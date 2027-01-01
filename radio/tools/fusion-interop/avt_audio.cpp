// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone libsstv test client. No RF, playback, device access or mode hint.
// Compiled with the caller's separate mmsstv-portable checkout, never for Arm.
#include "sstv_encoder.h"
#include "sstv_decoder.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

constexpr unsigned width = 320, height = 240, chunk = 4096;

static bool transmit(int rate) {
    std::vector<uint8_t> rgb(width * height * 3);
    if (std::fread(rgb.data(), 1, rgb.size(), stdin) != rgb.size() || std::getc(stdin) != EOF)
        return false;
    auto image = sstv_image_from_rgb(rgb.data(), width, height);
    std::unique_ptr<sstv_encoder_t, decltype(&sstv_encoder_free)> enc(
        sstv_encoder_create(SSTV_AVT90, rate), sstv_encoder_free);
    if (!enc || sstv_encoder_set_image(enc.get(), &image) != 0)
        return false;
    float samples[chunk];
    for (int i = 0; i <= 105 * rate / int(chunk); i++) {
        const auto n = sstv_encoder_generate(enc.get(), samples, chunk);
        if (n > chunk) return false;
        for (size_t j = 0; j < n; ++j) {
            if (!std::isfinite(samples[j]) || std::fabs(samples[j]) > 2) return false;
            samples[j] *= 27000;
        }
        if (std::fwrite(samples, sizeof(float), n, stdout) != n) return false;
        if (sstv_encoder_is_complete(enc.get())) return true;
        if (!n) return false;
    }
    return false;
}

static bool receive(int rate) {
    std::unique_ptr<sstv_decoder_t, decltype(&sstv_decoder_free)> dec(
        sstv_decoder_create(rate), sstv_decoder_free);
    if (!dec) return false;
    float samples[chunk];
    sstv_rx_status_t status = SSTV_RX_NEED_MORE;
    while (const size_t n = std::fread(samples, sizeof(float), chunk, stdin)) {
        status = sstv_decoder_feed(dec.get(), samples, n);
        if (status == SSTV_RX_ERROR) return false;
        if (status == SSTV_RX_IMAGE_READY) break;
    }
    if (std::ferror(stdin)) return false;
    if (status != SSTV_RX_IMAGE_READY) status = sstv_decoder_finish(dec.get());
    sstv_decoder_state_t st{};
    if (sstv_decoder_get_state(dec.get(), &st) != 0) return false;
    std::fprintf(stderr, "mmsstv-portable, %d Hz, mode %d, rows %d/%d, ready %d\n",
                 rate, int(st.current_mode), st.current_line, st.total_lines, st.image_ready);
    if (status != SSTV_RX_IMAGE_READY || st.current_mode != SSTV_AVT90 || !st.image_ready ||
        st.current_line != int(height) || st.total_lines != int(height)) return false;
    sstv_image_t image{};
    if (sstv_decoder_get_image(dec.get(), &image) || image.format != SSTV_RGB24 ||
        image.width != width || image.height != height || !image.pixels ||
        image.stride < width * 3) return false;
    for (unsigned y = 0; y < height; ++y)
        if (std::fwrite(image.pixels + y * image.stride, 3, width, stdout) != width) return false;
    return true;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    const int rate = !std::strcmp(argv[2], "12000") ? 12000 :
                     !std::strcmp(argv[2], "48000") ? 48000 : 0;
    if (rate && !std::strcmp(argv[1], "tx")) return !transmit(rate);
    if (rate && !std::strcmp(argv[1], "rx")) return !receive(rate);
    return 2;
}
