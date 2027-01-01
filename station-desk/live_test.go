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

const liveExample = "Fusion live: ready=1 src=DC input=13760 pack=7552 ichg=64 on=1 charging=1 lang=ZH page=WEATHER site=FIXED"

func TestP21Sample(t *testing.T) {
	c := &p2Console{mock: true}
	raw := c.mockReply(false)
	sample, e := parseInfo(raw, P2Status{})
	must(t, e)
	v := sample.Live
	if v == nil || !v.Ready || !v.Enabled || !v.Charging || v.Page != "WEATHER" || v.Position != "FIXED" || v.PackMV != 7552 || v.InputMV != 13760 || v.ChargeMA != 64 || !strings.Contains(v.Summary, "固定位置") {
		t.Fatal(v)
	}
	for _, s := range []string{"P2X1", "P2.10", "P2", "P1"} {
		if _, e := parseInfo(strings.ReplaceAll(raw, "P2.1", s), sample); e == nil {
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
	wait := parseLive("Fusion live: ready=0 src=NA input=0 pack=0 ichg=0 on=1 charging=0 lang=EN page=WEATHER site=FIXED")
	bat := parseLive("Fusion live: ready=1 src=BAT input=0 pack=7552 ichg=0 on=1 charging=0 lang=ZH page=CHARGE site=GPS")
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
func TestP2ToP21AndBack(t *testing.T) {
	old := os.Getenv("OLD_SDZIP")
	if old == "" {
		t.Skip("Set OLD_SDZIP to the original P2 SD zip")
	}
	pkg := packageFixture(t, "SDZIP")
	s, _, v := fixtures(t)
	raw, e := os.ReadFile(old)
	must(t, e)
	if sum(raw) != "cb5dadd2365112241b30c30aa26676c43300ac82b6c0c361e83b85dadb3e33e5" {
		t.Fatal("need the verified P2 fixture")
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
		f, e := z.Open("IC705-Fusion-P2-SD/" + name)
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
	if snapshot.State != "shackbox" || !strings.Contains(snapshot.Message, "上一版") {
		t.Fatal(snapshot)
	}
	r := perform(t, s, v, pkg, "install", "")
	check(true)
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
	t.Log("verified 48 original P2 files plus 7 user fixtures after upgrade, pause/resume and restore")
}
