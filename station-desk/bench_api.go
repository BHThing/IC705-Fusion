package main

import (
	"errors"
	"fmt"
	"net/http"
	"net/url"
)

func (a *station) benchRoute(action string, w http.ResponseWriter, r *http.Request) (any, error) {
	b := a.bench
	rr := a.radio
	switch action {
	case "bench/status":
	case "bench/versions":
		var req VersionRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		return b.versions(req)
	case "bench/panel":
		var req ChallengeRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		if e := b.beginTarget(rr, req); e != nil {
			return nil, e
		}
	case "bench/cancel-panel":
		b.endTarget("cancelled", "操作员取消")
		b.save()
	case "bench/step":
		var req ExcursionRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		a.note("检查收发状态和设置回读", 0, 1)
		if e := a.excursion(req); e != nil {
			return nil, e
		}
	case "bench/start":
		var req StartRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		if e := b.start(rr, a.pkg, req); e != nil {
			return nil, e
		}
		a.note("读取五项基本状态与扩展仪表", 0, 1)
		_ = a.sample(true)
		b.save()
	case "bench/end":
		b.finish("人工结束")
	case "bench/save":
		b.save()
	case "bench/note":
		var req NoteRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		if b.file == nil {
			return nil, errors.New("请先创建测试记录")
		}
		if e := b.file.note(req); e != nil {
			return nil, e
		}
		b.save()
	case "bench/simulate":
		var req struct{ Fault string }
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		if e := a.simulation(req.Fault); e != nil {
			return nil, e
		}
	case "bench/p2":
		var req OpenP2
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		a.note("核对 P2.2 标识，检查接收 DSP", 0, 1)
		if e := rr.startConsole(req, a.data.demo); e != nil {
			return nil, e
		}
		b.each(func(x *Run) { x.observeP2(*rr.P2) })
	case "bench/label":
		var req struct{ Session string }
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		a.note("读取并校验 P2.2 卡内发布标题", 0, 1)
		if e := rr.readLabel(req.Session); e != nil {
			if rr.ConsoleError != "" {
				b.consoleFault(e)
			}
			return nil, e
		}
		b.each(func(x *Run) { x.observeP2(*rr.P2) })
	case "bench/unlink":
		rr.endConsole()
		rr.ConsoleError = ""
	case "bench/probe":
		if !rr.Connected || rr.console == nil || rr.Reading.TX {
			return nil, errors.New("需要在 RX 状态连接 P2.2 诊断口")
		}
		if e := rr.probe(true, true); e != nil {
			b.consoleFault(e)
			return nil, e
		}
		b.each(func(x *Run) { x.observeP2(*rr.P2) })
	case "bench/list":
		return b.list(), nil
	case "bench/read", "bench/export", "bench/compare":
		var req struct{ ID, Base string }
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		x, e := b.read(req.ID)
		if e != nil {
			return nil, e
		}
		if action == "bench/read" {
			return x, nil
		}
		var c *Comparison
		if req.Base != "" {
			z, e := b.read(req.Base)
			if e != nil {
				return nil, e
			}
			cmp, e := compare(z, x)
			if e != nil {
				return nil, e
			}
			c = &cmp
		}
		if action == "bench/compare" {
			if c == nil {
				return nil, errors.New("请选择参照报告")
			}
			return c, nil
		}
		data, e := reportArchive(x, c)
		if e != nil {
			return nil, e
		}
		name := "IC705-Run-" + x.ID + ".zip"
		w.Header().Set("Content-Type", "application/zip")
		w.Header().Set("Content-Disposition", fmt.Sprintf(`attachment; filename="%s"`, name))
		w.Header().Set("X-Download-Name", name)
		w.Header().Set("Content-Length", fmt.Sprint(len(data)))
		_, _ = w.Write(data)
		return nil, nil
	case "bench/log-sd", "bench/log-file":
		var log LogSummary
		if action == "bench/log-sd" {
			var req struct{ VolumeID string }
			if e := decode(w, r, &req); e != nil {
				return nil, e
			}
			x, e := a.data.scanLogs(req.VolumeID)
			if e != nil {
				return nil, e
			}
			log = x
		} else {
			name, e := url.PathUnescape(r.Header.Get("X-File-Name"))
			if e != nil {
				return nil, e
			}
			raw, e := binaryBody(w, r, 1<<20)
			if e != nil {
				return nil, e
			}
			if e = log.addFile(name, raw); e != nil {
				return nil, e
			}
		}
		b.logs = &log
		return log, nil
	case "bench/log-attach":
		var req struct{ ID string }
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		if b.file == nil || b.file.ID != req.ID || b.logs == nil {
			return nil, errors.New("请先选择本轮记录和对应日志")
		}
		b.file.Logs = b.logs
		b.file.Updated = nowUTC()
		b.save()
	default:
		return nil, errors.New("未知的验证操作")
	}
	return b.status(rr), nil
}
