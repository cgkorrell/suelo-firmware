#pragma once
#include <atomic>
namespace suelo {
// Runtime only: 0 quiet, 1 normal, 2 debug. Errors always printed.
inline std::atomic<unsigned>& serviceLogLevel(){static std::atomic<unsigned> level{1};return level;}
inline bool serviceDebug(){return serviceLogLevel().load()==2;}
}
