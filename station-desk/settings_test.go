package main

import (
	"strings"
	"testing"
	"time"
)

func TestSettingAllowlist(t *testing.T) {
	if len(setQueries) != 22 {
		t.Fatal("setting count")
	}
	seen := map[string]bool{}
	for _, q := range setQueries {
		c := q.query()
		if !allowedCommand(c) || allowedCommand(append(c, 0)) || allowedCommand(append(c, 1)) || allowedCommand(c[:3]) || seen[string(c)] {
			t.Fatal(c)
		}
		seen[string(c)] = true
		for _, invalid := range [][]byte{{0xff}, {0x99, 0x99}, {0, 0, 0}, nil} {
			m := Setting{}
			q.reading(&m, invalid)
			if m.OK {
				t.Fatal(invalid, q)
			}
		}
	}
	for i := 0; i <= 0xffff; i++ {
		cmd := []byte{0x1a, 0x05, byte(i >> 8), byte(i)}
		if allowedCommand(cmd) != seen[string(cmd)] {
			t.Fatal(cmd)
		}
	}
}
func TestStockSetup(t *testing.T) {
	r := newRadio(true)
	must(t, r.connect(Connection{Safe: true, Address: "A4", Baud: 19200}))
	defer r.stop()
	s := r.Setup
	if s == nil || s.Count != 22 || s.Safe != 3 || r.ControlGuard != "" || !r.Auto {
		t.Fatal(s)
	}
	sim := r.line.wire.(*simulator)
	x := Run{Cases: templates(), ID: "two"}
	x.observeSetup(s)
	x.observeSetup(s)
	if x.item("C08").Runs != 1 || x.item("C09").Status != "pass" || len(x.Issues) > 0 {
		t.Fatal(x.Issues)
	}
	sim.modified = true
	r.readSettings()
	x.observeSetup(r.Setup)
	if len(x.Changes) != 1 || !strings.Contains(x.Changes[0], "USB → MIC") {
		t.Fatal(x.Changes)
	}
	cmp, e := compare(&Run{ID: "one", Ended: nowUTC(), Setup: s}, &x)
	must(t, e)
	if cmp.SettingMatches != 22 || len(cmp.SettingChanges) != 1 {
		t.Fatal(cmp)
	}
	sim.unsafeKeys = true
	r.readSettings()
	x.observeSetup(r.Setup)
	prev := len(sim.writes)
	if r.Auto || r.watch != nil || r.ControlGuard == "" || x.item("C09").Status != "fail" || !findIssue(&x, "KEYING") {
		t.Fatal(r.ControlGuard)
	}
	if r.control(ControlRequest{Session: r.Session, Action: "frequency", Previous: r.Reading, Confirm: true, Frequency: 7111000}) == nil || len(sim.writes) != prev {
		t.Fatal("allowed control when guarded")
	}
	sim.unsafeKeys = false
	r.readSettings()
	if r.ControlGuard != "" || r.Auto {
		t.Fatal("safe but automatic reconnect should require new opt-in")
	}
	r.Setup = nil
	r.Profile = "fusion"
	r.nextSetup = time.Time{}
	r.readSettings()
	if r.Setup != nil {
		t.Fatal("used stock queries on P2.2")
	}
	r.Profile = "stock"
	r.Reading.TX = true
	r.readSettings()
	if r.Setup != nil {
		t.Fatal("read settings during TX")
	}
}
