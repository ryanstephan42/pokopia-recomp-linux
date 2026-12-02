// SPDX-License-Identifier: GPL-3.0-or-later
// Native ASTC and BC passthrough only. No Windows decoder DLL or x86 BC7 encoder.
#include "astc2bc7.h"
#include "nxrt/log.h"

#include <cstring>
#include <limits>

namespace {
a2b_status unavailable() {
    NXLOG_E("texture.codec", "CPU ASTC decoding and BC7 encoding are unavailable; native GPU format support is required");
    return A2B_ERR_UNSUPPORTED;
}
uint64_t block_bytes(uint32_t w, uint32_t h, uint32_t bw, uint32_t bh, uint32_t bytes) {
    if (!w || !h || !bw || !bh || !bytes) return 0;
    const uint64_t x = (uint64_t{w} + bw - 1) / bw, y = (uint64_t{h} + bh - 1) / bh;
    return x > std::numeric_limits<uint64_t>::max() / bytes / y ? 0 : x * y * bytes;
}
}

extern "C" {
a2b_status a2b_init(const char*) { return unavailable(); }
const char* a2b_status_string(a2b_status status) {
    switch (status) {
        case A2B_OK: return "ok";
        case A2B_ERR_ARGS: return "bad arguments";
        case A2B_ERR_SIZE: return "buffer size does not match dimensions";
        case A2B_ERR_UNSUPPORTED: return "CPU ASTC/BC7 codec is not built on this platform";
        case A2B_ERR_NO_ASTC_LIB: return "no CPU ASTC decoder built";
        case A2B_ERR_DECODE: return "ASTC decode failed";
    }
    return "unknown codec error";
}
int a2b_is_astc(a2b_format f) { return f == A2B_ASTC_UNORM || f == A2B_ASTC_SRGB; }
int a2b_is_srgb(a2b_format f) {
    return f == A2B_ASTC_SRGB || f == A2B_BC1_SRGB || f == A2B_BC2_SRGB || f == A2B_BC3_SRGB || f == A2B_BC7_SRGB;
}
uint32_t a2b_bcn_block_bytes(a2b_format f) {
    switch (f) {
        case A2B_BC1_UNORM: case A2B_BC1_SRGB: case A2B_BC4_UNORM: case A2B_BC4_SNORM: return 8;
        case A2B_BC2_UNORM: case A2B_BC2_SRGB: case A2B_BC3_UNORM: case A2B_BC3_SRGB:
        case A2B_BC5_UNORM: case A2B_BC5_SNORM: case A2B_BC6H_UF16: case A2B_BC6H_SF16:
        case A2B_BC7_UNORM: case A2B_BC7_SRGB: return 16;
        default: return 0;
    }
}
uint64_t a2b_astc_size(uint32_t w, uint32_t h, uint32_t bw, uint32_t bh) {
    if (bw < 4 || bw > 12 || bh < 4 || bh > 12) return 0;
    return block_bytes(w, h, bw, bh, 16);
}
uint64_t a2b_output_size(const a2b_input* input) {
    return input ? block_bytes(input->width, input->height, 4, 4,
                               a2b_is_astc(input->format) ? 16 : a2b_bcn_block_bytes(input->format)) : 0;
}
a2b_status a2b_transcode(const a2b_input* input, const void* data, size_t size, const a2b_options*,
                         a2b_format* format, void* output, size_t capacity, a2b_stats* stats) {
    if (!input || !data || !output) return A2B_ERR_ARGS;
    if (a2b_is_astc(input->format)) return unavailable();
    const uint64_t required = a2b_output_size(input);
    if (!required) return A2B_ERR_UNSUPPORTED;
    if (size != required || capacity < required) return A2B_ERR_SIZE;
    std::memcpy(output, data, size);
    if (format) *format = input->format;
    if (stats) *stats = {};
    return A2B_OK;
}
a2b_status a2b_decode_astc_rgba8(const a2b_input*, const void*, size_t, int, uint8_t*, a2b_stats*) { return unavailable(); }
a2b_status a2b_encode_bc7(uint32_t, uint32_t, const uint8_t*, const a2b_options*, void*, size_t, a2b_stats*) { return unavailable(); }
}
