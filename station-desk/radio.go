package main

import (
	"bytes"
	"crypto/rand"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"slices"
	"time"
)

func nonce() string { var b [16]byte; _, _ = rand.Read(b[:]); return hex.EncodeToString(b[:]) }

type RadioView struct {
	Setup                             *Settings
	ControlGuard                      string
	Meters                            []Meter
	MeterTime                         string
	Profile                           string
	P2                                *P2Status
	ConsoleError                      string
	Ports                             []Port
	Connected, Auto                   bool
	Device                            Port
	Reading                           Reading
	Checks                            []Check
	DiagnosticTime                    string
	LastControl                       *Check
	Session, Status, Problem, Address string
	Baud                              int
}
type Radio struct {
	dialFault  *Check
	nextSetup  time.Time
	recent     []Check
	console    *p2Console
	nextMeters time.Time
	pinned     string
	RadioView
	line     *link
	scan     func() ([]Port, error)
	open     func(Port, int) (io.ReadWriteCloser, error)
	watch    *Connection
	nextScan time.Time
}

func newRadio(demo bool) *Radio {
	r := &Radio{scan: serialPorts, open: openPort}
	r.Status = "尚未连接"
	r.Address = "A4"
	r.Baud = 19200
	if demo {
		sim := &simulator{hz: 14074000, mode: 1, filter: 2}
		r.scan = func() ([]Port, error) {
			return []Port{{Name: "SIM", Key: "simulated", Label: "IC-705 · 模拟电台", Kind: "模拟 CI-V", Auto: true}}, nil
		}
		r.open = func(_ Port, _ int) (io.ReadWriteCloser, error) { sim.buf.Reset(); return sim, nil }
	}
	return r
}
func (r *Radio) halt() {
	r.endConsole()
	r.Meters = nil
	r.Setup = nil
	r.ControlGuard = ""
	r.nextSetup = time.Time{}
	r.MeterTime = ""
	r.nextMeters = time.Time{}
	if r.line != nil {
		_ = r.line.wire.Close()
		r.line = nil
	}
	r.Connected = false
	r.Session = ""
	r.Device = Port{}
	r.Reading = Reading{}
}
func (r *Radio) stop() {
	r.watch = nil
	r.Auto = false
	r.halt()
	r.Checks = nil
	r.LastControl = nil
	r.DiagnosticTime = ""
	r.Status = "已断开连接"
	r.Problem = ""
}
func (r *Radio) enumerate() error {
	ps, e := r.scan()
	r.Ports = ps
	if e != nil {
		return fmt.Errorf("扫描串口失败 · %w", e)
	}
	return nil
}
func (r *Radio) connect(c Connection) error {
	r.dialFault = nil
	addr, e := c.parse()
	if e != nil {
		return e
	}
	if r.Connected {
		return errors.New("请先断开已有连接")
	}
	r.watch = nil
	r.Auto = false
	r.Problem = ""
	r.LastControl = nil
	r.Checks = nil
	r.DiagnosticTime = ""
	r.pinned = ""
	r.ConsoleError = ""
	r.Address = fmt.Sprintf("%02X", addr)
	r.Baud = c.Baud
	if c.Key == "" {
		r.watch = &c
		r.Auto = true
	}
	return r.try(c, addr)
}
func (r *Radio) try(c Connection, addr byte) (err error) {
	r.dialFault = nil
	defer func() {
		r.nextScan = time.Now().Add(4 * time.Second)
		if err != nil {
			r.fail(err)
		}
	}()
	if err = r.enumerate(); err != nil {
		return err
	}
	p, err := choosePort(r.Ports, c.Key)
	if err != nil {
		return err
	}
	if !p.Auto && !c.Manual {
		return errors.New("通用端口需要核对设备管理器并勾选手动连接确认")
	}
	if r.pinned != "" && r.pinned != p.Key {
		return errors.New("检测到另一台设备或端口已更换，请停止后重新连接")
	}
	w, err := r.open(p, c.Baud)
	if err != nil {
		r.dialFault = &Check{Title: "打开串口", Problem: err.Error()}
		return fmt.Errorf("打开 %s 失败，请排除其他软件占用 · %w", p.Name, err)
	}
	r.line = &link{w, addr, 650 * time.Millisecond}
	if err = r.inspect(true); err != nil {
		for _, c := range r.Checks {
			if !c.OK {
				r.dialFault = &c
				break
			}
		}
		return err
	}
	r.Connected = true
	r.Device = p
	r.pinned = p.Key
	if c.Reconnect && c.Key != "" {
		r.watch = &c
		r.Auto = true
	}
	r.Profile = "generic"
	if p.P2 || p.Kind == "ShackBox CI-V" {
		r.Profile = "fusion"
	} else if p.Kind == "IC-705 端口 A" || p.Name == "SIM" {
		r.Profile = "stock"
	}
	r.readMeters()
	r.readSettings()
	r.Session = nonce()
	r.LastControl = nil
	r.Problem = ""
	r.Status = "CI-V 已连接"
	return nil
}
func (r *Radio) fail(err error) {
	r.halt()
	r.Problem = err.Error()
	if r.Auto {
		r.Status = "正在自动查找"
	} else {
		r.Status = "连接中断"
	}
}
func (r *Radio) inspect(full bool) error {
	if r.line == nil {
		return errors.New("电台未连接")
	}
	next, items, err := r.line.inspect(full, r.Reading)
	r.recent = items
	if full {
		r.Checks = items
		r.DiagnosticTime = nowUTC()
	}
	if err != nil {
		return err
	}
	r.Reading = next
	return nil
}
func (r *Radio) poll(full bool) error {
	if r.line != nil {
		e := r.inspect(full)
		if e == nil && (full || time.Now().After(r.nextMeters)) {
			r.readMeters()
		}
		if e == nil && (full || time.Now().After(r.nextSetup)) {
			r.readSettings()
		}
		if e != nil {
			r.fail(e)
			r.nextScan = time.Now().Add(4 * time.Second)
		}
		return e
	}
	if r.watch != nil && !time.Now().Before(r.nextScan) {
		c := *r.watch
		addr, e := c.parse()
		if e != nil {
			return e
		}
		return r.try(c, addr)
	}
	if full {
		return errors.New("电台未连接")
	}
	return nil
}
func (r *Radio) control(req ControlRequest) error {
	if r.ControlGuard != "" {
		return errors.New(r.ControlGuard)
	}
	if !r.Connected || r.line == nil || r.Session != req.Session {
		return errors.New("会话已切换，请重新连接后确认")
	}
	result, e := r.line.control(req)
	if result.Request != "" {
		r.LastControl = &result
	}
	if refresh := r.poll(false); refresh != nil {
		return fmt.Errorf("失去通信，请直接检查电台的实际状态 · %w", refresh)
	}
	return e
}

