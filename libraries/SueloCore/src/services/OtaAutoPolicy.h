#pragma once
namespace suelo {
// Pure policy; actual controller still rechecks its preconditions before entering maintenance.
struct OtaAutoInputs {
 bool optedIn, polling, installerIdle, online, clockSynced;
 bool maintenance, bootPending, faultLatched, storageFault, eventPending;
 bool newer, statusValid, powerKnown, zafBusy, hxBusy, powerOn, inhibited, armed;
};
inline bool canAutoInstall(const OtaAutoInputs& s){
 return s.optedIn&&s.polling&&s.installerIdle&&s.online&&s.clockSynced&&
 !s.maintenance&&!s.bootPending&&!s.faultLatched&&!s.storageFault&&!s.eventPending&&
 s.newer&&s.statusValid&&s.powerKnown&&!s.zafBusy&&!s.hxBusy&&(!s.powerOn||s.inhibited||s.armed);
}
}
