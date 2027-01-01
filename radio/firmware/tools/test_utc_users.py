#!/usr/bin/env python3
"""Who may use a clock chip's time (src/app/utc_clock.h).

    python3 tools/test_utc_users.py [SRC]

utc_clock_get(), utc_clock_unix() and the texts made of them may give the
clock chip's time, which can be wrong (its clock changed in stock firmware)
until the GPS comes. So every file that calls them is listed here with why
that is good enough. A displayed time must never reach an automatic
transmitter or a tracking tune. Native FT8, FT4 and satellite may also
use a current qualified GPS/NTP phase. Their policy is tested separately.
Other sensitive users stay GPS-only.

Prints "test_utc_users: N checks, M failed" as the C tests do.
"""
import re
import sys
from pathlib import Path

ALLOWED = {
    "app/utc_clock.c": "it is here",
    "app/p2_clock_ui.c": "source shown above station local and UTC clocks; manual input is explicit",
    "app/p2_gate.c": "UTC receive timestamps in local history only. Duplicate suppression and network posting use monotonic ticks",
    "app/p2_aprs.c": "Outbox display time and starting message number only. Elapsed ticks govern retry and expiry.",
    "app/p2_charge.c": "read-only time source/status telemetry on USB",
    "app/p2_tools.c": "weather only. Satellite uses p2_radio_read exclusively",
    "wifi/fusion_ntp.c": "SNTP originate echo, neither a certificate date nor an authentication clock",
    "app/main.c": "utc_clock_poll, the gui task's",
    "app/menu_ui.c": "SET > Time Set: shown, with where it is from",
    "app/setup_ui.c": "the setup wizard's clock page: shown",
    "app/world_ui.c": "the world map's clocks and the sun: shown",
    "app/radio_ui.c": "the status bar's clock: shown",
    "app/call_alert_ui.c": "when somebody called us: shown, on this radio's screen only",
    "app/hotspot.c": "when a call was heard: shown",
    "app/hotspot_ui.c": "a list's age in days: shown",
    "app/hc_feed.c": "the HamClock web page's clock: shown",
    "app/qso_time.c": "a contact's time, source H: 'check time', not uploaded by itself",
    "app/startup_cw.c": "the start-up Morse's date, the speaker only",
    "app/app_cmd.c": "handed to a card app as ShackBox's time (receive and show; js8 asks the GPS)",
    "app/app_go.c": "handed to a card app, the same",
    "app/apps_ui.c": "handed to a card app, the same",
}

# must not take it: (file, what it asks instead)
GPS_ONLY = [
    ("app/wspr_tx.c", r"\bft8_rx_utc_ms\("),
    ("apps/js8/js8_app.c", r"\bgps\.time_ok\b"),
    ("app/js8_tx.c", r"\bjs8_utc_ms\("),
    ("app/upd_run.c", r"\btimeset_ok\(&gps"),
    ("app/pskrep_run.c", r"\btimeset_unix\(&gps"),
    ("app/fd_ui.c", r"\btimeset_unix\(&gps"),
    ("app/macro_ui.c", r"\btimeset_unix\(&gps"),
    ("app/timeset.c", r"\btimeset_ok\("),
]
USE = re.compile(r"\butc_clock_(?!poll\b)\w+\s*\(|\"utc_clock\.h\"")

checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("test_utc_users: FAIL: " + what)


def main():
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "src"
    users = set()
    for top in ("app", "apps", "drivers", "modes", "remote", "rtos", "ui", "wifi", "lib", "dsp"):
        for f in sorted((src / top).rglob("*.c")):
            if USE.search(f.read_text(encoding="utf-8", errors="replace")):
                users.add(f.relative_to(src).as_posix())
    for f in sorted(users | set(ALLOWED)):
        ok(f in ALLOWED, f + " uses the clock chip's time: is that good enough? (list it here with why)")
        ok(f in users, f + " is listed and does not use utc_clock: take it out")
    for f, asks in GPS_ONLY:
        text = (src / f).read_text(encoding="utf-8", errors="replace")
        ok(f not in ALLOWED and "utc_clock" not in text, f + " must ask the GPS alone")
        ok(re.search(asks, text), f + " no longer asks the GPS as this test knows it: look again")
    for name in ("app/ft8_tx.c","app/ft8_rx.c","app/p2_sync.c","apps/sat/sat_trk.c"):
        text=(src/name).read_text()
        ok(name not in ALLOWED and not USE.search(text),name+" must not use a display or RTC clock")
        ok("p2_continuous(" in text or name=="app/p2_sync.c",name+" checks for time jumps")
    sat=(src/"apps/sat/sat_trk.c").read_text()
    ok("!st.preview && st.state == SAT_ST_OK" in sat, "no arming TRACK on estimates")
    ok("o->track = !o->preview &&" in sat and "if (!o->track || o->preview)" in sat, "TRACK excludes previews")
    ok("if (c->session==session) want.track=0;" in sat and
       "if (jumped || !p2_precise(&tick)) untrack(c);" in sat,"invalid clock disarms only this session")
    ok("timeset_ok(&gps" in sat and "if (sat_host_clock)" in sat, "standalone card app still asks for GPS")
    srcs=(src/"app/p2_sync.c").read_text()
    ok("mode!=FT8_M_FT8 && mode!=FT8_M_FT4" in srcs and "ft8_rx_utc_ms()" in srcs,
       "JT65, Scout and unknown modes use the GPS-only clock")
    ok("return p2_precise(stamp)?" in srcs and "p2_clock_phase(" in srcs, "no manual or RTC time as phase")
    rx=(src/"app/ft8_rx.c").read_text().split("int32_t ft8_rx_utc_ms(void)",1)[1].split("\n}",1)[0]
    ok("gps.time_ok" in rx and "p2_" not in rx,"GPS-only shared WSPR/Scout getter")
    marks=(src/"app/radio_ui.c").read_text().split("static int ft8_spots(",1)[1].split("\n}",1)[0]
    ok("p2_radio_read(0," in marks and "p2_ft_time(" not in marks, "idle scope does not accelerate the time server")
    for filename in ("app/ft8_rx.c","app/ft8_tx.c"):
        ok("p2_ft_time(" in (src/filename).read_text(), filename+" explicitly opts into qualified timing")
    for filename in ("app/wspr_rx.c","app/wspr_tx.c","app/scout_run.c","app/js8_tx.c"):
        ok("p2_ft_time(" not in (src/filename).read_text(),filename+" stays GPS-only")
    aprs,mail,lane=[(src/("app/"+n)).read_text() for n in ("p2_aprs.c","p2_mail.c","p2_lane.c")]
    ok(aprs.count("utc_clock_unix()")==1 and "now=xTaskGetTickCount()*portTICK_PERIOD_MS" in aprs
       and "mail_send(h.to,h.msg,now,utc,&h.key)" in aprs,"APRS separates UTC for display from elapsed time")
    ok("p->deadline=now+MAIL_WAIT" in mail and "p->deadline=now;" in mail
       and not USE.search(mail+lane) and "xTaskGetTickCount()" in lane,
       "APRS automatic responses, retries and expiry stay on elapsed time")
    ok(USE.search("    if (utc_clock_unix())"), "the checker finds a use")
    ok(not USE.search("    utc_clock_poll();"), "the poll alone is no use of the time")
    print("test_utc_users: %d checks, %d failed" % (checks, failed))
    return failed != 0


sys.exit(main())
