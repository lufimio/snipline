#pragma once

#include <QtGlobal>

namespace snip {

inline bool startupTimingEnabled() {
#if defined(SNIPLINE_ENABLE_TIMING_LOGS) && SNIPLINE_ENABLE_TIMING_LOGS
  return qEnvironmentVariableIsSet("SNIPLINE_TRACE_STARTUP");
#else
  return false;
#endif
}

} // namespace snip
