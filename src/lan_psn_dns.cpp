// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_psn_dns.hpp"

#include "lan_hosts.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace lanplay {
namespace {

constexpr size_t kHeaderBytes = 12;
constexpr uint16_t kTypeA = 1;
constexpr uint16_t kTypeCname = 5;
constexpr uint16_t kClassIn = 1;
constexpr uint16_t kFlagResponse = 0x8000;
constexpr uint16_t kFlagTruncated = 0x0200;
constexpr unsigned kRcodeNoName = 3;
constexpr size_t kMaxNameText = 253;   // dotted, without the trailing dot
constexpr size_t kMaxNameWire = 255;   // RFC 1035 section 2.3.4
constexpr size_t kMaxLabel = 63;
constexpr int kMaxPointerHops = 32;
constexpr size_t kMaxCnameHops = 8;
constexpr uint32_t kCgnatMask = 0xFFC00000u;  // 100.64.0.0/10
constexpr uint32_t kCgnatNetwork = 0x64400000u;

enum class Read { Ok, Truncated, Malformed };

char lower(char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch; }

// Lowercase, without the trailing dot; nullopt unless it is a host name.
std::optional<std::string> normalize_name(std::string_view host) {
    if (!host.empty() && host.back() == '.') host.remove_suffix(1);
    if (host.empty() || host.size() > kMaxNameText) return std::nullopt;
    std::string name;
    name.reserve(host.size());
    size_t label = 0;
    for (const char raw : host) {
        const char ch = lower(raw);
        if (ch == '.') {
            if (label == 0 || name.back() == '-') return std::nullopt;
            label = 0;
        } else {
            const bool ldh = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-';
            if (!ldh || (ch == '-' && label == 0) || ++label > kMaxLabel) return std::nullopt;
        }
        name += ch;
    }
    if (label == 0 || name.back() == '-') return std::nullopt;
    return name;
}

PsnDnsResult result_of(Read read) {
    return read == Read::Truncated ? PsnDnsResult::Truncated : PsnDnsResult::Malformed;
}

uint16_t read_u16(const std::vector<uint8_t> &data, size_t at) {
    return static_cast<uint16_t>((data[at] << 8) | data[at + 1]);
}

uint32_t read_u32(const std::vector<uint8_t> &data, size_t at) {
    return (static_cast<uint32_t>(read_u16(data, at)) << 16) | read_u16(data, at + 2);
}

// The name at `at`, following compression pointers, as lowercase dotted text
// without the trailing dot. `at` moves past the name where it is written.
// Running off the end where the name is written is Truncated; a pointer to
// nowhere, a pointer loop or a name over 255 bytes is Malformed.
Read read_name(const std::vector<uint8_t> &data, size_t &at, std::string &out) {
    out.clear();
    size_t pos = at;
    size_t wire = 1;  // the root label
    int hops = 0;
    bool jumped = false;
    for (;;) {
        if (pos >= data.size()) return jumped ? Read::Malformed : Read::Truncated;
        const uint8_t length = data[pos];
        if ((length & 0xC0) == 0xC0) {
            if (pos + 1 >= data.size()) return jumped ? Read::Malformed : Read::Truncated;
            const size_t target = (static_cast<size_t>(length & 0x3F) << 8) | data[pos + 1];
            if (!jumped) at = pos + 2;
            jumped = true;
            if (++hops > kMaxPointerHops || target >= data.size()) return Read::Malformed;
            pos = target;
            continue;
        }
        if ((length & 0xC0) != 0) return Read::Malformed;  // no extended label types
        if (length == 0) {
            if (!jumped) at = pos + 1;
            return Read::Ok;
        }
        if (pos + 1 + length > data.size()) return jumped ? Read::Malformed : Read::Truncated;
        wire += 1 + static_cast<size_t>(length);
        if (wire > kMaxNameWire) return Read::Malformed;
        if (!out.empty()) out += '.';
        for (size_t index = 1; index <= length; ++index)
            out += lower(static_cast<char>(data[pos + index]));
        pos += 1 + static_cast<size_t>(length);
    }
}

struct Record {
    std::string owner;
    uint16_t type = 0;
    uint32_t ttl = 0;
    uint32_t address = 0;  // A
    std::string target;    // CNAME
};

// The answer section's A and CNAME records of class IN.
PsnDnsResult read_records(const std::vector<uint8_t> &message, size_t at, unsigned count,
                          std::vector<Record> &records) {
    for (unsigned index = 0; index < count; ++index) {
        Record record;
        if (const Read read = read_name(message, at, record.owner); read != Read::Ok)
            return result_of(read);
        if (message.size() - at < 10) return PsnDnsResult::Truncated;
        record.type = read_u16(message, at);
        const uint16_t klass = read_u16(message, at + 2);
        record.ttl = read_u32(message, at + 4);
        if (record.ttl & 0x80000000u) record.ttl = 0;  // RFC 2181 section 8
        const size_t length = read_u16(message, at + 8);
        at += 10;
        if (message.size() - at < length) return PsnDnsResult::Truncated;
        const size_t end = at + length;
        if (klass == kClassIn && record.type == kTypeA) {
            if (length != 4) return PsnDnsResult::Malformed;
            record.address = read_u32(message, at);
            records.push_back(std::move(record));
        } else if (klass == kClassIn && record.type == kTypeCname) {
            size_t target = at;
            if (read_name(message, target, record.target) != Read::Ok || target != end)
                return PsnDnsResult::Malformed;
            records.push_back(std::move(record));
        }
        at = end;
    }
    return PsnDnsResult::Ok;
}

} // namespace

