package main

// Only qualified local diagnostic records are shown. Never capture the
// server name, IP, SSID, raw GPS position, or received station identity.
import (
	"fmt"
	"regexp"
	"strconv"
	"time"
)

type ClockSample struct {
	Source, State, Page, LastUTC, Summary, Sync string
	GPS, Automatic, Online                      bool
	Last, RTT, Code                             int64
}
type HomeSample struct {
	Tuning, Receive          string
	Memory, Call, AGC, Notch int64
}

var clockLineRE = regexp.MustCompile(`^Fusion time: src=([0-7]) gps=([01]) auto=([01]) net=([01]) state=([0-9]|10) last=([0-9]{1,10}) rtt=([0-9]{1,4}) page=([0-3])$`)
var homeRE = regexp.MustCompile(`^Fusion home: vfo=([01]) lock=([01]) scale=([0-5]) mem=([0-9]{1,3}) call=([0-4]) fine=([01]) qtr=([01]) scope=([0-3]) speed=([0-2]) mark=([0-2]) ref2=(-?[0-9]{1,2})$`)
var rxRE = regexp.MustCompile(`^Fusion RX: agc=([0-9]{1,3}) notch=([0-2]) pos=([0-9]{1,4}) width=([0-2]) nbLevel=([0-9]{1,3}) depth=([0-9]{1,2}) blank=([0-9]{1,3}) nr=([01]) level=([0-9]{1,2})$`)

// Read the P2.5 precision health line separately from the wall clock.
// No raw clock, site, grid, call or station data in the exported summary.
var syncRE = regexp.MustCompile(`^Fusion sync: clock=([0-5]) age=([0-9]{1,5}) site=([0-4]) origin=([0-2]) ft=([0-3]) qso=([01]) track=([0-2])$`)

func syncHealth(raw string, time *ClockSample) string {
	x := panelField(raw, "Fusion sync:", syncRE)
	if x == nil {
		return ""
	}
	k, age, site, origin := count64(x[1]), count64(x[2]), count64(x[3]), count64(x[4])
	if age > 21600 || (k == 1 && age > 3) || (k == 2 && (age >= 1800 || time.Last == 0 || time.RTT > 400)) ||
		(k == 3 && (age >= 1800 || time.Last == 0 || time.RTT <= 400)) || (k == 4 && age < 1800) ||
		((site == 0 || site == 4) != (origin == 0)) || (site == 1 && origin != 1) {
		return ""
	}
	clk := [...]string{"等待校时", "GPS", "NTP", "网络延迟高", "需重新校时", "手动时间仅预览"}[k]
	if k == 2 {
		clk += fmt.Sprintf(" 余 %d 分钟", (1800-age+59)/60)
	}
	pos := [...]string{"无位置", "实时 GPS", "固定", "自动回退", "台站网格"}[site]
	if site == 2 || site == 3 {
		if origin == 2 {
			pos += " · 手动坐标"
		} else {
			pos += " · 已存定位"
		}
	}
	info := "时隙与跟踪时钟 " + clk + " · " + pos
	if x[5] != "0" {
		info += " · " + [...]string{"", "FT8", "FT4", "JT65"}[count64(x[5])]
	}
	if x[6] == "1" {
		info += " · 通联中"
	}
	if x[7] == "1" {
		info += " · 等待过境"
	}
	if x[7] == "2" {
		info += " · 下行跟踪中"
	}
	return info
}

