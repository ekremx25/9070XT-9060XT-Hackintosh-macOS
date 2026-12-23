// Navi48Audio.cpp: see Navi48Audio.hpp. What it does and when:
//  - every 2 s (until found) it asks Navi48Bringup for a monitor that takes audio: the HDMI monitor of three displays (NVRAM navi48-hdmi3audio=1), else the
//    second display on DisplayPort when its EDID says so. Root may name one DisplayPort encoder (registry property Navi48AudioEncoder, -1 = automatic). Without one it never touches the audio function: no MMIO, no DMA, no sound device.
//  - with one: controller reset, codec read, the display side opened (Attach), the codec routed into it, then ONE output appears in macOS under the
//    monitor's name: 48 kHz, stereo, 16 bit; volume and mute are applied to the samples (HDMI has none of its own).
//  - sleep, shutdown: the stream stops first, then the display side is closed, then the controller goes back into reset. After a wake it looks again.
#include <IOKit/IOCommandGate.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>
#include <libkern/c++/OSData.h>
#include "Navi48Audio.hpp"

#define LOG(fmt, ...) IOLog("Navi48Audio: " fmt "\n", ##__VA_ARGS__)
OSDefineMetaClassAndStructors(Navi48Audio, IOAudioDevice)
OSDefineMetaClassAndStructors(Navi48AudioEngine, IOAudioEngine)

static constexpr uint32_t kDma = 2 * 4096 + n48pcm::kBytes;      // rings | buffer list | sound
static constexpr uint32_t kLooks = 90;                            // 3 minutes
static uint64_t nowNs() { uint64_t ns = 0; absolutetime_to_nanoseconds(mach_absolute_time(), &ns); return ns; }
void N48AudioIo::us(uint32_t n) { if (n >= 1000) IOSleep((n + 999) / 1000); else IODelay(n); }

static uint16_t reg16(IORegistryEntry *e, const char *key) {
	OSObject *o = e->copyProperty(key); uint16_t v = 0;
	if (OSData *d = OSDynamicCast(OSData, o)) if (d->getLength() >= 2) {
		const uint8_t *b = static_cast<const uint8_t *>(d->getBytesNoCopy()); v = static_cast<uint16_t>(b[0] | b[1] << 8);
	}
	OSSafeReleaseNULL(o); return v;
}
// RX 9070 / 9070 XT (7550, 7551) or RX 9060 XT (7590) as function 0 of the same slot; registry data only.
static IOPCIDevice *copyGpu(IOPCIDevice *hda) {
	IORegistryEntry *up = hda->copyParentEntry(gIOServicePlane); IOPCIDevice *gpu = nullptr;
	if (!up) return nullptr;
	if (OSIterator *it = up->getChildIterator(gIOServicePlane)) {
		while (OSObject *o = gpu ? nullptr : it->getNextObject()) {
			IOPCIDevice *d = OSDynamicCast(IOPCIDevice, o);
			if (!d || d == hda || d->getFunctionNumber() != 0 || d->getBusNumber() != hda->getBusNumber() ||
			    d->getDeviceNumber() != hda->getDeviceNumber() || reg16(d, "vendor-id") != 0x1002) continue;
			const uint16_t id = reg16(d, "device-id");
			if (id == 0x7550 || id == 0x7551 || id == 0x7590) { gpu = d; gpu->retain(); }
		}
		it->release();
	}
	up->release(); return gpu;
}

