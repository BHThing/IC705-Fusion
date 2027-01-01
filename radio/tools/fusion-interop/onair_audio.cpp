// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone desktop test adapter. Compiles against an external OnAir checkout.
// Never linked to ShackBox. See the notice printed by --credits.
#include "dect2/hfdig/hfdig_gen.h"
#include "dect2/hfdig/hfdig_sstv.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char **argv)
{
    using namespace dect2;

    if (argc == 2 && std::string(argv[1]) == "--credits") {
        std::puts("Based on OnAir by Kristijonas Adomaitis - https://on-air.dev\n"
                  "OnAir contributors: https://github.com/adswill/OnAir-SDR/blob/main/CONTRIBUTORS.md\n"
                  "OnAir SDR copyright (C) 2026 Kristijonas Adomaitis and OnAir contributors\n"
                  "GNU GPL v3 or later. See LICENSE and ADDITIONAL-TERMS.md in the external source.");
        return 0;
    }
    if (argc == 1) {
        for (int i = 0; i < sstvModeCount(); ++i) {
            const auto &m = sstvModeInfo(i);
            std::printf("%d %d %d %s\n", m.vis, m.width, m.height, m.name);
        }
        return 0;
    }
    if (argc != 3)
        return 2;

    // VIS selects the transmitter. The receiver has to detect the mode
    // itself. It is checked against the expected mode after demodulation.
    const int vis = std::atoi(argv[2]);
    int idx = 0;
    while (idx < sstvModeCount() && sstvModeInfo(idx).vis != vis)
        ++idx;
    if (idx == sstvModeCount())
        return 3;
    const auto &m = sstvModeInfo(idx);
    size_t n = size_t(m.width * m.height * 3);
    float buf[160];
    if (std::string(argv[1]) == "tx") {
        std::vector<uint8_t> rgb(n);
        if (std::fread(rgb.data(), 1, n, stdin) != n || std::fgetc(stdin) != EOF)
            return 4;
        auto tx = makeSstvTx(idx, rgb, false);
        for (int step = 0; step < 24000; ++step) {
            tx->generate(buf, 160);
            if (std::fwrite(buf, sizeof(float), 160, stdout) != 160)
                return 5;
            if (tx->finished())
                return 0;
        }
        return 6;
    }
    if (std::string(argv[1]) != "rx")
        return 7;
    auto rx = makeSstvDecoder();
    rx->reset();
    size_t count;
    while ((count = std::fread(buf, sizeof(float), 160, stdin)))
        rx->feedAudio(buf, count);
    HfdigSstvTelemetry t;
    rx->telemetry(t);
    const auto im = t.image;
    if (!im || t.visCode != vis)
        return 8;
    if (im->rgb.size() != n || im->width != m.width || im->height != m.height || im->mode != m.name)
        return 9;
    if (!im->complete || im->lines != m.height)
        return 10;
    return std::fwrite(im->rgb.data(), 1, n, stdout) == n ? 0 : 11;
}
