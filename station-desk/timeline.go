package main

import (
	"bytes"
	"encoding/csv"
	"fmt"
	"time"
)

// The raw trace is a rolling window. Keep small per-minute totals in addition
// to the trace so the first hours of an overnight run stay visible.
type Minute struct {
	UTC                             string
	Samples, Online, TX, MinS, MaxS int
	PeakMS                          int64
}

func (x *Run) addPoint(p Sample) {
	x.Points = append(x.Points, p)
	if len(x.Points) > 3600 {
		x.LostSamples++
		x.Points = x.Points[1:]
	}
	for i := range x.Issues {
		f := &x.Issues[i]
		if len(f.Following) < 4 {
			f.Following = append(f.Following, p)
		}
	}
	t, e := time.Parse(time.RFC3339, p.At)
	if e != nil {
		return
	}
	key := t.UTC().Truncate(time.Minute).Format(time.RFC3339)
	if n := len(x.Minutes); n == 0 || x.Minutes[n-1].UTC != key {
		x.Minutes = append(x.Minutes, Minute{UTC: key, MinS: -1, MaxS: -1})
		if len(x.Minutes) > 1441 {
			x.Minutes = x.Minutes[1:]
			x.LostMinutes++
		}
	}
	m := &x.Minutes[len(x.Minutes)-1]
	m.Samples++
	if !p.Online {
		return
	}
	m.Online++
	if p.TX {
		m.TX++
	}
	if m.MinS < 0 || m.MinS > p.Signal {
		m.MinS = p.Signal
	}
	if m.MaxS < p.Signal {
		m.MaxS = p.Signal
	}
	m.PeakMS = max(m.PeakMS, p.LongestMS)
}
func minuteTable(x *Run) ([]byte, error) {
	var out bytes.Buffer
	csvw := csv.NewWriter(&out)
	csvw.UseCRLF = true
	_ = csvw.Write([]string{"UTC_minute", "Samples", "Online", "Offline", "TX_samples", "Min_S_raw", "Max_S_raw", "Peak_ms"})
	for _, m := range x.Minutes {
		if !timeRE.MatchString(m.UTC) {
			continue
		}
		minS, maxS, peak := "", "", ""
		if m.Online > 0 {
			minS = fmt.Sprint(m.MinS)
			maxS = fmt.Sprint(m.MaxS)
			peak = fmt.Sprint(m.PeakMS)
		}
		_ = csvw.Write([]string{m.UTC, fmt.Sprint(m.Samples), fmt.Sprint(m.Online), fmt.Sprint(m.Samples - m.Online), fmt.Sprint(m.TX), minS, maxS, peak})
	}
	csvw.Flush()
	return out.Bytes(), csvw.Error()
}
