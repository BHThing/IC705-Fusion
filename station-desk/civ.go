package main

// Bounded IC-705 CI-V subset. This file is shared by the Windows serial
// interface and the in-process radio simulator. No generic command API.
import (
	"bytes"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"regexp"
	"strconv"
	"strings"
	"time"
)

const controller byte = 0xe0

var modes = map[byte]string{0x00: "LSB", 0x01: "USB", 0x02: "AM", 0x03: "CW", 0x04: "RTTY", 0x05: "FM", 0x06: "WFM", 0x07: "CW-R", 0x08: "RTTY-R", 0x17: "DV"}
var checks = []struct {
	Title string
	Cmd   []byte
}{
	{"电台识别", []byte{0x19, 0}}, {"工作频率", []byte{3}}, {"模式与滤波器", []byte{4}}, {"收发状态", []byte{0x1c, 0}}, {"信号电平", []byte{0x15, 2}},
}

func inRange(hz int64) bool {
	return (hz >= 30_000 && hz < 200_000_000) || (hz >= 400_000_000 && hz <= 470_000_000)
}
func bcd(n int64) byte { return byte((n/10%10)<<4 | n%10) }
func packFreq(hz int64) []byte {
	b := make([]byte, 5)
	for i := range b {
		b[i] = bcd(hz)
		hz /= 100
	}
	return b
}
func readBCD(b []byte) (int64, error) {
	var n int64
	for _, v := range b {
		if v&0x0f > 9 || v>>4 > 9 {
			return 0, errors.New("CI-V 返回了无效 BCD")
		}
		n = n*100 + int64(v>>4)*10 + int64(v&15)
	}
	return n, nil
}
func readFreq(b []byte) (int64, error) {
	if len(b) != 5 {
		return 0, errors.New("频率长度有误")
	}
	return readBCD([]byte{b[4], b[3], b[2], b[1], b[0]})
}
func frame(dst, src byte, payload []byte) []byte {
	f := []byte{0xfe, 0xfe, dst, src}
	return append(append(f, payload...), 0xfd)
}

type decoder struct {
	nFE    int
	active bool
	buf    []byte
}

func (d *decoder) push(x byte) []byte {
	switch x {
	case 0xfe:
		d.nFE++
		if d.nFE >= 2 {
			d.active = true
			d.buf = nil
		}
		return nil
	case 0xfc:
		*d = decoder{}
		return nil
	case 0xfd:
		var body []byte
		if d.active && d.nFE == 0 && len(d.buf) >= 3 {
			body = d.buf
		}
		*d = decoder{}
		return body
	}
	if d.nFE == 1 {
		d.active = false
	}
	d.nFE = 0
	if d.active {
		if len(d.buf) >= 32 {
			*d = decoder{}
		} else {
			d.buf = append(d.buf, x)
		}
	}
	return nil
}
func hexLine(b []byte) string { return fmt.Sprintf("% X", b) }
func allowedCommand(cmd []byte) bool {
	if _, ok := settingDef(cmd); ok {
		return true
	}
	if len(cmd) == 2 && cmd[0] == 0x15 && meterNames[cmd[1]] != "" {
		return true
	}
	for _, c := range checks {
		if bytes.Equal(cmd, c.Cmd) {
			return true
		}
	}
	if len(cmd) == 6 && cmd[0] == 5 {
		hz, e := readFreq(cmd[1:])
		return e == nil && inRange(hz)
	}
	return len(cmd) == 3 && cmd[0] == 6 && modes[cmd[1]] != "" && cmd[2] >= 1 && cmd[2] <= 3
}

type link struct {
	wire    io.ReadWriteCloser
	addr    byte
	timeout time.Duration
}

func (l *link) transact(cmd []byte) ([]byte, error) {
	if !allowedCommand(cmd) {
		return nil, errors.New("不支持此指令")
	}
	req := frame(l.addr, controller, cmd)
	n, e := l.wire.Write(req)
	if e != nil {
		return nil, e
	}
	if n != len(req) {
		return nil, io.ErrShortWrite
	}
	var dec decoder
	var raw [256]byte
	until := time.Now().Add(l.timeout)
	ack := cmd[0] == 5 || cmd[0] == 6
	for time.Now().Before(until) {
		n, e = l.wire.Read(raw[:])
		if e != nil {
			return nil, e
		}
		if n == 0 {
			time.Sleep(time.Millisecond * 3)
			continue
		}
		for _, v := range raw[:n] {
			body := dec.push(v)
			if len(body) < 3 || body[0] != controller || body[1] != l.addr {
				continue
			}
			answer := body[2:]
			if len(answer) == 1 && answer[0] == 0xfa {
				return answer, errors.New("电台返回 NG，当前模式或操作可能不支持")
			}
			if ack && len(answer) == 1 && answer[0] == 0xfb {
				return answer, nil
			}
			if !ack && bytes.HasPrefix(answer, cmd) {
				return answer, nil
			}
		}
	}
	return nil, errors.New("CI-V 超时，请检查端口、地址和波特率")
}

