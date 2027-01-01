package main

import (
	"bytes"
	"io"
	"slices"
	"strings"
	"testing"
	"time"
)

func TestBCD(t *testing.T) {
	if !bytes.Equal(packFreq(14_074_000), []byte{0x00, 0x40, 0x07, 0x14, 0x00}) {
		t.Fatal("CI-V byte order")
	}
	for _, hz := range []int64{30_000, 7_100_000, 14_074_000, 118_000_000, 145_500_000, 433_500_000, 470_000_000} {
		x, e := readFreq(packFreq(hz))
		must(t, e)
		if x != hz || !inRange(x) {
			t.Fatal(hz)
		}
	}
	for _, bad := range []int64{-1, 29_999, 200_000_000, 333_000_000, 470_000_001} {
		if inRange(bad) {
			t.Fatal(bad)
		}
	}
	for _, b := range [][]byte{{0xff, 0, 0, 0, 0}, {0x1a, 0, 0, 0, 0}, {1, 2}} {
		if _, e := readFreq(b); e == nil {
			t.Fatal("bad BCD accepted")
		}
	}
	for _, cmd := range [][]byte{{0x1c, 0, 1}, {0x1c, 0, 0}, {0x18, 1}, {0x15, 2, 1}, {5, 0}, {6, 0xff, 3}, {6, 1, 0}, {6, 7, 5}, {0x1c}, {}} {
		if allowedCommand(cmd) {
			t.Fatalf("allowed %x", cmd)
		}
	}
}
func TestPortClassification(t *testing.T) {
	tests := []struct {
		label, hw     string
		auto, blocked bool
	}{
		{"IC-705 Serial Port A (CI-V) (COM3)", "", true, false},
		{"IC-705 Serial Port B (COM4)", "", false, true},
		{"IC-7300 Serial Port A (CI-V) (COM5)", "", false, false},
		{"IC-7050 Serial Port A (CI-V) (COM5)", "", false, false},
		{"USB Serial Device (COM6)", `USB\VID_1209&PID_0001&MI_02`, false, false},
		{"USB Serial Device (COM5)", `USB\VID_1209&PID_0001&MI_00`, false, true},
		{"ShackBox CI-V", "", true, false}, {"ShackBox console", "", false, true},
	}
	var ports []Port
	for _, c := range tests {
		p := classify("COM12", c.label, c.hw, c.label)
		if p.Auto != c.auto || p.Blocked != c.blocked {
			t.Fatal(c, p)
		}
		ports = append(ports, p)
	}
	if _, e := choosePort(ports, ""); e == nil {
		t.Fatal("more than one radio")
	}
	if p, e := choosePort(ports[:6], ""); e != nil || !p.Auto {
		t.Fatal("single radio")
	}
	if _, e := choosePort(ports, ports[1].Key); e == nil {
		t.Fatal("serial B")
	}
	for _, addr := range []string{"00", "E0", "FD", "1GG", "FE", "F0", ""} {
		if _, e := (Connection{Safe: true, Address: addr, Baud: 19200}).parse(); e == nil {
			t.Fatal("bad address", addr)
		}
	}
}
func TestSessionControls(t *testing.T) {
	r := newRadio(true)
	if r.connect(Connection{Address: "A4", Baud: 19200}) == nil {
		t.Fatal("USB SEND warning bypassed")
	}
	must(t, r.connect(Connection{Address: "A4", Baud: 19200, Safe: true}))
	defer r.stop()
	s := r.line.wire.(*simulator)
	if len(r.Checks) != 5 || r.Reading.Frequency != 14074000 || r.Reading.Mode != "USB" || r.Reading.Filter != 2 || r.Reading.TX || r.Reading.Signal != 114 {
		t.Fatalf("%+v", r.RadioView)
	}
	for _, req := range s.writes {
		if req[0] == 5 || req[0] == 6 || (req[0] == 0x1c && len(req) != 2) {
			t.Fatal("unexpected write")
		}
	}
	next := func() ControlRequest {
		return ControlRequest{Session: r.Session, Action: "frequency", Frequency: 7_100_000, Confirm: true, Previous: r.Reading}
	}
	c := next()
	c.Confirm = false
	if r.control(c) == nil {
		t.Fatal("no confirmation")
	}
	c = next()
	c.Session = "old"
	if r.control(c) == nil {
		t.Fatal("stale session")
	}
	c = next()
	s.hz = 145_500_000
	if r.control(c) == nil || s.hz != 145_500_000 {
		t.Fatal("settings changed")
	}
	s.tx = true
	if r.control(next()) == nil || s.hz != 145_500_000 {
		t.Fatal("tuned in TX")
	}
	s.tx = false
	must(t, r.poll(false))
	must(t, r.control(next()))
	if r.Reading.Frequency != 7_100_000 || !r.LastControl.OK {
		t.Fatal("readback")
	}
	c = next()
	c.Action = "mode"
	c.Mode = "FM"
	c.Filter = 1
	must(t, r.control(c))
	if r.Reading.Mode != "FM" || r.Reading.Filter != 1 {
		t.Fatal("mode")
	}
	s.ignoreWrite = true
	c = next()
	c.Frequency = 435_000_000
	if e := r.control(c); e == nil || r.LastControl.OK || !strings.Contains(e.Error(), "回读") {
		t.Fatal("ACK alone should not pass", e)
	}
	r.stop()
	if r.Connected || r.Auto || r.Session != "" {
		t.Fatal("manual disconnect")
	}
}

