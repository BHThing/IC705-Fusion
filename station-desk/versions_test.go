package main

import (
	"testing"
	"time"
)

func TestVersionTable(t *testing.T) {
	a := demoStation(t)
	b, r := a.bench, a.radio
	must(t, b.start(r, nil, StartRequest{Title: "版本测试", Version: "1.40", Session: r.Session}))
	q := VersionRequest{ID: b.file.ID, Target: "1.40", Observed: []string{"1.40", "1.01", "1.12", "1.00", "1.01", "1.11", "13196", "1.12", "2.0.0.0_2.2.0.7_3.17.0.4"}}
	for _, bt := range []string{"1.12", "2.01"} {
		q.Observed[7] = bt
		v, e := b.versions(q)
		must(t, e)
		if v.Status != "pass" || v.Matched != 9 {
			t.Fatal(v)
		}
	}
	q.Target = "1.41"
	v, e := b.versions(q)
	must(t, e)
	if v.Status != "warn" || v.Fields[0].Status != "warn" || !findIssue(b.file, "VERSION") {
		t.Fatal(v)
	}
	q.Observed[0] = ""
	v, e = b.versions(q)
	must(t, e)
	if v.Status != "pending" || v.Checked != 8 || b.file.item("A06").Status != "warn" {
		t.Fatal("missing or overwrote previous finding")
	}
	q.Observed[0] = "<unknown>"
	if _, e = b.versions(q); e == nil {
		t.Fatal("invalid")
	}
	_, e = reportArchive(b.file, nil)
	must(t, e)
}
func TestGracefulRelease(t *testing.T) {
	a := demoStation(t)
	now := time.Now()
	if a.idleExpired(now.Add(12*time.Second)) || !a.idleExpired(now.Add(182*time.Second)) {
		t.Fatal("idle")
	}
	requestOK(t, a, "detach", nil)
	if a.idleExpired(now.Add(5*time.Second)) || !a.idleExpired(now.Add(14*time.Second)) {
		t.Fatal("close")
	}
	requestOK(t, a, "status", nil)
	if a.idleExpired(now.Add(14 * time.Second)) {
		t.Fatal("reload")
	}
	must(t, a.bench.start(a.radio, nil, StartRequest{Title: "timed", Version: "140", Session: a.radio.Session, Seconds: 3600}))
	if a.idleExpired(now.Add(222 * time.Second)) {
		t.Fatal("browser suspended during scheduled test")
	}
	requestOK(t, a, "detach", nil)
	a.pending.Add(1)
	if a.idleExpired(now.Add(222 * time.Second)) {
		t.Fatal("in-flight operation")
	}
	a.pending.Add(-1)
	if !a.idleExpired(now.Add(222 * time.Second)) {
		t.Fatal("explicit close")
	}
}
