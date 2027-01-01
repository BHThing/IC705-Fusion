package main

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"regexp"
	"strconv"
	"strings"
	"time"
)

// Optional read-only P2.4 console telemetry. The two periodic queries are
// fixed literals. Never use the Icom A/B ports as a text console.
type P2Status struct {
	Clock                                                                                    *ClockSample
	Home                                                                                     *HomeSample
	ClockSeen, HomeSeen                                                                      bool
	Panel                                                                                    *PanelSample
	PanelSeen                                                                                bool
	Live                                                                                     *LiveSample
	Label, LabelSHA, LabelAt, LabelNote                                                      string
	Sequence                                                                                 int
	LogWarnings, LogErrors                                                                   int
	Incoming                                                                                 []LogFinding
	Banner, Time, Port, CardLog, Audio, DSP, DSPTime, Address                                string
	Total, Free, Minimum, Frames, WorstMS, FlushMS, NG, Requests, Resets, Dropped, Underruns int64
	Polls, Answered, Words                                                                   int64
}
type p2Console struct {
	wire              io.ReadWriteCloser
	name              string
	nextInfo, nextDSP time.Time
	mock              bool
	n                 int
	failDSP           bool
	injectWarning     bool
}
type OpenP2 struct {
	Key, Session string
	ReadLabel    bool
	Confirm      bool
}

var (
	bannerRE = regexp.MustCompile(`(?m)^Fusion P2\.4 / ShackBox \(FreeRTOS [A-Za-z0-9._+-]{1,28}, LVGL [0-9.]+\)[ \t]*$`)
	usbRE    = regexp.MustCompile(`USB address [0-9]+, ([0-9]+) requests, ([0-9]+) bus resets`)
	heapRE   = regexp.MustCompile(`Heap: ([0-9]+) bytes \([0-9]+ of them after BOOT.BIN\), ([0-9]+) free, at least ([0-9]+) free since the start`)
	uiRE     = regexp.MustCompile(`LVGL: the whole screen in [0-9]+ us; ([0-9]+) rounds, the slowest ([0-9]+) ms, ([0-9]+) ms copying to the LCD`)
	civRE    = regexp.MustCompile(`CI-V USB: ON, address ([0-9A-Fa-f]{2}); ([0-9]+) frames, ([0-9]+) NG`)
	audioRE  = regexp.MustCompile(`USB Audio: (OFF \(no room\)|ON, streaming|ON|OFF); [0-9]+ packets, [0-9]+ samples to the PC, [0-9]+ stream starts; dropped ([0-9]+) \(full\) ([0-9]+) \(stall\), ([0-9]+) underruns`)
	dspRE    = regexp.MustCompile(`rxcheck: ([0-9]+) polls in ~[0-9]+ ms, ([0-9]+) answered, [0-9]+ with no reply; ([0-9]+) status words`)
)

