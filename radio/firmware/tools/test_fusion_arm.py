#!/usr/bin/env python3
"""Check the real ARM link, card payloads and the scope of the SSTV-only features."""
from pathlib import Path
import os
import re
import struct
import subprocess
import sys

import fusion_sd as sd
import mkboot

FW = Path(__file__).resolve().parents[1]
OUT = FW/"src/build"
sys.path.insert(0, str(FW))
from build import APPS  # noqa: E402

REQUIRED = {
    "APP": """hf_card_load hf_period hf_colour vu_get vu_grade vu_best vu_upgrade others_ui_build
        p2_aprs_open p2_aprs_handoff p2_aprs_tick p2_aprs_input aprs_tx_quick sbx_aprs_send_message
        p2_alert_update p2_alert_input p2_gate_notice p2_gate_letter p2_gate_unread
        p2_mail_arm p2_mail_poll p2_mail_key mail_observe mail_pick mail_finish mail_format
        mail_send mail_cancel mail_parse mail_gateway mail_ack mail_retry sbx_aprs_send_info
        p2_gate_wifi p2_gate_gui p2_gate_rf p2_gate_card p2_gate_identity p2_gate_history
        p2_map_target p2_map_input p2_map_card map_render_restore map_render_full
        ax_gate ax_parse ax_verified ax_beacon ax_filter ig_socket_link ig_socket_send ig_socket_read
        p2_clock_init p2_clock_select p2_time_wifi p2_clock_finish p2_clock_manual p2_clock_set_host
        p2_edge_decode p2_edge_read p2_edge_write p2_edge_mode
        p2_clock_phase p2_radio_read p2_ft_time p2_ft_grid p2_place_operating
        sat_host_clock sat_trk_select sat_trk_track sat_trk_activity p2_tools_tracking
        p2_start_open p2_start_input p2_start_off p2_bank_init p2_bank_flush p2_bands_open
        p2_show p2_sheet_input p2_meters_update p2_meters_set ft8_ui_build pic_ui_build
        pic_ysf_enable air_feed p2_font p2_button p2_icon
        p2_charge_open power_dc_present p2_charge_update p2_filter_open p2_filter_input
        panel_if_twin p2_offset_open p2_offset_input cp_tune_offset p2_pbt_turn p2_pbt_push
        p2_place_open p2_place_input p2_place_card p2_coord_parse p2_coord_grid p2_place_effective
        p2_return_begin p2_return_ready p2_return_poll p2_tools_open p2_tools_rx_only p2_tools_card
        p2_map_open map_render_visible wx_ui_build wx_panel_make sat_ui_build sat_trk_open""",
    "WEATHER": """wx_panel_make wx_panel_draw wx_scene_new wx_scene_show
        hf_card_load hf_card_poll hf_fetch_step hf_xml vu_request vu_decode vu_refractivity vu_psk_begin vu_psk_feed vu_psk_finish vu_best
        sbx_wx_work_init sbx_wx_cache_load_in sbx_wx_cache_save_in sbx_wx_request_in
        sbx_wx_feed_in tcp_stream_open sl_Recv sl_Send""",
    "PROP": "hf_card_load hf_fresh prop_ui_build",
    "SAT": "timeset_ok p2_place_operating sat_ui_build sat_trk_open sat_trk_select sat_trk_track",
    "SSTV": """netcon_poll netcon_stop netcon_lost kit_photo_poll photo_socket_open
        photo_socket_accept photo_socket_write photo_socket_read sl_Bind sl_Listen
        sl_Accept sl_Recv sl_Send st4001_init sstv_jpeg sstv_rx_photo sstv_rx_lend
        sstv_album_show sstv_rx_album_open sstv_rx_album_delete sstv_rx_album_zoom
        sstv_picker_build sstv_picker_show sstv_picker_turn sstv_picker_hide
        sstv_tx_confirm sbx_sstv_tx_start sbx_sstv_tx_start_avt90_triple sbx_sstv_tx_start_r12_porch sbx_sstv_tx_read_freq sbx_sstv_rxw_init
        sbx_sstv_rxw_push kit_tx_start kit_tx_poll tx_guard_sstv_once tx_guard_tot_min
        tx_guard_band_of tx_guard_ceiling tx_guard_swr tx_guard_thermal""",
}
EXCLUSIVE = ("photo_socket_", "kit_photo_", "st4001_", "tx_guard_sstv_once", "sstv_tx_confirm",
             "sstv_album_", "sstv_rx_album_", "sstv_picker_")