// Replies use the same decoder, read-back path, packet fragmentation and
// echo filtering as the Windows COM implementation.
type simulator struct {
	modified, unsafeKeys          bool
	buf                           bytes.Buffer
	hz                            int64
	mode, filter                  byte
	tx, ignoreWrite, drop, badBCD bool
	tick                          int
	writes                        [][]byte
}

func (s *simulator) Close() error { return nil }
func (s *simulator) Read(b []byte) (int, error) {
	if s.buf.Len() == 0 {
		return 0, nil
	}
	return s.buf.Read(b[:min(4, len(b))])
}
func (s *simulator) Write(b []byte) (int, error) {
	if len(b) < 6 || b[0] != 0xfe || b[1] != 0xfe || b[3] != controller || b[len(b)-1] != 0xfd {
		return 0, errors.New("bad frame")
	}
	c := b[4 : len(b)-1]
	s.writes = append(s.writes, bytes.Clone(c))
	if len(s.writes) > 128 {
		s.writes = slices.Clone(s.writes[64:])
	}
	if s.drop {
		s.drop = false
		return 0, errors.New("演练 · USB 断开")
	}
	s.buf.Write(b)
	if b[2] != 0xa4 {
		return len(b), nil
	}
	out := []byte{0xfa}
	if allowedCommand(c) {
		switch c[0] {
		case 0x1a:
			f, _ := settingDef(c)
			v := f.demo
			if f.page == 1 && f.index == 0x19 && s.modified {
				v = 0
			}
			if f.page == 1 && f.index == 0x25 && s.unsafeKeys {
				v = 2
			}
			out = bytes.Clone(c)
			if f.options == nil {
				out = append(out, bcd(int64(v/100)))
			}
			out = append(out, bcd(int64(v)))
		case 0x19:
			out = []byte{0x19, 0, 0xa4}
		case 3:
			out = append([]byte{3}, packFreq(s.hz)...)
			if s.badBCD {
				s.badBCD = false
				out[1] = 0xff
			}
		case 4:
			out = []byte{4, s.mode, s.filter}
		case 0x1c:
			out = []byte{0x1c, 0, byte(boolInt(s.tx))}
		case 0x15:
			if c[1] != 2 {
				if c[1] < 0x10 {
					out = []byte{0x15, c[1], byte(boolInt(c[1] == 1))}
				} else {
					v := map[byte]int64{0x15: 195, 0x16: 22}[c[1]]
					out = []byte{0x15, c[1], bcd(v / 100), bcd(v)}
				}
				break
			}
			n := int64(114 + (s.tick*7)%27)
			s.tick++
			out = []byte{0x15, 2, bcd(n / 100), bcd(n)}
		case 5:
			if !s.tx {
				if !s.ignoreWrite {
					s.hz, _ = readFreq(c[1:])
				}
				out = []byte{0xfb}
			}
		case 6:
			if !s.tx {
				if !s.ignoreWrite {
					s.mode = c[1]
					s.filter = c[2]
				}
				out = []byte{0xfb}
			}
		}
	}
	s.buf.Write(frame(controller, b[2], out))
	return len(b), nil
}
