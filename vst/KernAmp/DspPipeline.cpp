// SetRealtimePriority for DspPipeline's worker (see DspPipeline.h). Best effort on every platform.
#include "DspPipeline.h"

#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif

namespace kernamp {

bool SetRealtimePriority(double periodSec) {
#if defined(__APPLE__)
  // the time-constraint policy CoreAudio's own I/O threads use: a period (the buffer), the computation the thread needs
  // in it, and the window it must be done in. The computation asked for is half the period (the kernel may refuse more);
  // "preemptible" so a busy worker cannot starve the host's own audio thread.
  mach_timebase_info_data_t tb;
  mach_timebase_info(&tb);
  const double ticksPerSec = 1e9 * (double)tb.denom / (double)tb.numer;
  const double p = periodSec > 0.0005 ? periodSec : 0.0005;
  thread_time_constraint_policy_data_t pol;
  pol.period = (uint32_t)(p * ticksPerSec);
  pol.computation = (uint32_t)(0.5 * p * ticksPerSec);
  pol.constraint = (uint32_t)(p * ticksPerSec);
  pol.preemptible = 1;
  return thread_policy_set(mach_thread_self(), THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&pol,
                           THREAD_TIME_CONSTRAINT_POLICY_COUNT) == KERN_SUCCESS;
#elif defined(_WIN32)
  (void)periodSec;
  return SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL) != 0;
#else
  (void)periodSec;
  sched_param sp{};
  sp.sched_priority = sched_get_priority_min(SCHED_FIFO) + 10;
  return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0;   // needs a permission most desktops do not give
#endif
}

}  // namespace kernamp
