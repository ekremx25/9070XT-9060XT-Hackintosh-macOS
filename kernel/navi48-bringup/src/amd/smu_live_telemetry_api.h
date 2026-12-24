#pragma once
#include "../Navi48LiveTelemetryABI.h"
#include "../Navi48BootCaptureGate.h"
#include "../Navi48PostEngineABI.h"
#include "n48_tune_live_pure.h"
namespace amdgpu {
struct DeviceContext;
void smu_live_telemetry(const DeviceContext&,const n48captureboot::ReadTicket&,Navi48LiveTelemetry&);
void dal_n44_sensors(const DeviceContext&,const n48captureboot::ReadTicket&,Navi48LiveTelemetry&);
void smu_n44_sensors_locked(const DeviceContext&,const n48captureboot::ReadTicket&,Navi48LiveTelemetry&);
// 0.1.199 (n48_tune_live_pure.h, kernel_smu_tune_live.inc): one change of the undervolt / power limit / fan curve while the system runs.
// smu_tune_live_attempt = the whole step (reads NVRAM, writes the run marker, picks the path); dal_dp_tune_live / dal_tune_live = the two owners;
// smu_tune_live_locked = the messages, under the owner and the mailbox lock.
bool smu_tune_live_attempt(DeviceContext&,const n48captureboot::ReadTicket&,bool tune,bool fan,bool last,char*text,size_t cap);
bool dal_dp_tune_live(DeviceContext&,const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&);
void dal_tune_live(const DeviceContext&,const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&);
void smu_tune_live_locked(const DeviceContext&,const n48captureboot::ReadTicket&,uint32_t token,const n48tunelive::Want&,n48tunelive::Report&);
void smu_observe_mailboxes(const DeviceContext&,const n48captureboot::ReadTicket&,Navi48MailboxObservation&);
}
namespace n48dcn { void tuneLive(const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&); }   // 0.1.199: under the kept DisplayPort owner
namespace n48vcnrt {
void tuneLive(const amdgpu::DeviceContext&,const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&);   // 0.1.199: without a DisplayPort owner
void sampleN44Sensors(const amdgpu::DeviceContext&,const n48captureboot::ReadTicket&,Navi48LiveTelemetry&);
}
