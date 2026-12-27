#pragma once
namespace supota {
// Pure predicates shared by production controller and host tests.
struct SafetyInputs {
  bool hardwareOK, otaStorageOK, pulseActive;
  bool contactsResting, configClean, maintenance, rebootPending, startupReady;
};
inline bool safe(const SafetyInputs& s) {
  return s.hardwareOK && s.otaStorageOK &&
    !s.pulseActive && s.contactsResting && s.configClean &&
    !s.maintenance && !s.rebootPending && s.startupReady;
}
inline bool resetBlocked(bool installing,bool bootPending,bool failureLatched,bool journalOK) {
  return installing || bootPending || failureLatched || !journalOK;
}
}
