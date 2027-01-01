package main

import (
	"errors"
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"time"
)

// The normal HTTP lock protects state changes; slow removable-drive reads run
// outside it. One immutable snapshot is published only after the scan ends.
type appBatch struct {
	Cards []AppCard
	Error string
}
type appScanJob struct {
	result chan appBatch
	deep   atomic.Bool
}
type appWatch struct {
	batch appBatch
	job   *appScanJob
	last  *AppReceipt
	next  time.Time
}
type appView struct {
	Cards        []AppCard
	Error        string
	Scanning     bool
	Last         *AppReceipt
	DemoInserted bool
}

func (a *station) takeScan(wait bool) {
	w := &a.apps
	if w.job == nil {
		return
	}
	if wait {
		w.batch = <-w.job.result
	} else {
		select {
		case w.batch = <-w.job.result:
		default:
			return
		}
	}
	w.job = nil
}

// Directory stamps make external additions/removals discoverable without
// rereading 32 MiB on every poll. An explicit rescan always rehashes everything.
func appStamp(v Volume) string {
	if !strings.EqualFold(v.FS, "FAT32") || v.Total == 0 || v.Total > 32<<30 {
		return "not-media"
	}
	d, e := openDisk(v.dir)
	if e != nil {
		return "error"
	}
	defer d.Close()
	stamp := fmt.Sprint(v.Free)
	for _, rel := range []string{cardDir, cardDir + "/APPS", bootFile, mainFile} {
		f, e := d.info(rel)
		if e != nil {
			return "error"
		}
		if f == nil {
			stamp += "/-"
			continue
		}
		stamp += fmt.Sprintf("/%d-%d", f.ModTime().UnixNano(), f.Size())
	}
	return stamp
}

func (s *Storage) appInventory(previous []AppCard, job *appScanJob, progress Progress) appBatch {
	out := appBatch{Cards: []AppCard{}}
	drives, e := s.volumes()
	if e != nil {
		out.Error = "未能读取可移动磁盘列表，请检查读卡器后重试"
		return out
	}
	for _, v := range drives {
		if v.Demo != s.demo || v.ID == "" || v.Key == "" {
			continue
		}
		stamp := appStamp(v)
		var cached *AppCard
		for i := range previous {
			c := &previous[i]
			if sameVolume(c.Volume, v) && stamp == c.stamp && c.State != "error" && stamp != "error" {
				cached = c
				break
			}
		}
		if cached != nil {
			out.Cards = append(out.Cards, *cached)
			continue
		}
		if job != nil {
			job.deep.Store(true)
		}
		c := probeAppCard(v, progress)
		c.stamp = stamp
		if c.State == "missing" || c.State == "complete" {
			if err := s.sameCard(v); err != nil {
				c.Ticket = ""
				c.State = "error"
				c.Note = err.Error()
			}
		}
		out.Cards = append(out.Cards, c)
	}
	return out
}
func (a *station) pollApps() {
	a.takeScan(false)
	w := &a.apps
	if w.job != nil || time.Now().Before(w.next) || a.closing.Load() {
		return
	}
	job := &appScanJob{result: make(chan appBatch, 1)}
	old, s := w.batch.Cards, a.data
	w.job = job
	w.next = time.Now().Add(1800 * time.Millisecond)
	go func() { job.result <- s.appInventory(old, job, noProgress) }()
}
func (a *station) appPulse() {
	a.mutex.Lock()
	defer a.mutex.Unlock()
	a.pollApps()
}
func (a *station) appView() appView {
	a.takeScan(false)
	w := &a.apps
	return appView{Cards: w.batch.Cards, Error: w.batch.Error, Last: w.last, DemoInserted: a.data.demo && a.data.demoApps != nil,
		Scanning: w.job != nil && (w.batch.Cards == nil || w.job.deep.Load())}
}
func (a *station) appRescan() appView {
	a.takeScan(true)
	a.apps.batch = a.data.appInventory(nil, nil, a.note)
	a.apps.next = time.Now().Add(1800 * time.Millisecond)
	return a.appView()
}
func (a *station) invalidateApps() {
	a.takeScan(true)
	a.apps.batch = appBatch{}
	a.apps.next = time.Time{}
}