// ---- the device ----------------------------------------------------------------------------------------------------------------------------------
IOService *Navi48Audio::probe(IOService *provider, SInt32 *score) {
	IOPCIDevice *d = OSDynamicCast(IOPCIDevice, provider), *gpu = d ? copyGpu(d) : nullptr;
	if (!gpu) { LOG("no RX 9070 / 9060 XT beside this audio function: not used"); return nullptr; }
	gpu->release();
	return super::probe(provider, score);
}
void Navi48Audio::say(const char *fmt, ...) {
	char s[sizeof(text)]; va_list a; va_start(a, fmt); vsnprintf(s, sizeof(s), fmt, a); va_end(a);
	if (!strncmp(s, text, sizeof(text))) return;
	strlcpy(text, s, sizeof(text)); setProperty("Navi48AudioState", s); LOG("%s", s);
}
bool Navi48Audio::initHardware(IOService *provider) {
	IOPCIDevice *d = OSDynamicCast(IOPCIDevice, provider);
	if (!d || !super::initHardware(provider)) return false;
	pci = d; pci->retain();
	setDeviceName("Monitor"); setDeviceShortName("Monitor"); setManufacturerName("AMD"); setDeviceTransportType('hdmi');
	timer = IOTimerEventSource::timerEventSource(this, [](OSObject *o, IOTimerEventSource *) { static_cast<Navi48Audio *>(o)->look(); });
	if (!timer || getWorkLoop()->addEventSource(timer) != kIOReturnSuccess) { OSSafeReleaseNULL(timer); OSSafeReleaseNULL(pci); return false; }
	say("waiting for a monitor that takes audio");
	timer->setTimeoutMS(2000);
	return true;
}
void Navi48Audio::look() {
	if (closing || asleep || stuck || !timer) return;
	n48audabi::Message m;
	if (display(n48audabi::OpList, 3, m, n48audabi::kAskDp | forced << 8) == n48audabi::kOk && m.hdmi) {
		dig = (m.hdmi & 0xff) - 1;
		m.name[15] = 0; if (!m.name[0]) strlcpy(m.name, "Monitor", sizeof(m.name));
		if (strncmp(name, m.name, sizeof(name))) {
			strlcpy(name, m.name, sizeof(name)); setDeviceName(name); setDeviceShortName(name); setDeviceTransportType(m.hdmi & n48audabi::kIsDp ? 'dprt' : 'hdmi');
			if (engine) engine->setDescription(name);
		}
		if (!ready && !controller()) quiet(nullptr);
		if (stuck || link.failed) return;      // the codec did not answer once: it is not asked again before a sleep or a restart
		if (ready && !attached && path()) {
			if (!engine) {
				Navi48AudioEngine *e = OSTypeAlloc(Navi48AudioEngine);
				if (e && e->init(this) && activateAudioEngine(e) == kIOReturnSuccess) engine = e;      // our reference stays with `engine`
				else { OSSafeReleaseNULL(e); quiet(nullptr); say("the sound device could not be made"); return; }
			} else if (paused) { paused = false; engine->resumeAudioEngine(); }
			say("ready: %s on encoder %u, pin %u, converter %u", name, dig, pin, converter);
			return;
		}
		if (attached || stuck || link.failed) return;
	}
	if (++looks < kLooks) timer->setTimeoutMS(2000);
	else say("no monitor that takes audio was found; looking again after a sleep or a restart");
}
bool Navi48Audio::controller() {
	UInt8 pm = 0;
	if (!pci->findPCICapability(kIOPCIPowerManagementCapability, &pm) || !pm) { say("no PM capability"); return false; }
	const UInt16 cs = pci->configRead16(static_cast<UInt8>(pm + 4)), cmd = pci->configRead16(kIOPCIConfigCommand);
	if (cs == 0xFFFF || cmd == 0xFFFF || (cs & 3)) { say("the audio function is not awake (pmcsr %#x, command %#x)", cs, cmd); return false; }
	if (!opened && !(opened = pci->open(this))) { say("another driver holds the audio function"); return false; }
	if (!bar) bar = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
	if (!bar || bar->getLength() < 0x4000) { say("BAR0 not mapped"); return false; }
	if (!cpu) {
		buf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMapInhibitCache, kDma, 0xFFFFF000ull);
		mapper = IOMapper::copyMapperForDevice(pci);
		dma = buf ? IODMACommand::withSpecification(kIODMACommandOutputHost64, 32, 0, IODMACommand::kMapped, 0, 128, mapper, nullptr) : nullptr;
		UInt64 off = 0; IODMACommand::Segment64 seg {}; UInt32 n = 1;
		if (!dma || dma->setMemoryDescriptor(buf, false) != kIOReturnSuccess) { say("no DMA buffer"); return false; }
		if (dma->prepare() != kIOReturnSuccess) { dma->clearMemoryDescriptor(false); OSSafeReleaseNULL(dma); say("no DMA buffer"); return false; }
		if (dma->gen64IOVMSegments(&off, &seg, &n) != kIOReturnSuccess || n != 1 || seg.fLength != kDma || (seg.fIOVMAddr & 127) || seg.fIOVMAddr + kDma > (1ull << 32)) {
			dma->complete(); dma->clearMemoryDescriptor(false); OSSafeReleaseNULL(dma); say("DMA buffer not usable"); return false;
		}
		bus = seg.fIOVMAddr; cpu = static_cast<uint32_t *>(buf->getBytesNoCopy());
	}
	pci->configWrite16(kIOPCIConfigCommand, static_cast<UInt16>(cmd | kIOPCICommandMemorySpace | kIOPCICommandBusMaster));
	io.m = reinterpret_cast<volatile uint8_t *>(bar->getVirtualAddress());
	const uint16_t cap = io.r16(n48hda::GCAP);
	if (cap == 0xFFFF || !(cap >> 12)) { say("the audio controller does not answer (%#x)", cap); return false; }
	stream = cap >> 8 & 15;
	memset(cpu, 0, kDma); link.failed = nullptr;
	const uint16_t mask = link.begin(bus, cpu);
	ready = mask && link.read(mask, &codec);      // on a failure look() ends with quiet(), which puts the controller back into reset
	if (!ready) say("audio codec: %s", link.failed ? link.failed : "?");
	return ready;
}
bool Navi48Audio::path() {
	pin = static_cast<uint8_t>(3 + 2 * dig); converter = 0;      // AMD display codecs: pin 3, 5, 7, 9 = endpoint 0-3
	for (unsigned i = 0; i < codec.pins; i++) if (codec.pin[i].node == pin) converter = codec.pin[i].firstInput;
	if (!converter) { say("encoder %u has no audio pin", dig); return false; }
	n48audabi::Message m; const uint32_t rc = display(n48audabi::OpAttach, dig, m);
	if (rc != n48audabi::kOk) { say("the display side answered %u (lit %#x)", rc, m.lit); return false; }      // busy: the next look asks again
	attached = true;
	if (link.route(codec.address, converter, pin, static_cast<uint8_t>(stream + 1))) return true;
	quiet(nullptr); say("audio route: %s", link.failed ? link.failed : "?");
	return false;
}
bool Navi48Audio::play() {
	if (!attached || !ready || closing || asleep) return false;
	memset(pcm(), 0, n48pcm::kBytes);
	playing = link.play(stream, static_cast<uint8_t>(stream + 1), bus + 4096, cpu + 1024, bus + 8192, n48pcm::kPartBytes, n48pcm::kParts);
	if (!playing) say("stream: %s", link.failed ? link.failed : "?");
	return playing;
}
void Navi48Audio::silence() {
	if (!playing) return;
	playing = false;
	if (!link.silence()) say("the stream did not stop");
}
uint32_t Navi48Audio::frame() { const uint32_t f = playing ? link.position() / n48pcm::kFrameBytes : 0; return f < n48pcm::kFrames ? f : 0; }
void Navi48Audio::quiet(const char *why) {
	silence();
	if (attached) { n48audabi::Message m; attached = false; display(n48audabi::OpDetach, dig, m); }
	if (io.m && opened) {
		const UInt16 cmd = pci->configRead16(kIOPCIConfigCommand);
		if (cmd != 0xFFFF && (cmd & kIOPCICommandMemorySpace)) {
			if (!link.halt()) stuck = true;
			pci->configWrite16(kIOPCIConfigCommand, static_cast<UInt16>(cmd & ~kIOPCICommandBusMaster));      // nothing of ours reads memory from here on
		}
	}
	ready = false;
	if (stuck) say("the audio controller did not stop: off until the next restart"); else if (why) say("%s", why);
}
IOReturn Navi48Audio::quietGated(OSObject *me, void *why, void *, void *, void *) {
	Navi48Audio *a = static_cast<Navi48Audio *>(me);
	a->closing = true; if (a->timer) a->timer->cancelTimeout();
	a->quiet(static_cast<const char *>(why)); return kIOReturnSuccess;
}
IOReturn Navi48Audio::performPowerStateChange(IOAudioDevicePowerState from, IOAudioDevicePowerState to, UInt32 *) {
	if (to == kIOAudioDeviceSleep && !asleep) {
		asleep = true; if (timer) timer->cancelTimeout();
		if (engine && !paused) { paused = true; engine->pauseAudioEngine(); }
		quiet("asleep");
	} else if (from == kIOAudioDeviceSleep && asleep) {
		asleep = false; looks = 0; link.failed = nullptr;
		if (timer && !closing) timer->setTimeoutMS(3000);      // the display side comes back first; look() resumes the engine
	}
	return kIOReturnSuccess;
}
// Navi48AudioEncoder = 0..3: serve the DisplayPort monitor on this encoder, whatever its EDID says; -1 = automatic. Root only.
IOReturn Navi48Audio::setProperties(OSObject *properties) {
	OSDictionary *d = OSDynamicCast(OSDictionary, properties);
	OSNumber *n = d ? OSDynamicCast(OSNumber, d->getObject("Navi48AudioEncoder")) : nullptr;
	if (!n) return super::setProperties(properties);
	if (IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeAdministrator) != kIOReturnSuccess) return kIOReturnNotPrivileged;
	const int32_t to = static_cast<int32_t>(n->unsigned32BitValue());
	if (to < -1 || to > 3) return kIOReturnBadArgument;
	IOCommandGate *g = getCommandGate();
	return g ? g->runAction(&Navi48Audio::chooseGated, reinterpret_cast<void *>(static_cast<uintptr_t>(to + 1))) : kIOReturnNotReady;
}
IOReturn Navi48Audio::chooseGated(OSObject *me, void *to, void *, void *, void *) {
	Navi48Audio *a = static_cast<Navi48Audio *>(me);
	if (a->closing || a->asleep || a->stuck) return kIOReturnNotReady;
	a->timer->cancelTimeout(); a->forced = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(to));
	if (a->engine && !a->paused) { a->paused = true; a->engine->pauseAudioEngine(); }      // as before a sleep; look() resumes it
	a->quiet("another monitor was chosen"); a->looks = 0; a->link.failed = nullptr;
	a->timer->setTimeoutMS(200);
	return kIOReturnSuccess;
}
void Navi48Audio::systemWillShutdown(IOOptionBits specifier) {
	if (IOCommandGate *g = getCommandGate()) g->runAction(&Navi48Audio::quietGated, const_cast<char *>("shutting down"));
	super::systemWillShutdown(specifier);
}
void Navi48Audio::stop(IOService *provider) {
	if (IOCommandGate *g = getCommandGate()) g->runAction(&Navi48Audio::quietGated, nullptr);
	if (timer) { getWorkLoop()->removeEventSource(timer); OSSafeReleaseNULL(timer); }
	super::stop(provider);
	if (opened) { pci->close(this); opened = false; }
}
void Navi48Audio::free() {
	OSSafeReleaseNULL(engine);
	if (!stuck) {      // otherwise the buffer stays mapped for the rest of the boot
		if (dma) { if (cpu) dma->complete(); dma->clearMemoryDescriptor(false); }
		OSSafeReleaseNULL(dma); OSSafeReleaseNULL(buf); OSSafeReleaseNULL(mapper);
	}
	OSSafeReleaseNULL(bar); OSSafeReleaseNULL(pci);
	super::free();
}
// Navi48Bringup's answer, or kNotReady when it is not there.
uint32_t Navi48Audio::display(uint32_t op, uint32_t encoder, n48audabi::Message &m, uint32_t ask) {
	m = n48audabi::Message {}; m.magic = n48audabi::kMagic; m.op = op; m.dig = encoder; m.lit = ask; m.rc = n48audabi::kNotReady;
	IOPCIDevice *gpu = copyGpu(pci); IOService *driver = nullptr;
	if (!gpu) return m.rc;
	if (OSIterator *it = gpu->getChildIterator(gIOServicePlane)) {
		while (OSObject *o = driver ? nullptr : it->getNextObject()) if (o->metaCast("Navi48Bringup")) { driver = OSDynamicCast(IOService, o); if (driver) driver->retain(); }
		it->release();
	}
	gpu->release();
	if (!driver) return m.rc;
	const OSSymbol *fn = OSSymbol::withCStringNoCopy(N48_AUDIO_PATH_FUNCTION);
	const IOReturn r = fn ? driver->callPlatformFunction(fn, false, this, &m, nullptr, nullptr) : kIOReturnNoMemory;
	OSSafeReleaseNULL(fn); driver->release();
	return r == kIOReturnSuccess ? m.rc : static_cast<uint32_t>(n48audabi::kNotReady);
}

