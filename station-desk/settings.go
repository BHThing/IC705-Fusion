package main

// IC-705 CI-V Reference Guide, command 1A 05, pp. 5, 7 and 8.
// Exactly four request bytes are permitted, so none can change a setting.
import (
	"fmt"
	"slices"
	"strings"
	"time"
)

type setField struct {
	page, index byte
	name        string
	options     []string // nil = 2-byte 0000..0255 BCD
	demo        int
}
type Setting struct {
	Code, Title, Value, Problem, Reply string
	Raw                                int
	OK, Guard                          bool
}
type Settings struct {
	At          string
	Hz          int64
	Values      []Setting
	Count, Safe int
}
type SettingDiff struct{ Code, Title, Before, After string }

var (
	keyOptions    = []string{"OFF", "USB (A) DTR", "USB (A) RTS", "USB (B) DTR", "USB (B) RTS"}
	switchOptions = []string{"OFF", "ON"}
	modOptions    = []string{"MIC", "USB", "MIC + USB", "WLAN"}
	wattOptions   = []string{"0.5 W", "1 W", "2.5 W", "5 W", "10 W"}
	setQueries    = []setField{
		{1, 0x25, "USB SEND", keyOptions, 0}, {1, 0x26, "USB Keying (CW)", keyOptions, 0}, {1, 0x27, "USB Keying (RTTY)", keyOptions, 0},
		{1, 0x31, "CI-V Transceive", switchOptions, 1}, {1, 0x32, "CI-V USB Echo Back", switchOptions, 1},
		{1, 0x09, "USB 输出源", []string{"AF", "IF"}, 0}, {1, 0x10, "USB AF 输出电平", nil, 128},
		{1, 0x11, "USB AF 静噪", switchOptions, 0}, {1, 0x12, "USB 提示音与语音输出", switchOptions, 0},
		{1, 0x13, "USB IF 输出电平", nil, 128}, {1, 0x16, "USB 调制电平", nil, 128},
		{1, 0x18, "DATA OFF 调制源", modOptions, 2}, {1, 0x19, "DATA 调制源", modOptions, 1},
		{1, 0x33, "USB (B) 功能", []string{"OFF", "RTTY Decode", "DV Data", "Weather"}, 0},
		{1, 0x34, "GPS 输出开关", switchOptions, 0},
		{0, 0x87, "电源键截图", switchOptions, 0}, {0, 0x88, "截图格式", []string{"PNG", "BMP"}, 0},
		{0, 0x36, "电池供电功率上限", wattOptions[:4], 3}, {0, 0x37, "直流供电功率上限", wattOptions, 4},
		{0, 0x92, "DV 数据发送", []string{"PTT", "Auto"}, 0},
		{0, 0x93, "DV Fast Data", switchOptions, 0}, {0, 0x94, "DV GPS 数据速率", []string{"Slow", "Fast"}, 0},
	}
)