type scripted struct{ *bytes.Reader }

func (s scripted) Write(b []byte) (int, error) { return len(b), nil }
func (s scripted) Close() error                { return nil }
func TestFraming(t *testing.T) {
	f := frame(0xe0, 0xa4, []byte{3, 5, 4, 3, 2, 1})
	raw := slices.Concat([]byte{0, 0x33, 0xfe, 0xfe, 0x01, 0x02, 0xfc, 0xfd}, frame(0xe0, 0x94, []byte{3, 1}), frame(0xa4, 0xe0, []byte{3}), frame(0, 0xa4, []byte{3, 9}), frame(0xe0, 0xa4, bytes.Repeat([]byte{3}, 66)), []byte{0xfe}, f)
	l := link{scripted{bytes.NewReader(raw)}, 0xa4, 50 * time.Millisecond}
	reply, e := l.transact([]byte{3})
	must(t, e)
	if !bytes.Equal(reply, []byte{3, 5, 4, 3, 2, 1}) {
		t.Fatal(reply)
	}
	l.wire = scripted{bytes.NewReader(frame(0xe0, 0xa4, []byte{0xfa}))}
	if _, e = l.transact([]byte{4}); e == nil || !strings.Contains(e.Error(), "NG") {
		t.Fatal("NG")
	}
	l.wire = &simulator{}
	l.addr = 0x94
	l.timeout = 10 * time.Millisecond
	if _, e = l.transact([]byte{3}); e == nil {
		t.Fatal("timeout")
	}
}
func TestAutoReconnect(t *testing.T) {
	r := newRadio(true)
	c := Connection{Address: "A4", Baud: 19200, Safe: true}
	scan := r.scan
	r.scan = func() ([]Port, error) { return nil, nil }
	if e := r.connect(c); e == nil || !r.Auto {
		t.Fatal("should wait")
	}
	r.scan = scan
	r.nextScan = time.Time{}
	must(t, r.poll(false))
	first := r.Session
	if !r.Connected {
		t.Fatal("no reconnect")
	}
	r.line.wire = scripted{bytes.NewReader(nil)}
	if e := r.poll(false); e == nil || r.Connected || !r.Auto {
		t.Fatal("disconnect")
	}
	r.nextScan = time.Time{}
	must(t, r.poll(false))
	if !r.Connected || r.Session == first {
		t.Fatal("not a fresh session")
	}
	r.stop()
	r.open = func(Port, int) (io.ReadWriteCloser, error) { t.Fatal("unexpected open"); return nil, nil }
	must(t, r.poll(false))
}
func TestInitialContactIssue(t *testing.T) {
	a := demoStation(t)
	requestOK(t, a, "radio/stop", nil)
	orig := a.radio.open
	a.radio.open = func(p Port, speed int) (io.ReadWriteCloser, error) { return nil, io.ErrClosedPipe }
	conf := Connection{Address: "A4", Baud: 19200, Safe: true}
	w := call(a, req(a, "radio/connect", pretty(conf)))
	if w.Code == 200 || a.bench.watch == nil || !findIssue(a.bench.watch, "HANDSHAKE") || a.radio.Connected {
		t.Fatal("missing failed-open evidence")
	}
	a.radio.open = orig
	a.radio.nextScan = time.Time{}
	must(t, a.sample(false))
	if !a.radio.Connected || !findIssue(a.bench.watch, "HANDSHAKE") {
		t.Fatal("lost early event after reconnect")
	}
	a.radio.stop()
	a.radio.open = func(Port, int) (io.ReadWriteCloser, error) {
		return scripted{bytes.NewReader(frame(0xe0, 0xa4, []byte{0xfa}))}, nil
	}
	w = call(a, req(a, "radio/connect", pretty(conf)))
	if w.Code == 200 || a.bench.watch == nil || !findIssue(a.bench.watch, "HANDSHAKE") || a.bench.watch.Issues[0].Reply == "" {
		t.Fatal("missing initial diagnostic frames")
	}
}
func TestNewRunNeedsCurrentData(t *testing.T) {
	a := demoStation(t)
	r := a.radio
	must(t, r.startConsole(OpenP2{Confirm: true, Session: r.Session, ReadLabel: true}, true))
	s := r.line.wire.(*simulator)
	s.tx = true
	must(t, a.bench.start(r, nil, StartRequest{Title: "TX", Version: "1.40", Session: r.Session}))
	must(t, a.sample(true))
	x := a.bench.file
	if x.item("P01").Status != "pending" || x.item("C08").Status != "pending" || x.P2 != nil || x.Setup != nil {
		t.Fatal("reused old readings")
	}
	s.tx = false
	must(t, a.sample(true))
	if x.item("P01").Status != "pass" || x.item("C08").Status != "pass" {
		t.Fatal("missing fresh results")
	}
}
