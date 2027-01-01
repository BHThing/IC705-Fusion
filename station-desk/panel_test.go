package main

import (
	"net/http"
	"strings"
	"testing"
	"time"
)

func controlHTTP(a *station, c ControlRequest) *http.Request {
	return req(a, "radio/control", pretty(c))
}
func panelFixture(t *testing.T) (*station, *simulator) {
	a := demoStation(t)
	must(t, a.bench.start(a.radio, nil, StartRequest{Title: "验收", Session: a.radio.Session, Version: "P2.6"}))
	return a, a.radio.line.wire.(*simulator)
}
func TestPanelMatchAndTimeout(t *testing.T) {
	a, sim := panelFixture(t)
	b, r := a.bench, a.radio
	x := b.file
	req := ChallengeRequest{ID: x.ID, Session: r.Session, Frequency: 145_500_000, Mode: "FM", Filter: 1, Previous: r.Reading}
	must(t, b.beginTarget(r, req))
	if b.beginTarget(r, req) == nil {
		t.Fatal("duplicate observation")
	}
	c := ControlRequest{Session: r.Session, Action: "mode", Mode: "FM", Filter: 1, Previous: r.Reading, Confirm: true}
	if call(a, controlHTTP(a, c)).Code == 200 {
		t.Fatal("manual control in panel observation")
	}
	sim.hz = req.Frequency
	sim.filter = 1
	sim.mode = 5
	tm := time.Now()
	for i, correct := range []bool{true, false, true, true} {
		r.Reading.Frequency = sim.hz
		r.Reading.Filter = 1
		r.Reading.Mode = "FM"
		if !correct {
			r.Reading.Mode = "USB"
		}
		r.Reading.Updated = tm.Add(time.Duration(i+1) * time.Second).UTC().Format(time.RFC3339)
		b.measureTarget(r, tm)
		if i < 3 && !b.activeTarget() {
			t.Fatal("premature pass")
		}
	}
	if b.activeTarget() || x.item("A03").Status != "pass" || len(x.PanelRecords) != 1 {
		t.Fatal(x.Target)
	}
	req.Previous = r.Reading
	req.Frequency += 1000
	must(t, b.beginTarget(r, req))
	b.measureTarget(r, tm.Add(65*time.Second))
	if x.item("A03").Status != "warn" || !findIssue(x, "PANEL") {
		t.Fatal("timeout not recorded")
	}
	for _, q := range sim.writes {
		if q[0] == 5 || q[0] == 6 {
			t.Fatal("observation changed radio")
		}
	}
}
func TestRoundTripGuards(t *testing.T) {
	a, s := panelFixture(t)
	b, r := a.bench, a.radio
	x := b.file
	q := ExcursionRequest{x.ID, r.Session, r.Reading, 1, true, true}
	start := s.hz
	step := q
	step.Confirm = false
	if a.excursion(step) == nil {
		t.Fatal("missing confirmation")
	}
	step = q
	step.VFO = false
	if a.excursion(step) == nil {
		t.Fatal("missing VFO confirmation")
	}
	step = q
	step.Direction = 2
	if a.excursion(step) == nil {
		t.Fatal("bad step")
	}
	s.tx = true
	must(t, a.excursion(q))
	if s.hz != start || x.Excursions[0].Status != "fail" || !strings.Contains(x.Excursions[0].Note, "发射") {
		t.Fatal("TX guard")
	}
	s.tx = false
	must(t, a.sample(false))
	q.Previous = r.Reading
	must(t, a.excursion(q))
	if s.hz != start || x.Excursions[1].Status != "pass" || len(x.Excursions[1].Checks) != 2 {
		t.Fatal("failed to restore", x.Excursions)
	}
	writes := 0
	for _, q := range s.writes {
		if q[0] == 5 {
			writes++
		}
	}
	if writes != 2 {
		t.Fatal(writes)
	}
	s.ignoreWrite = true
	must(t, a.excursion(q))
	if s.hz != start || x.Excursions[2].Status != "fail" || len(x.Excursions[2].Checks) != 1 {
		t.Fatal("ambiguous response", x.Excursions)
	}
	s.hz = 145_999_900
	must(t, a.sample(false))
	q.Previous = r.Reading
	if a.excursion(q) == nil {
		t.Fatal("crossed MHz boundary")
	}
}
