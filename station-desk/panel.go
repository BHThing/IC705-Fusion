package main

import (
	"errors"
	"fmt"
	"slices"
	"time"
)

// A passive panel challenge can verify that the radio reported the desired
// change. It cannot tell which front-panel control caused that change.
type ChallengeRequest struct {
	ID, Session, Mode string
	Frequency         int64
	Filter            int
	Previous          Reading
}
type Challenge struct {
	Started, Deadline, Ended, Status, Reason, Mode string
	Frequency                                      int64
	Filter, Matches, Samples                       int
	Initial, Last                                  Reading
}

func (c *Challenge) matches(v Reading) bool {
	return !v.TX && (c.Frequency == 0 || v.Frequency == c.Frequency) && (c.Mode == "" || v.Mode == c.Mode) && (c.Filter == 0 || v.Filter == c.Filter)
}
func sameControl(a, b Reading) bool {
	return a.Frequency == b.Frequency && a.Mode == b.Mode && a.Filter == b.Filter && a.TX == b.TX
}
func (b *Bench) activeTarget() bool {
	return b.live && b.file.Target != nil && b.file.Target.Status == "running"
}
func (b *Bench) beginTarget(r *Radio, req ChallengeRequest) error {
	if !b.live || b.file.ID != req.ID || !r.Connected || r.Session != req.Session || r.Reading.TX || b.activeTarget() {
		return errors.New("请在正在记录的 RX 会话中启动一个面板检查")
	}
	if !sameControl(req.Previous, r.Reading) {
		return errors.New("当前电台状态已变化，请重新选择验证目标")
	}
	if req.Frequency != 0 && !inRange(req.Frequency) {
		return errors.New("面板频率超出工具覆盖范围")
	}
	if req.Mode != "" {
		valid := false
		for _, m := range modes {
			if req.Mode == m {
				valid = true
			}
		}
		if !valid {
			return errors.New("不支持此模式")
		}
	}
	if req.Filter < 0 || req.Filter > 3 || req.Filter > 0 && req.Mode == "" {
		return errors.New("核对目标模式和滤波器")
	}
	c := &Challenge{Started: nowUTC(), Deadline: time.Now().Add(60 * time.Second).UTC().Format(time.RFC3339), Status: "running", Mode: req.Mode, Frequency: req.Frequency, Filter: req.Filter, Initial: r.Reading, Last: r.Reading}
	if c.matches(c.Initial) {
		return errors.New("至少一项需与当前读数不同。请先设定一个新目标")
	}
	if len(b.file.PanelRecords) >= 100 {
		return errors.New("本轮已完成 100 次面板验证，请另开新一轮")
	}
	b.file.Target = c
	b.save()
	return nil
}
func (b *Bench) endTarget(status, why string) {
	if !b.activeTarget() {
		return
	}
	x := b.file
	t := x.Target
	t.Ended = nowUTC()
	t.Status = status
	t.Reason = why
	x.PanelRecords = append(x.PanelRecords, *t)
	if status == "cancelled" {
		return
	}
	target := targetString(t)
	msg := fmt.Sprintf("%s · %s · 实际 %d Hz / %s / FIL%d", target, why, t.Last.Frequency, t.Last.Mode, t.Last.Filter)
	x.test("A03", status, msg)
	if status == "warn" {
		x.issue("warn", "PANEL", "面板观察", "未能确认面板目标", msg, "确认操作已完成、VFO 模式正确、CI-V 已连接，复测触控或调谐路径。仅凭超时无法判定固件故障", nil)
	}
}
func targetString(c *Challenge) string {
	goal := ""
	if c.Frequency > 0 {
		goal = fmt.Sprintf("%d Hz", c.Frequency)
	}
	if c.Mode != "" {
		if goal != "" {
			goal += " / "
		}
		goal += c.Mode
	}
	if c.Filter > 0 {
		goal += fmt.Sprintf(" / FIL%d", c.Filter)
	}
	return goal
}
func (b *Bench) measureTarget(r *Radio, now time.Time) {
	if !b.activeTarget() {
		return
	}
	c := b.file.Target
	until, _ := time.Parse(time.RFC3339, c.Deadline)
	switch {
	case !r.Connected:
		b.endTarget("warn", "连接中断")
	case r.Reading.TX:
		b.endTarget("warn", "进入 TX，检查中止")
	case !now.Before(until):
		b.endTarget("warn", "60 秒内未连续读到两次目标")
	default:
		if c.Last.Updated == r.Reading.Updated {
			return
		}
		c.Samples++
		c.Last = r.Reading
		if c.matches(c.Last) {
			c.Matches++
		} else {
			c.Matches = 0
		}
		if c.Matches < 2 {
			return
		}
		b.endTarget("pass", "已连续两轮匹配")
	}
	b.save()
}