// ---- the engine ----------------------------------------------------------------------------------------------------------------------------------
bool Navi48AudioEngine::init(Navi48Audio *d) { if (!d || !super::init(nullptr)) return false; device = d; return true; }
bool Navi48AudioEngine::initHardware(IOService *provider) {
	if (!super::initHardware(provider)) return false;
	const IOAudioSampleRate rate = { n48pcm::kRate, 0 };
	setDescription(device->monitor()); setSampleRate(&rate); setNumSampleFramesPerBuffer(n48pcm::kFrames);
	setSampleOffset(256);      // the controller fetches ahead of what it plays
	timer = IOTimerEventSource::timerEventSource(this, [](OSObject *o, IOTimerEventSource *) { static_cast<Navi48AudioEngine *>(o)->tick(); });
	if (!timer || getWorkLoop()->addEventSource(timer) != kIOReturnSuccess) { OSSafeReleaseNULL(timer); return false; }
	IOAudioStream *s = OSTypeAlloc(IOAudioStream);
	if (!s || !s->initWithAudioEngine(this, kIOAudioStreamDirectionOutput, 1)) { OSSafeReleaseNULL(s); return false; }
	IOAudioStreamFormat f {}; f.fNumChannels = 2; f.fSampleFormat = kIOAudioStreamSampleFormatLinearPCM; f.fNumericRepresentation = kIOAudioStreamNumericRepresentationSignedInt;
	f.fBitDepth = 16; f.fBitWidth = 16; f.fAlignment = kIOAudioStreamAlignmentHighByte; f.fByteOrder = kIOAudioStreamByteOrderLittleEndian; f.fIsMixable = true;
	s->setSampleBuffer(device->pcm(), n48pcm::kBytes);
	s->addAvailableFormat(&f, &rate, &rate); s->setFormat(&f, false);
	const bool ok = addAudioStream(s) == kIOReturnSuccess; s->release();
	if (!ok) return false;
	if (IOAudioLevelControl *v = IOAudioLevelControl::createVolumeControl(static_cast<SInt32>(volume), 0, n48pcm::kVolumeMax, -(50 << 16), 0, kIOAudioControlChannelIDAll, "All", 0, kIOAudioControlUsageOutput)) {
		v->setValueChangeHandler(&Navi48AudioEngine::volumeChanged, this); addDefaultAudioControl(v); v->release();
	}
	if (IOAudioToggleControl *t = IOAudioToggleControl::createMuteControl(false, kIOAudioControlChannelIDAll, "All", 1, kIOAudioControlUsageOutput)) {
		t->setValueChangeHandler(&Navi48AudioEngine::muteChanged, this); addDefaultAudioControl(t); t->release();
	}
	return true;
}
IOReturn Navi48AudioEngine::volumeChanged(OSObject *me, IOAudioControl *, SInt32, SInt32 to) {
	static_cast<Navi48AudioEngine *>(me)->volume = static_cast<uint32_t>(to < 0 ? 0 : to > n48pcm::kVolumeMax ? n48pcm::kVolumeMax : to); return kIOReturnSuccess;
}
IOReturn Navi48AudioEngine::muteChanged(OSObject *me, IOAudioControl *, SInt32, SInt32 to) { static_cast<Navi48AudioEngine *>(me)->muted = to != 0; return kIOReturnSuccess; }
IOReturn Navi48AudioEngine::performAudioEngineStart() {
	if (!device->play()) return kIOReturnNotReady;
	loop.start(nowNs()); takeTimeStamp(false); running = true; timer->setTimeoutMS(10);
	return kIOReturnSuccess;
}
IOReturn Navi48AudioEngine::performAudioEngineStop() { running = false; if (timer) timer->cancelTimeout(); device->silence(); return kIOReturnSuccess; }
UInt32 Navi48AudioEngine::getCurrentSampleFrame() { return device->frame(); }
void Navi48AudioEngine::tick() {
	if (!running) return;
	const uint64_t a = nowNs(); const uint32_t f = device->frame(); const uint64_t b = nowNs(); uint64_t at[4];
	const unsigned n = loop.poll(a + (b - a) / 2, f, at);
	for (unsigned i = 0; i < n; i++) { AbsoluteTime t; nanoseconds_to_absolutetime(at[i], &t); takeTimeStamp(true, &t); }
	timer->setTimeoutMS(10);
}
IOReturn Navi48AudioEngine::performFormatChange(IOAudioStream *, const IOAudioStreamFormat *, const IOAudioSampleRate *rate) {
	return !rate || (rate->whole == n48pcm::kRate && !rate->fraction) ? kIOReturnSuccess : kIOReturnUnsupported;
}
IOReturn Navi48AudioEngine::clipOutputSamples(const void *mix, void *out, UInt32 first, UInt32 frames, const IOAudioStreamFormat *, IOAudioStream *) {
	if (first >= n48pcm::kFrames || frames > n48pcm::kFrames - first) return kIOReturnBadArgument;
	const uint32_t *in = static_cast<const uint32_t *>(mix) + first * 2, g = muted ? 0u : n48pcm::kGain[volume];
	int16_t *to = static_cast<int16_t *>(out) + first * 2;
	for (UInt32 i = 0; i < frames * 2; i++) to[i] = n48pcm::sample(in[i], g);
	return kIOReturnSuccess;
}
void Navi48AudioEngine::stop(IOService *provider) {
	running = false;
	if (timer) { timer->cancelTimeout(); if (getWorkLoop()) getWorkLoop()->removeEventSource(timer); OSSafeReleaseNULL(timer); }
	super::stop(provider);
}
void Navi48AudioEngine::free() { OSSafeReleaseNULL(timer); super::free(); }