func count64(s string) int64 {
	v, e := strconv.ParseUint(s, 10, 32)
	if e != nil {
		return -1
	}
	return int64(v)
}
func parseInfo(raw string, prev P2Status) (P2Status, error) {
	raw = strings.ReplaceAll(raw, "\r", "\n")
	banner := bannerRE.FindString(raw)
	heap := heapRE.FindStringSubmatch(raw)
	ui := uiRE.FindStringSubmatch(raw)
	usb := usbRE.FindStringSubmatch(raw)
	civ := civRE.FindStringSubmatch(raw)
	audio := audioRE.FindStringSubmatch(raw)
	if banner == "" || heap == nil || ui == nil || usb == nil || civ == nil {
		return prev, errors.New("Fusion P2.4 回包不完整或版本不受支持")
	}
	p := prev
	p.ClockSeen = strings.Contains(raw, "Fusion time:")
	p.Clock = parseClock(raw)
	p.HomeSeen = strings.Contains(raw, "Fusion home:") || strings.Contains(raw, "Fusion RX:")
	p.Home = parseHome(raw)
	p.Live = parseLive(raw)
	p.PanelSeen = strings.Contains(raw, "Fusion panel:") || strings.Contains(raw, "Fusion IF:")
	p.Panel = parsePanel(raw)
	p.Banner = strings.TrimSpace(banner)
	p.Time = nowUTC()
	p.Total = count64(heap[1])
	p.Free = count64(heap[2])
	p.Minimum = count64(heap[3])
	p.Frames = count64(ui[1])
	p.WorstMS = count64(ui[2])
	p.FlushMS = count64(ui[3])
	p.Address = strings.ToUpper(civ[1])
	p.Requests = count64(civ[2])
	p.NG = count64(civ[3])
	p.Resets = count64(usb[2])
	if p.Total <= 0 || p.Free < 0 || p.Free > p.Total || p.Minimum < 0 || p.Minimum > p.Free || p.Frames < 0 || p.NG < 0 || p.Requests < 0 || p.Resets < 0 {
		return prev, errors.New("Fusion 统计数据超出范围")
	}
	p.Audio = "未报告"
	p.Dropped = -1
	p.Underruns = -1
	if audio != nil {
		p.Audio = audio[1]
		p.Dropped = count64(audio[2]) + count64(audio[3])
		p.Underruns = count64(audio[4])
	}
	p.CardLog = "未报告"
	switch {
	case strings.Contains(raw, "card log: stopped"):
		p.CardLog = "写入已停止"
	case strings.Contains(raw, "card log: no card"):
		p.CardLog = "无卡"
	case strings.Contains(raw, "card log: "):
		p.CardLog = "已启用"
	}
	return p, nil
}
func parseRX(raw string, p P2Status) (P2Status, error) {
	p.Polls = 0
	p.Answered = 0
	p.Words = 0
	p.DSPTime = nowUTC()
	if strings.Contains(raw, "the receiver is not set up") {
		p.DSP = "未启动"
		return p, nil
	}
	parts := dspRE.FindStringSubmatch(raw)
	if parts == nil {
		return p, errors.New("未收到完整的 rxcheck 回包")
	}
	p.Polls = count64(parts[1])
	p.Answered = count64(parts[2])
	p.Words = count64(parts[3])
	switch {
	case p.Answered < 0 || p.Polls < p.Answered || p.Words < 0:
		return p, errors.New("DSP 计数无效")
	case p.Answered == 0 && p.Words == 0 && strings.Contains(raw, "DSP is NOT answering"):
		p.DSP = "无应答"
	case (p.Answered > 0 || p.Words > 0) && strings.Contains(raw, "DSP is answering"):
		p.DSP = "有应答"
	default:
		return p, errors.New("DSP 输出与计数不符")
	}
	return p, nil
}
func (c *p2Console) receive(timeout time.Duration, match string) (string, error) {
	until := time.Now().Add(timeout)
	var data bytes.Buffer
	buf := make([]byte, 2048)
	for time.Now().Before(until) && data.Len() < 192<<10 {
		n, e := c.wire.Read(buf)
		if e != nil {
			return "", e
		}
		if n > 0 {
			data.Write(buf[:n])
			continue
		}
		b := data.Bytes()
		if bytes.HasSuffix(bytes.TrimSpace(b), []byte("ic705>")) && bytes.Contains(b, []byte(match)) {
			return data.String(), nil
		}
		time.Sleep(time.Millisecond * 3)
	}
	return "", errors.New("P2.4 诊断端口超时或会话数据过长")
}
func (c *p2Console) query(dsp bool) (string, error) {
	if c.mock {
		text := c.mockReply(dsp)
		if c.injectWarning && !dsp {
			c.injectWarning = false
			text = "  123.011 W    LCD slow refresh (simulator)\n" + text
		}
		return text, nil
	}
	q := "info\r"
	marker := "CI-V USB: "
	if dsp {
		q = "rxcheck\r"
		marker = "rxcheck:"
	}
	n, e := c.wire.Write([]byte(q))
	if e != nil {
		return "", e
	}
	if n != len(q) {
		return "", io.ErrShortWrite
	}
	return c.receive(2600*time.Millisecond, marker)
}
func (c *p2Console) mockReply(dsp bool) string {
	if dsp {
		if c.failDSP {
			c.failDSP = false
			return "rxcheck: 51 polls in ~800 ms, 0 answered, 51 with no reply; 0 status words\nthe DSP is NOT answering: no status words in ~800 ms (receive is dead)\n"
		}
		return "rxcheck: 51 polls in ~800 ms, 51 answered, 0 with no reply; 102 status words\nthe DSP is answering\n"
	}
	c.n++
	return fmt.Sprintf("Fusion P2.4 / ShackBox (FreeRTOS V11.1.0, LVGL 9.2.2)\nUSB address 3, 5 requests, 1 bus resets, 334 bytes in, 982 out\nHeap: 1600000 bytes (12800 of them after BOOT.BIN), 902160 free, at least 765432 free since the start\nLVGL: the whole screen in 3000 us; %d rounds, the slowest 23 ms, 2 ms copying to the LCD\nFusion live: ready=1 src=DC input=13760 pack=7552 ichg=64 on=1 charging=1 lang=ZH page=WEATHER site=FIXED dcin=1 usb=1 wake=0408 keep=1\nFusion time: src=5 gps=1 auto=1 net=1 state=3 last=1798596000 rtt=100 page=0\nFusion sync: clock=2 age=120 site=2 origin=2 ft=0 qso=0 track=0\nFusion panel: hz=439540000 mode=FM knob=kHz rit=0 dup=1 off=5000000 dir=1 val=5000100 step=100 tx=434539900\nFusion IF: fil=1 nominal=15000 bw=15000 sft=0 a=0 b=0 soft=0 page=0 sel=1 peek=0\nFusion home: vfo=0 lock=0 scale=0 mem=0 call=0 fine=0 qtr=0 scope=2 speed=0 mark=0 ref2=0\nFusion RX: agc=0 notch=0 pos=1000 width=1 nbLevel=50 depth=8 blank=50 nr=0 level=4\ncard log: IC-705/LOG.TXT, 4510 bytes; 273 written this run, 0 waiting\nCI-V USB: ON, address A4; %d frames, 0 NG\nUSB Audio: ON, streaming; 22 packets, 4416 samples to the PC, 2 stream starts; dropped 0 (full) 0 (stall), 0 underruns\nic705> ", c.n*432, c.n*30)
}
func (r *Radio) endConsole() {
	if r.console != nil && r.console.wire != nil {
		_ = r.console.wire.Close()
	}
	r.console = nil
	r.P2 = nil
}
func (r *Radio) startConsole(req OpenP2, demo bool) (err error) {
	if !r.Connected || r.Session != req.Session || !req.Confirm || r.Reading.TX {
		return errors.New("请先在接收状态连接目标 P2.4，并确认独立控制台端口")
	}
	if r.console != nil {
		return errors.New("诊断口已连接")
	}
	c := &p2Console{mock: demo, name: "SIM-INFO"}
	if !demo {
		if !r.Device.P2 {
			return errors.New("仅允许已识别 VID_1209、PID_0001、MI_02 的融合版 CI-V 会话")
		}
		if err = r.enumerate(); err != nil {
			return err
		}
		var console Port
		var nP2, nConsole int
		for _, p := range r.Ports {
			if p.Console {
				nConsole++
				if p.Key == req.Key {
					console = p
				}
			}
			if p.P2 {
				nP2++
			}
		}
		if nP2 != 1 || nConsole != 1 || !console.Console || console.Name == r.Device.Name {
			return errors.New("请只连接一台 P2.4 并选中同一设备的 MI_00 控制台")
		}
		c.name = console.Name
		c.wire, err = openConsolePort(console)
		if err != nil {
			return err
		}
		greeting, e := c.receive(2600*time.Millisecond, "Fusion P2.4 / ShackBox")
		if e != nil || !bannerRE.MatchString(strings.ReplaceAll(greeting, "\r", "\n")) {
			_ = c.wire.Close()
			return errors.New("缺少 P2.4 启动标识和提示符，未发送文本查询")
		}
	}
	r.console = c
	r.ConsoleError = ""
	if err = r.probe(true, true); err != nil {
		return err
	}
	if req.ReadLabel {
		return r.readLabel(req.Session)
	}
	return nil
}
func (r *Radio) probe(force, run bool) (err error) {
	c := r.console
	if c == nil || r.Reading.TX {
		return nil
	}
	defer func() {
		if err != nil {
			r.endConsole()
			r.ConsoleError = err.Error()
		}
	}()
	if !force && time.Now().Before(c.nextInfo) {
		return nil
	}
	raw, e := c.query(false)
	if e != nil {
		return e
	}
	p := P2Status{Port: c.name}
	if r.P2 != nil {
		p = *r.P2
	}
	var lines LogSummary
	if r.P2 != nil {
		collectP2(&lines, raw)
	}
	p, e = parseInfo(raw, p)
	if e != nil {
		return e
	}
	if p.Address != r.Address {
		return errors.New("控制台与 CI-V 地址不匹配，已断开诊断口")
	}
	if force || (run && !time.Now().Before(c.nextDSP)) {
		raw, e = c.query(true)
		if e != nil {
			return e
		}
		if r.P2 != nil {
			collectP2(&lines, raw)
		}
		p, e = parseRX(raw, p)
		if e != nil {
			return e
		}
		c.nextDSP = time.Now().Add(30 * time.Second)
	}
	p.Sequence++
	p.Incoming = lines.Findings
	p.LogWarnings += lines.Warnings
	p.LogErrors += lines.Errors
	r.P2 = &p
	c.nextInfo = time.Now().Add(8 * time.Second)
	return nil
}
