// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>

namespace cloudplay {

// While one exists, the HTTPS diagnostics (catalog_trace.cpp, psn_resolve.cpp)
// write no headers, curl text, response fields or addresses to debug.log.
// Used for the LAN account sign-in, whose requests carry tokens.
class HttpTraceQuiet {
public:
    HttpTraceQuiet() { count_.fetch_add(1); }
    ~HttpTraceQuiet() { count_.fetch_sub(1); }
    HttpTraceQuiet(const HttpTraceQuiet &) = delete;
    HttpTraceQuiet &operator=(const HttpTraceQuiet &) = delete;
    static bool active() { return count_.load() > 0; }

private:
    inline static std::atomic<int> count_{0};
};

} // namespace cloudplay