bool psn_dns_name(std::string_view host) {
    const std::optional<std::string> name = normalize_name(host);
    if (!name) return false;
    for (const std::string_view suffix : kPsnDnsSuffixes) {
        if (*name == suffix) return true;
        if (name->size() > suffix.size() &&
            name->compare(name->size() - suffix.size(), suffix.size(), suffix) == 0 &&
            (*name)[name->size() - suffix.size() - 1] == '.')
            return true;
    }
    return false;
}

bool psn_dns_public(uint32_t address, uint32_t self) {
    return is_host_ipv4(address) && !is_private_ipv4(address) &&
           (address & kCgnatMask) != kCgnatNetwork && address != self;
}

bool psn_dns_blocked(const std::vector<uint32_t> &answer, uint32_t self) {
    return std::none_of(answer.begin(), answer.end(),
                        [self](uint32_t address) { return psn_dns_public(address, self); });
}

std::vector<uint8_t> psn_dns_query(std::string_view host) {
    const std::optional<std::string> name = normalize_name(host);
    if (!name) return {};
    // ID 0, RD, one question, no other records.
    std::vector<uint8_t> query = {0, 0, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0};
    size_t start = 0;
    for (;;) {
        const size_t dot = name->find('.', start);
        const size_t end = dot == std::string::npos ? name->size() : dot;
        query.push_back(static_cast<uint8_t>(end - start));
        query.insert(query.end(), name->begin() + static_cast<long>(start),
                     name->begin() + static_cast<long>(end));
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    query.insert(query.end(), {0, 0, kTypeA, 0, kClassIn});
    return query;
}

PsnDnsAnswer psn_dns_parse(const std::vector<uint8_t> &message, std::string_view host) {
    const auto fail = [](PsnDnsResult result) {
        PsnDnsAnswer answer;
        answer.result = result;
        return answer;
    };
    if (message.size() < kHeaderBytes) return fail(PsnDnsResult::Truncated);
    if (message.size() > kPsnDnsMaxMessageBytes) return fail(PsnDnsResult::Malformed);
    const uint16_t flags = read_u16(message, 2);
    if (read_u16(message, 0) != 0) return fail(PsnDnsResult::Mismatch);  // our ID is 0
    if (!(flags & kFlagResponse) || ((flags >> 11) & 0xF) != 0)
        return fail(PsnDnsResult::Malformed);
    if (flags & kFlagTruncated) return fail(PsnDnsResult::Truncated);
    const unsigned rcode = flags & 0xF;
    if (rcode == kRcodeNoName) return fail(PsnDnsResult::NoName);
    if (rcode != 0) return fail(PsnDnsResult::ServerFailure);

    const std::optional<std::string> expected = normalize_name(host);
    if (!expected || read_u16(message, 4) != 1) return fail(PsnDnsResult::Mismatch);
    size_t at = kHeaderBytes;
    std::string question;
    if (const Read read = read_name(message, at, question); read != Read::Ok)
        return fail(result_of(read));
    if (message.size() - at < 4) return fail(PsnDnsResult::Truncated);
    if (question != *expected || read_u16(message, at) != kTypeA ||
        read_u16(message, at + 2) != kClassIn)
        return fail(PsnDnsResult::Mismatch);
    std::vector<Record> records;
    if (const PsnDnsResult read = read_records(message, at + 4, read_u16(message, 6), records);
        read != PsnDnsResult::Ok)
        return fail(read);

    // Follow the CNAME chain from the question, then take its A records.
    std::string current = *expected;
    std::vector<std::string> seen{current};
    uint32_t ttl = std::numeric_limits<uint32_t>::max();
    for (size_t hops = 0;; ++hops) {
        const auto cname = std::find_if(records.begin(), records.end(), [&](const Record &record) {
            return record.type == kTypeCname && record.owner == current;
        });
        if (cname == records.end()) break;
        if (hops == kMaxCnameHops ||
            std::find(seen.begin(), seen.end(), cname->target) != seen.end())
            return fail(PsnDnsResult::Malformed);
        ttl = std::min(ttl, cname->ttl);
        current = cname->target;
        seen.push_back(current);
    }
    PsnDnsAnswer answer;
    for (const Record &record : records) {
        if (record.type != kTypeA || record.owner != current) continue;
        if (std::find(answer.addresses.begin(), answer.addresses.end(), record.address) !=
            answer.addresses.end())
            continue;
        if (answer.addresses.size() == kPsnDnsMaxAddresses) break;
        answer.addresses.push_back(record.address);
        ttl = std::min(ttl, record.ttl);
    }
    if (answer.addresses.empty()) return fail(PsnDnsResult::NoAddress);
    answer.result = PsnDnsResult::Ok;
    answer.ttl = ttl;
    return answer;
}

PsnDnsResolver::PsnDnsResolver(PsnDohPost post, PsnDnsLog log)
    : post_(std::move(post)), log_(std::move(log)) {}

void PsnDnsResolver::set_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    ++generation_;
    cache_.clear();
}