func (f setField) query() []byte { return []byte{0x1a, 0x05, f.page, f.index} }
func settingDef(req []byte) (setField, bool) {
	if len(req) == 4 && req[0] == 0x1a && req[1] == 5 {
		for _, f := range setQueries {
			if req[2] == f.page && req[3] == f.index {
				return f, true
			}
		}
	}
	return setField{}, false
}
func (f setField) reading(m *Setting, p []byte) {
	v, err := readBCD(p)
	if err == nil && f.options == nil && len(p) == 2 && v <= 255 {
		m.OK = true
		m.Value = fmt.Sprintf("%.1f%% · %d", float64(v)*100/255, v)
	} else if err == nil && f.options != nil && len(p) == 1 && v < int64(len(f.options)) {
		m.OK = true
		m.Value = f.options[v]
	}
	if m.OK {
		m.Raw = int(v)
	} else {
		m.Problem = "设置值格式或范围有误"
	}
}
func (l *link) setting(f setField) Setting {
	req := f.query()
	v := Setting{Code: hexLine(req), Title: f.name, Guard: f.page == 1 && f.index >= 0x25 && f.index <= 0x27}
	reply, err := l.transact(req)
	if len(reply) > 0 {
		v.Reply = hexLine(frame(controller, l.addr, reply))
	}
	if err != nil {
		v.Problem = err.Error()
		return v
	}
	f.reading(&v, reply[len(req):])
	return v
}
func (r *Radio) readSettings() {
	if r.line == nil || r.Reading.TX || r.Profile != "stock" {
		return
	}
	s := &Settings{At: nowUTC(), Hz: r.Reading.Frequency}
	denied := []string{}
	for _, q := range setQueries {
		v := r.line.setting(q)
		s.Values = append(s.Values, v)
		if !v.OK {
			if v.Reply == "" {
				break
			}
			continue
		}
		s.Count++
		if v.Guard {
			if v.Raw == 0 {
				s.Safe++
			} else {
				denied = append(denied, v.Title+" = "+v.Value)
			}
		}
	}
	if len(denied) > 0 {
		r.ControlGuard = strings.Join(denied, "，") + "。请先在电台将 USB SEND 与两项 USB Keying 设为 OFF，再重新自检。已停止自动重连"
		r.Auto = false
		r.watch = nil
	} else if s.Safe == 3 {
		r.ControlGuard = ""
	}
	r.Setup = s
	r.nextSetup = time.Now().Add(60 * time.Second)
}
func setDifference(a, b *Settings) []SettingDiff {
	var out []SettingDiff
	if a == nil || b == nil {
		return out
	}
	for _, before := range a.Values {
		for _, after := range b.Values {
			if before.Code == after.Code && before.OK && after.OK && before.Raw != after.Raw {
				out = append(out, SettingDiff{before.Code, before.Title, before.Value, after.Value})
			}
		}
	}
	return out
}
func (x *Run) observeSetup(s *Settings) {
	if s == nil || x.Setup == s {
		return
	}
	if x.FirstSetup == nil {
		x.FirstSetup = s
	}
	prev := x.Setup
	x.Setup = s
	state := "pass"
	summary := fmt.Sprintf("%d / %d 项已读取", s.Count, len(setQueries))
	if s.Count < len(setQueries) {
		state = "warn"
		x.issue("warn", "SET-READ", "原厂设置", "部分设置未读取", summary, "核对当前模式、地区可用的设置和电台版本。仅比较两轮均成功读出的值", nil)
	}
	if prev != nil {
		changes := setDifference(prev, s)
		if len(changes) > 0 {
			state = "warn"
			summary += fmt.Sprintf(" · %d 项设置变化", len(changes))
		}
		for _, d := range changes {
			detail := d.Title + "　" + d.Before + " → " + d.After
			if len(x.Changes) < 120 {
				x.Changes = append(x.Changes, s.At+" · "+detail)
			}
			x.issue("warn", "CHANGE-"+strings.ReplaceAll(d.Code, " ", ""), "设置变化", d.Title+"已改变", detail, "核对是否由人工操作、预设或重启引起。设置变化本身不能判定为软件错误", nil)

		}
	}
	x.test("C08", state, summary)
	switch {
	case s.Safe == 3:
		x.test("C09", "pass", "USB SEND、USB Keying (CW / RTTY) 均为 OFF")
	case slices.ContainsFunc(s.Values, func(v Setting) bool { return v.Guard && v.OK && v.Raw != 0 }):
		msg := ""
		for _, v := range s.Values {
			if v.Guard && v.OK && v.Raw != 0 {
				msg += v.Title + " = " + v.Value + "　"
			}
		}
		x.test("C09", "fail", msg)
		x.issue("error", "KEYING", "原厂设置", "USB 键控未全部关闭", msg, "在电台上关闭 USB SEND、USB Keying (CW) 和 USB Keying (RTTY)，重新自检", nil)
	default:
		x.test("C09", "warn", "部分设置未返回，请手动核对三项均为 OFF")
	}
}
