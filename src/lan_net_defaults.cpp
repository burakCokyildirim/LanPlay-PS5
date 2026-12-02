// SPDX-License-Identifier: GPL-3.0-or-later
// Linker wraps for "Play over PSN" (tools/build.sh adds them to every build).
//
// libchiaki's holepunch code uses libcurl and libevent with their desktop
// defaults, which do not fit this console:
//  - libcurl was built to read /user/homebrew/etc/ca-bundle.crt, a file the app
//    does not have, so every PSN request would fail certificate verification.
//  - libevent would pick kqueue; poll() is what libcurl already uses here.
//  - getifaddrs is unproven in this sandbox, and holepunch.c would silently
//    offer an empty local address when it fails.
//
// getaddrinfo: the PacBrew libcurl resolves names with its threaded resolver
// (no c-ares; libcurl.a's asyn-thrdd.o calls getaddrinfo), and psn_resolve.cpp
// builds our HTTP client's CURLOPT_RESOLVE entries with getaddrinfo too. So
// this one hook covers our HTTP client and libchiaki's curl handles. While
// "Play over PSN" is on, a name under kPsnDnsSuffixes whose system answer is
// missing or not public (a DNS filter such as nanoDNS) is resolved over
// DNS-over-HTTPS (lan_psn_dns.hpp). Every other name, and every name while it
// is off, goes to the socket shim's getaddrinfo (src/ps5_sockets.c) unchanged.
#include "lan_psn_dns.hpp"

#if CLOUDPLAY_PS5
#include "app_log.hpp"
#include "ca_bundle.h"
#include "lan_local_ip.hpp"

#include <curl/curl.h>
#include <event2/event.h>

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>

#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <new>
#include <string>
#include <unistd.h>
#include <vector>

#undef curl_easy_setopt

extern "C" int __real_getaddrinfo(const char *node, const char *service,
                                  const struct addrinfo *hints, struct addrinfo **result);

namespace {

constexpr const char *kCaBundlePath = "/app0/assets/ca-certificates.crt";
constexpr long kConnectTimeoutSeconds = 15;
// One resolver may take this long before the next one is asked.
constexpr long kDohConnectTimeoutMs = 4000;
constexpr long kDohTimeoutMs = 6000;
// Addresses handed to the caller from one DNS-over-HTTPS answer.
constexpr size_t kReplyAddresses = 4;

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

// ---- DNS-over-HTTPS -------------------------------------------------------

size_t append_capped(char *data, size_t size, size_t count, void *user) {
    auto *body = static_cast<std::vector<uint8_t> *>(user);
    if (count != 0 && size > SIZE_MAX / count) return 0;
    const size_t bytes = size * count;
    if (bytes > lanplay::kPsnDnsMaxMessageBytes - body->size()) return 0;  // ends the transfer
    body->insert(body->end(), data, data + bytes);
    return bytes;
}

// RFC 8484 POST. The URL is an IP address, so no lookup happens here; the
// certificate is checked against that address with the app's CA bundle
// (__wrap_curl_easy_init). Nothing of it is logged.
lanplay::PsnDohReply doh_post(const std::string &url, const std::vector<uint8_t> &query) {
    lanplay::PsnDohReply reply;
    CURL *curl = curl_easy_init();
    if (!curl) return reply;
    curl_slist *headers = curl_slist_append(nullptr, "Content-Type: application/dns-message");
    if (headers) {
        curl_slist *more = curl_slist_append(headers, "Accept: application/dns-message");
        if (more) headers = more;
    }
    std::vector<uint8_t> body;
    long status = 0;
    const bool ready =
        headers && headers->next &&
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str()) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https") == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, query.data()) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(query.size())) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, kDohConnectTimeoutMs) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, kDohTimeoutMs) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append_capped) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body) == CURLE_OK;
    if (ready && curl_easy_perform(curl) == CURLE_OK &&
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) == CURLE_OK && status == 200) {
        reply.ok = true;
        reply.body = std::move(body);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return reply;
}