// Demo runs the same scanner and commit code on an isolated, synthetic card
// under the existing temporary desk workspace. No user-supplied path or data.
func (s *Storage) demoInsertAppCard(kind string) error {
	if !s.demo || !strings.HasPrefix(filepath.Base(s.directory), "IC705-Desk-Sim-") {
		return errors.New("只允许在演练工作区插入模拟卡")
	}
	if kind == "eject" {
		if s.demoApps == nil {
			return nil
		}
		v := s.demoApps
		if !v.Demo || filepath.Dir(v.dir) != s.directory || !strings.HasPrefix(filepath.Base(v.dir), "APPS-SIM-") {
			return errors.New("无效模拟介质")
		}
		s.demoApps = nil
		return os.RemoveAll(v.dir)
	}
	if kind != "two" && kind != "empty" && kind != "changed" {
		return errors.New("未知的演练卡")
	}
	if s.demoApps != nil {
		return errors.New("请先弹出上一张演练卡")
	}
	src, e := s.appPackage()
	if e != nil {
		return e
	}
	dir, e := os.MkdirTemp(s.directory, "APPS-SIM-")
	if e != nil {
		return e
	}
	defer func() {
		if s.demoApps == nil {
			_ = os.RemoveAll(dir)
		}
	}()
	for _, rel := range keys(src.data) {
		if isApp(rel) && (kind == "empty" || rel == appDir+"RTTY.BIN" || rel == appDir+"ACARS.BIN") {
			continue
		}
		body := src.data[rel]
		if kind == "changed" && rel == appDir+"PSK.BIN" {
			body = []byte("DEMO BAD APP")
		}
		file := filepath.Join(dir, rel)
		if e = os.MkdirAll(filepath.Dir(file), 0700); e != nil {
			return e
		}
		if e = os.WriteFile(file, body, 0600); e != nil {
			return e
		}
	}
	s.demoApps = &Volume{ID: "SIM-3", Key: "SIM-3", Drive: "SIM-3", Label: "P2.5 演练卡", FS: "FAT32", Free: 4 << 30, Total: 16 << 30, Demo: true, dir: dir}
	return nil
}

func (a *station) appRoute(action string, w http.ResponseWriter, r *http.Request) (any, error) {
	switch action {
	case "apps/status":
		a.pollApps()
		return a.appView(), nil
	case "apps/rescan":
		return a.appRescan(), nil
	case "apps/demo":
		if !a.data.demo {
			return nil, errors.New("仅演练环境可用")
		}
		var req struct{ Kind string }
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		a.takeScan(true)
		if e := a.data.demoInsertAppCard(req.Kind); e != nil {
			return nil, e
		}
		a.active = nil
		a.apps = appWatch{}
		a.pollApps()
		return a.appView(), nil
	case "apps/repair":
		var req AppRepairRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		if !a.data.demo && (a.radio.Connected || a.radio.Auto) {
			return nil, errors.New("先停止串口连接和自动查找，确认电台已关机取卡")
		}
		a.takeScan(true)
		var selected *AppCard
		for i := range a.apps.batch.Cards {
			v := &a.apps.batch.Cards[i]
			if req.VolumeID == v.ID && req.Ticket != "" && req.Ticket == v.Ticket {
				if selected != nil {
					return nil, errors.New("检测到重复的卷标识，已停止")
				}
				selected = v
			}
		}
		if selected == nil {
			return nil, errors.New("检测结果已失效或介质已更换，请重新检测")
		}
		a.active = nil
		previous := a.apps.batch.Cards
		a.apps.batch = appBatch{}
		result, e := a.data.repairApps(*selected, a.note)
		if e != nil && result == nil {
			result = &AppReceipt{CardKey: selected.Key, Drive: selected.Drive, VolumeID: selected.ID, Label: selected.Label, When: nowUTC(), Build: version, Demo: a.data.demo, Message: e.Error(), Added: []string{}}
		}
		a.apps.last = result
		// Preserve the verified read-back. Re-reading the entire card again
		// here would keep a slow reader busy after completion.
		if e != nil {
			a.appRescan()
			return nil, errors.New(result.Message)
		}
		*selected = result.after
		a.apps.batch = appBatch{Cards: previous}
		a.apps.next = time.Time{}
		a.pollApps()
		return a.appView(), nil
	}
	return nil, errors.New("未知的补件操作")
}
