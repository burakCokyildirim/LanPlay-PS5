// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_psn_log_filter.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace lanplay {
namespace {

constexpr size_t kMaxLine = 300;
constexpr size_t kSecretRun = 20;     // letters and digits
constexpr size_t kSecretHexRun = 12;  // hex digits only, which covers MACs and long IDs

bool is_digit(char ch) { return ch >= '0' && ch <= '9'; }
bool is_alpha(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); }
bool is_space(char ch) { return ch == ' ' || ch == '\t'; }
bool is_hex(char ch) {
    return is_digit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}
bool is_run_char(char ch) {
    return is_digit(ch) || is_alpha(ch) || ch == '_' || ch == '-' || ch == '+' || ch == '/' ||
           ch == '~';
}
bool is_word_char(char ch) { return is_run_char(ch) || ch == '.' || ch == ':' || ch == '%'; }

std::string lower(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return result;
}

bool names_a_secret(std::string_view line) {
    static constexpr std::array<std::string_view, 12> kMarkers = {
        "bearer",        "authorization", "access_token", "refresh_token", "accesstoken",
        "refreshtoken",  "npsso",         "client_secret", "cookie",       "registkey",
        "rp-key",        "password"};
    const std::string text = lower(line);
    return std::any_of(kMarkers.begin(), kMarkers.end(), [&](std::string_view marker) {
        return text.find(marker) != std::string::npos;
    });
}

// chiaki_log_hexdump: a header line, then "<offset> xx xx xx ... <ascii>".
bool is_hexdump(std::string_view line) {
    if (line.substr(0, 7) == "offset ") return true;
    size_t pairs = 0;
    size_t index = 0;
    bool starts_with_hex = false;
    for (size_t at = 0; at < line.size(); ++index) {
        while (at < line.size() && is_space(line[at])) ++at;
        const size_t start = at;
        while (at < line.size() && !is_space(line[at])) ++at;
        const std::string_view word = line.substr(start, at - start);
        if (word.empty()) break;
        const bool hex = std::all_of(word.begin(), word.end(), is_hex);
        const bool pair = hex && word.size() == 2;
        if (index == 0) starts_with_hex = hex;
        if (index == 1 && starts_with_hex && pair) return true;
        pairs = pair ? pairs + 1 : 0;
        if (pairs >= 3) return true;
    }
    return false;
}

bool has_ipv4(std::string_view word) {
    for (size_t start = 0; start < word.size(); ++start) {
        if (!is_digit(word[start])) continue;
        size_t at = start;
        int parts = 0;
        while (parts < 4) {
            const size_t digits = at;
            while (at < word.size() && is_digit(word[at]) && at - digits < 3) ++at;
            if (at == digits) break;
            ++parts;
            if (parts == 4) return true;
            if (at >= word.size() || word[at] != '.') break;
            ++at;
        }
    }
    return false;
}

// IPv6 addresses (with a %zone) and MAC addresses.
bool is_colon_address(std::string_view word) {
    word = word.substr(0, word.find('%'));
    size_t colons = 0;
    size_t digits = 0;
    for (const char ch : word) {
        if (ch == ':') ++colons;
        else if (is_hex(ch)) ++digits;
        else if (ch != '.') return false;
    }
    return colons >= 2 && digits > 0;
}

bool is_secret_run(std::string_view run) {
    const size_t hex = static_cast<size_t>(std::count_if(run.begin(), run.end(), is_hex));
    const bool digit = std::any_of(run.begin(), run.end(), is_digit);
    if (hex == run.size() && run.size() >= kSecretHexRun) return true;
    if (run.size() < kSecretRun) return false;
    // Function names such as http_ps4_session_wakeup.
    const bool identifier =
        std::count(run.begin(), run.end(), '_') >= 2 &&
        std::count_if(run.begin(), run.end(), is_digit) <= 2 &&
        std::all_of(run.begin(), run.end(), [](char ch) {
            return (ch >= 'a' && ch <= 'z') || is_digit(ch) || ch == '_';
        });
    if (identifier) return false;
    if (digit) return true;
    if (run.find('_') != std::string_view::npos) return false;
    const bool has_upper = std::any_of(run.begin(), run.end(),
                                       [](char ch) { return ch >= 'A' && ch <= 'Z'; });
    const bool has_lower = std::any_of(run.begin(), run.end(),
                                       [](char ch) { return ch >= 'a' && ch <= 'z'; });
    return (has_upper && has_lower) || run.find('/') == std::string_view::npos;
}

void append_word(std::string &output, std::string_view word) {
    if (has_ipv4(word) || is_colon_address(word)) {
        output += "[ip]";
        return;
    }
    for (size_t at = 0; at < word.size();) {
        if (!is_run_char(word[at])) {
            output += word[at++];
            continue;
        }
        const size_t start = at;
        while (at < word.size() && is_run_char(word[at])) ++at;
        const std::string_view run = word.substr(start, at - start);
        if (is_secret_run(run)) output += "[redacted]";
        else output += run;
    }
}

// Copies "scheme://host" and drops user, port, path and query. Returns the
// position after the URL.
size_t append_url(std::string &output, std::string_view line, size_t separator) {
    size_t at = separator + 3;
    const size_t host = at;
    while (at < line.size() && (is_alpha(line[at]) || is_digit(line[at]) || line[at] == '.' ||
                                line[at] == '-'))
        ++at;
    output += "://";
    const bool user_info = at < line.size() && line[at] == '@';
    if (user_info) output += "[redacted]";
    else append_word(output, line.substr(host, at - host));
    const size_t end = at;
    while (at < line.size() && !is_space(line[at])) ++at;
    if (at > end) output += "/[path]";
    return at;
}

} // namespace

std::string filter_psn_log(std::string_view message) {
    const size_t newline = message.find_first_of("\r\n");
    const bool more = newline != std::string_view::npos;
    std::string_view line = message.substr(0, newline);
    while (!line.empty() && is_space(line.back())) line.remove_suffix(1);
    if (line.empty() || is_hexdump(line)) return {};
    if (names_a_secret(line)) return "[redacted line]";
    const size_t registered = line.find(" successfully registered");
    std::string output;
    size_t at = 0;
    if (registered != std::string_view::npos) {  // "<console name> successfully registered ..."
        output = "[name]";
        at = registered;
    }
    while (at < line.size() && output.size() < kMaxLine) {
        const char ch = line[at];
        if (ch == '{' || ch == '[') {
            // JSON, or an address in brackets: only the latter has an end nearby.
            const size_t close = ch == '[' ? line.find(']', at) : std::string_view::npos;
            if (close == std::string_view::npos ||
                !is_colon_address(line.substr(at + 1, close - at - 1))) {
                output += "[data]";
                break;
            }
            output += "[ip]";
            at = close + 1;
            while (at < line.size() && (line[at] == ':' || is_digit(line[at]))) ++at;
        } else if (ch == '"' || (ch == '\'' && (at == 0 || !is_alpha(line[at - 1])))) {
            output += "[text]";
            const size_t close = line.find(ch, at + 1);
            if (close == std::string_view::npos) break;
            at = close + 1;
        } else if (line.substr(at, 3) == "://") {
            at = append_url(output, line, at);
        } else if (is_word_char(ch)) {
            const size_t start = at;
            while (at < line.size() && is_word_char(line[at]) && line.substr(at, 3) != "://") ++at;
            append_word(output, line.substr(start, at - start));
        } else {
            output += static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f ? ' ' : ch;
            ++at;
        }
    }
    if (output.size() > kMaxLine) output.resize(kMaxLine);
    if (more) output += " [more lines omitted]";
    return output;
}

} // namespace lanplay
