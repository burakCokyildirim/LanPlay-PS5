// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_hevc_colour.hpp"

#include <algorithm>
#include <vector>

namespace lanplay {
namespace {

constexpr unsigned kNalSps = 33;
constexpr unsigned kNalFirstNonVcl = 32;
constexpr size_t kNalHeaderBytes = 2;
constexpr size_t kMaxSpsBytes = 1024;
constexpr unsigned kMaxShortTermSets = 64;
constexpr unsigned kMaxDeltaPocs = 16;
constexpr unsigned kMaxLongTermPictures = 32;
constexpr unsigned kExtendedSar = 255;

// Big-endian bit reader; reading past the end sets a sticky error and yields 0.
class BitReader {
public:
    explicit BitReader(const std::vector<uint8_t> &data) : data_(data) {}

    uint32_t bits(unsigned count) {
        uint32_t value = 0;
        while (count--) value = (value << 1) | bit();
        return value;
    }
    bool flag() { return bit() != 0; }
    uint32_t ue() {
        unsigned zeros = 0;
        while (ok_ && !bit()) {
            if (++zeros > 31) ok_ = false;
        }
        return ok_ ? (1u << zeros) - 1 + bits(zeros) : 0;
    }
    void skip(unsigned count) {
        while (count--) (void)bit();
    }
    bool ok() const { return ok_; }
    void fail() { ok_ = false; }

private:
    uint32_t bit() {
        if (position_ >= data_.size() * 8) {
            ok_ = false;
            return 0;
        }
        const uint32_t value = (data_[position_ / 8] >> (7 - position_ % 8)) & 1u;
        ++position_;
        return value;
    }

