package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"time"
)

type Bench struct {
	pair         [2]*Capture
	directory    string
	demo         bool
	watch, file  *Run
	live         bool
	previousHash string
	nextSave     time.Time
	problem      string
	logs         *LogSummary
}
type BenchStatus struct {
	Recording       bool
	Run             *Run
	Watch           []Finding
	Points          []Sample
	Problem, Folder string
	Radio           RadioView
}
type HistoryItem struct {
	ID, Title, Version, Started, Ended string
	Errors, Warnings                   int
}
type Comparison struct {
	SettingChanges                            []SettingDiff
	SettingMatches                            int
	Base, Current                             string
	Regressed, Improved, Uncovered, NewIssues []string
	BaselineP95, CurrentP95                   int64
	Context                                   string
}

func newBench(s *Storage) *Bench {
	return &Bench{directory: filepath.Join(filepath.Dir(s.backups), "Reports"), demo: s.demo}
}
func (b *Bench) status(r *Radio) BenchStatus {
	st := BenchStatus{Recording: b.live, Problem: b.problem, Folder: b.directory, Radio: r.RadioView}
	if b.demo {
		st.Folder = "模拟环境，退出前请导出需要的报告"
	}
	if b.file != nil {
		x := *b.file
		x.Points = nil
		x.Minutes = nil
		st.Run = &x
	}
	if b.watch != nil {
		st.Watch = b.watch.Issues
		st.Points = b.watch.Points[max(0, len(b.watch.Points)-60):]
	}
	return st
}
func (b *Bench) start(r *Radio, p *Package, req StartRequest) error {
	if b.live {
		return errors.New("上一轮仍在记录")
	}
	x, e := newRun(r, p, b.demo, req)
	if e != nil {
		return e
	}
	if b.problem != "" && b.file != nil {
		return errors.New("上轮报告尚未保存，请导出后重试保存")
	}
	x.startP2 = r.P2
	x.startSetup = r.Setup
	b.file = x
	b.live = true
	b.previousHash = ""
	b.problem = ""
	b.save()
	return nil
}
func (b *Bench) finish(reason string) {
	if !b.live {
		return
	}
	x := b.file
	t := nowUTC()
	b.endTarget("cancelled", "本轮已结束")
	x.Ended = t
	x.Updated = t
	x.Reason = reason
	x.Elapsed = x.elapsed(time.Now())
	b.live = false
	b.save()
}
func (b *Bench) save() {
	if b.file == nil {
		return
	}
	b.nextSave = time.Now().Add(12 * time.Second)
	b.problem = ""
	if e := b.write(); e != nil {
		b.problem = "保存报告失败，请先导出本轮副本 · " + e.Error()
	}
}
func (b *Bench) write() error {
	if e := os.MkdirAll(b.directory, 0700); e != nil {
		return e
	}
	d, e := openDisk(b.directory)
	if e != nil {
		return e
	}
	defer d.Close()
	data := pretty(b.file)
	if e = d.publish(b.file.ID+".json", data, b.previousHash); e != nil {
		return e
	}
	b.previousHash = sum(data)
	return nil
}
func (b *Bench) read(id string) (*Run, error) {
	if b.file != nil && b.file.ID == id {
		return b.file, nil
	}
	if !receiptID.MatchString(id) {
		return nil, errors.New("轮次标识无效")
	}
	d, e := openDisk(b.directory)
	if e != nil {
		return nil, e
	}
	defer d.Close()
	data, e := d.read(id + ".json")
	if e != nil {
		return nil, e
	}
	var x Run
	if len(data) > 6<<20 || strictJSON(data, &x) != nil || x.Schema != reportSchema || x.ID != id || x.Demo != b.demo || len(x.Points) > 3600 || len(x.Minutes) > 1441 || len(x.Visuals) > 60 || len(x.Changes) > 120 || len(x.Issues) > 150 || len(x.Cases) > 50 {
		return nil, errors.New("报告缺失、格式不匹配或不属于此环境")
	}
	if x.Ended == "" {
		x.Reason = "上次记录未正常结束，仅供排查"
	}
	return &x, nil
}
func (b *Bench) list() []HistoryItem {
	names := []string{}
	if b.file != nil {
		names = append(names, b.file.ID)
	}
	entries, _ := os.ReadDir(b.directory)
	slices.Reverse(entries)
	for _, ent := range entries {
		id, ok := strings.CutSuffix(ent.Name(), ".json")
		if ok && receiptID.MatchString(id) && (b.file == nil || id != b.file.ID) {
			names = append(names, id)
		}
		if len(names) >= 40 {
			break
		}
	}
	out := []HistoryItem{}
	for _, id := range names {
		x, e := b.read(id)
		if e != nil {
			continue
		}
		row := HistoryItem{ID: x.ID, Title: x.Title, Started: x.Started, Ended: x.Ended, Version: x.Device.ReportedVersion}
		for _, issue := range x.Issues {
			if issue.Level == "error" {
				row.Errors++
			} else {
				row.Warnings++
			}
		}
		out = append(out, row)
	}
	return out
}
func compare(base, current *Run) (Comparison, error) {
	c := Comparison{}
	if base == nil || current == nil || base.ID == current.ID || base.Demo != current.Demo || base.Ended == "" {
		return c, errors.New("请选择同一环境下的另一份已结束报告作为基准")
	}
	c.SettingChanges = setDifference(base.Setup, current.Setup)
	if base.Setup != nil && current.Setup != nil {
		for _, z := range base.Setup.Values {
			if z.OK && slices.ContainsFunc(current.Setup.Values, func(y Setting) bool { return z.Code == y.Code && y.OK }) {
				c.SettingMatches++
			}
		}
	}
	c.Base = base.Device.ReportedVersion
	c.Current = current.Device.ReportedVersion
	c.BaselineP95 = base.P95MS
	c.CurrentP95 = current.P95MS
	c.Context = "按用例和异常码对比。需复核负载、接收条件和测试时长。"
	if base.Device.USB != current.Device.USB || base.Device.Profile != current.Device.Profile {
		c.Context = "两轮的 USB 标识或接口类型不同。差异需在相同条件下复测。"
	}
	for _, a := range base.Cases {
		z := current.item(a.ID)
		covered := a.Status == "pass" || a.Status == "fail" || a.Status == "warn"
		if z == nil || z.Status == "pending" || z.Status == "na" {
			if covered {
				c.Uncovered = append(c.Uncovered, a.Name)
			}
			continue
		}
		if a.Status == "pass" && (z.Status == "fail" || z.Status == "warn") || a.Status == "warn" && z.Status == "fail" {
			c.Regressed = append(c.Regressed, a.Name)
		}
		if (a.Status == "fail" || a.Status == "warn") && z.Status == "pass" {
			c.Improved = append(c.Improved, a.Name)
		}
	}
	for _, f := range current.Issues {
		found := slices.ContainsFunc(base.Issues, func(z Finding) bool { return z.Code == f.Code && z.Title == f.Title && z.Level == f.Level })
		if !found {
			c.NewIssues = append(c.NewIssues, f.Code+" · "+f.Title)
		}
	}
	return c, nil
}
func (b *Bench) each(f func(*Run)) {
	if b.watch != nil {
		f(b.watch)
	}
	if b.live && b.file != nil {
		f(b.file)
	}
}
func (b *Bench) capture(r *Radio, was bool, e error, record bool) {
	if !was && !r.Connected && e != nil && r.dialFault != nil {
		failure := r.dialFault
		if b.watch == nil {
			b.watch = &Run{Title: "会话巡检", Started: nowUTC(), Demo: b.demo, Cases: templates()}
		}
		b.each(func(x *Run) {
			x.issue("error", "HANDSHAKE", "初始通信", failure.Title+"未通过", e.Error(), "核对串口占用、机型、波特率、CI-V 地址及供电，再运行只读自检", failure)
		})
		r.dialFault = nil
	}
	if b.watch == nil && r.Connected {
		b.watch, _ = newRun(r, nil, b.demo, StartRequest{Title: "会话巡检", Version: "未知", Session: r.Session})
	}
	b.each(func(x *Run) { x.observe(r, was, e, record) })
	if record {
		b.measureTarget(r, time.Now())
	}
	b.periodic()
}
func (b *Bench) periodic() {
	if b.live {
		if b.file.Duration > 0 && b.file.elapsed(time.Now()) >= b.file.Duration {
			b.finish("已到设定时长")
			return
		}
		if time.Now().After(b.nextSave) {
			b.save()
		}
	}
}
func (b *Bench) consoleFault(e error) {
	b.each(func(x *Run) {
		x.test("P01", "fail", e.Error())
		x.issue("error", "CONSOLE", "P2.6 诊断口", "P2.6 诊断应答不可用", e.Error(), "核对配对端口、应用版本和是否其他软件占用，再重新连接", nil)
	})
}
func (b *Bench) control(c ControlRequest, x Check) {
	b.each(func(run *Run) { run.trackControl(c.Action, x) })
	if b.live {
		b.save()
	}
}
func (a *station) sample(full bool) error {
	r := a.radio
	b := a.bench
	was := r.Connected
	e := r.poll(full)
	if e == nil && r.Connected && r.console != nil {
		if err := r.probe(full, b.live); err != nil {
			b.consoleFault(err)
		}
	}
	b.capture(r, was, e, true)
	return e
}
func (a *station) tick() {
	a.mutex.Lock()
	defer a.mutex.Unlock()
	if a.closing.Load() {
		return
	}
	if a.radio.Connected || a.radio.Auto || a.bench.live {
		_ = a.sample(false)
	} else if time.Now().After(a.radio.nextScan) {
		_ = a.radio.enumerate()
		a.radio.nextScan = time.Now().Add(4 * time.Second)
	}
}
func (a *station) closeLink() {
	a.bench.finish("手动断开")
	a.radio.stop()
}
func (a *station) simulation(which string) error {
	if !a.data.demo || !a.radio.Connected {
		return errors.New("仅在已连接的演练环境中可用")
	}
	r := a.radio
	sim, ok := r.line.wire.(*simulator)
	if !ok {
		return errors.New("没有模拟设备")
	}
	switch which {
	case "config":
		sim.modified = !sim.modified
		return a.sample(true)
	case "panel":
		if !a.bench.activeTarget() {
			return errors.New("尚未设定面板目标")
		}
		t := a.bench.file.Target
		if t.Frequency != 0 {
			sim.hz = t.Frequency
		}
		for code, m := range modes {
			if m == t.Mode {
				sim.mode = code
			}
		}
		if t.Filter != 0 {
			sim.filter = byte(t.Filter)
		}
		return a.sample(false)
	case "drop":
		sim.drop = true
		_ = a.sample(false)
	case "bcd":
		sim.badBCD = true
		_ = a.sample(false)
	case "console-log":
		if r.console == nil {
			if e := r.startConsole(OpenP2{Session: r.Session, Confirm: true}, true); e != nil {
				return e
			}
		}
		r.console.injectWarning = true
		return a.sample(true)
	case "dsp":
		if r.console == nil {
			if e := r.startConsole(OpenP2{Session: r.Session, Confirm: true}, true); e != nil {
				return e
			}
		}
		r.console.failDSP = true
		return a.sample(true)
	case "mismatch":
		if a.bench.activeTarget() {
			return errors.New("请先结束面板响应检查")
		}
		sim.ignoreWrite = true
		defer func() { sim.ignoreWrite = false }()
		hz := int64(7_100_000)
		if r.Reading.Frequency == hz {
			hz = 14_074_000
		}
		req := ControlRequest{Session: r.Session, Confirm: true, Action: "frequency", Frequency: hz, Previous: r.Reading}
		err := r.control(req)
		if err == nil || r.LastControl == nil {
			return fmt.Errorf("未产生模拟回读异常")
		}
		a.bench.control(req, *r.LastControl)
	case "tx":
		sim.tx = !sim.tx
		return a.sample(false)
	default:
		return errors.New("未知的演练项目")
	}
	return nil
}
