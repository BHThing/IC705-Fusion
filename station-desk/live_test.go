package main

import (
	"archive/zip"
	"bytes"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

const liveExample = "Fusion live: ready=1 src=DC input=13760 pack=7552 ichg=64 on=1 charging=1 lang=ZH page=WEATHER site=FIXED dcin=1 usb=1 wake=0408 keep=1"

func TestP26Sample(t *testing.T) {
	c := &p2Console{mock: true}
	raw := c.mockReply(false)
	sample, e := parseInfo(raw, P2Status{})
	must(t, e)
	v := sample.Live
	if v == nil || !v.Ready || !v.Enabled || !v.Charging || v.Page != "WEATHER" || v.Position != "FIXED" || v.PackMV != 7552 || v.InputMV != 13760 || v.ChargeMA != 64 || !strings.Contains(v.Summary, "固定位置") {
		t.Fatal(v)
	}
	for _, s := range []string{"P2X3", "P2.5", "P2.4", "P2.60", "P2.2", "P2.1", "P2", "P1"} {
		if _, e := parseInfo(strings.ReplaceAll(raw, "P2.6", s), sample); e == nil {
			t.Fatal(s)
		}
	}
	for _, s := range []string{"", liveExample + "\n" + liveExample, liveExample + " lat=12345678", strings.Replace(liveExample, "src=DC", "src=USB", 1),
		strings.Replace(liveExample, "7552", "99999", 1), strings.Replace(liveExample, "ichg=64", "ichg=65", 1),
		strings.Replace(liveExample, "on=1", "on=0", 1), strings.Replace(liveExample, "ready=1", "ready=0", 1),
		strings.Replace(liveExample, "lang=ZH", "lang=JA", 1), strings.Replace(liveExample, "FIXED", "12345", 1)} {
		result, e := parseInfo(strings.ReplaceAll(raw, liveExample, s), sample)
		must(t, e)
		if result.Live != nil {
			t.Fatal("invalid/stale data:", s, result.Live)
		}
	}
	r := &Run{Cases: templates()}
	r.observeLive(v, nil)
	if r.item("P06").Status != "pass" || r.item("M13").Status != "pending" {
		t.Fatal(r.Cases)
	}
	wait := parseLive("Fusion live: ready=0 src=NA input=0 pack=0 ichg=0 on=1 charging=0 lang=EN page=WEATHER site=FIXED dcin=1 usb=1 wake=0408 keep=1")
	bat := parseLive("Fusion live: ready=1 src=BAT input=0 pack=7552 ichg=0 on=1 charging=0 lang=ZH page=CHARGE site=GPS dcin=0 usb=0 wake=0408 keep=1")
	bad := parseLive(strings.Replace(liveExample, "ichg=64", "ichg=0", 1))
	if wait == nil || wait.Ready || bat == nil || bat.Source != "BAT" || bad == nil {
		t.Fatal(wait, bat, bad)
	}
	r.observeLive(wait, v)
	if findIssue(r, "POWER-READ") {
		t.Fatal("single delayed sample")
	}
	r.observeLive(wait, wait)
	r.observeLive(bad, bad)
	if !findIssue(r, "POWER-READ") || !findIssue(r, "POWER-ADC") || r.item("M13").Status != "pending" {
		t.Fatal(r.Issues)
	}
}

// A real old SD archive is optional. Only fixed keys from the exact program
// manifest enter the test medium. No archive-supplied paths are extracted.
func TestP2ToP26AndBack(t *testing.T) {
	for _, c := range []struct{ env, version, digest string }{
		{"OLD_SDZIP", "P2", "cb5dadd2365112241b30c30aa26676c43300ac82b6c0c361e83b85dadb3e33e5"},
		{"P25_SDZIP", "P2.5", "05d135b05a1948ba13f3d9480f1bf62b7af0b8bb075e61171777255f7893fc0d"},
		{"P24_SDZIP", "P2.4", "b3c413b49df203a12e3e60c10df9ec26a35d76f213269eba0eff150dc7e5b2cb"},
		{"P23_SDZIP", "P2.3", "f2a4234bc8ad9519a879de00ed6d68bd1fe0acfa269ecf327a34cc8255418278"},
		{"P22_SDZIP", "P2.2", "cbe31ec80b3eecf017d260dcca9d70d7c7bf807baa8aeaf5c5b41612deea94bd"},
		{"P21_SDZIP", "P2.1", "a575964cdf156d5b574aa8726246aa0044ece141f374e58a5c5ace1d96590240"},
	} {
		t.Run(c.version, func(t *testing.T) { checkP26Upgrade(t, c.env, c.version, c.digest) })
	}
}
func checkP26Upgrade(t *testing.T, env, version, digest string) {
	old := os.Getenv(env)
	if old == "" {
		t.Skip("Set " + env + " to test " + version + " migration")
	}
	pkg := packageFixture(t, "SDZIP")
	s, _, v := fixtures(t)
	raw, e := os.ReadFile(old)
	must(t, e)
	if sum(raw) != digest {
		t.Fatal("need the verified " + version + " fixture")
	}
	z, e := zip.NewReader(bytes.NewReader(raw), int64(len(raw)))
	must(t, e)
	original := Table{}
	put := func(path string, data []byte) {
		p := filepath.Join(v.dir, filepath.FromSlash(path))
		must(t, os.MkdirAll(filepath.Dir(p), 0700))
		must(t, os.WriteFile(p, data, 0600))
		original[path] = sum(data)
	}
	for name := range base.Files {
		f, e := z.Open("IC705-Fusion-" + version + "-SD/" + name)
		must(t, e)
		data, e := io.ReadAll(f)
		must(t, e)
		must(t, f.Close())
		put(name, data)
	}
	for _, name := range []string{"IC-705/Picture/KEEP.JPG", "SHACKBOX/CONFIG/SETTINGS.BIN", "IC-705/SETTINGS.BIN", "IC-705/SETTINGS.BAK", "SHACKBOX/CONFIG/SETTINGS.BAK", "SHACKBOX/MAPS/KEEP.O7M", "IC-705/SAT/TLE.TXT"} {
		put(name, []byte("original user content "+name))
	}
	check := func(updated bool) {
		for path, h := range original {
			if updated && base.Files[path] != "" {
				h = base.Files[path]
			}
			b, e := os.ReadFile(filepath.Join(v.dir, filepath.FromSlash(path)))
			must(t, e)
			if sum(b) != h {
				t.Fatal("mismatch", path)
			}
		}
	}
	snapshot := inspectVolume(v, pkg)
	if snapshot.State != "shackbox" || !strings.Contains(snapshot.Message, "上一版 Fusion "+version+" ") {
		t.Fatal(snapshot)
	}
	if card := probeAppCard(v, noProgress); card.Ticket != "" || card.State == "missing" || card.State == "complete" {
		t.Fatal("old card mistaken for P2.6 app media", version, card)
	}
	r := perform(t, s, v, pkg, "install", "")
	check(true)
	if card := probeAppCard(v, noProgress); card.Ticket != "" || card.State != "complete" || card.Apps != 42 || card.Core != 6 {
		t.Fatal("P2.6 card not detected after upgrade", version, card)
	}
	if inspectVolume(v, pkg).Matched != 48 {
		t.Fatal("not 48")
	}
	perform(t, s, v, nil, "stock", "")
	perform(t, s, v, nil, "resume", "")
	check(true)
	perform(t, s, v, nil, "restore", r.BackupID)
	check(false)
	if inspectVolume(v, pkg).State != "shackbox" {
		t.Fatal("not back on P2")
	}
	t.Log("verified 48 original " + version + " files plus 7 user fixtures after upgrade, pause/resume and restore")
}

// Captured through the same firmware status path as the operator's info
// command, first during a one-detent edit and then with both PBTs active.
func TestPanelDraftAndIF(t *testing.T) {
	const k = "Fusion panel: hz=439540000 mode=FM knob=kHz rit=0 dup=1 off=5000000 dir=1 val=5000100 step=100 tx=434539900"
	const f = "Fusion IF: fil=1 nominal=15000 bw=15000 sft=0 a=0 b=0 soft=0 page=0 sel=1 peek=0"
	const snap = k + "\r\n" + f + "\r\n"
	const twin = "Fusion panel: hz=7072400 mode=USB knob=kHz rit=0 dup=0 off=0 dir=0 val=0 step=0 tx=0\nFusion IF: fil=3 nominal=2100 bw=1850 sft=25 a=150 b=-100 soft=0 page=2 sel=2 peek=0"
	p := parsePanel("info\r\n" + liveExample + "\r\n" + snap)
	if p == nil || p.Stored != 5000000 || p.Draft != 5000100 || p.Step != 100 || p.Preview != 434539900 || !strings.Contains(p.Tuning, "待确认 DUP− 5.0001 MHz") || !strings.Contains(p.Tuning, "434.539.900") {
		t.Fatal(p)
	}
	q := parsePanel(twin)
	if q == nil || q.Selected != 2 || q.PreviewPBT || q.PBT1 != 150 || q.PBT2 != -100 || q.Shift != 25 || q.Slot != 3 || !strings.Contains(q.Filter, "计算通带 1850 Hz") || strings.Contains(q.Tuning, "待确认") {
		t.Fatal(q)
	}
	// No prediction while entering digits or after another controller has
	// moved the VFO. This is a valid, unsaved draft, not a radio error.
	stale := parsePanel(strings.Replace(snap, "tx=434539900", "tx=0", 1))
	if stale == nil || strings.Contains(stale.Tuning, "预计 TX") {
		t.Fatal(stale)
	}
	r := &Run{Cases: templates()}
	r.observePanel(nil, false)
	if r.item("P07").Status != "pending" {
		t.Fatal(r.item("P07"))
	}
	r.observePanel(p, true)
	if r.item("P07").Status != "pass" {
		t.Fatal(r.item("P07"))
	}
	for _, s := range []string{"", k, f, snap + snap, snap + k, snap + f,
		strings.Replace(snap, "tx=434539900", "tx=434540000", 1), strings.Replace(snap, "step=100", "step=0", 1),
		strings.Replace(snap, "step=100", "step=10", 1), strings.Replace(snap, "val=5000100", "val=5000101", 1),
		strings.Replace(snap, "dir=1", "dir=2", 1), strings.Replace(snap, "rit=0", "rit=-9999", 1),
		strings.Replace(snap, "fil=1", "fil=4", 1), strings.Replace(snap, "kHz", "FAKE", 1),
		strings.Replace(snap, "page=0", "page=1", 1), strings.Replace(twin, "bw=1850", "bw=2400", 1),
		strings.Replace(twin, "sft=25", "sft=50", 1), strings.Replace(twin, "a=150", "a=1500", 1),
		strings.Replace(twin, "page=2", "page=2 extra", 1)} {
		if result := parsePanel(s); result != nil {
			t.Fatalf("Accepted invalid snapshot %q: %#v", s, result)
		}
	}
	r.observePanel(nil, true)
	if !findIssue(r, "PANEL-READ") || r.item("P07").Status != "warn" {
		t.Fatal(r.Issues, r.item("P07"))
	}
	for _, id := range []string{"M13", "M14", "M15", "M16", "M17", "M18", "M19"} {
		if r.item(id).Status != "pending" {
			t.Fatal(r.item(id))
		}
	}
}

func TestStandbyNeedsHardware(t *testing.T) {
	r := &Run{Cases: templates()}
	ok := parseLive(liveExample)
	miss := parseLive(strings.Replace(liveExample, "dcin=1", "dcin=0", 1))
	powerOnly := parseLive(strings.Replace(liveExample, "wake=0408", "wake=0400", 1))
	if ok == nil || miss == nil || powerOnly == nil {
		t.Fatal("missing sample")
	}
	r.observeLive(miss, ok)
	if findIssue(r, "POWER-DCIN") {
		t.Fatal("single DC transition")
	}
	r.observeLive(miss, miss)
	r.observeLive(powerOnly, ok)
	if !findIssue(r, "POWER-DCIN") || !findIssue(r, "POWER-WAKE") || r.item("M13").Status != "pending" {
		t.Fatal(r.Issues)
	}
	for _, key := range []string{"wake=0408", "usb=1", "dcin=1"} {
		if parseLive(strings.Replace(liveExample, key, key+"!", 1)) != nil {
			t.Fatal(key)
		}
	}
}