type ExcursionRequest struct {
	ID, Session  string
	Previous     Reading
	Direction    int
	Confirm, VFO bool
}
type Excursion struct {
	When, Status, Note string
	Original, Target   int64
	Final              Reading
	Checks             []Check
}

func (a *station) excursion(req ExcursionRequest) error {
	b, r := a.bench, a.radio
	if r.ControlGuard != "" {
		return errors.New(r.ControlGuard)
	}
	if !b.live || b.file.ID != req.ID || b.activeTarget() || !r.Connected || r.Session != req.Session || !req.Confirm || !req.VFO || r.Reading.TX || !sameControl(r.Reading, req.Previous) {
		return errors.New("请在当前 RX 验证轮次中确认 VFO 与目标频率，面板观察期间禁用此项")
	}
	if len(b.file.Excursions) >= 50 {
		return errors.New("本轮已完成 50 次频率往返，请另开一轮")
	}
	start := r.Reading
	goal := start.Frequency + int64(req.Direction)*1000
	if !slices.Contains([]int{-1, 1}, req.Direction) || !inRange(start.Frequency) || !inRange(goal) || goal/1e6 != start.Frequency/1e6 {
		return errors.New("仅允许同一 MHz 内的 ±1 kHz 频率往返")
	}
	x := Excursion{When: nowUTC(), Original: start.Frequency, Target: goal, Status: "fail"}
	previous := start
	for i, hz := range []int64{goal, start.Frequency} {
		c := ControlRequest{Session: req.Session, Action: "frequency", Frequency: hz, Confirm: true, Previous: previous}
		oldCheck := r.LastControl
		e := r.control(c)
		if r.LastControl != nil && r.LastControl != oldCheck {
			x.Checks = append(x.Checks, *r.LastControl)
		}
		if !r.Connected {
			b.capture(r, true, e, true)
		}
		if e != nil {
			x.Note = e.Error()
			break
		}
		if !r.Connected || r.Reading.TX || r.Reading.Frequency != hz || r.Reading.Mode != start.Mode || r.Reading.Filter != start.Filter {
			x.Note = "读数、模式或收发状态已变化，未继续控制"
			break
		}
		previous = r.Reading
		if i == 1 {
			x.Status = "pass"
			x.Note = "两次设置、ACK 与回读均一致，原频率已回读确认"
		}
	}
	if x.Status != "pass" {
		x.Note += "。操作已停止，请立即核对并按需手动恢复电台频率"
	}
	x.Final = r.Reading
	entry := fmt.Sprintf("%d Hz → %d Hz → %d Hz · %s", x.Original, x.Target, x.Final.Frequency, x.Note)
	if !r.Connected {
		entry = fmt.Sprintf("%d Hz → %d Hz · 最终状态未知 · %s", x.Original, x.Target, x.Note)
	}
	b.file.Excursions = append(b.file.Excursions, x)
	b.file.test("A04", x.Status, entry)
	if x.Status == "fail" {
		var item *Check
		if len(x.Checks) > 0 {
			item = &x.Checks[len(x.Checks)-1]
		}
		b.file.issue("error", "A04", "控制回读", "频率往返未完成", entry, "优先核对屏幕当前频率。确认没有 TX、其他控制程序或手动调谐", item)
	}
	b.save()
	return nil
}
