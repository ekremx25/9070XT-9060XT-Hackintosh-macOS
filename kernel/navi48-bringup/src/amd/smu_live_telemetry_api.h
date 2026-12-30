#pragma once
#include "../Navi48LiveTelemetryABI.h"
#include "../Navi48BootCaptureGate.h"
#include "../Navi48PostEngineABI.h"
#include "n48_tune_live_pure.h"
#include "n48_boost_pure.h"
#include "n48_thermal_monitor_pure.h"
namespace amdgpu {
struct DeviceContext;
void smu_live_telemetry(const DeviceContext&,const n48captureboot::ReadTicket&,Navi48LiveTelemetry&);
void dal_n44_sensors(const DeviceContext&,const n48captureboot::ReadTicket&,Navi48LiveTelemetry&);
void smu_n44_sensors_locked(const DeviceContext&,const n48captureboot::ReadTicket&,Navi48LiveTelemetry&);
void n44_sensor_log(const char*,uint32_t,uint32_t);
// 0.1.199 (n48_tune_live_pure.h, kernel_smu_tune_live.inc): one change of the undervolt / power limit / fan curve while the system runs.
// smu_tune_live_attempt = the whole step (reads NVRAM, writes the run marker, picks the path); dal_dp_tune_live / dal_tune_live = the two owners;
// smu_tune_live_locked = the messages, under the owner and the mailbox lock.
bool smu_tune_live_attempt(DeviceContext&,const n48captureboot::ReadTicket&,bool tune,bool fan,bool last,char*text,size_t cap);
// 0.1.203 (n48_app_profile_pure.h, kernel_smu_app_profile.inc): one switch to a slot of navi48-profiles. true = busy, nothing sent, ask again.
bool smu_app_profile_attempt(DeviceContext&,const n48captureboot::ReadTicket&,const n48prof::Table&,uint32_t slot,bool*done,char*text,size_t cap);
bool smu_app_profile_current(const DeviceContext&);      // the last switch still holds (the power firmware was not started again since)
n48prof::Change smu_app_profile_change(const DeviceContext&,const n48prof::Table&,uint32_t slot);      // 0.1.207
// 0.1.225, the busy boost's lowest clock (n48boost::floor_wanted), on the profile's own thread call. due: something is to be sent. attempt: true = busy, come back
bool smu_boost_floor_due(const DeviceContext&,bool wanted);
bool smu_boost_floor_attempt(DeviceContext&,const n48captureboot::ReadTicket&,bool wanted);
bool smu_app_profile_needed(const n48prof::Table&,uint32_t slot);      // false: slot 0 with nothing to undo and no power limit of the OC page
bool dal_dp_tune_live(DeviceContext&,const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&);
void dal_tune_live(const DeviceContext&,const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&);
void smu_tune_live_locked(const DeviceContext&,const n48captureboot::ReadTicket&,uint32_t token,const n48tunelive::Want&,n48tunelive::Report&,bool beside=false);
void vcn50Profile(DeviceContext&,const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&);      // 0.1.208: beside a running video (vcn50_dal.inc)
bool vcn50Reading(DeviceContext&,n48tmon::Reading*);      // 0.1.209: the temperature / clock / power reading there
void smu_observe_mailboxes(const DeviceContext&,const n48captureboot::ReadTicket&,Navi48MailboxObservation&);
}
namespace n48dcn { void tuneLive(const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&); }   // 0.1.199: under the kept DisplayPort owner
namespace n48vcnrt {
void tuneLive(const amdgpu::DeviceContext&,const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&);   // 0.1.199: without a DisplayPort owner
bool besideVideo();      // 0.1.208: the video engine is on in the bracket of the kept DisplayPort owner, where a profile can be sent without stopping it
void tuneBeside(amdgpu::DeviceContext&,const n48captureboot::ReadTicket&,const n48tunelive::Want&,n48tunelive::Report&);
bool readBeside(amdgpu::DeviceContext&,n48tmon::Reading*);      // 0.1.209: the temperature / clock / power reading the same way
void sampleN44Sensors(const amdgpu::DeviceContext&,const n48captureboot::ReadTicket&,Navi48LiveTelemetry&);
}
