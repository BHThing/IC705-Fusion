package main

import (
	"archive/zip"
	"bytes"
	"errors"
	"io"
	"os"
	"slices"
	"strings"
	"testing"
	"time"
)

func demoStation(t *testing.T) *station {
	t.Helper()
	a, e := newStation("127.0.0.1:39121", true)
	must(t, e)
	t.Cleanup(a.dispose)
	return a
}
func findIssue(r *Run, code string) bool {
	return slices.ContainsFunc(r.Issues, func(z Finding) bool { return z.Code == code })
}
func TestP2ReadOnly(t *testing.T) {
	c := &p2Console{mock: true}
	raw := c.mockReply(false)
	p, e := parseInfo(raw, P2Status{})
	must(t, e)
	if p.Total != 1600000 || p.Free != 902160 || p.Minimum != 765432 || p.Frames != 432 || p.WorstMS != 23 || p.FlushMS != 2 || p.NG != 0 || p.Requests != 30 || p.Resets != 1 || p.Dropped != 0 || p.Address != "A4" || p.CardLog != "已启用" {
		t.Fatal(p)
	}
	p, e = parseRX(c.mockReply(true), p)
	must(t, e)
	if p.DSP != "有应答" || p.Words != 102 {
		t.Fatal(p)
	}
	c.failDSP = true
	p, e = parseRX(c.mockReply(true), p)
	must(t, e)
	if p.DSP != "无应答" {
		t.Fatal(p)
	}
	if _, e = parseInfo("ic705> ", p); e == nil {
		t.Fatal("missing info")
	}
	if _, e = parseInfo(strings.Replace(raw, "902160 free", "1902160 free", 1), p); e == nil {
		t.Fatal("impossible heap")
	}
	if _, e = parseRX("rxcheck: 51 polls", p); e == nil {
		t.Fatal("missing samples")
	}
	if _, e = parseRX("rxcheck: 1 polls in ~800 ms, 0 answered, 1 with no reply; 0 status words\nthe DSP is answering", p); e == nil {
		t.Fatal("invalid success")
	}
	if _, e = parseInfo(strings.ReplaceAll(raw, "P2.4", "P1"), p); e == nil {
		t.Fatal("unknown firmware")
	}
	a := demoStation(t)
	allow := OpenP2{Session: a.radio.Session, Confirm: true}
	if a.radio.startConsole(allow, false) == nil {
		t.Fatal("not P2.4 hardware")
	}
	must(t, a.radio.startConsole(allow, true))
	a.radio.endConsole()
	if a.radio.console != nil || a.radio.P2 != nil {
		t.Fatal("console left connected")
	}
}
func TestAnomalyRules(t *testing.T) {
	r := &Run{Cases: templates()}
	p := P2Status{Time: "1", DSPTime: "1", DSP: "无应答", Audio: "ON, streaming", Total: 1000, Free: 15, Frames: 100, CardLog: "写入已停止"}
	r.observeP2(p)
	p.Time = "2"
	p.Dropped = 5
	p.Resets = 2
	p.NG++
	r.observeP2(p)
	p.Time = "3"
	r.observeP2(p)
	p.Time = "4"
	r.observeP2(p)
	p.Time = "5"
	p.Frames = 1
	r.observeP2(p)
	for _, code := range []string{"HEAP", "DSP", "AUDIO", "UI-STALL", "RESET", "CARD", "USB-RESET", "NG"} {
		if !findIssue(r, code) {
			t.Fatal(code)
		}
	}
	if len(r.Issues) != 8 {
		t.Fatal("deduplication", r.Issues)
	}
	r.test("P02", "pass", "later OK")
	if r.item("P02").Status != "fail" {
		t.Fatal("lost failure")
	}
}
func TestAutomaticVerification(t *testing.T) {
	a := demoStation(t)
	b, r := a.bench, a.radio
	if len(r.Meters) != 5 || r.Meters[3].Raw != 195 || r.Meters[4].Raw != 22 || !r.Meters[0].OK {
		t.Fatal(r.Meters)
	}
	must(t, b.start(r, nil, StartRequest{Title: "基线", Session: r.Session, Version: "1.40"}))
	for i := 0; i < 4; i++ {
		must(t, a.sample(i == 0))
	}
	b.finish("基线完成")
	ref := b.file
	if ref.item("C06").Status != "pass" || ref.item("C01").Status != "pass" || b.problem != "" {
		t.Fatal("baseline", b.problem)
	}
	must(t, b.start(r, demoDAT(), StartRequest{Title: "<script>alert(1)</script>", Session: r.Session, Version: "P2.4", Seconds: 30}))
	x := b.file
	must(t, a.sample(true))
	must(t, a.simulation("mismatch"))
	must(t, a.simulation("dsp"))
	if !findIssue(x, "A01") || !findIssue(x, "DSP") || x.P2 == nil {
		t.Fatal("undetected faults", x.Issues)
	}
	must(t, a.simulation("bcd"))
	if r.Connected || !findIssue(x, "LINK") || !findIssue(x, "C02") {
		t.Fatal("bad frame", x.Issues)
	}
	r.nextScan = time.Time{}
	must(t, a.sample(false))
	if !r.Connected || x.Reconnects != 1 {
		t.Fatal("reconnect")
	}
	must(t, a.simulation("drop"))
	r.nextScan = time.Time{}
	must(t, a.sample(false))
	if x.Drops != 2 || x.Reconnects != 2 {
		t.Fatal(x.Drops, x.Reconnects)
	}
	must(t, x.note(NoteRequest{x.ID, "M02", "fail", "触摸测试 · <script>bad</script>"}))
	if x.note(NoteRequest{x.ID, "C01", "pass", "override"}) == nil {
		t.Fatal("edited automatic result")
	}
	x.Started = time.Now().Add(-40 * time.Second).UTC().Format(time.RFC3339)
	b.periodic()
	if b.live || b.problem != "" || x.Ended == "" || len(b.list()) != 2 {
		t.Fatal("save", b.problem)
	}
	diskBench := newBench(a.data)
	stored, e := diskBench.read(x.ID)
	must(t, e)
	if stored.Drops != 2 || stored.Device.RuntimeBanner == "" || stored.PackageFingerprint == "" {
		t.Fatal("report missing data")
	}
	cmp, e := compare(ref, stored)
	must(t, e)
	if !slices.Contains(cmp.Regressed, "工作频率") || !slices.Contains(cmp.Regressed, "连接稳定性") {
		t.Fatal(cmp)
	}
	if _, e = compare(stored, stored); e == nil {
		t.Fatal("same test id")
	}
	out, e := reportArchive(stored, &cmp)
	must(t, e)
	zr, e := zip.NewReader(bytes.NewReader(out), int64(len(out)))
	must(t, e)
	if len(zr.File) != 6 {
		t.Fatal("export entries")
	}
	for _, obj := range zr.File {
		f, e := obj.Open()
		must(t, e)
		content, e := io.ReadAll(f)
		must(t, e)
		f.Close()
		if len(content) == 0 || bytes.Contains(content, []byte("<script>")) {
			t.Fatal("report encoding", obj.Name)
		}
		if obj.Name == "report.html" && (!bytes.Contains(content, []byte("模拟演练")) || !bytes.Contains(content, []byte("基准版本"))) {
			t.Fatal("report incomplete")
		}
	}
	if dest := os.Getenv("DESK_REPORT_TEST"); dest != "" {
		must(t, os.WriteFile(dest, out, 0600))
	}
	if _, e = diskBench.read("../not-a-report"); e == nil {
		t.Fatal("invalid ID")
	}
}
func TestLogImport(t *testing.T) {
	var l LogSummary
	e := l.addFile("LOG.TXT", []byte("unrecognized\n 1.120 E     OS watchdog reset\n 1.122 W   WIFI SSID=radio-secret\n 1.125 I    GPS gps details\n 1.222 W   CARD write delay\n"))
	must(t, e)
	if l.Records != 4 || l.Errors != 1 || l.Warnings != 2 || l.Filtered != 1 || l.Skipped != 1 || l.Fatal != 1 || bytes.Contains(pretty(l), []byte("radio-secret")) || bytes.Contains(pretty(l), []byte("gps details")) {
		t.Fatal(l)
	}
	for _, name := range []string{"../LOG.TXT", "LOG4.TXT", "WIFI.TXT", "LOG1.TXT.bak"} {
		if l.addFile(name, []byte("test")) == nil {
			t.Fatal("accepted log", name)
		}
	}
	if l.addFile("LOG1.TXT", []byte{0}) == nil {
		t.Fatal("binary")
	}
	s, _, v := fixtures(t)
	got, e := s.scanLogs(v.ID)
	must(t, e)
	if got.Fatal != 1 || got.Errors != 2 || got.Warnings != 1 {
		t.Fatal(got)
	}
}
func TestReportRetainsMonitoring(t *testing.T) {
	a := demoStation(t)
	r := a.radio
	b := a.bench
	must(t, b.start(r, nil, StartRequest{Title: "session", Session: r.Session, Version: "1.40"}))
	r.recent = []Check{{OK: true, Title: "工作频率", Millis: 400, Value: "1"}}
	for i := 0; i < 4; i++ {
		b.capture(r, true, nil, true)
	}
	if !findIssue(b.file, "SLOW") || b.file.P95MS != 400 {
		t.Fatal(b.file.Issues)
	}
	b.consoleFault(errors.New("simulated failure"))
	if !findIssue(b.file, "CONSOLE") {
		t.Fatal("missing console error")
	}
	b.finish("test stop")
}