int64_t monotonic_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::vector<uint32_t> ipv4_answer(const addrinfo *list) {
    std::vector<uint32_t> addresses;
    for (const addrinfo *entry = list; entry; entry = entry->ai_next)
        if (entry->ai_family == AF_INET && entry->ai_addr &&
            entry->ai_addrlen >= sizeof(sockaddr_in))
            addresses.push_back(
                ntohl(reinterpret_cast<const sockaddr_in *>(entry->ai_addr)->sin_addr.s_addr));
    return addresses;
}

// What the shim answers for these addresses written as literals: no DNS
// query, the caller's port and socket type, and a list freeaddrinfo() frees
// like any other (the shim allocates and frees one entry at a time).
int addresses_reply(const std::vector<uint32_t> &addresses, const char *service,
                    const addrinfo *hints, addrinfo **result) {
    addrinfo request{};
    if (hints) {
        request.ai_flags = hints->ai_flags;
        request.ai_socktype = hints->ai_socktype;
        request.ai_protocol = hints->ai_protocol;
    }
    request.ai_family = AF_INET;
    addrinfo *head = nullptr;
    addrinfo **tail = &head;
    int error = EAI_NONAME;
    size_t count = 0;
    for (const uint32_t address : addresses) {
        if (count == kReplyAddresses) break;
        char text[16];
        std::snprintf(text, sizeof(text), "%u.%u.%u.%u", address >> 24, (address >> 16) & 0xff,
                      (address >> 8) & 0xff, address & 0xff);
        addrinfo *one = nullptr;
        error = __real_getaddrinfo(text, service, &request, &one);
        if (error != 0 || !one) continue;
        *tail = one;
        while (*tail) tail = &(*tail)->ai_next;
        ++count;
    }
    *result = head;
    return head ? 0 : (error != 0 ? error : EAI_NONAME);
}

int psn_getaddrinfo(const char *node, const char *service, const addrinfo *hints,
                    addrinfo **result) {
    lanplay::PsnDnsResolver &dns = lanplay::psn_dns_resolver();
    const bool ipv4 = !hints || hints->ai_family == AF_UNSPEC || hints->ai_family == AF_INET;
    if (!node || !result || !ipv4 || !dns.handles(node))
        return __real_getaddrinfo(node, service, hints, result);
    const int64_t now = monotonic_ms();
    if (const auto cached = dns.cached(node, now)) return addresses_reply(*cached, service, hints, result);
    const int system = __real_getaddrinfo(node, service, hints, result);
    std::vector<uint32_t> answer;
    try {
        if (system == 0) answer = ipv4_answer(*result);
    } catch (...) {
        return 0;  // out of memory: keep the system's answer rather than leak it
    }
    if (system == 0 && !lanplay::psn_dns_blocked(answer, dns.self_address())) return 0;
    if (system == 0) {
        freeaddrinfo(*result);
        *result = nullptr;
    }
    const lanplay::PsnDnsLookup lookup = dns.resolve(node, now, system == 0);
    // Only when DNS-over-HTTPS fails too: never hand out the blocked answer.
    if (lookup.result != lanplay::PsnDnsResult::Ok) return system == 0 ? EAI_NONAME : system;
    return addresses_reply(lookup.addresses, service, hints, result);
}

} // namespace

namespace lanplay {

PsnDnsResolver &psn_dns_resolver() {
    static PsnDnsResolver resolver(doh_post, [](const std::string &detail) {
        cloudplay::app_log_text("lan", "psn_dns", detail);
    });
    return resolver;
}

} // namespace lanplay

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

// Called from C (libcurl's resolver threads): nothing may throw out of it.
int __wrap_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints,
                       struct addrinfo **result) {
    try {
        return psn_getaddrinfo(node, service, hints, result);
    } catch (...) {
        return EAI_MEMORY;
    }
}

} // extern "C"
#endif
