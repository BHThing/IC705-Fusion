package main

import (
	"fmt"
	"regexp"
	"strings"
)

// LiveSample is a display-only record from the on-state info command.
// USB is gone during the monitored shutdown. It must never pass M13 or M17.
// The protocol carries NO callsign, Maidenhead grid or coordinates.
type LiveSample struct {
	DC, USB, Wake, KeepDC            string
	Ready, Enabled, Charging         bool
	Source, Language, Page, Position string
	InputMV, PackMV, ChargeMA        int64
	Summary                          string
}

var liveLine = regexp.MustCompile(`^Fusion live: ready=([01]) src=(BAT|DC|USB|NA) input=([0-9]{1,5}) pack=([0-9]{1,5}) ichg=([0-9]{1,4}) on=([01]) charging=([01]) lang=(EN|ZH|NA) page=(WEATHER|SAT|MAP|CHARGE|OTHER) site=(GPS|FIXED|NONE|NA) dcin=(-1|0|1) usb=(-1|0|1) wake=([0-9a-fA-F]{4}) keep=([01])$`)

func parseLive(text string) *LiveSample {
	var m []string
	for _, line := range strings.Split(text, "\n") {
		line = strings.TrimSuffix(line, "\r")
		if !strings.HasPrefix(line, "Fusion live:") {
			continue
		}
		if m != nil {
			return nil
		}
		m = liveLine.FindStringSubmatch(line)
		if m == nil {
			return nil
		}
	}
	if m == nil {
		return nil
	}
	x := &LiveSample{Ready: m[1] == "1", Source: m[2], InputMV: count64(m[3]), PackMV: count64(m[4]), ChargeMA: count64(m[5]), Enabled: m[6] == "1", Charging: m[7] == "1", Language: m[8], Page: m[9], Position: m[10], DC: m[11], USB: m[12], Wake: m[13], KeepDC: m[14]}
	if x.Ready {
		if x.DC == "-1" || x.USB == "-1" || x.Source == "NA" || x.Language == "NA" || x.Position == "NA" ||
			x.PackMV < 2880 || x.PackMV > 19200 || (x.PackMV-2880)%64 != 0 ||
			x.ChargeMA < 0 || x.ChargeMA > 8128 || x.ChargeMA%64 != 0 ||
			(x.Charging && (!x.Enabled || x.Source == "BAT")) {
			return nil
		}
		if x.Source == "BAT" {
			if x.InputMV != 0 {
				return nil
			}
		} else if x.InputMV < 3264 || x.InputMV > 19520 || (x.InputMV-3200)%64 != 0 ||
			(x.Source == "DC") != (x.InputMV > 7000) {
			return nil
		}
	} else if x.Source != "NA" || x.Charging || x.PackMV != 0 || x.InputMV != 0 || x.ChargeMA != 0 {
		return nil
	}
	loc := map[string]string{"NONE": "无定位", "GPS": "实时 GPS", "FIXED": "固定位置", "NA": "位置未知"}[x.Position]
	lang := map[string]string{"ZH": "中文", "EN": "英文", "NA": "语言未知"}[x.Language]
	page := map[string]string{"WEATHER": "天气/传播", "SAT": "卫星", "MAP": "地图", "CHARGE": "关机充电页", "OTHER": "其他页面"}[x.Page]
	power := "等待读数"
	if x.Ready {
		source := "仅电池"
		if x.Source != "BAT" {
			source = fmt.Sprintf("%s %.2f V", x.Source, float64(x.InputMV)/1000)
		}
		status := "空闲"
		switch {
		case !x.Enabled:
			status = "开机充电关闭"
		case x.Charging && x.ChargeMA == 0:
			status = "芯片报告充电，未测到电流"
		case x.Charging:
			status = "芯片报告充电"
		}
		pack := fmt.Sprintf("电池 %.2f V", float64(x.PackMV)/1000)
		if x.Source != "BAT" && x.PackMV < 5500 {
			pack = "未检测到电池"
		}
		power = fmt.Sprintf("%s · %s · %s · %d mA", source, pack, status, x.ChargeMA)
	}
	state := map[string]string{"0": "未连接", "1": "已接入", "-1": "未知"}
	wake := "唤醒配置异常"
	if x.Wake == "0408" && x.KeepDC == "1" {
		wake = "已配置关机后插入和持续供电两种交接"
	}
	x.Summary = fmt.Sprintf("%s · %s · %s · %s · DC 检测%s · USB %s · %s", power, lang, page, loc, state[x.DC], state[x.USB], wake)
	return x
}

func (x *Run) observeLive(v, previous *LiveSample) {
	if v == nil {
		x.test("P06", "warn", "开机诊断记录缺失或格式无效")
		return
	}
	if v.Wake != "0408" || v.KeepDC != "1" {
		x.test("P06", "warn", "DC 唤醒配置不匹配")
		x.issue("warn", "POWER-WAKE", "开机监测", "DC 唤醒配置不匹配", v.Summary, "检查 SD 程序是否混装。请用原厂模式充电。", nil)
		return
	}
	if !v.Ready {
		// Allow two normal charger polls after startup. Do not retain
		// readings from a previous successful query.
		if previous != nil && !previous.Ready {
			x.test("P06", "warn", "连续未取得有效的电源读数")
			x.issue("warn", "POWER-READ", "开机监测", "电源读数无效", v.Summary, "检查电池和电源连接。请勿进行关机充电测试。", nil)
		}
		return
	}
	mismatch := func(p *LiveSample) bool { return p != nil && p.Ready && (p.DC == "1") != (p.Source == "DC") }
	if mismatch(v) {
		x.test("P06", "warn", "DC 检测与供电电压不符，请等待稳定读数")
		if mismatch(previous) {
			x.issue("warn", "POWER-DCIN", "开机监测", "连续两次 DC 检测与供电电压不符", v.Summary, "检查 DC 插头、供电和电台上的 DC 检测，先使用原厂模式。", nil)
		}
		return
	}
	if v.Charging && v.ChargeMA == 0 && previous != nil && previous.Ready && previous.Charging && previous.ChargeMA == 0 {
		x.test("P06", "warn", v.Summary)
		x.issue("warn", "POWER-ADC", "开机监测", "连续两次有充电标志，电流读数为零", v.Summary, "小电流可能低于 ADC 分辨率。核对电池状态和实际电流，不能仅凭指示灯判定充电。", nil)
		return
	}
	x.test("P06", "pass", "仅验证开机读数 · "+v.Summary)
}