func parseClock(raw string) *ClockSample {
	f := panelField(raw, "Fusion time:", clockLineRE)
	if f == nil {
		return nil
	}
	v := &ClockSample{GPS: f[2] == "1", Automatic: f[3] == "1", Online: f[4] == "1", Code: count64(f[5]), Last: count64(f[6]), RTT: count64(f[7])}
	src := count64(f[1])
	if (v.Last != 0 && (v.Last < 1577836800 || v.Last >= 4102444800)) || v.RTT > 3000 ||
		(v.Last == 0 && (v.RTT != 0 || v.Code == 3 || src == 5 || src == 6)) ||
		(!v.Online && (v.Code == 2 || v.Code == 3)) {
		return nil
	}
	v.Source = [...]string{"未校时", "RTC 时区未知", "RTC", "GPS 保持", "GPS", "NTP", "NTP 保持", "手动"}[src]
	v.State = [...]string{"自动校时关闭", "等待联网", "正在查询", "收到有效回复", "地址解析失败", "网络不可用", "查询超时", "时间回复无效", "请求受限", "服务器拒绝", "等待查询"}[v.Code]
	v.Page = [...]string{"", "时间设置", "手动校时", "服务器设置"}[count64(f[8])]
	on := func(b bool) string {
		if b {
			return "开"
		}
		return "关"
	}
	network := "离线"
	if v.Online {
		network = "已联网"
	}
	v.Summary = fmt.Sprintf("来源 %s · GPS 校时%s · NTP 自动%s · %s · %s", v.Source, on(v.GPS), on(v.Automatic), network, v.State)
	if v.Last != 0 {
		v.LastUTC = time.Unix(v.Last, 0).UTC().Format("2006-01-02 15:04:05")
		v.Summary += fmt.Sprintf(" · 上次 %s UTC · 往返 %d ms", v.LastUTC, v.RTT)
	}
	if v.Page != "" {
		v.Summary += " · " + v.Page
	}
	v.Sync = syncHealth(raw, v)
	if v.Sync != "" {
		v.Summary += " · " + v.Sync
	}
	return v
}
func parseHome(raw string) *HomeSample {
	h, r := panelField(raw, "Fusion home:", homeRE), panelField(raw, "Fusion RX:", rxRE)
	if h == nil || r == nil {
		return nil
	}
	ref, _ := strconv.Atoi(h[11])
	mem, call, agc, pos := count64(h[4]), count64(h[5]), count64(r[1]), count64(r[3])
	level, depth, width := count64(r[5]), count64(r[6]), count64(r[7])
	if mem > 100 || ref < -40 || ref > 40 ||
		agc > 14 && agc != 255 || pos < 100 || pos > 5000 || pos%10 != 0 ||
		level > 100 || depth < 1 || depth > 10 || width < 1 || width > 100 || count64(r[9]) > 15 {
		return nil
	}
	v := &HomeSample{Memory: mem, Call: call, AGC: agc, Notch: count64(r[2])}
	station := "VFO " + [...]string{"A", "B"}[count64(h[1])]
	if mem > 0 {
		station = fmt.Sprintf("记忆 %02d", mem)
	}
	if call > 0 {
		station = [...]string{"", "144 C1", "144 C2", "430 C1", "430 C2"}[call]
	}
	if h[2] == "1" {
		station += " · 主拨盘锁定"
	}
	if h[6] == "1" {
		station += " · 1 Hz"
	}
	if h[7] == "1" {
		station += " · 1/4"
	}
	scale := [...]string{"Po", "SWR", "ALC", "COMP", "Vd", "Id"}[count64(h[3])]
	scope := [...]string{"关闭", "迷你", "标准", "展开"}[count64(h[8])]
	v.Tuning = fmt.Sprintf("%s · 仪表 %s · 频谱%s", station, scale, scope)
	if h[8] != "0" {
		v.Tuning += fmt.Sprintf(" · %s · 标记 %s · REF %+.1f dB",
			[...]string{"快", "中", "慢"}[count64(h[9])], [...]string{"RX", "TX", "关"}[count64(h[10])], float64(ref)/2)
	}
	notch := [...]string{"关", "自动", "手动"}[v.Notch]
	if v.Notch == 2 {
		notch += fmt.Sprintf(" %d Hz %s", pos, [...]string{"宽", "中", "窄"}[count64(r[4])])
	}
	nr := "关"
	if r[8] == "1" {
		nr = r[9]
	}
	v.Receive = fmt.Sprintf("NOTCH %s · NB 设定 %d / %d / %d · NR %s", notch, level, depth, width, nr)
	return v
}
func (x *Run) observeTimeHome(p P2Status, prev *P2Status) {
	if v := p.Clock; v == nil {
		if p.ClockSeen || prev != nil && prev.Clock == nil {
			x.test("P08", "warn", "时间状态缺失或格式无效")
		}
	} else {
		x.test("P08", "pass", v.Summary)
		if v.Code >= 4 && v.Code <= 9 {
			x.test("P09", "warn", v.Summary)
			if prev == nil || prev.Clock == nil || prev.Clock.Code != v.Code {
				hint := "检查无线网络、时间服务器和 UDP 123。保留 GPS 或手动时间。"
				if v.Code == 8 {
					hint = "等待自动重试，请勿连续发起请求。"
				}
				if v.Code == 9 {
					hint = "服务器已拒绝请求，请更换为可用的授权时间服务器。"
				}
				x.issue("warn", "TIME-NTP-"+fmt.Sprint(v.Code), "网络校时", v.State, v.Summary, hint, nil)
			}
		} else if v.Code == 3 && v.Online && v.Last != 0 && v.Automatic && prev != nil && prev.Clock != nil &&
			prev.Clock.Automatic && v.Last != prev.Clock.Last {
			x.test("P09", "pass", "本轮观察到自动模式下更新了 NTP 样本。手动触发和真实走时精度需另行核对。"+v.Summary)
		}
	}
	if h := p.Home; h != nil {
		x.test("P10", "pass", h.Tuning+" · "+h.Receive)
	} else if p.HomeSeen || p.Panel != nil {
		x.test("P10", "warn", "接收面板和主页快照不完整或字段异常")
	}
}
