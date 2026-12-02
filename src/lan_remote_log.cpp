// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_remote_log.hpp"

#include <algorithm>

namespace lanplay {
namespace {

constexpr std::string_view kMark = "[remote]";

bool is_digit(char ch) { return ch >= '0' && ch <= '9'; }

bool is_hex(char ch) {
    return is_digit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

// Characters of IPv4/IPv6 literals, ports, zones and brackets.
bool is_address_char(char ch) {
    return is_hex(ch) || ch == ':' || ch == '.' || ch == '%' || ch == '[' || ch == ']';
}

char lower(char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch; }

bool equals_ignore_case(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

// Four dot-separated groups of 1-3 digits anywhere in `run`.
bool has_ipv4(std::string_view run) {
    for (size_t start = 0; start < run.size(); ++start) {
        if (!is_digit(run[start]) || (start > 0 && is_digit(run[start - 1]))) continue;
        size_t at = start;
        for (int groups = 1;; ++groups) {
            const size_t digits = at;
            while (at < run.size() && is_digit(run[at]) && at - digits < 3) ++at;
            if (at == digits) break;
            if (groups == 4) return true;
            if (at >= run.size() || run[at] != '.') break;
            ++at;
        }
    }
    return false;
}

std::string replace_name(std::string_view line, std::string_view name) {
    std::string out;
    out.reserve(line.size());
    for (size_t at = 0; at < line.size();) {
        if (!name.empty() && line.size() - at >= name.size() &&
            equals_ignore_case(line.substr(at, name.size()), name)) {
            out += kMark;
            at += name.size();
            continue;
        }
        out += line[at++];
    }
    return out;
}

} // namespace

std::string redact_remote_log(std::string_view line, std::string_view remote_host) {
    const std::string named = replace_name(line, remote_host);
    const std::string_view text = named;
    std::string out;
    out.reserve(text.size());
    for (size_t at = 0; at < text.size();) {
        if (!is_address_char(text[at])) {
            out += text[at++];
            continue;
        }
        const size_t start = at;
        while (at < text.size() && is_address_char(text[at])) ++at;
        const std::string_view run = text.substr(start, at - start);
        // Two colons: IPv6 (or a MAC); never anything chiaki needs in a bug report.
        const bool address = std::count(run.begin(), run.end(), ':') >= 2 || has_ipv4(run);
        if (address)
            out += kMark;
        else
            out += run;
    }
    return out;
}

} // namespace lanplay
