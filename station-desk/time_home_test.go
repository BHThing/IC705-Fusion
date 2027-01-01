package main

import (
	"strings"
	"testing"
)

func TestTimeHome(t *testing.T) {
	c := &p2Console{mock: true}
	raw := c.mockReply(false)
	p, e := parseInfo(raw, P2Status{})
	must(t, e)
	if p.Clock == nil || p.Home == nil || p.Live == nil || p.Panel == nil || !p.Clock.Online ||
		p.Clock.LastUTC != "2026-12-30 02:00:00" || p.Clock.Source != "NTP" || p.Clock.RTT != 100 ||
		!strings.Contains(p.Home.Tuning, "VFO A") || !strings.Contains(p.Home.Receive, "NB 设定 50 / 8 / 50") {
		t.Fatal(p.Clock, p.Home, p.Live, p.Panel)
	}
	r := &Run{Cases: templates()}
	r.observeTimeHome(p, nil)
	r.observeTimeHome(p, &p)
	if r.item("P09").Status != "pending" || r.item("P08").Status != "pass" || r.item("P10").Status != "pass" {
		t.Fatal(r.item("P09"))
	}
	packet := func(a, b string) P2Status {
		v, e := parseInfo(strings.Replace(raw, a, b, 1), p)
		must(t, e)
		return v
	}
	gps := packet("time: src=5", "time: src=4")
	if gps.Clock == nil || gps.Clock.Source != "GPS" {
		t.Fatal(gps.Clock)
	}
	next := packet("1798596000", "1798599600")
	r.observeTimeHome(next, &p)
	if r.item("P09").Status != "pass" {
		t.Fatal(r.item("P09"))
	}
	off := packet("src=5 gps=1 auto=1 net=1 state=3 last=1798596000 rtt=100", "src=7 gps=0 auto=0 net=0 state=0 last=0 rtt=0")
	if off.Clock == nil || off.Clock.Source != "手动" || off.Clock.Online || off.Clock.Automatic || off.Clock.GPS {
		t.Fatal(off.Clock)
	}
	bad := packet("state=3", "state=6")
	r.observeTimeHome(bad, &p)
	if r.item("P09").Status != "warn" || !findIssue(r, "TIME-NTP-6") {
		t.Fatal(r.Issues)
	}
	for _, pair := range [][2]string{{"src=5", "src=8"}, {"state=3", "state=11"}, {"net=1", "net=0"}, {"rtt=100", "rtt=3001"}, {"1798596000", "9999999999"}, {"1798596000", "0"}, {"page=0\nFusion sync", "page=0 host=example.net\nFusion sync"}, {"Fusion time:", "Fusion time: bad\nFusion time:"}} {
		if packet(pair[0], pair[1]).Clock != nil {
			t.Error(pair)
		}
	}
	for _, pair := range [][2]string{{"lock=0", "lock=2"}, {"mem=0", "mem=101"}, {"ref2=0", "ref2=-41"}, {"blank=50", "blank=0"}, {"pos=1000", "pos=1001"}, {"nr=0", "nr=9"}, {"notch=0", "notch=3"}, {"Fusion RX:", "Fusion RX: bad\nFusion RX:"}} {
		if packet(pair[0], pair[1]).Home != nil {
			t.Error(pair)
		}
	}
	for _, id := range []string{"M13", "M17", "M18", "M19"} {
		if r.item(id).Status != "pending" {
			t.Fatal(id)
		}
	}
	noDC := packet("keep=1", "keep=0")
	r.observeLive(noDC.Live, p.Live)
	if !findIssue(r, "POWER-WAKE") {
		t.Fatal("missing DC warning")
	}
	data := packet("mode=FM knob=kHz", "mode=FM-D knob=NB_DEP")
	if data.Panel == nil || data.Panel.Role != "NB DEP" || data.Panel.Mode != "FM-D" {
		t.Fatal(data.Panel)
	}
	for _, pair := range [][2]string{{"sel=1", "sel=0"}, {"peek=0", "peek=9"}} {
		if packet(pair[0], pair[1]).Panel != nil {
			t.Error(pair)
		}
	}
}
func TestTimeHomeWire(t *testing.T) {
	// Bit-for-bit lines from a P2.4 warm receiver. Diagnostic voltage is
	// absent in a firmware simulator and must stay absent here.
	raw := `Fusion live: ready=0 src=NA input=0 pack=0 ichg=0 on=1 charging=0 lang=ZH page=OTHER site=GPS dcin=0 usb=1 wake=0408 keep=1
Fusion time: src=4 gps=1 auto=1 net=0 state=1 last=0 rtt=0 page=0
Fusion panel: hz=7072400 mode=USB-D knob=kHz rit=0 dup=0 off=0 dir=0 val=0 step=0 tx=0
Fusion IF: fil=2 nominal=1200 bw=1200 sft=0 a=0 b=0 soft=0 page=0 sel=1 peek=0
Fusion home: vfo=0 lock=0 scale=0 mem=0 call=0 fine=0 qtr=0 scope=2 speed=0 mark=0 ref2=0
Fusion RX: agc=7 notch=0 pos=1000 width=1 nbLevel=50 depth=8 blank=50 nr=0 level=4`
	l, c, p, h := parseLive(raw), parseClock(raw), parsePanel(raw), parseHome(raw)
	if l == nil || l.Ready || c == nil || c.State != "等待联网" || c.Source != "GPS" || h == nil || p == nil || p.Bandwidth != 1200 {
		t.Fatal(l, c, p, h)
	}
}

func TestPrecisionClock(t *testing.T) {
	sample := &ClockSample{Last: 1798596000, RTT: 45}
	line := "Fusion sync: clock=2 age=120 site=3 origin=2 ft=0 qso=0 track=2"
	val := syncHealth(line, sample)
	for _, s := range []string{"NTP 余 28 分钟", "自动回退", "手动坐标", "下行跟踪中"} {
		if !strings.Contains(val, s) {
			t.Fatal(val)
		}
	}
	for _, v := range []string{line + " grid=PM95", line + "\n" + line, strings.Replace(line, "age=120", "age=1800", 1), strings.Replace(line, "origin=2", "origin=0", 1)} {
		if syncHealth(v, sample) != "" {
			t.Fatal("invalid health line", v)
		}
	}
	sample.RTT = 401
	if syncHealth(line, sample) != "" {
		t.Fatal("slow sample accepted")
	}
	if !strings.Contains(syncHealth(strings.Replace(line, "clock=2", "clock=3", 1), sample), "网络延迟高") {
		t.Fatal("missing delay warning")
	}
}