    const std::vector<uint8_t> &data_;
    size_t position_ = 0;
    bool ok_ = true;
};

// NAL payload after its header, without emulation prevention bytes.
std::vector<uint8_t> raw_payload(const uint8_t *data, size_t size) {
    std::vector<uint8_t> out;
    unsigned zeros = 0;
    for (size_t i = kNalHeaderBytes; i < size && out.size() < kMaxSpsBytes; ++i) {
        if (zeros >= 2 && data[i] == 3) {
            zeros = 0;
            continue;
        }
        zeros = data[i] == 0 ? zeros + 1 : 0;
        out.push_back(data[i]);
    }
    return out;
}

void skip_profile_tier_level(BitReader &reader, unsigned max_sub_layers_minus1) {
    reader.skip(88);  // general profile and constraint flags
    reader.skip(8);   // general_level_idc
    bool profile_present[8]{};
    bool level_present[8]{};
    for (unsigned i = 0; i < max_sub_layers_minus1; ++i) {
        profile_present[i] = reader.flag();
        level_present[i] = reader.flag();
    }
    if (max_sub_layers_minus1 > 0) reader.skip(2 * (8 - max_sub_layers_minus1));
    for (unsigned i = 0; i < max_sub_layers_minus1; ++i) {
        if (profile_present[i]) reader.skip(88);
        if (level_present[i]) reader.skip(8);
    }
}

void skip_scaling_list_data(BitReader &reader) {
    for (unsigned size_id = 0; size_id < 4; ++size_id) {
        for (unsigned matrix = 0; matrix < 6; matrix += size_id == 3 ? 3 : 1) {
            if (!reader.flag()) {
                (void)reader.ue();
                continue;
            }
            if (size_id > 1) (void)reader.ue();
            const unsigned coefficients = std::min(64u, 1u << (4 + (size_id << 1)));
            for (unsigned i = 0; i < coefficients; ++i) (void)reader.ue();
            if (!reader.ok()) return;
        }
    }
}

void skip_short_term_sets(BitReader &reader) {
    const uint32_t sets = reader.ue();
    if (sets > kMaxShortTermSets) return reader.fail();
    unsigned previous_deltas = 0;
    for (uint32_t set = 0; set < sets && reader.ok(); ++set) {
        unsigned deltas = 0;
        if (set != 0 && reader.flag()) {  // inter_ref_pic_set_prediction_flag
            (void)reader.flag();          // delta_rps_sign
            (void)reader.ue();            // abs_delta_rps_minus1
            for (unsigned i = 0; i <= previous_deltas; ++i) {
                const bool used = reader.flag();
                const bool use_delta = used || reader.flag();
                if (used || use_delta) ++deltas;
            }
        } else {
            const uint32_t negative = reader.ue();
            const uint32_t positive = reader.ue();
            if (negative > kMaxDeltaPocs || positive > kMaxDeltaPocs) return reader.fail();
            deltas = negative + positive;
            for (unsigned i = 0; i < deltas; ++i) {
                (void)reader.ue();
                (void)reader.flag();
            }
        }
        previous_deltas = deltas;
    }
}

void read_vui_colour(BitReader &reader, HevcColour &colour) {
    if (reader.flag() && reader.bits(8) == kExtendedSar) reader.skip(32);
    if (reader.flag()) reader.skip(1);  // overscan
    if (!reader.flag()) return;         // video_signal_type_present_flag
    reader.skip(3);                     // video_format
    colour.full_range = reader.flag();
    if (!reader.flag()) return;  // colour_description_present_flag
    colour.primaries = reader.bits(8);
    colour.transfer = reader.bits(8);
    colour.matrix = reader.bits(8);
}

std::optional<HevcColour> parse_sps(const uint8_t *nal, size_t size) {
    const std::vector<uint8_t> payload = raw_payload(nal, size);
    BitReader reader(payload);
    HevcColour colour;
    reader.skip(4);
    const unsigned max_sub_layers_minus1 = reader.bits(3);
    if (max_sub_layers_minus1 > 6) return std::nullopt;
    reader.skip(1);
    skip_profile_tier_level(reader, max_sub_layers_minus1);
    (void)reader.ue();                       // sps_id
    if (reader.ue() == 3) reader.skip(1);    // chroma_format_idc
    (void)reader.ue();                       // width
    (void)reader.ue();                       // height
    if (reader.flag())
        for (int i = 0; i < 4; ++i) (void)reader.ue();  // conformance window
    const uint32_t depth_minus8 = reader.ue();
    (void)reader.ue();  // chroma depth
    if (!reader.ok() || depth_minus8 > 8) return std::nullopt;
    colour.bit_depth = 8 + depth_minus8;
    const uint32_t poc_bits = reader.ue() + 4;
    const unsigned layers = reader.flag() ? max_sub_layers_minus1 + 1 : 1;
    for (unsigned i = 0; i < layers * 3; ++i) (void)reader.ue();
    for (int i = 0; i < 6; ++i) (void)reader.ue();  // coding/transform block sizes
    if (reader.flag() && reader.flag()) skip_scaling_list_data(reader);
    reader.skip(2);       // amp, sao
    if (reader.flag()) {  // pcm
        reader.skip(8);
        (void)reader.ue();
        (void)reader.ue();
        reader.skip(1);
    }
    skip_short_term_sets(reader);
    if (reader.flag()) {  // long-term references
        const uint32_t pictures = reader.ue();
        if (pictures > kMaxLongTermPictures || poc_bits > 16) return std::nullopt;
        reader.skip(pictures * (poc_bits + 1));
    }
    reader.skip(2);  // temporal MVP, strong intra smoothing
    if (reader.flag()) read_vui_colour(reader, colour);
    if (!reader.ok()) return std::nullopt;
    return colour;
}

} // namespace

std::optional<HevcColour> hevc_colour(const uint8_t *data, size_t size) {
    if (!data) return std::nullopt;
    for (size_t i = 0; i + 4 < size; ++i) {
        if (data[i] != 0 || data[i + 1] != 0 || data[i + 2] != 1) continue;
        const size_t nal = i + 3;
        const unsigned type = (data[nal] >> 1) & 0x3fu;
        if (type == kNalSps) return parse_sps(data + nal, std::min(size - nal, kMaxSpsBytes));
        // Parameter sets come first: no need to scan the picture data.
        if (type < kNalFirstNonVcl) return std::nullopt;
        i = nal;
    }
    return std::nullopt;
}

bool hdr_stream_supported(const HevcColour &colour) {
    if (colour.bit_depth == 8) return true;
    return colour.bit_depth == 10 &&
           (colour.transfer == kTransferPq || colour.transfer == kColourUnspecified);
}

std::string hevc_colour_log_detail(const HevcColour &colour) {
    return " depth=" + std::to_string(colour.bit_depth) +
           " primaries=" + std::to_string(colour.primaries) +
           " transfer=" + std::to_string(colour.transfer) +
           " matrix=" + std::to_string(colour.matrix) +
           " full_range=" + (colour.full_range ? "1" : "0");
}

} // namespace lanplay
