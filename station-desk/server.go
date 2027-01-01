package main

import (
	"bytes"
	"crypto/sha256"
	"crypto/subtle"
	"embed"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"runtime"
	"strings"
	"sync"
	"sync/atomic"
	"time"
)

const version = "1.2.6"

//go:embed web/*
var assets embed.FS

type summary struct {
	AppCatalog                       map[string]appDescriptor
	Build, OS, Workspace, BackupHome string
	Demo                             bool
	Radio                            RadioView
	Package                          *PackageView
	Last                             *Result
}
type progressInfo struct {
	Text        string
	Done, Total int
}
type station struct {
	apps                   appWatch
	bench                  *Bench
	mutex                  sync.Mutex
	host, token, workspace string
	data                   *Storage
	radio                  *Radio
	pkg                    *Package
	active                 *Plan
	last                   *Result
	progress               atomic.Pointer[progressInfo]
	lastActivity           atomic.Int64
	detached               atomic.Bool
	pending                atomic.Int64
	stopping               chan struct{}
	closing                atomic.Bool
}

func (a *station) note(s string, n, total int) { a.progress.Store(&progressInfo{s, n, total}) }
func (a *station) changeMode(demo bool) error {
	var sys *Storage
	var err error
	if demo {
		sys, err = mockStorage()
	} else {
		sys, err = realStorage()
	}
	if err != nil {
		return err
	}
	a.dispose()
	a.data = sys
	a.bench = newBench(sys)
	a.pkg = nil
	a.last = nil
	a.active = nil
	a.workspace = nonce()
	a.radio = newRadio(demo)
	if demo {
		e := a.radio.connect(Connection{Address: "A4", Safe: true, Baud: 19200})
		a.bench.capture(a.radio, true, e, true)
		return e
	}
	if e := a.radio.enumerate(); e != nil {
		a.radio.Problem = e.Error()
	}
	return nil
}
func newStation(host string, demo bool) (*station, error) {
	a := &station{host: host, token: nonce() + nonce(), stopping: make(chan struct{})}
	a.lastActivity.Store(time.Now().Unix())
	if e := a.changeMode(demo); e != nil {
		return nil, e
	}
	return a, nil
}
func (a *station) dispose() {
	a.takeScan(true)
	a.apps = appWatch{}
	if a.bench != nil {
		a.bench.finish("会话已结束")
	}
	if a.radio != nil {
		a.radio.stop()
	}
	if a.data != nil {
		a.data.close()
	}
}
func (a *station) status() summary {
	s := summary{AppCatalog: appCatalog, Build: version, OS: runtime.GOOS, Demo: a.data.demo, Radio: a.radio.RadioView, Last: a.last, Workspace: a.workspace, BackupHome: a.data.backups}
	if s.Demo {
		s.BackupHome = "临时模拟目录（退出演示后清理）"
	}
	if a.pkg != nil {
		s.Package = &a.pkg.View
	}
	return s
}
func (a *station) shutdown() {
	if a.closing.CompareAndSwap(false, true) {
		close(a.stopping)
	}
}
func send(w http.ResponseWriter, code int, x any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.WriteHeader(code)
	_ = json.NewEncoder(w).Encode(x)
}
func reject(w http.ResponseWriter, code int, err error) {
	send(w, code, map[string]string{"Error": err.Error()})
}
func binaryBody(w http.ResponseWriter, r *http.Request, max int64) ([]byte, error) {
	if r.ContentLength > max {
		return nil, errors.New("文件过大")
	}
	b, e := io.ReadAll(http.MaxBytesReader(w, r.Body, max))
	if e != nil {
		return nil, errors.New("请求过大或传输不完整")
	}
	return b, nil
}
func decode(w http.ResponseWriter, r *http.Request, dst any) error {
	if !strings.HasPrefix(r.Header.Get("Content-Type"), "application/json") {
		return errors.New("请求需要 JSON")
	}
	b, e := binaryBody(w, r, 128<<10)
	if e != nil {
		return e
	}
	bs := bytes.TrimSpace(b)
	if len(bs) == 0 || bs[0] != '{' || strictJSON(bs, dst) != nil {
		return errors.New("请求内容无效")
	}
	return nil
}
func (a *station) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	h := w.Header()
	h.Set("Cache-Control", "no-store")
	h.Set("Referrer-Policy", "no-referrer")
	h.Set("X-Content-Type-Options", "nosniff")
	h.Set("X-Frame-Options", "DENY")
	h.Set("Cross-Origin-Resource-Policy", "same-origin")
	h.Set("Content-Security-Policy", "default-src 'none'; script-src 'self'; style-src 'self'; font-src 'self'; img-src 'self' data:; connect-src 'self'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
	if r.Host != a.host || r.URL.RawQuery != "" {
		http.Error(w, "invalid host", 403)
		return
	}
	if r.Method == "GET" {
		found, ok := map[string]struct{ File, MIME string }{
			"/":            {"index.html", "text/html; charset=utf-8"},
			"/aprs":        {"aprs25.html", "text/html; charset=utf-8"},
			"/map":         {"map25.html", "text/html; charset=utf-8"},
			"/apps.js":     {"apps.js", "text/javascript; charset=utf-8"},
			"/apps.css":    {"apps.css", "text/css; charset=utf-8"},
			"/app.js":      {"app.js", "text/javascript; charset=utf-8"},
			"/setup.js":    {"setup.js", "text/javascript; charset=utf-8"},
			"/setup.css":   {"setup.css", "text/css; charset=utf-8"},
			"/style.css":   {"style.css", "text/css; charset=utf-8"},
			"/icons.svg":   {"icons.svg", "image/svg+xml"},
			"/station.svg": {"station.svg", "image/svg+xml"},
		}[r.URL.Path]
		if !ok {
			http.NotFound(w, r)
			return
		}
		b, e := assets.ReadFile("web/" + found.File)
		if e != nil {
			http.NotFound(w, r)
			return
		}
		if found.File == "aprs25.html" || found.File == "map25.html" {
			// No session token, network or device APIs in the independent
			// tools. Allow only the embedded script's exact bytes to run.
			_, tail, ok := bytes.Cut(b, []byte("<script>"))
			source, _, closed := bytes.Cut(tail, []byte("</script>"))
			if !ok || !closed || len(source) == 0 {
				http.Error(w, "invalid panel resource", 500)
				return
			}
			hash := sha256.Sum256(bytes.ReplaceAll(source, []byte("\r\n"), []byte("\n")))
			scripts := "'sha256-" + base64.StdEncoding.EncodeToString(hash[:]) + "'"
			worker := "'none'"
			if found.File == "map25.html" {
				worker = "blob:"
				scripts += " 'wasm-unsafe-eval'"
			}
			h.Set("Content-Security-Policy", "default-src 'none'; script-src "+scripts+"; style-src 'unsafe-inline'; font-src data:; img-src data:; worker-src "+worker+"; connect-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
			h.Set("Cross-Origin-Opener-Policy", "same-origin")
			h.Set("Permissions-Policy", "geolocation=(), camera=(), microphone=(), serial=(), usb=()")
		}
		h.Set("Content-Type", found.MIME)
		_, _ = w.Write(b)
		return
	}
	if r.Method != "POST" || !strings.HasPrefix(r.URL.Path, "/api/") || r.Header.Get("Origin") != "http://"+a.host ||
		subtle.ConstantTimeCompare([]byte(r.Header.Get("X-Station-Session")), []byte(a.token)) != 1 {
		reject(w, 403, errors.New("会话无效，请从软件重新打开窗口"))
		return
	}
	if a.closing.Load() {
		reject(w, 503, errors.New("软件正在退出"))
		return
	}
	a.pending.Add(1)
	a.lastActivity.Store(time.Now().Unix())
	defer func() { a.lastActivity.Store(time.Now().Unix()); a.pending.Add(-1) }()
	action := strings.TrimPrefix(r.URL.Path, "/api/")
	if action == "progress" {
		send(w, 200, a.progress.Load())
		return
	}
	a.mutex.Lock()
	defer a.mutex.Unlock()
	if action != "status" && r.Header.Get("X-Station-Workspace") != a.workspace {
		reject(w, 409, errors.New("工作环境已切换，请刷新页面"))
		return
	}
	if a.closing.Load() {
		reject(w, 503, errors.New("软件正在退出"))
		return
	}
	a.detached.Store(action == "detach")
	defer a.progress.Store(nil)
	if r.Context().Err() != nil {
		return
	}
	value, err := a.route(action, w, r)
	if err != nil {
		data := map[string]any{"Error": err.Error()}
		if strings.HasPrefix(action, "radio/") {
			data["Radio"] = a.radio.RadioView
		}
		send(w, 400, data)
		return
	}
	if value != nil {
		send(w, 200, value)
	}
}
func (a *station) route(action string, w http.ResponseWriter, r *http.Request) (any, error) {
	if strings.HasPrefix(action, "apps/") {
		return a.appRoute(action, w, r)
	}
	if strings.HasPrefix(action, "setup/") {
		return a.setupRoute(action, w, r)
	}
	if strings.HasPrefix(action, "bench/screen-") {
		return a.screenRoute(action, w, r)
	}
	if strings.HasPrefix(action, "bench/") {
		return a.benchRoute(action, w, r)
	}
	switch action {
	case "status":
		return a.status(), nil
	case "detach":
		return map[string]bool{"Acknowledged": true}, nil
	case "quit":
		a.bench.finish("软件退出")
		a.radio.stop()
		a.shutdown()
		return map[string]bool{"Stopped": true}, nil
	case "switch":
		var v struct{ Demo, Confirm bool }
		if e := decode(w, r, &v); e != nil {
			return nil, e
		}
		if !v.Confirm {
			return nil, errors.New("请确认切换")
		}
		if v.Demo != a.data.demo {
			if e := a.changeMode(v.Demo); e != nil {
				return nil, e
			}
		}
		return a.status(), nil
	case "radio/scan":
		e := a.radio.enumerate()
		return a.radio.RadioView, e
	case "radio/connect":
		var req Connection
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		a.active = nil
		if a.bench.live {
			return nil, errors.New("请先结束本轮记录再切换目标")
		}
		if a.radio.Connected {
			return nil, errors.New("请先断开已有连接")
		}
		a.bench.watch = nil
		e := a.radio.connect(req)
		if e == nil {
			a.bench.capture(a.radio, true, nil, true)
		} else if a.radio.dialFault != nil {
			a.bench.capture(a.radio, false, e, false)
		}
		return a.radio.RadioView, e
	case "radio/stop":
		a.closeLink()
		return a.radio.RadioView, nil
	case "radio/read", "radio/test":
		e := a.sample(action == "radio/test")
		return a.radio.RadioView, e
	case "radio/control":
		if a.bench.activeTarget() {
			return nil, errors.New("正在观察面板响应，电脑控制已暂时锁定")
		}
		var req ControlRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		was := a.radio.Connected
		prev := a.radio.LastControl
		e := a.radio.control(req)
		if a.radio.LastControl != nil && a.radio.LastControl != prev {
			a.bench.control(req, *a.radio.LastControl)
		}
		if was && !a.radio.Connected {
			a.bench.capture(a.radio, true, e, true)
		}
		return a.radio.RadioView, e
	case "package/open":
		name, e := url.PathUnescape(r.Header.Get("X-File-Name"))
		if e != nil {
			return nil, errors.New("文件名格式不支持")
		}
		a.note("读取所选文件", 0, 1)
		raw, e := binaryBody(w, r, maxUpload)
		if e != nil {
			return nil, e
		}
		a.note("校验包内容和校验值", 0, 1)
		p, e := readBundle(name, raw)
		if e != nil {
			return nil, e
		}
		a.pkg = p
		a.active = nil
		return p.View, nil
	case "package/sample":
		if !a.data.demo {
			return nil, errors.New("示例仅限演练模式")
		}
		a.pkg = demoDAT()
		a.active = nil
		return a.pkg.View, nil
	case "package/close":
		a.pkg = nil
		a.active = nil
		return map[string]bool{"Closed": true}, nil
	case "package/record":
		if a.pkg == nil || a.pkg.View.Kind != "stock" {
			return nil, errors.New("请先导入对应的原厂文件")
		}
		raw, e := binaryBody(w, r, 16384)
		if e != nil {
			return nil, e
		}
		if e = a.pkg.loadProject(raw); e != nil {
			return nil, e
		}
		a.active = nil
		return a.pkg.View, nil
	case "package/edit":
		var req EditRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		a.note("复核可编辑字段", 0, 1)
		p, e := a.pkg.edit(req)
		if e != nil {
			return nil, e
		}
		a.active = nil
		a.pkg = p
		return p.View, nil
	case "package/export", "package/report":
		var req struct{ ID string }
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		if a.pkg == nil || a.pkg.View.ID != req.ID {
			return nil, errors.New("请重新选择固件包")
		}
		name := "IC705-Inspection.json"
		data := pretty(a.pkg.View)
		if action == "package/export" {
			a.note("生成并重新打开校验副本", 0, 1)
			var err error
			data, name, err = a.pkg.output()
			if err != nil {
				return nil, err
			}
		}
		w.Header().Set("Content-Type", "application/octet-stream")
		w.Header().Set("Content-Disposition", fmt.Sprintf(`attachment; filename="%s"`, name))
		w.Header().Set("X-Download-Name", name)
		w.Header().Set("Content-Length", fmt.Sprint(len(data)))
		_, _ = w.Write(data)
		return nil, nil
	case "card/list":
		a.note("扫描可移动磁盘", 0, 1)
		vols, e := a.data.volumes()
		if e != nil {
			return nil, e
		}
		cards := []Card{}
		for i, v := range vols {
			a.note("核对 "+v.Drive, i, len(vols))
			cards = append(cards, inspectVolume(v, a.pkg))
		}
		return struct {
			Cards   []Card
			Backups []Backup
			Last    *Result
		}{cards, a.data.history(), a.last}, nil
	case "card/plan", "card/run":
		if !a.data.demo && (a.radio.Connected || a.radio.Auto) {
			return nil, errors.New("请先停止串口连接和自动查找，电台正常关机后取卡")
		}
		if action == "card/plan" {
			var req PlanRequest
			if e := decode(w, r, &req); e != nil {
				return nil, e
			}
			a.note("核对目标卡与待写文件", 0, 1)
			a.active = nil
			source, e := a.planPackage(&req)
			if e != nil {
				return nil, e
			}
			p, e := a.data.prepare(req, source)
			if e == nil && !p.Noop {
				a.active = p
			}
			return p, e
		}
		var c Confirmation
		if e := decode(w, r, &c); e != nil {
			return nil, e
		}
		plan := a.active
		a.active = nil
		if plan == nil || c.ID != plan.ID || c.Phrase != plan.Phrase || !c.Confirm || !c.Ready {
			return nil, errors.New("核对码不符或操作已失效，请重新预检")
		}
		req := plan.req
		source, e := a.planPackage(&req)
		if e != nil {
			return nil, e
		}
		a.invalidateApps()
		a.apps.last = nil
		res, e := a.data.execute(plan, c, source, a.note)
		if e != nil {
			return nil, e
		}
		a.last = res
		return res, nil
	default:
		return nil, errors.New("未知操作")
	}
}
