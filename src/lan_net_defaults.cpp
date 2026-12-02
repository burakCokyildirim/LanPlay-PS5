// SPDX-License-Identifier: GPL-3.0-or-later
// Linker wraps for internet play (tools/build.sh adds them only when
// LANPLAY_ENABLE_INTERNET is 1). libchiaki's holepunch code uses libcurl and
// libevent with their desktop defaults, which do not fit this console:
//  - libcurl was built to read /user/homebrew/etc/ca-bundle.crt, a file the app
//    does not have, so every PSN request would fail certificate verification.
//  - libevent would pick kqueue; poll() is what libcurl already uses here.
//  - getifaddrs is unproven in this sandbox, and holepunch.c would silently
//    offer an empty local address when it fails.
#include "lan_internet_play.hpp"

#if CLOUDPLAY_PS5 && LANPLAY_ENABLE_INTERNET
#include "ca_bundle.h"
#include "lan_local_ip.hpp"

#include <curl/curl.h>
#include <event2/event.h>

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>

#include <cstdarg>
#include <new>
#include <string>
#include <unistd.h>

#undef curl_easy_setopt

namespace {

constexpr const char *kCaBundlePath = "/app0/assets/ca-certificates.crt";
constexpr long kConnectTimeoutSeconds = 15;

// What holepunch.c looks for: an IPv4 address on an interface that is up.
bool has_usable_address(const ifaddrs *list) {
    constexpr unsigned kMask = IFF_UP | IFF_RUNNING | IFF_LOOPBACK;
    for (const ifaddrs *entry = list; entry; entry = entry->ifa_next)
        if (entry->ifa_addr && entry->ifa_addr->sa_family == AF_INET &&
            (entry->ifa_flags & kMask) == (IFF_UP | IFF_RUNNING))
            return true;
    return false;
}

constexpr char kFallbackName[] = "lanplay0";

struct FallbackInterface {
    ifaddrs entry{};
    sockaddr_in address{};
};

ifaddrs *fallback_interface() {
    const std::string ip = lanplay::local_ipv4_address();
    auto *fallback = new (std::nothrow) FallbackInterface;
    if (!fallback) return nullptr;
    fallback->address.sin_len = sizeof(fallback->address);
    fallback->address.sin_family = AF_INET;
    if (ip.empty() || inet_pton(AF_INET, ip.c_str(), &fallback->address.sin_addr) != 1) {
        delete fallback;
        return nullptr;
    }
    fallback->entry.ifa_name = const_cast<char *>(kFallbackName);
    fallback->entry.ifa_flags = IFF_UP | IFF_RUNNING;
    fallback->entry.ifa_addr = reinterpret_cast<sockaddr *>(&fallback->address);
    return &fallback->entry;
}

bool pipes_available() {
    int fds[2];
    if (pipe(fds) != 0) return false;
    (void)close(fds[0]);
    (void)close(fds[1]);
    return true;
}

} // namespace

extern "C" {

CURL *__real_curl_easy_init(void);
CURLcode __real_curl_easy_setopt(CURL *handle, CURLoption option, ...);
struct event_base *__real_event_base_new(void);
int __real_getifaddrs(struct ifaddrs **list);
void __real_freeifaddrs(struct ifaddrs *list);

static CURLcode use_app_ca_bundle(CURL *handle) {
    size_t size = 0;
    const unsigned char *data = cloudplay_ca_bundle(&size);
    if (!data) return CURLE_SSL_CACERT_BADFILE;
    // The bundle stays in memory for the whole run.
    struct curl_blob blob = {const_cast<unsigned char *>(data), size, CURL_BLOB_NOCOPY};
    return __real_curl_easy_setopt(handle, CURLOPT_CAINFO_BLOB, &blob);
}

CURL *__wrap_curl_easy_init(void) {
    CURL *handle = __real_curl_easy_init();
    if (!handle) return nullptr;
    (void)__real_curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    (void)__real_curl_easy_setopt(handle, CURLOPT_IPRESOLVE, static_cast<long>(CURL_IPRESOLVE_V4));
    (void)__real_curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, kConnectTimeoutSeconds);
    // chiaki's certificate chain recovery reads the file; TLS uses the blob.
    (void)__real_curl_easy_setopt(handle, CURLOPT_CAINFO, kCaBundlePath);
    (void)use_app_ca_bundle(handle);
    return handle;
}

// Every curl option is one 64-bit integer or pointer argument on this ABI.
CURLcode __wrap_curl_easy_setopt(CURL *handle, unsigned int option_value, ...) {
    static_assert(sizeof(CURLoption) == sizeof(unsigned int));
    const CURLoption option = static_cast<CURLoption>(option_value);
    va_list arguments;
    va_start(arguments, option_value);
    void *value = va_arg(arguments, void *);
    va_end(arguments);
    // holepunch.c probes for blob support with NULL, which would drop ours.
    if (option == CURLOPT_CAINFO_BLOB && !value) return use_app_ca_bundle(handle);
    return __real_curl_easy_setopt(handle, option, value);
}

struct event_base *__wrap_event_base_new(void) {
    // libevent's poll backend exits the process when it cannot make a pipe.
    if (!pipes_available()) return __real_event_base_new();
    struct event_config *config = event_config_new();
    if (!config) return nullptr;
    struct event_base *base = nullptr;
    if (event_config_avoid_method(config, "kqueue") == 0) base = event_base_new_with_config(config);
    event_config_free(config);
    return base;
}

int __wrap_getifaddrs(struct ifaddrs **list) {
    const int result = __real_getifaddrs(list);
    if (result == 0 && has_usable_address(*list)) return 0;
    ifaddrs *fallback = fallback_interface();
    if (!fallback) return result;
    if (result == 0 && *list) __real_freeifaddrs(*list);
    *list = fallback;
    return 0;
}

void __wrap_freeifaddrs(struct ifaddrs *list) {
    // The entry is the first member of FallbackInterface.
    if (list && list->ifa_name == kFallbackName) delete reinterpret_cast<FallbackInterface *>(list);
    else if (list) __real_freeifaddrs(list);
}

} // extern "C"
#endif
