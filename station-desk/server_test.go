package main

import (
	"bytes"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"strings"
	"sync"
	"testing"
)

func req(a *station, name string, data []byte) *http.Request {
	r := httptest.NewRequest("POST", "http://"+a.host+"/api/"+name, bytes.NewReader(data))
	r.Header.Set("X-Station-Workspace", a.workspace)
	r.Header.Set("X-Station-Session", a.token)
	r.Header.Set("Origin", "http://"+a.host)
	r.Header.Set("Content-Type", "application/json")
	return r
}
func call(a *station, r *http.Request) *httptest.ResponseRecorder {
	w := httptest.NewRecorder()
	a.ServeHTTP(w, r)
	return w
}
func requestOK(t *testing.T, a *station, name string, v any) []byte {
	t.Helper()
	r := req(a, name, pretty(v))
	w := call(a, r)
	if w.Code != 200 {
		t.Fatalf("%s %d: %s", name, w.Code, w.Body.String())
	}
	return w.Body.Bytes()
}
func TestLocalIsolation(t *testing.T) {
	a := demoStation(t)
	for _, field := range []string{"origin", "host", "session", "workspace", "method"} {
		r := req(a, "radio/stop", []byte("{}"))
		switch field {
		case "origin":
			r.Header.Set("Origin", "https://unrelated.invalid")
		case "host":
			r.Host = "unrelated.invalid"
		case "session":
			r.Header.Del("X-Station-Session")
		case "workspace":
			r.Header.Set("X-Station-Workspace", "previous")
		case "method":
			r.Method = "GET"
		}
		if w := call(a, r); w.Code < 400 || !a.radio.Connected {
			t.Fatal(field, w.Code)
		}
	}
	for _, route := range []string{"radio/send", "radio/command", "radio/tx", "card/delete", "package/patch", "bench/console"} {
		if w := call(a, req(a, route, []byte("{}"))); w.Code < 400 {
			t.Fatal("unexpected route", route)
		}
	}
	for _, input := range []string{`{"Session":"s","Cmd":"anything"}`, "{}{}", "null", "[]", "not-json", strings.Repeat("0", 180000)} {
		if w := call(a, req(a, "radio/control", []byte(input))); w.Code < 400 {
			t.Fatal("invalid request")
		}
	}
	for _, name := range []string{"/aprs", "/map", "/", "/app.js", "/icons.svg", "/style.css", "/station.svg"} {
		rr := call(a, httptest.NewRequest("GET", "http://"+a.host+name, nil))
		if name == "/map" || name == "/aprs" {
			policy := rr.Header().Get("Content-Security-Policy")
			if !strings.Contains(policy, "script-src 'sha256-") || !strings.Contains(policy, "connect-src 'none'") || strings.Contains(policy, "'self'") || strings.Contains(policy, "'unsafe-eval'") || strings.Contains(rr.Body.String(), "X-Station-Session") || (name == "/map") != strings.Contains(policy, "worker-src blob:") {
				t.Fatal("bad panel isolation", name)
			}
		}
		if rr.Code != 200 || rr.Header().Get("Content-Security-Policy") == "" || strings.Contains(rr.Body.String(), a.token) {
			t.Fatal(name)
		}
	}
	if w := call(a, httptest.NewRequest("GET", "http://"+a.host+"/reference/FUSION-SHA256.json", nil)); w.Code != 404 {
		t.Fatal("resource leak")
	}
	r := req(a, "package/open", []byte("tiny"))
	r.ContentLength = maxUpload + 1
	r.Header.Set("X-File-Name", url.PathEscape("705E140.dat"))
	if w := call(a, r); w.Code == 200 {
		t.Fatal("bad length")
	}
	requestOK(t, a, "package/sample", nil)
	old := req(a, "card/run", []byte("{}"))
	demoDir := a.data.directory
	requestOK(t, a, "switch", map[string]bool{"Demo": false, "Confirm": true})
	if a.radio.Connected || a.pkg != nil || a.data.demo || a.radio.Auto || a.bench.watch != nil {
		t.Fatal("demo state escaped to hardware mode")
	}
	if _, err := os.Stat(demoDir); !os.IsNotExist(err) {
		t.Fatal("demo files retained")
	}
	if call(a, old).Code != 409 {
		t.Fatal("workspace replay")
	}
	if call(a, req(a, "package/sample", []byte("{}"))).Code != 400 || call(a, req(a, "bench/simulate", []byte(`{"Fault":"tx"}`))).Code != 400 {
		t.Fatal("mock available outside demonstration")
	}
}
func TestOneUseCardConfirmation(t *testing.T) {
	a := demoStation(t)
	requestOK(t, a, "package/sample", nil)
	p := Plan{}
	must(t, json.Unmarshal(requestOK(t, a, "card/plan", PlanRequest{VolumeID: "SIM-1", PackageID: a.pkg.View.ID, Region: "E", Action: "stage"}), &p))
	c := confirm(&p)
	requestOK(t, a, "card/run", c)
	if call(a, req(a, "card/run", pretty(c))).Code != 400 {
		t.Fatal("plan reused")
	}
	if len(a.data.history()) != 1 {
		t.Fatal("duplicate receipts")
	}
}
func TestConcurrency(t *testing.T) {
	a := demoStation(t)
	requestOK(t, a, "bench/start", StartRequest{Title: "Concurrent", Version: "A", Session: a.radio.Session})
	var g sync.WaitGroup
	for i := range 12 {
		g.Add(1)
		go func() {
			defer g.Done()
			if i%3 == 0 {
				a.tick()
				return
			}
			action := "bench/status"
			if i%3 == 2 {
				action = "progress"
			}
			if w := call(a, req(a, action, []byte("{}"))); w.Code != 200 {
				t.Errorf("%v", w.Code)
			}
		}()
	}
	g.Wait()
	requestOK(t, a, "bench/end", nil)
	if a.bench.file.Cycles != 5 {
		t.Fatal(a.bench.file.Cycles)
	}
}
