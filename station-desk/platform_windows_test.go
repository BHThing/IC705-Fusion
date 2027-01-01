//go:build windows

package main

import (
	"os"
	"testing"
	"time"
	"unsafe"
)

func TestWindowsBindings(t *testing.T) {
	if unsafe.Sizeof(dcb{}) != 28 || unsafe.Sizeof(deviceInfo{}) != 32 || unsafe.Sizeof(timeouts{}) != 20 {
		t.Fatal("Win64 layout")
	}
	configureOS()
	ports, e := serialPorts()
	must(t, e)
	vols, e := removable()
	must(t, e)
	t.Logf("SetupAPI returned %d serial ports. %d removable volumes. No device opened.", len(ports), len(vols))
	n, e := freeSpace(os.TempDir())
	must(t, e)
	if n == 0 {
		t.Fatal("no disk space")
	}
}

// Opt-in only for an isolated Wine prefix with a generated PTY.
// Never point this test at a user's physical serial device.
func TestWinePTY(t *testing.T) {
	if os.Getenv("STATION_DESK_WINE_PTY") != "isolated-pty73" {
		t.Skip("requires a temporary Wine prefix and synthetic PTY")
	}
	w, e := openPort(Port{Name: "COM73"}, 19200)
	must(t, e)
	defer w.Close()
	l := link{w, 0xa4, 650 * time.Millisecond}
	r, _, e := l.inspect(true, Reading{})
	must(t, e)
	if r.Frequency != 14074000 || r.Mode != "USB" || r.TX || r.Signal != 120 {
		t.Fatal(r)
	}
	stock := &Radio{line: &l, RadioView: RadioView{Profile: "stock", Reading: r}}
	stock.readSettings()
	if stock.Setup == nil || stock.Setup.Count != 22 || stock.Setup.Safe != 3 || stock.Setup.Values[6].Value != "50.2% · 128" || stock.Setup.Values[12].Value != "USB" {
		t.Fatal(stock.Setup)
	}
	t.Log("COM73: 22 fixed read-only 1A 05 setting queries, valid BCD and USB guards")
	_, e = l.control(ControlRequest{Previous: r, Action: "frequency", Frequency: 145_500_000, Confirm: true})
	must(t, e)
	r, _, e = l.inspect(true, r)
	must(t, e)
	if r.Frequency != 145_500_000 {
		t.Fatal(r)
	}
	_, e = l.control(ControlRequest{Previous: r, Action: "mode", Mode: "FM", Filter: 1, Confirm: true})
	must(t, e)
	r, _, e = l.inspect(true, r)
	must(t, e)
	if r.Mode != "FM" || r.Filter != 1 {
		t.Fatal(r)
	}
	if _, e = l.transact([]byte{0x19, 0}); e == nil {
		t.Fatal("expected timeout")
	}
	// A second PTY acts as MI_00 with a synthetic P2.3 greeting.
	radio := newRadio(true)
	must(t, radio.connect(Connection{Safe: true, Address: "A4", Baud: 19200}))
	defer radio.stop()
	radio.Device = Port{Name: "COM73", P2: true, Key: "ci"}
	radio.scan = func() ([]Port, error) {
		return []Port{radio.Device, {Name: "COM74", Console: true, Blocked: true, Key: "info"}}, nil
	}
	must(t, radio.startConsole(OpenP2{Key: "info", Session: radio.Session, Confirm: true}, false))
	if radio.P2.Live == nil || radio.P2.Live.PackMV != 7552 || radio.P2.Live.Position != "FIXED" {
		t.Fatal("missing live sample", radio.P2)
	}
	if f := radio.P2.Panel; f == nil || f.Draft != 5000100 || f.Preview != 434539900 || f.Step != 100 || f.Bandwidth != 15000 {
		t.Fatal("missing or inconsistent real-console fields", radio.P2.Panel)
	}
	if radio.P2.DSP != "有应答" || radio.P2.Frames != 1234 || radio.P2.Free != 822500 || radio.P2.LogWarnings != 0 {
		t.Fatal(radio.P2)
	}
	must(t, radio.probe(true, true))
	if radio.P2.LogWarnings != 1 || radio.P2.LogErrors != 1 || radio.P2.Frames != 2234 || radio.P2.DSP != "无应答" {
		t.Fatal(radio.P2)
	}
	must(t, radio.readLabel(radio.Session))
	if radio.P2.Label != "P2.3" || radio.P2.LabelSHA != base.Files[langFile] {
		t.Fatal(radio.P2)
	}
	err := radio.readyForProduct(radio.Session)
	must(t, err)
	img, e := radio.obtain(displayPixels)
	must(t, e)
	m, e := framebuffer(img)
	must(t, e)
	if m.RGBAAt(0, 0).R != 255 || m.RGBAAt(0, 0).G != 0 || m.RGBAAt(479, 271).R != 0 {
		t.Fatal("RGB565 pixels")
	}
	t.Log("Independent P2.3 console passed: greeting, info/rxcheck cycles, live warnings, DSP failure, real P2.3 LANG.TXT integrity and split 261120-byte shot")
}
func TestWindowsSingleWriter(t *testing.T) {
	k := "sim-" + nonce()
	release, e := claimCard(k)
	must(t, e)
	other, e := claimCard(k)
	if e == nil {
		other()
		t.Fatal("permit duplicate writer")
	}
	release()
	final, e := claimCard(k)
	must(t, e)
	final()
	t.Log(platformBuild())
}
