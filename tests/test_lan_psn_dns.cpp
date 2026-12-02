// SPDX-License-Identifier: GPL-3.0-or-later
// DNS-over-HTTPS for Sony's names: query building, answer parsing, the
// blocked-answer rule, the suffix match and the resolver's cache. Every reply
// here is a fixture built below; nothing goes to the network. Addresses are
// documentation ranges (192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24) except
// where a test is about the non-public ranges themselves.
#include "lan_psn_dns.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace lanplay;

namespace {

constexpr uint32_t ip(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    return (a << 24) | (b << 16) | (c << 8) | d;
}

constexpr const char *kWeb = "web.np.playstation.com";
constexpr const char *kAuth = "auth.api.sonyentertainmentnetwork.com";
constexpr uint32_t kSelf = ip(192, 0, 2, 50);

// ---- a small DNS message writer for fixtures ------------------------------

struct Message {
    std::vector<uint8_t> bytes;

    size_t size() const { return bytes.size(); }
    void u8(uint32_t value) { bytes.push_back(static_cast<uint8_t>(value)); }
    void u16(uint32_t value) {
        u8(value >> 8);
        u8(value);
    }
    void u32(uint32_t value) {
        u16(value >> 16);
        u16(value);
    }
    // Labels of `dotted`, then a pointer to `pointer` (if set) or the root.
    size_t name(std::string_view dotted, int pointer = -1) {
        const size_t at = size();
        while (!dotted.empty()) {
            const size_t dot = dotted.find('.');
            const std::string_view label = dotted.substr(0, dot);
            u8(static_cast<uint32_t>(label.size()));
            for (const char ch : label) u8(static_cast<unsigned char>(ch));
            dotted = dot == std::string_view::npos ? std::string_view() : dotted.substr(dot + 1);
        }
        if (pointer >= 0) u16(0xC000u | static_cast<uint32_t>(pointer));
        else u8(0);
        return at;
    }
    void header(uint32_t id, uint32_t flags, uint32_t questions, uint32_t answers) {
        u16(id);
        u16(flags);
        u16(questions);
        u16(answers);
        u16(0);
        u16(0);
    }
    // Question for `host`, type A, class IN. Returns the name's offset (12).
    size_t question(std::string_view host, uint32_t type = 1) {
        const size_t at = name(host);
        u16(type);
        u16(1);
        return at;
    }
    void a(int owner, uint32_t address, uint32_t ttl) {
        u16(0xC000u | static_cast<uint32_t>(owner));
        a_data(address, ttl);
    }
    // The same with the owner written out instead of a pointer.
    void a_named(std::string_view owner, uint32_t address, uint32_t ttl) {
        name(owner);
        a_data(address, ttl);
    }
    void a_data(uint32_t address, uint32_t ttl) {
        u16(1);
        u16(1);
        u32(ttl);
        u16(4);
        u32(address);
    }
    // CNAME at `owner` (a pointer) to `target`; returns the target's offset.
    size_t cname(int owner, std::string_view target, uint32_t ttl, int pointer = -1) {
        u16(0xC000u | static_cast<uint32_t>(owner));
        u16(5);
        u16(1);
        u32(ttl);
        const size_t length_at = size();
        u16(0);
        const size_t start = size();
        const size_t at = name(target, pointer);
        const size_t length = size() - start;
        bytes[length_at] = static_cast<uint8_t>(length >> 8);
        bytes[length_at + 1] = static_cast<uint8_t>(length);
        return at;
    }
    void record(int owner, uint32_t type, uint32_t klass, uint32_t ttl,
                const std::vector<uint8_t> &data) {
        u16(0xC000u | static_cast<uint32_t>(owner));
        u16(type);
        u16(klass);
        u32(ttl);
        u16(static_cast<uint32_t>(data.size()));
        bytes.insert(bytes.end(), data.begin(), data.end());
    }
};

constexpr uint32_t kResponse = 0x8180;  // QR, RD, RA, NOERROR

// web.np.playstation.com A 203.0.113.10 (300 s) and 203.0.113.11 (120 s).
Message direct_answer() {
    Message m;
    m.header(0, kResponse, 1, 2);
    const int q = static_cast<int>(m.question(kWeb));
    m.a(q, ip(203, 0, 113, 10), 300);
    m.a(q, ip(203, 0, 113, 11), 120);
    return m;
}

// auth... CNAME psn.edge.example.net (600 s) CNAME e123.cdn.example.net (300 s,
// compressed against the first target) A 198.51.100.20 (60 s), plus an A
// record of an unrelated name that must be ignored.
Message chain_answer() {
    Message m;
    m.header(0, kResponse, 1, 4);
    const int q = static_cast<int>(m.question(kAuth));
    const int first = static_cast<int>(m.cname(q, "psn.edge.example.net", 600));
    const int example_net = first + 4 + 5;  // "psn" and "edge" labels
    const int second = static_cast<int>(m.cname(first, "e123.cdn", 300, example_net));
    m.a(second, ip(198, 51, 100, 20), 60);
    m.a(first + 4, ip(192, 0, 2, 99), 30);  // edge.example.net: not on the chain
    return m;
}

PsnDnsAnswer parse(const Message &m, std::string_view host) { return psn_dns_parse(m.bytes, host); }

// ---- suffix match ----------------------------------------------------------

void matches_only_sony_suffixes() {
    for (const char *name :
         {kWeb, kAuth, "mobile-pushcl.np.communication.playstation.net",
          "asm.np.community.playstation.net", "remoteplay.dl.playstation.net", "playstation.net",
          "playstation.com", "sony.com", "sonyentertainmentnetwork.com", "WEB.NP.PlayStation.COM",
          "x.sony.com."})
        assert(psn_dns_name(name));
    for (const char *name :
         {"", ".", "example.net", "evilplaystation.net", "playstation.net.example.net",
          "sony.com.example.net", "notsony.com", "xsonyentertainmentnetwork.com",
          "playstation.network", "sony.co", "a..playstation.com", ".playstation.com",
          "playstation.com..", "web np.playstation.com", "198.51.100.7", "203.0.113.7",
          "stun.example.net", "web_np.playstation.com"})
        assert(!psn_dns_name(name));
    assert(!psn_dns_name(std::string(250, 'a') + ".sony.com"));
}

// ---- blocked-answer rule ---------------------------------------------------

void classifies_blocked_answers() {
    assert(psn_dns_blocked({}, kSelf));  // the system lookup found nothing
    for (const uint32_t address :
         {ip(0, 0, 0, 0), ip(0, 1, 2, 3), ip(127, 0, 0, 1), ip(127, 255, 255, 254), ip(10, 0, 0, 1),
          ip(172, 16, 0, 1), ip(172, 31, 255, 255), ip(192, 168, 1, 2), ip(169, 254, 7, 7),
          ip(100, 64, 0, 1), ip(100, 127, 255, 255), ip(224, 0, 0, 1), ip(255, 255, 255, 255),
          kSelf}) {
        assert(!psn_dns_public(address, kSelf));
        assert(psn_dns_blocked({address}, kSelf));
    }
    assert(psn_dns_blocked({ip(0, 0, 0, 0), ip(127, 0, 0, 1), kSelf}, kSelf));
    for (const uint32_t address : {ip(203, 0, 113, 10), ip(198, 51, 100, 7), ip(192, 0, 2, 1)}) {
        assert(psn_dns_public(address, kSelf));
        assert(!psn_dns_blocked({address}, kSelf));
    }
    // Just outside 100.64.0.0/10: the edges, not addresses of anything.
    assert(psn_dns_public(ip(100, 64, 0, 0) - 1, kSelf));
    assert(psn_dns_public(ip(100, 127, 255, 255) + 1, kSelf));
    // One public address is enough; the own address only counts when known.
    assert(!psn_dns_blocked({ip(0, 0, 0, 0), ip(203, 0, 113, 10)}, kSelf));
    assert(!psn_dns_blocked({kSelf}, 0));
}

// ---- query -----------------------------------------------------------------

void builds_an_a_query() {
    const std::vector<uint8_t> expected = {
        0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0,                                // ID 0, RD, one question
        3, 'w', 'e', 'b', 2, 'n', 'p', 11, 'p', 'l', 'a', 'y', 's', 't', 'a', 't', 'i', 'o', 'n',
        3, 'c', 'o', 'm', 0, 0, 1, 0, 1};                                  // A, IN
    assert(psn_dns_query(kWeb) == expected);
    assert(psn_dns_query("WEB.NP.PlayStation.COM.") == expected);
    for (const std::string &bad :
         {std::string(), std::string("."), std::string("a..b.com"), std::string(".sony.com"),
          std::string("-a.sony.com"), std::string("a-.sony.com"), std::string("a b.sony.com"),
          std::string(64, 'a') + ".sony.com", std::string(250, 'a') + ".sony.com"})
        assert(psn_dns_query(bad).empty());
    assert(psn_dns_query(std::string(63, 'a') + ".sony.com").size() == 12 + 64 + 6 + 4 + 4);
}

void the_resolvers_are_addressed_by_ip() {
    assert(std::string(kPsnDohUrls[0]) == "https://1.1.1.1/dns-query");
    assert(std::string(kPsnDohUrls[1]) == "https://8.8.8.8/dns-query");
}

// ---- answer parsing --------------------------------------------------------

void parses_a_records() {
    const PsnDnsAnswer answer = parse(direct_answer(), kWeb);
    assert(answer.result == PsnDnsResult::Ok);
    assert((answer.addresses == std::vector<uint32_t>{ip(203, 0, 113, 10), ip(203, 0, 113, 11)}));
    assert(answer.ttl == 120);
    // The question is compared without regard to case or a trailing dot.
    assert(parse(direct_answer(), "Web.NP.playstation.com.").result == PsnDnsResult::Ok);
}

void follows_cname_chains() {
    const PsnDnsAnswer answer = parse(chain_answer(), kAuth);
    assert(answer.result == PsnDnsResult::Ok);
    assert((answer.addresses == std::vector<uint32_t>{ip(198, 51, 100, 20)}));
    assert(answer.ttl == 60);

    // The address comes before the CNAME that leads to it.
    Message m;
    m.header(0, kResponse, 1, 2);
    const int q = static_cast<int>(m.question(kAuth));
    m.a_named("E9.cdn.example.net", ip(198, 51, 100, 21), 90);
    m.cname(q, "e9.cdn.example.net", 400);
    const PsnDnsAnswer reversed = parse(m, kAuth);
    assert(reversed.result == PsnDnsResult::Ok);
    assert((reversed.addresses == std::vector<uint32_t>{ip(198, 51, 100, 21)}));
    assert(reversed.ttl == 90);
}

void refuses_cname_loops_and_long_chains() {
    Message loop;
    loop.header(0, kResponse, 1, 2);
    const int q = static_cast<int>(loop.question(kWeb));
    const int other = static_cast<int>(loop.cname(q, "loop.example.net", 60));
    loop.cname(other, kWeb, 60);  // back to the question
    assert(parse(loop, kWeb).result == PsnDnsResult::Malformed);

    Message chain;
    chain.header(0, kResponse, 1, 12);
    int owner = static_cast<int>(chain.question(kWeb));
    for (int hop = 0; hop < 11; ++hop)
        owner = static_cast<int>(chain.cname(owner, "h" + std::to_string(hop) + ".example.net", 60));
    chain.a(owner, ip(203, 0, 113, 5), 60);
    assert(parse(chain, kWeb).result == PsnDnsResult::Malformed);
}

void maps_response_codes_and_flags() {
    Message nxdomain;
    nxdomain.header(0, 0x8183, 1, 0);
    nxdomain.question(kWeb);
    assert(parse(nxdomain, kWeb).result == PsnDnsResult::NoName);

    Message servfail;
    servfail.header(0, 0x8182, 1, 0);
    servfail.question(kWeb);
    assert(parse(servfail, kWeb).result == PsnDnsResult::ServerFailure);

    Message truncated = direct_answer();
    truncated.bytes[2] |= 0x02;  // TC
    assert(parse(truncated, kWeb).result == PsnDnsResult::Truncated);

    Message query = direct_answer();
    query.bytes[2] &= 0x7F;  // QR clear: a query, not an answer
    assert(parse(query, kWeb).result == PsnDnsResult::Malformed);

    Message opcode = direct_answer();
    opcode.bytes[2] |= 0x10;  // opcode 2
    assert(parse(opcode, kWeb).result == PsnDnsResult::Malformed);

    Message id = direct_answer();
    id.bytes[1] = 7;  // our queries always carry ID 0
    assert(parse(id, kWeb).result == PsnDnsResult::Mismatch);

    Message empty;
    empty.header(0, kResponse, 1, 0);
    empty.question(kWeb);
    assert(parse(empty, kWeb).result == PsnDnsResult::NoAddress);
}

void rejects_answers_to_another_question() {
    assert(parse(direct_answer(), kAuth).result == PsnDnsResult::Mismatch);
    Message aaaa;
    aaaa.header(0, kResponse, 1, 0);
    aaaa.question(kWeb, 28);
    assert(parse(aaaa, kWeb).result == PsnDnsResult::Mismatch);
    Message none;
    none.header(0, kResponse, 0, 0);
    assert(parse(none, kWeb).result == PsnDnsResult::Mismatch);
    Message two;
    two.header(0, kResponse, 2, 0);
    two.question(kWeb);
    two.question(kWeb);
    assert(parse(two, kWeb).result == PsnDnsResult::Mismatch);
}

void ignores_other_types_and_classes() {
    Message m;
    m.header(0, kResponse, 1, 4);
    const int q = static_cast<int>(m.question(kWeb));
    m.record(q, 28, 1, 30, std::vector<uint8_t>(16, 0x20));              // AAAA
    m.record(q, 1, 3, 30, {203, 0, 113, 66});                            // A in class CH
    m.record(q, 16, 1, 30, {3, 'a', 'b', 'c'});                          // TXT
    m.a(q, ip(203, 0, 113, 67), 45);
    const PsnDnsAnswer answer = parse(m, kWeb);
    assert(answer.result == PsnDnsResult::Ok && answer.ttl == 45);
    assert((answer.addresses == std::vector<uint32_t>{ip(203, 0, 113, 67)}));

    // A TTL with the top bit set counts as zero (RFC 2181 section 8).
    Message high;
    high.header(0, kResponse, 1, 1);
    high.a(static_cast<int>(high.question(kWeb)), ip(203, 0, 113, 68), 0x80000000u);
    assert(parse(high, kWeb).ttl == 0);
}

void rejects_malformed_records() {
    Message rdlength;
    rdlength.header(0, kResponse, 1, 1);
    rdlength.record(static_cast<int>(rdlength.question(kWeb)), 1, 1, 30, {203, 0, 113, 1, 9});
    assert(parse(rdlength, kWeb).result == PsnDnsResult::Malformed);

    Message self_pointer = direct_answer();
    self_pointer.bytes[12] = 0xC0;  // the question name points at itself
    self_pointer.bytes[13] = 12;
    assert(parse(self_pointer, kWeb).result == PsnDnsResult::Malformed);

    Message outside = direct_answer();
    const size_t first_answer = 12 + 24 + 4;
    outside.bytes[first_answer] = 0xC0;
    outside.bytes[first_answer + 1] = 0xFF;  // past the end
    assert(parse(outside, kWeb).result == PsnDnsResult::Malformed);

    Message label_type = direct_answer();
    label_type.bytes[12] = 0x43;  // 0x40: extended label type
    assert(parse(label_type, kWeb).result == PsnDnsResult::Malformed);

    // A CNAME whose name runs past its RDLENGTH.
    Message spill;
    spill.header(0, kResponse, 1, 2);
    const int q = static_cast<int>(spill.question(kWeb));
    const int target = static_cast<int>(spill.cname(q, "t.example.net", 60));
    spill.a(target, ip(203, 0, 113, 2), 60);
    spill.bytes[static_cast<size_t>(target) - 1] = 3;  // RDLENGTH 3 for a 15-byte name
    assert(parse(spill, kWeb).result == PsnDnsResult::Malformed);

    // An owner name longer than 255 bytes, built from pointers. The labels sit
    // in the data of a record type the parser skips.
    Message long_name;
    long_name.header(0, kResponse, 1, 2);
    const int lq = static_cast<int>(long_name.question(kWeb));
    long_name.u16(0xC000u | static_cast<uint32_t>(lq));
    long_name.u16(99);
    long_name.u16(1);
    long_name.u32(30);
    const size_t length_at = long_name.size();
    long_name.u16(0);
    const size_t start = long_name.size();
    int previous = lq;
    for (int i = 0; i < 5; ++i)
        previous = static_cast<int>(long_name.name(std::string(60, 'a'), previous));
    const size_t length = long_name.size() - start;
    long_name.bytes[length_at] = static_cast<uint8_t>(length >> 8);
    long_name.bytes[length_at + 1] = static_cast<uint8_t>(length);
    long_name.a(previous, ip(203, 0, 113, 3), 60);
    assert(parse(long_name, kWeb).result == PsnDnsResult::Malformed);
}

void survives_every_truncation() {
    for (const Message &whole : {direct_answer(), chain_answer()}) {
        for (size_t size = 0; size < whole.size(); ++size) {
            const std::vector<uint8_t> part(whole.bytes.begin(),
                                            whole.bytes.begin() + static_cast<long>(size));
            const PsnDnsResult web = psn_dns_parse(part, kWeb).result;
            const PsnDnsResult auth = psn_dns_parse(part, kAuth).result;
            assert(web != PsnDnsResult::Ok && auth != PsnDnsResult::Ok);
        }
    }
    assert(psn_dns_parse({}, kWeb).result == PsnDnsResult::Truncated);
}

void survives_noise() {
    uint32_t state = 0x2545F491u;
    const auto next = [&] {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };
    const Message base = chain_answer();
    for (int round = 0; round < 20000; ++round) {
        std::vector<uint8_t> bytes = base.bytes;
        const int flips = 1 + static_cast<int>(next() % 6);
        for (int flip = 0; flip < flips; ++flip)
            bytes[next() % bytes.size()] = static_cast<uint8_t>(next());
        if (next() % 4 == 0) bytes.resize(next() % (bytes.size() + 1));
        const PsnDnsAnswer answer = psn_dns_parse(bytes, kAuth);
        assert(answer.addresses.size() <= kPsnDnsMaxAddresses);
    }
    for (int round = 0; round < 2000; ++round) {
        std::vector<uint8_t> bytes(next() % 600);
        for (uint8_t &byte : bytes) byte = static_cast<uint8_t>(next());
        (void)psn_dns_parse(bytes, kWeb);
    }
}

// ---- resolver ---------------------------------------------------------------

struct FakeDoh {
    std::mutex mutex;
    std::vector<std::string> urls;
    std::vector<std::vector<uint8_t>> queries;
    std::vector<PsnDohReply> replies;  // one per call, in order; empty: failure
    PsnDohPost fn() {
        return [this](const std::string &url, const std::vector<uint8_t> &query) {
            std::lock_guard<std::mutex> lock(mutex);
            urls.push_back(url);
            queries.push_back(query);
            if (urls.size() > replies.size()) return PsnDohReply{};
            return replies[urls.size() - 1];
        };
    }
};

PsnDohReply ok(const Message &m) { return PsnDohReply{true, m.bytes}; }

struct Logs {
    std::vector<std::string> lines;
    PsnDnsLog fn() {
        return [this](const std::string &line) { lines.push_back(line); };
    }
};

void handles_sony_names_only_while_enabled() {
    FakeDoh doh;
    PsnDnsResolver resolver(doh.fn());
    assert(!resolver.enabled() && !resolver.handles(kWeb));
    assert(resolver.resolve(kWeb, 0, true).result == PsnDnsResult::Off);
    resolver.set_enabled(true);
    assert(resolver.handles(kWeb) && resolver.handles(kAuth));
    assert(!resolver.handles("example.net") && !resolver.handles("203.0.113.9"));
    assert(resolver.resolve("example.net", 0, true).result == PsnDnsResult::Skipped);
    assert(doh.urls.empty());
}

void resolves_through_the_first_resolver() {
    FakeDoh doh;
    doh.replies = {ok(direct_answer())};
    Logs logs;
    PsnDnsResolver resolver(doh.fn(), logs.fn());
    resolver.set_enabled(true);
    resolver.set_self_address(kSelf);
    const PsnDnsLookup lookup = resolver.resolve(kWeb, 1000, true);
    assert(lookup.result == PsnDnsResult::Ok && lookup.resolver == 1);
    assert((lookup.addresses == std::vector<uint32_t>{ip(203, 0, 113, 10), ip(203, 0, 113, 11)}));
    assert(doh.urls.size() == 1 && doh.urls[0] == kPsnDohUrls[0]);
    assert(doh.queries[0] == psn_dns_query(kWeb));
    assert(logs.lines.size() == 1);
    assert(logs.lines[0] == " psn_dns=doh system=blocked result=0 resolver=1");
}

void falls_back_to_the_second_resolver() {
    const struct {
        PsnDohReply first;
    } cases[] = {
        {PsnDohReply{}},                                    // no HTTP answer
        {PsnDohReply{true, {1, 2, 3}}},                     // not a DNS message
        {PsnDohReply{true, {}}},                            // empty body
    };
    for (const auto &item : cases) {
        FakeDoh doh;
        doh.replies = {item.first, ok(chain_answer())};
        Logs logs;
        PsnDnsResolver resolver(doh.fn(), logs.fn());
        resolver.set_enabled(true);
        const PsnDnsLookup lookup = resolver.resolve(kAuth, 0, false);
        assert(lookup.result == PsnDnsResult::Ok && lookup.resolver == 2);
        assert((lookup.addresses == std::vector<uint32_t>{ip(198, 51, 100, 20)}));
        assert(doh.urls.size() == 2 && doh.urls[1] == kPsnDohUrls[1]);
        assert(logs.lines.back() == " psn_dns=doh system=missing result=0 resolver=2");
    }
}

void only_public_addresses_count() {
    Message hijacked;
    hijacked.header(0, kResponse, 1, 3);
    const int q = static_cast<int>(hijacked.question(kWeb));
    hijacked.a(q, ip(0, 0, 0, 0), 60);
    hijacked.a(q, kSelf, 60);
    hijacked.a(q, ip(10, 1, 2, 3), 60);
    FakeDoh doh;
    doh.replies = {ok(hijacked), ok(hijacked)};
    PsnDnsResolver resolver(doh.fn());
    resolver.set_enabled(true);
    resolver.set_self_address(kSelf);
    const PsnDnsLookup lookup = resolver.resolve(kWeb, 0, true);
    assert(lookup.result == PsnDnsResult::NoAddress && lookup.addresses.empty());
    assert(lookup.resolver == 0 && doh.urls.size() == 2);
    assert(!resolver.cached(kWeb, 0));
}

void fails_only_when_both_resolvers_fail() {
    FakeDoh doh;
    Logs logs;
    PsnDnsResolver resolver(doh.fn(), logs.fn());
    resolver.set_enabled(true);
    const PsnDnsLookup lookup = resolver.resolve(kWeb, 0, true);
    assert(lookup.result == PsnDnsResult::Http && lookup.resolver == 0);
    assert(doh.urls.size() == 2 && !resolver.cached(kWeb, 0));
    assert(logs.lines.back() == " psn_dns=doh system=blocked result=1 resolver=0");
}

void caches_for_the_ttl() {
    FakeDoh doh;
    doh.replies = {ok(direct_answer()), ok(direct_answer())};  // TTL 120 s
    PsnDnsResolver resolver(doh.fn());
    resolver.set_enabled(true);
    assert(!resolver.cached(kWeb, 5000));
    assert(resolver.resolve(kWeb, 5000, true).result == PsnDnsResult::Ok);
    const auto hit = resolver.cached("WEB.np.playstation.com.", 5000 + 119999);
    assert(hit && hit->size() == 2 && doh.urls.size() == 1);
    assert(!resolver.cached(kWeb, 5000 + 120000));
    assert(resolver.cache_size() == 0);
    assert(resolver.resolve(kWeb, 200000, true).resolver == 1 && doh.urls.size() == 2);
}

void clamps_the_ttl() {
    Message zero;
    zero.header(0, kResponse, 1, 1);
    zero.a(static_cast<int>(zero.question(kWeb)), ip(203, 0, 113, 30), 0);
    Message day;
    day.header(0, kResponse, 1, 1);
    day.a(static_cast<int>(day.question(kAuth)), ip(203, 0, 113, 31), 86400);
    FakeDoh doh;
    doh.replies = {ok(zero), ok(day)};
    PsnDnsResolver resolver(doh.fn());
    resolver.set_enabled(true);
    assert(resolver.resolve(kWeb, 0, true).result == PsnDnsResult::Ok);
    assert(resolver.cached(kWeb, kPsnDnsMinTtlSeconds * 1000 - 1));
    assert(!resolver.cached(kWeb, kPsnDnsMinTtlSeconds * 1000));
    assert(resolver.resolve(kAuth, 0, true).result == PsnDnsResult::Ok);
    assert(resolver.cached(kAuth, int64_t{kPsnDnsMaxTtlSeconds} * 1000 - 1));
    assert(!resolver.cached(kAuth, int64_t{kPsnDnsMaxTtlSeconds} * 1000));
}

// Answer for <name>.playstation.net with one address.
Message single(const std::string &host, uint32_t address, uint32_t ttl) {
    Message m;
    m.header(0, kResponse, 1, 1);
    m.a(static_cast<int>(m.question(host)), address, ttl);
    return m;
}

void keeps_the_cache_bounded() {
    FakeDoh doh;
    std::vector<std::string> names;
    for (size_t i = 0; i < kPsnDnsCacheSize + 8; ++i) {
        names.push_back("n" + std::to_string(i) + ".playstation.net");
        // Later names live longer, so the earliest expiries are evicted first.
        doh.replies.push_back(ok(single(names.back(), ip(203, 0, 113, 100), 100 + static_cast<uint32_t>(i))));
    }
    PsnDnsResolver resolver(doh.fn());
    resolver.set_enabled(true);
    for (const std::string &name : names) assert(resolver.resolve(name, 0, true).result == PsnDnsResult::Ok);
    assert(resolver.cache_size() == kPsnDnsCacheSize);
    assert(!resolver.cached(names.front(), 1));
    assert(resolver.cached(names.back(), 1));
}

void switching_off_forgets_everything() {
    FakeDoh doh;
    doh.replies = {ok(direct_answer())};
    PsnDnsResolver resolver(doh.fn());
    resolver.set_enabled(true);
    assert(resolver.resolve(kWeb, 0, true).result == PsnDnsResult::Ok);
    resolver.set_enabled(false);
    assert(!resolver.handles(kWeb) && resolver.cache_size() == 0);
    assert(!resolver.cached(kWeb, 1));
    resolver.set_enabled(true);
    assert(!resolver.cached(kWeb, 1));
}

void a_lookup_switched_off_midway_is_dropped() {
    PsnDnsResolver *target = nullptr;
    PsnDnsResolver resolver([&](const std::string &, const std::vector<uint8_t> &) {
        target->set_enabled(false);
        return ok(direct_answer());
    });
    target = &resolver;
    resolver.set_enabled(true);
    (void)resolver.resolve(kWeb, 0, true);
    resolver.set_enabled(true);
    assert(resolver.cache_size() == 0 && !resolver.cached(kWeb, 1));
}

void logs_no_names_or_addresses() {
    FakeDoh doh;
    doh.replies = {ok(chain_answer())};
    Logs logs;
    PsnDnsResolver resolver(doh.fn(), logs.fn());
    resolver.set_enabled(true);
    (void)resolver.resolve(kAuth, 0, true);
    (void)resolver.resolve(kWeb, 0, false);  // both resolvers fail
    assert(logs.lines.size() == 2);
    for (const std::string &line : logs.lines) {
        for (const char *secret : {"playstation", "sony", "example", "198.51", "203.0", "1.1.1.1",
                                   "8.8.8.8"})
            assert(line.find(secret) == std::string::npos);
        assert(line.rfind(" psn_dns=doh ", 0) == 0);
    }
}

void lookups_do_not_block_each_other() {
    std::mutex mutex;
    std::condition_variable changed;
    bool inside = false;
    bool release = false;
    PsnDnsResolver resolver([&](const std::string &, const std::vector<uint8_t> &) {
        std::unique_lock<std::mutex> lock(mutex);
        inside = true;
        changed.notify_all();
        changed.wait(lock, [&] { return release; });
        return ok(direct_answer());
    });
    resolver.set_enabled(true);
    std::thread slow([&] { (void)resolver.resolve(kWeb, 0, true); });
    {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [&] { return inside; });
    }
    // The cache and the switch stay usable while a lookup waits on the network.
    assert(resolver.handles(kAuth) && !resolver.cached(kAuth, 0));
    resolver.set_self_address(kSelf);
    {
        std::lock_guard<std::mutex> lock(mutex);
        release = true;
        changed.notify_all();
    }
    slow.join();
    assert(resolver.cached(kWeb, 1));
}

} // namespace

int main() {
    matches_only_sony_suffixes();
    classifies_blocked_answers();
    builds_an_a_query();
    the_resolvers_are_addressed_by_ip();
    parses_a_records();
    follows_cname_chains();
    refuses_cname_loops_and_long_chains();
    maps_response_codes_and_flags();
    rejects_answers_to_another_question();
    ignores_other_types_and_classes();
    rejects_malformed_records();
    survives_every_truncation();
    survives_noise();
    handles_sony_names_only_while_enabled();
    resolves_through_the_first_resolver();
    falls_back_to_the_second_resolver();
    only_public_addresses_count();
    fails_only_when_both_resolvers_fail();
    caches_for_the_ttl();
    clamps_the_ttl();
    keeps_the_cache_bounded();
    switching_off_forgets_everything();
    a_lookup_switched_off_midway_is_dropped();
    logs_no_names_or_addresses();
    lookups_do_not_block_each_other();
    std::puts("lan psn dns tests passed");
    return 0;
}