type Reading struct {
	Frequency              int64
	Mode, Address, Updated string
	Filter, Signal         int
	TX                     bool
}

func (r *Reading) parse(cmd, b []byte, addr byte) (string, error) {
	if !bytes.HasPrefix(b, cmd) {
		return "", errors.New("CI-V 应答命令有误")
	}
	p := b[len(cmd):]
	switch cmd[0] {
	case 0x19:
		if len(p) == 1 && (p[0] == addr || p[0] == 0xa4) {
			r.Address = fmt.Sprintf("%02X", p[0])
			return r.Address + "h", nil
		}
	case 3:
		n, err := readFreq(p)
		if err != nil {
			return "", err
		}
		if n < 1 || n > 999_999_999 {
			break
		}
		r.Frequency = n
		return fmt.Sprintf("%.6f MHz", float64(n)/1e6), nil
	case 4:
		if len(p) >= 1 && len(p) <= 2 && modes[p[0]] != "" {
			r.Mode = modes[p[0]]
			r.Filter = 0
			if len(p) == 2 && p[1] >= 1 && p[1] <= 3 {
				r.Filter = int(p[1])
				return r.Mode + " · FIL" + strconv.Itoa(r.Filter), nil
			}
			if len(p) == 1 || p[1] == 0 {
				return r.Mode, nil
			}
		}
	case 0x1c:
		if len(p) == 1 && p[0] <= 1 {
			r.TX = p[0] == 1
			if r.TX {
				return "TX", nil
			}
			return "RX", nil
		}
	case 0x15:
		n, e := readBCD(p)
		if e == nil && len(p) == 2 && n <= 255 {
			r.Signal = int(n)
			return fmt.Sprintf("%d / 255", n), nil
		}
	}
	return "", errors.New("应答长度、ID 或数据范围有误")
}

type Check struct {
	Title, Request, Reply, Value, Problem string
	OK                                    bool
	Millis                                int64
}

func (l *link) readOne(i int, r *Reading) Check {
	c := checks[i]
	start := time.Now()
	a, err := l.transact(c.Cmd)
	item := Check{Title: c.Title, Request: hexLine(frame(l.addr, controller, c.Cmd)), Millis: time.Since(start).Milliseconds()}
	if len(a) > 0 {
		item.Reply = hexLine(frame(controller, l.addr, a))
	}
	if err == nil {
		item.Value, err = r.parse(c.Cmd, a, l.addr)
	}
	if err != nil {
		item.Problem = err.Error()
	} else {
		item.OK = true
	}
	return item
}
func (l *link) inspect(full bool, last Reading) (Reading, []Check, error) {
	r := last
	r.Updated = ""
	out := []Check{}
	var problem error
	for i := range checks {
		if i == 0 && !full {
			continue
		}
		c := l.readOne(i, &r)
		out = append(out, c)
		if !c.OK {
			if problem == nil {
				problem = fmt.Errorf("%s · %s", c.Title, c.Problem)
			}
			if !full || i == 0 {
				break
			}
		}
	}
	if problem == nil {
		r.Updated = nowUTC()
	}
	return r, out, problem
}

type ControlRequest struct {
	Session, Action, Mode string
	Frequency             int64
	Filter                int
	Previous              Reading
	Confirm               bool
}

func (l *link) control(c ControlRequest) (Check, error) {
	var cmd []byte
	var i int
	switch c.Action {
	case "frequency":
		if !inRange(c.Frequency) {
			return Check{}, errors.New("频率超出本工具的接收范围")
		}
		cmd = append([]byte{5}, packFreq(c.Frequency)...)
		i = 1
	case "mode":
		for k, m := range modes {
			if m == c.Mode && c.Filter >= 1 && c.Filter <= 3 {
				cmd = []byte{6, k, byte(c.Filter)}
			}
		}
		if len(cmd) == 0 {
			return Check{}, errors.New("请选择模式和滤波器")
		}
		i = 2
	default:
		return Check{}, errors.New("仅允许设置接收频率或模式")
	}
	if !c.Confirm || c.Previous.TX {
		return Check{}, errors.New("需要确认接收状态和目标值")
	}
	var current Reading
	for _, j := range []int{1, 2, 3} {
		if chk := l.readOne(j, &current); !chk.OK {
			return chk, errors.New("控制前读取失败 · " + chk.Problem)
		}
	}
	if current.TX {
		return Check{}, errors.New("电台正在发射，已取消控制")
	}
	if current.Mode != c.Previous.Mode || current.Frequency != c.Previous.Frequency || current.Filter != c.Previous.Filter {
		return Check{}, errors.New("电台参数已变化，请刷新后重新确认")
	}
	start := time.Now()
	reply, e := l.transact(cmd)
	x := Check{Title: []string{"", "设置频率", "设置模式"}[i], Request: hexLine(frame(l.addr, controller, cmd)), Millis: time.Since(start).Milliseconds()}
	if len(reply) > 0 {
		x.Reply = hexLine(frame(controller, l.addr, reply))
	}
	if e != nil {
		x.Problem = e.Error()
		return x, fmt.Errorf("设置未确认，请核对电台屏幕 · %w", e)
	}
	rd := l.readOne(i, &current)
	x.Millis = time.Since(start).Milliseconds()
	x.Value = rd.Value
	x.Reply += "  /  " + rd.Reply
	if !rd.OK || (i == 1 && current.Frequency != c.Frequency) || (i == 2 && (current.Mode != c.Mode || current.Filter != c.Filter)) {
		x.Problem = "已收到 ACK，回读与目标不一致，请核对电台"
		return x, errors.New(x.Problem)
	}
	x.OK = true
	return x, nil
}