bool PsnDnsResolver::enabled() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return enabled_;
}

void PsnDnsResolver::set_self_address(uint32_t address) {
    std::lock_guard<std::mutex> lock(mutex_);
    self_ = address;
}

uint32_t PsnDnsResolver::self_address() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return self_;
}

bool PsnDnsResolver::handles(std::string_view host) const {
    return enabled() && psn_dns_name(host);
}

std::optional<std::vector<uint32_t>> PsnDnsResolver::cached(std::string_view host, int64_t now_ms) {
    const std::optional<std::string> name = normalize_name(host);
    if (!name) return std::nullopt;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto entry = std::find_if(cache_.begin(), cache_.end(),
                                    [&](const Entry &item) { return item.name == *name; });
    if (entry == cache_.end()) return std::nullopt;
    if (entry->expires_ms <= now_ms) {
        cache_.erase(entry);
        return std::nullopt;
    }
    return entry->addresses;
}

PsnDnsLookup PsnDnsResolver::resolve(std::string_view host, int64_t now_ms, bool system_answered) {
    PsnDnsLookup lookup;
    uint64_t generation = 0;
    uint32_t self = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!enabled_) return lookup;  // Off
        generation = generation_;
        self = self_;
    }
    const std::optional<std::string> name = normalize_name(host);
    if (!name || !psn_dns_name(*name)) {
        lookup.result = PsnDnsResult::Skipped;
        return lookup;
    }
    const std::vector<uint8_t> query = psn_dns_query(*name);
    uint32_t ttl = 0;
    lookup.result = PsnDnsResult::Http;
    for (size_t index = 0; index < kPsnDohUrls.size(); ++index) {
        const PsnDohReply reply = post_ ? post_(kPsnDohUrls[index], query) : PsnDohReply{};
        if (!reply.ok) {
            lookup.result = PsnDnsResult::Http;
            continue;
        }
        PsnDnsAnswer answer = psn_dns_parse(reply.body, *name);
        if (answer.result != PsnDnsResult::Ok) {
            lookup.result = answer.result;
            continue;
        }
        std::vector<uint32_t> usable;
        for (const uint32_t address : answer.addresses)
            if (psn_dns_public(address, self)) usable.push_back(address);
        if (usable.empty()) {
            lookup.result = PsnDnsResult::NoAddress;
            continue;
        }
        lookup.result = PsnDnsResult::Ok;
        lookup.addresses = std::move(usable);
        lookup.resolver = static_cast<int>(index + 1);
        ttl = answer.ttl;
        break;
    }
    if (lookup.result == PsnDnsResult::Ok) {
        std::lock_guard<std::mutex> lock(mutex_);
        // Switched off (or off and on) while asking: the answer is not kept.
        if (enabled_ && generation_ == generation) store_locked(*name, lookup.addresses, ttl, now_ms);
    }
    if (log_)
        log_(std::string(" psn_dns=doh system=") + (system_answered ? "blocked" : "missing") +
             " result=" + std::to_string(static_cast<int>(lookup.result)) +
             " resolver=" + std::to_string(lookup.resolver));
    return lookup;
}

size_t PsnDnsResolver::cache_size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return cache_.size();
}

void PsnDnsResolver::store_locked(const std::string &name, std::vector<uint32_t> addresses,
                                  uint32_t ttl, int64_t now_ms) {
    const uint32_t seconds = std::clamp(ttl, kPsnDnsMinTtlSeconds, kPsnDnsMaxTtlSeconds);
    cache_.erase(std::remove_if(cache_.begin(), cache_.end(),
                                [&](const Entry &item) { return item.name == name; }),
                 cache_.end());
    if (cache_.size() >= kPsnDnsCacheSize) {
        // The entry that expires first goes, which is an expired one if any.
        cache_.erase(std::min_element(cache_.begin(), cache_.end(),
                                      [](const Entry &left, const Entry &right) {
                                          return left.expires_ms < right.expires_ms;
                                      }));
    }
    cache_.push_back(Entry{name, std::move(addresses), now_ms + int64_t{seconds} * 1000});
}

} // namespace lanplay
