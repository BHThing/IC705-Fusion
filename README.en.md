# IC-705 Fusion · P2.6

[Open the converter](https://bhthing.github.io/IC705-Fusion/#en) · [Offline web kit](https://raw.githubusercontent.com/BHThing/IC705-Fusion/refs/heads/downloads/P2.6/IC705-Fusion-P2.6-Web.zip) · [中文主页](README.md) · [Releases](https://github.com/BHThing/IC705-Fusion/releases) · [Source history](manuals/HISTORY.zh.md) · [Contributors](CONTRIBUTORS.md) · [Licensing](LICENSE.md)

Unofficial Chinese / English SD development firmware for the Icom IC-705, derived from [ShackBox](https://github.com/bwattendorf/ShackBox/tree/ea29bfb51d4a030956f44b8b4005d5f9e6f81801) and [Open705](https://github.com/va3bpf/Open705). Includes a Windows 10/11 x64 test utility, web tools and offline interactive previews. There is no affiliation with Icom.

> [!WARNING]
> Requires a working, compatible ShackBox SD boot environment. A stock radio running factory firmware, including 1.40, cannot use this package directly. Do not select these ZIPs in Icom Firmware Update. No Icom DAT, first installation loader or FPGA image is supplied. Retain a working backup and start with transmission disabled.

## Quick start

[Verified packages](https://github.com/BHThing/IC705-Fusion/tree/downloads/P2.6) · [Station Desk 1.2.7 with SD](https://github.com/BHThing/IC705-Fusion/releases/download/p2.6/IC705-Station-Desk-Win64-v1.2.7.zip) · [P2.6 SD only](https://github.com/BHThing/IC705-Fusion/releases/download/p2.6/IC705-Fusion-P2.6-SD.zip) · [SHA-256](https://raw.githubusercontent.com/BHThing/IC705-Fusion/refs/heads/downloads/P2.6/SHA256SUMS.txt)

1. Download the matching release. Station Desk 1.2.7 includes the P2.6 SD package. The standalone SD ZIP is sufficient for a manual installation. A GitHub source download is for development.
2. Shut down the radio. Keep a working card untouched and use a spare, single-partition FAT32 card. Stop if the operating system reports RAW. Extract the Windows kit to your computer, keeping the `Fusion` folder next to the executable. Use the install and recovery panel to back up and install.
3. For an empty spare card, copy the extracted `IC-705` directory to the card root. Check for `IC-705/BOOT.BIN` and `IC-705/APP.BIN`. Never mix program, application or language files from different builds.
4. Eject, reinsert and check **48/48** files via the desktop tool or `IC705-P2-Check.html`. Eject again. Insert while powered off. Start on battery with USB and DC disconnected, briefly tap POWER and select Fusion. To return to the factory system, power down, remove the development card and start again. This leaves internal flash unchanged.
5. For a simulated tour, extract the Web kit and open `index.html` in a recent Edge or Chrome. Open the APRS demo, select English and try an incoming message. The offline demo neither connects to the radio nor transmits.

## Highlights and limitations

- FM → FUNCTION → page 2 → APRS. Open QUICK for stations, offline O7M maps, the iGate and messages. The inbox supports pop-ups, an unread indicator, protocol ACKs, retries and an outbox. An ACK is not a read receipt. History is session-based. Bidirectional gating is opt-in and limited to eligible local directed messages and acknowledgements. APRS-IS traffic is plaintext. Location subscriptions and beacons can expose coordinates.
- The image menu covers an album and [28 SSTV formats](radio/firmware/docs/FUSION-SSTV-28.csv). ST-4001A/I interoperability is experimental. D-STAR currently records raw data and offers local previews. C4FM has limited experimental picture reception. D-STAR and C4FM picture transmission is locked.
- FT8/FT4 and satellite downlink tracking can use qualified network time and saved coordinates indoors. Satellite tracking only retunes the receiver. Weather and HF/VHF/UHF propagation reports depend on network data or cache.
- Bench, emulator and loopback tests cannot certify actual charging behavior, RF operation, thermal limits, phone interoperability or long-term stability. Follow local licensing, power and unattended-operation rules. See the [test report](manuals/TEST-REPORT.zh-CN.md) and [power test scope](radio/firmware/docs/FUSION-P23-POWER.md).

## Contributors

- **[BHThing](https://github.com/BHThing)** maintains the project, plans features, tests on the IC-705 and publishes releases.
- **[OpenAI Codex](https://github.com/codex)**, an AI coding assistant, helped develop the firmware, Station Desk and web tools. It also helped write tests and documentation and verify release packages.

## Development

- [Radio sources](radio/) and [build notes](radio/firmware/docs/FUSION-BUILD.zh.md) use Rust, C, the Arm toolchain and a SHARC toolchain.
- [Station Desk](station-desk/) uses Go. See [build commands and tests](station-desk/BUILD.zh-CN.md).
- [Offline web tools](docs/) and the [Python converter](tools/) verify known archive hashes before converting between the release SD ZIP and its card-root form.
- Full firmware is for **non-commercial use**. The OpenDMR modules in APP.BIN carry additional conditions. Source for codec2 1.3.0 and the build files to relink FreeDV are included. Keep individual notices. See [LICENSE.md](LICENSE.md).