type Port struct {
	Driver, Revision            string
	Key, Name, Label, Kind, USB string
	Auto, Blocked, Console, P2  bool
}

var usbParts = regexp.MustCompile(`VID_[0-9A-F]{4}&PID_[0-9A-F]{4}`)
var usbRev = regexp.MustCompile(`REV_[0-9A-F]{4}`)
var usbMI = regexp.MustCompile(`MI_[0-9A-F]{2}`)
var portRE = regexp.MustCompile(`^COM[1-9][0-9]{0,3}$`)
var portARE = regexp.MustCompile(`\bIC[- ]?705\b.*\bPORT\s*A\b.*CI[- ]?V\b`)
var portBRE = regexp.MustCompile(`\bIC[- ]?705\b.*\bPORT\s*B\b`)

func classify(name, label, hardware, instance string) Port {
	p := Port{Name: name, Key: sum([]byte(name + "\n" + instance + "\n" + hardware))[:20], Label: label, Kind: "手动选择"}
	label = strings.ToUpper(label)
	hardware = strings.ToUpper(hardware)
	shared := strings.Contains(hardware, "VID_1209&PID_0001")
	p.USB = usbParts.FindString(hardware)
	p.Revision = usbRev.FindString(hardware)
	mi := usbMI.FindString(hardware)
	if mi != "" && p.USB != "" {
		p.USB += " · " + mi
	}
	p.P2 = shared && mi == "MI_02"
	p.Console = shared && mi == "MI_00"
	switch {
	case !portRE.MatchString(name):
		p.Blocked = true
		p.Kind = "无效的 COM 端口"
	case portBRE.MatchString(label) || strings.Contains(label, "SHACKBOX CONSOLE") || (shared && !strings.Contains(hardware, "MI_02")):
		p.Blocked = true
		p.Kind = "非 CI-V 端口"
		if p.Console {
			p.Kind = "候选 P2.5 控制台"
		}
	case portARE.MatchString(label):
		p.Auto = true
		p.Kind = "IC-705 端口 A"
	case strings.Contains(label, "SHACKBOX CI-V"):
		p.Auto = true
		p.Kind = "ShackBox CI-V"
	case shared && strings.Contains(hardware, "MI_02"):
		p.Kind = "可能为 P2.5，核对 MI_02"
	}
	return p
}
func choosePort(ports []Port, key string) (Port, error) {
	var candidates []Port
	for _, p := range ports {
		if p.Blocked {
			continue
		}
		if (key == "" && p.Auto) || (key != "" && p.Key == key) {
			candidates = append(candidates, p)
		}
	}
	if len(candidates) > 1 {
		return Port{}, errors.New("找到多个候选电台，请选择一个端口")
	}
	if len(candidates) == 0 {
		if key != "" {
			return Port{}, errors.New("未找到所选端口，请重新扫描")
		}
		return Port{}, errors.New("等待 IC-705 串口 A。通用 USB 串口请手动选择")
	}
	return candidates[0], nil
}

type Connection struct {
	Key, Address            string
	Baud                    int
	Safe, Manual, Reconnect bool
}

func (c Connection) parse() (byte, error) {
	if !c.Safe {
		return 0, errors.New("请先确认 USB SEND 和两项 USB Keying 均为 OFF")
	}
	b, e := hex.DecodeString(c.Address)
	if e != nil || len(b) != 1 || b[0] == 0 || b[0] >= 0xe0 {
		return 0, errors.New("CI-V 电台地址应为 01–DF，如 A4")
	}
	switch c.Baud {
	case 4800, 9600, 19200, 38400, 57600, 115200:
		return b[0], nil
	}
	return 0, errors.New("不支持此波特率")
}
