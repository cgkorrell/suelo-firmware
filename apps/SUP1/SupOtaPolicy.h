#pragma once
namespace supota {
// Pure predicates shared by production controller and host tests.
struct SafetyInputs {
  bool hardwareOK, storageOK, otaStorageOK, feedbackFault, pulseActive, inFlight;
  bool contactsResting, configClean, maintenance, rebootPending, startupReady;
};
inline bool safe(const SafetyInputs& s) {
  return s.hardwareOK && s.storageOK && s.otaStorageOK && !s.feedbackFault &&
    !s.pulseActive && !s.inFlight && s.contactsResting && s.configClean &&
    !s.maintenance && !s.rebootPending && s.startupReady;
}
inline bool resetBlocked(bool installing,bool bootPending,bool failureLatched,bool journalOK) {
  return installing || bootPending || failureLatched || !journalOK;
}
}
