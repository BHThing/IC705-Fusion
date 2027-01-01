package main

// Read-only Fusion panel snapshots. A draft can be invalid while its
// last digit is being entered. It must not be reported as a TX event.
import (
	"fmt"
	"regexp"
	"strconv"
	"strings"
)

type PanelSample struct {
	Frequency, RIT, Direction, Stored, DraftDirection, Draft, Step, Preview int64
	Slot, Nominal, Bandwidth, Shift, PBT1, PBT2, FilterPage, Selected       int64
	Mode, Role, Tuning, Filter                                              string
	Soft, PreviewPBT                                                        bool
}

var knobsRE = regexp.MustCompile(`^Fusion panel: hz=([0-9]{1,9}) mode=(LSB|USB|LSB-D|USB-D|CW|CW-R|RTTY|RTTY-R|AM|AM-D|FM|FM-D|WFM|D-STAR|DMR|C4FM|P26|M17|NXDN48|NXDN96|FreeDV) knob=(kHz|M-CH|CH|RF_PWR|MIC_G|COMP|MONI|SPEED|PITCH|BKIN_D|NB_LEV|NB_DEP|NB_WID|NR_LEV|NOTCH|WIDTH|VOX_G|A-VOX|VOX_D|RIT|dTX|R\+T|REF|dB) rit=(-?[0-9]{1,5}) dup=([0-2]) off=([0-9]{1,9}) dir=([0-2]) val=([0-9]{1,8}) step=([0-9]{1,7}) tx=([0-9]{1,9})$`)
var filterRE = regexp.MustCompile(`^Fusion IF: fil=([0-3]) nominal=([0-9]{1,6}) bw=([0-9]{1,6}) sft=(-?[0-9]{1,4}) a=(-?[0-9]{1,4}) b=(-?[0-9]{1,4}) soft=([01]) page=([0-2]) sel=([12]) peek=([01])$`)

func panelField(raw, prefix string, pat *regexp.Regexp) []string {
	var m []string
	for _, s := range strings.Split(raw, "\n") {
		s = strings.TrimSuffix(s, "\r")
		if !strings.HasPrefix(s, prefix) {
			continue
		}
		if m != nil {
			return nil
		}
		m = pat.FindStringSubmatch(s)
		if m == nil {
			return nil
		}
	}
	return m
}
func parsePanel(raw string) *PanelSample {
	k := panelField(raw, "Fusion panel:", knobsRE)
	f := panelField(raw, "Fusion IF:", filterRE)
	if k == nil || f == nil {
		return nil
	}
	// Regexes above constrain all numeric fields to signed 32-bit.
	n := func(s string) int64 { v, _ := strconv.ParseInt(s, 10, 32); return v }
	x := &PanelSample{Frequency: n(k[1]), Mode: k[2], Role: strings.ReplaceAll(k[3], "_", " "), RIT: n(k[4]), Direction: n(k[5]), Stored: n(k[6]),
		DraftDirection: n(k[7]), Draft: n(k[8]), Step: n(k[9]), Preview: n(k[10]), Slot: n(f[1]), Nominal: n(f[2]),
		Bandwidth: n(f[3]), Shift: n(f[4]), PBT1: n(f[5]), PBT2: n(f[6]), Soft: f[7] == "1", FilterPage: n(f[8]), Selected: n(f[9]), PreviewPBT: f[10] == "1"}
	if x.Frequency == 0 || x.RIT < -9990 || x.RIT > 9990 || x.Nominal > 200000 || x.Bandwidth > x.Nominal ||
		x.PBT1 < -1200 || x.PBT1 > 1200 || x.PBT2 < -1200 || x.PBT2 > 1200 ||
		x.PBT1+x.PBT2 != 2*x.Shift || x.Draft%100 != 0 {
		return nil
	}
	switch x.Step {
	case 0:
		if x.Draft != 0 || x.DraftDirection != 0 || x.Preview != 0 {
			return nil
		}
	case 100, 1000, 10000, 100000, 1000000:
		if x.FilterPage != 0 {
			return nil
		}
		// Incomplete/out-of-range input and a stale keypad have no TX
		// prediction. If present, it may include dTX, never RX-only RIT.
		if x.Preview != 0 {
			predicted := x.Frequency + [...]int64{0, -1, 1}[x.DraftDirection]*x.Draft
			if x.Draft == 0 || x.Draft > 10000000 || (x.Preview != predicted && x.Preview != predicted+x.RIT) {
				return nil
			}
		}
	default:
		return nil
	}
	dir := [3]string{"OFF", "DUP−", "DUP+"}
	hz := func(v int64) string { return fmt.Sprintf("%d.%03d.%03d", v/1000000, v/1000%1000, v%1000) }
	x.Tuning = fmt.Sprintf("%s · %s · MULTI %s", x.Mode, hz(x.Frequency), x.Role)
	if x.RIT != 0 {
		x.Tuning += fmt.Sprintf(" · 微调 %+d Hz", x.RIT)
	}
	if x.Stored > 0 {
		x.Tuning += fmt.Sprintf(" · 当前 %s %.4f MHz", dir[x.Direction], float64(x.Stored)/1e6)
	}
	if x.Step > 0 {
		x.Tuning += fmt.Sprintf(" · 待确认 %s %.4f MHz · 步长 %d Hz", dir[x.DraftDirection], float64(x.Draft)/1e6, x.Step)
		if x.Preview > 0 {
			x.Tuning += " · 预计 TX " + hz(x.Preview)
		}
	}
	label := [4]string{"", "FIL1", "FIL2", "FIL3"}[x.Slot]
	if x.Slot == 0 && (x.Mode == "LSB" || x.Mode == "USB") {
		label = "eSSB"
	}
	if x.FilterPage == 2 {
		label += "（BW 调整）"
	}
	if x.Bandwidth > 0 {
		x.Filter = fmt.Sprintf("%s · 设定 %d Hz · 计算通带 %d Hz · SFT %+d Hz", label, x.Nominal, x.Bandwidth, x.Shift)
		if x.Mode != "FM" && x.Mode != "FM-D" && x.Mode != "D-STAR" {
			x.Filter += fmt.Sprintf(" · PBT1 %+d / PBT2 %+d Hz · 已选 PBT%d", x.PBT1, x.PBT2, x.Selected)
			if x.PreviewPBT {
				x.Filter += " · 主页预览"
			}
		}
		switch x.Mode {
		case "USB", "LSB", "USB-D", "LSB-D", "CW", "CW-R":
			if x.Soft {
				x.Filter += " · SOFT"
			} else {
				x.Filter += " · SHARP"
			}
		}
	} else if x.Nominal > 0 {
		x.Filter = fmt.Sprintf("固定带宽 %d Hz", x.Nominal)
	} else {
		x.Filter = "当前模式使用专用接收滤波器"
	}
	return x
}

func (x *Run) observePanel(p *PanelSample, present bool) {
	if p == nil {
		if present {
			x.test("P07", "warn", "面板快照字段无效或不完整")
			x.issue("warn", "PANEL-READ", "操作面板", "面板状态无法复核", "诊断数据不完整或频差、滤波参数有矛盾", "回到接收主屏后重读，确认电脑和 SD 发行版本匹配。", nil)
		}
		return
	}
	x.test("P07", "pass", p.Tuning+" · "+p.Filter)
}
