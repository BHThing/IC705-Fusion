package main

import (
	"archive/zip"
	"bytes"
	"encoding/csv"
	"fmt"
	"testing"
	"time"
)

func TestDayTimeline(t *testing.T) {
	a := demoStation(t)
	r, b := a.radio, a.bench
	must(t, b.start(r, nil, StartRequest{Title: "24-hour clock simulation", Session: r.Session, Version: "1.40", Seconds: 86400}))
	x := b.file
	t0 := time.Date(2026, 1, 1, 0, 0, 0, 0, time.UTC)
	x.Started = t0.Format(time.RFC3339)
	for i := 0; i < 43200; i++ {
		at := t0.Add(time.Duration(i) * 2 * time.Second)
		if i == 12 {
			x.issue("error", "TEST", "模拟", "断线注入", "sample 12", "", nil)
		}
		p := Sample{At: at.Format(time.RFC3339), Online: i != 12, Mode: "USB", Signal: i % 256, Frequency: 14074000, Filter: 2, LongestMS: int64(i % 123)}
		x.Cycles++
		if p.Online {
			x.OKCycles++
		}
		x.addPoint(p)
	}
	if len(x.Minutes) != 1440 || x.LostMinutes != 0 || x.Minutes[0].Online != 29 || x.Minutes[0].Samples != 30 || x.Minutes[0].PeakMS != 29 || x.Minutes[0].MaxS != 29 {
		t.Fatal("minute aggregation")
	}
	if len(x.Points) != 3600 || x.LostSamples != 39600 || x.Points[0].At != "2026-01-01T22:00:00Z" {
		t.Fatal("rolling window")
	}
	for i := 0; i < 200; i++ {
		x.issue("warn", fmt.Sprint(i), "测试", "测试", "模拟", "", nil)
	}
	if len(x.Issues) != 150 || x.UnlistedEvents != 51 {
		t.Fatal("event cap")
	}
	b.finish("模拟时间跨度")
	if b.problem != "" {
		t.Fatal(b.problem)
	}
	x, e := newBench(a.data).read(x.ID)
	must(t, e)
	f := x.Issues[0]
	if len(f.Before) != 4 || len(f.Following) != 4 || f.Following[0].Online || f.Following[0].At != "2026-01-01T00:00:24Z" || f.Before[0].At != "2026-01-01T00:00:16Z" {
		t.Fatal(f)
	}
	data, e := minuteTable(x)
	must(t, e)
	rows, e := csv.NewReader(bytes.NewReader(data)).ReadAll()
	must(t, e)
	if len(rows) != 1441 || rows[1][3] != "1" || rows[1440][0] != "2026-01-01T23:59:00Z" {
		t.Fatal("minutes.csv")
	}
	out, e := reportArchive(x, nil)
	must(t, e)
	archive, e := zip.NewReader(bytes.NewReader(out), int64(len(out)))
	must(t, e)
	if len(archive.File) != 5 {
		t.Fatal("unexpected file count")
	}
	t.Logf("Synthetic 86400 s, %d ticks, %d minutes, %d retained raw rows, %d distinct event slots, %d JSON bytes, %d ZIP bytes", x.Cycles, len(x.Minutes), len(x.Points), len(x.Issues), len(pretty(x)), len(out))
}