def check(path, rel):
    elf, raw = path.with_suffix(".elf"), path.with_suffix(".raw")
    payload = path.read_bytes()
    sd.image(payload, rel)
    # Check for embedded Japanese phrases. An isolated byte sequence
    # inside executable code is not by itself evidence of a text string.
    words = payload[512:].decode("utf-8", "replace")
    kana = re.search(r"[ぁ-ゖァ-ヺｦ-ﾝ][ぁ-ゖァ-ヺｦ-ﾝ一-鿿]|[一-鿿][ぁ-ゖァ-ヺｦ-ﾝ]", words)
    sd.require(not kana, f"{path.name}: unexpected kana in payload")
    sd.require(payload[512:] == raw.read_bytes(), f"{path.name}: differs from ARM payload")
    nm = os.environ.get("CROSS", "arm-none-eabi-")+"nm"
    symbols = subprocess.check_output([nm, "--defined-only", elf], text=True)
    by_name = {}
    for line in symbols.splitlines():
        bits = line.split()
        if len(bits) == 3:
            by_name[bits[2]] = bits[1]
    name = path.stem
    sd.require(not any(k.startswith(("sim_ft_", "p26_", "p2_gate_sim_", "p25_map_state", "p25_aprs_view")) for k in by_name), f"{name}: simulator-only symbols")
    for ident in by_name:
        sd.require(not ident.startswith(("dc_watch_", "dc_request", "p2_charge_armed")),
                   f"{name}: retired DC controller {ident}")
    if name != "BOOT":
        for ident in ("power_off","charger_switch_off","app_switch_off"):
            sd.require(by_name.get(ident) == "T", f"{name}: shutdown routine missing: {ident}")
    if name != "APP":
        sd.require("air_feed" not in by_name and "p2_start_open" not in by_name, f"{name}: selector or image RX outside main program")
    for target in REQUIRED.get(name, "").split():
        sd.require(by_name.get(target) == "T", f"{name}: missing or weak {target}")
    if name == "SAT":
        # Standalone SAT has the GPS-only implementation. Only APP has
        # a live network task and can supply the shared slot clock.
        for ident in ("sat_host_clock", "p2_radio_read", "p2_clock_phase", "p2_ft_time"):
            sd.require(ident not in by_name, f"{name}: main-only clock linked: {ident}")
    if name != "SSTV":
        for ident in by_name:
            if ident.startswith(EXCLUSIVE):
                raise sd.CardError(f"{name}: unexpected SSTV-only symbol {ident}")
    if name in ("SSTV", "WEATHER", "PROP"):
        flags, = struct.unpack_from("<I", payload, mkboot.APP_BLOCK_AT+40)
        sd.require(bool(flags & mkboot.APP_F_TX) == (name == "SSTV"), f"{name}: bad TX flag")


def main():
    check(OUT/"BOOT.BIN", sd.BOOT)
    check(OUT/"app/APP.BIN", sd.APP)
    for name, _, _ in APPS:
        check(OUT/"apps"/name, sd.BASE+"/APPS/"+name)
    print(f"fusion_arm: {len(APPS)+2} images checked. Strong target definitions, "
          "photo service and one-frame extension confined to SSTV.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, sd.CardError, subprocess.CalledProcessError) as err:
        sys.exit(f"fusion_arm: {err}")
