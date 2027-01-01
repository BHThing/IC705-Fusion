package main

import (
	"fmt"
	"time"
)

var meterNames = map[byte]string{1: "静噪 SQL", 5: "音调静噪", 7: "溢出 OVF", 0x11: "功率表 Po", 0x12: "驻波表 SWR", 0x13: "ALC", 0x14: "压缩 COMP", 0x15: "电压 Vd", 0x16: "电流 Id"}

type Meter struct {
	Code, Title, Value, Problem, Reply string
	Raw                                int
	OK                                 bool
}

func meterValue(sub byte, x int) string {
	switch sub {
	case 1, 5, 7:
		if x == 1 {
			return "ON"
		}
		return "OFF"
	case 0x15:
		// Piecewise linear interpolation between the three CI-V reference points.
		v := float64(x) / 15
		if x > 75 {
			v = 5 + float64(x-75)*11/166
		}
		if x <= 241 {
			return fmt.Sprintf("≈ %.1f V", v)
		}
	case 0x16:
		v := float64(x) * 2 / 121
		if x > 121 {
			v = 2 + float64(x-121)/60
		}
		if x <= 241 {
			return fmt.Sprintf("≈ %.2f A", v)
		}
	}
	return fmt.Sprintf("%d / 255", x)
}
func (l *link) readMeter(sub byte) Meter {
	m := Meter{Code: fmt.Sprintf("15 %02X", sub), Title: meterNames[sub]}
	cmd := []byte{0x15, sub}
	b, e := l.transact(cmd)
	if len(b) > 0 {
		m.Reply = hexLine(frame(controller, l.addr, b))
	}
	if e != nil {
		m.Problem = e.Error()
		return m
	}
	n, e := readBCD(b[2:])
	if e != nil || (sub < 0x10 && (len(b) != 3 || n > 1)) || (sub >= 0x10 && (len(b) != 4 || n > 255)) {
		m.Problem = "仪表数据格式有误"
		return m
	}
	m.Raw = int(n)
	m.OK = true
	m.Value = meterValue(sub, int(n))
	return m
}
func (r *Radio) readMeters() {
	list := []byte{1}
	if r.Profile == "stock" {
		list = append(list, 5, 7, 0x15, 0x16)
		if r.Reading.TX {
			list = append(list, 0x11, 0x12, 0x13, 0x14)
		}
	}
	r.Meters = nil
	for _, sub := range list {
		m := r.line.readMeter(sub)
		r.Meters = append(r.Meters, m)
		if !m.OK && m.Reply == "" {
			break
		}
	}
	r.MeterTime = nowUTC()
	r.nextMeters = time.Now().Add(8 * time.Second)
}
