package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"os"
	"path/filepath"
	"runtime"
	"slices"
	"strings"
	"testing"
	"time"
)

func appFixture(t *testing.T, kind string) (*station, *Package, Volume) {
	t.Helper()
	a := demoStation(t)
	src := packageFixture(t, "SDZIP")
	a.data.appSource = func() (*Package, error) { return src, nil }
	must(t, a.data.demoInsertAppCard(kind))
	return a, src, *a.data.demoApps
}
func observeApps(t *testing.T, a *station) appView {
	t.Helper()
	a.apps.next = time.Time{}
	a.appPulse()
	a.takeScan(true)
	return a.appView()
}
func appReport(t *testing.T, a *station, id string) AppCard {
	t.Helper()
	for _, card := range observeApps(t, a).Cards {
		if card.ID == id {
			return card
		}
	}
	t.Fatal("no app report for ", id)
	return AppCard{}
}
func TestAppCatalogMatchesAllReleasePaths(t *testing.T) {
	count := 0
	for rel := range base.Files {
		if isApp(rel) {
			name := strings.TrimPrefix(rel, appDir)
			c, ok := appCatalog[name]
			if !ok || c.Title == "" || c.Bytes == 0 {
				t.Fatal(name)
			}
			count++
		}
	}
	if count != 42 {
		t.Fatal(count)
	}
}
func TestAppRepairAutoDetectAndAddOnly(t *testing.T) {
	for _, kind := range []string{"two", "empty"} {
		t.Run(kind, func(t *testing.T) {
			a, src, v := appFixture(t, kind)
			for _, name := range []string{"IC-705/Picture/me.jpg", "IC-705/LOG.TXT", "SHACKBOX/CONFIG/mine.json", "IC-705/Settings/x.icf"} {
				name = filepath.Join(v.dir, name)
				must(t, os.MkdirAll(filepath.Dir(name), 0700))
				must(t, os.WriteFile(name, []byte("keep"), 0600))
			}
			seen := appReport(t, a, v.ID)
			want := 2
			if kind == "empty" {
				want = 42
			}
			if seen.Ticket == "" || seen.State != "missing" || len(seen.Missing) != want || seen.Core != 6 || seen.Apps+want != 42 {
				t.Fatalf("%+v", seen)
			}
			if kind == "empty" {
				if _, e := os.Stat(filepath.Join(v.dir, cardDir, "APPS")); !os.IsNotExist(e) {
					t.Fatal("scan created APPS")
				}
			}
			if fresh := appReport(t, a, v.ID); fresh.Ticket != seen.Ticket {
				t.Fatal("constant re-audit")
			}
			// The metadata editor and any preflight plan cannot supply the source.
			a.pkg = demoDAT()
			pkg := a.pkg
			a.active = &Plan{}
			for _, bad := range []any{
				AppRepairRequest{"SIM-2", seen.Ticket}, AppRepairRequest{v.ID, ""},
				map[string]any{"VolumeID": v.ID, "Ticket": seen.Ticket, "Path": "IC-705/APP.BIN"},
				map[string]any{"VolumeID": v.ID, "Ticket": seen.Ticket, "Files": []string{"BOOT.BIN"}},
			} {
				if w := call(a, req(a, "apps/repair", pretty(bad))); w.Code < 400 {
					t.Fatal("bad request accepted")
				}
			}
			for _, f := range seen.Missing {
				if _, e := os.Stat(filepath.Join(v.dir, appDir, f)); !os.IsNotExist(e) {
					t.Fatal("automatic writes")
				}
			}
			writes := []string{}
			a.data.beforeWrite = func(rel string) error {
				writes = append(writes, strings.TrimPrefix(rel, appDir))
				if !isApp(rel) {
					t.Fatal("core write")
				}
				return nil
			}
			r := AppRepairRequest{v.ID, seen.Ticket}
			var out appView
			must(t, json.Unmarshal(requestOK(t, a, "apps/repair", r), &out))
			if a.pkg != pkg || a.active != nil || out.Last == nil || !out.Last.Verified || out.Last.Matched != 48 ||
				!slices.Equal(out.Last.Added, seen.Missing) || !slices.Equal(writes, seen.Missing) {
				t.Fatal("wrong write set", writes, out.Last)
			}
			if w := call(a, req(a, "apps/repair", pretty(r))); w.Code < 400 {
				t.Fatal("replayed ticket")
			}
			after := appReport(t, a, v.ID)
			if after.State != "complete" || len(after.Missing) != 0 || after.Ticket != "" {
				t.Fatal(after)
			}
			for path, body := range src.data {
				b, e := os.ReadFile(filepath.Join(v.dir, path))
				must(t, e)
				if !bytes.Equal(b, body) {
					t.Fatal(path)
				}
			}
			for _, name := range []string{"IC-705/Picture/me.jpg", "IC-705/LOG.TXT", "SHACKBOX/CONFIG/mine.json", "IC-705/Settings/x.icf"} {
				b, e := os.ReadFile(filepath.Join(v.dir, name))
				must(t, e)
				if string(b) != "keep" {
					t.Fatal("personal data changed")
				}
			}
			for _, card := range []string{"SIM-1", "SIM-2"} {
				if _, e := os.Stat(filepath.Join(a.data.directory, card, appDir)); !os.IsNotExist(e) {
					t.Fatal("wrong volume")
				}
			}
			if f, e := filepath.Glob(filepath.Join(v.dir, appDir, "*.TMP")); e != nil || len(f) > 0 {
				t.Fatal(f, e)
			}
			requestOK(t, a, "apps/demo", map[string]string{"Kind": "eject"})
			if len(observeApps(t, a).Cards) != 2 {
				t.Fatal("removal not seen")
			}
		})
	}
}
func TestAppRepairInterruptionAndRetry(t *testing.T) {
	a, _, v := appFixture(t, "two")
	first := appReport(t, a, v.ID)
	a.data.beforeWrite = func(rel string) error {
		if strings.HasSuffix(rel, "RTTY.BIN") {
			return errors.New("模拟移除")
		}
		return nil
	}
	w := call(a, req(a, "apps/repair", pretty(AppRepairRequest{v.ID, first.Ticket})))
	if w.Code < 400 || !strings.Contains(w.Body.String(), "已回读 1") || a.apps.last.Verified {
		t.Fatal(w.Code, w.Body.String())
	}
	again := appReport(t, a, v.ID)
	if again.Apps != 41 || !slices.Equal(again.Missing, []string{"RTTY.BIN"}) || again.Ticket == first.Ticket {
		t.Fatal(again)
	}
	a.data.beforeWrite = nil
	requestOK(t, a, "apps/repair", AppRepairRequest{v.ID, again.Ticket})
	if !a.apps.last.Verified || a.apps.last.Matched != 48 || len(a.apps.last.Added) != 1 {
		t.Fatal(a.apps.last)
	}
}
func TestAppRepairBlocksChangesAndReplays(t *testing.T) {
	a, src, v := appFixture(t, "two")
	s := a.data
	report := appReport(t, a, v.ID)
	write := func(rel string, b []byte) { must(t, os.WriteFile(filepath.Join(v.dir, rel), b, 0600)) }
	remove := func(rel string) { must(t, os.Remove(filepath.Join(v.dir, rel))) }
	blocked := func() {
		t.Helper()
		c := probeAppCard(*s.demoApps, noProgress)
		if c.State == "missing" || c.Ticket != "" {
			t.Fatal("unexpected ticket", c)
		}
		if _, e := s.repairApps(report, noProgress); e == nil {
			t.Fatal("unexpected write")
		}
	}
	for _, k := range []string{mainFile, bootFile, langFile, cardDir + "/WORLD.MAP", "IC-705/APPS/PSK.BIN"} {
		body := slices.Clone(src.data[k])
		body[len(body)/2] ^= 1
		write(k, body)
		blocked()
		write(k, src.data[k])
	}
	for _, k := range []string{offFile, holdFile, cardDir + "/705E140.DAT", cardDir + "/RTTY.BIN", appDir + "RTTY.BIN"} {
		write(k, []byte{})
		blocked()
		remove(k)
	}
	s.demoApps.Free = 0
	blocked()
	*s.demoApps = v
	s.demoApps.FS = "exFAT"
	blocked()
	*s.demoApps = v
	s.demoApps.Total = 64 << 30
	blocked()
	*s.demoApps = v
	s.demoApps.Key = "different"
	if _, e := s.repairApps(report, noProgress); e == nil {
		t.Fatal("swapped card")
	}
	*s.demoApps = v
	if runtime.GOOS != "windows" {
		must(t, os.Symlink(filepath.Join(v.dir, mainFile), filepath.Join(v.dir, appDir, "RTTY.BIN")))
		blocked()
		remove(appDir + "RTTY.BIN")
	}
	// A changed source, even with its old description, is not trusted.
	src.data[appDir+"RTTY.BIN"][700] ^= 1
	if _, e := s.repairApps(report, noProgress); e == nil {
		t.Fatal("tampered source accepted")
	}
	src.data[appDir+"RTTY.BIN"][700] ^= 1
	d, e := openDisk(v.dir)
	must(t, e)
	defer d.Close()
	if d.publishNewApp(mainFile, src.data[mainFile], func() error { return nil }) == nil {
		t.Fatal("core accepted")
	}
	// Simulate a competing file appearing after we have written the temp file.
	checks := 0
	e = d.publishNewApp(appDir+"RTTY.BIN", src.data[appDir+"RTTY.BIN"], func() error {
		checks++
		if checks == 2 {
			write(appDir+"RTTY.BIN", []byte("do not overwrite"))
		}
		return nil
	})
	if e == nil || checks != 2 {
		t.Fatal("exclusive commit", e, checks)
	}
	b, e := d.read(appDir + "RTTY.BIN")
	must(t, e)
	if string(b) != "do not overwrite" {
		t.Fatal("overwritten")
	}
}
func TestAppRepairNeverTargetsOtherCard(t *testing.T) {
	a, _, v := appFixture(t, "two")
	seen := appReport(t, a, v.ID)
	a.data.beforeWrite = func(rel string) error {
		a.data.demoApps.Key = "NEW"
		return nil
	}
	if _, e := a.data.repairApps(seen, noProgress); e == nil {
		t.Fatal("media identity change ignored")
	}
	a.data.demoApps.Key = v.Key
	a.data.beforeWrite = nil
	report := appReport(t, a, v.ID)
	if report.Apps != 40 {
		t.Fatal(report)
	}
	// A card could be completed by hand between observation and clicking.
	must(t, os.WriteFile(filepath.Join(v.dir, appDir, "ACARS.BIN"), []byte("already here"), 0600))
	if _, e := a.data.repairApps(seen, noProgress); e == nil {
		t.Fatal("replaced existing data")
	}
	if w := call(a, req(a, "apps/repair", pretty(AppRepairRequest{v.ID, seen.Ticket}))); w.Code < 400 {
		t.Fatal("stale request")
	}
}
func TestAppWatchDoesNotHoldRadioLock(t *testing.T) {
	a := demoStation(t)
	done := make(chan struct{})
	started := make(chan bool, 1)
	a.data.volumes = func() ([]Volume, error) {
		started <- true
		<-done
		return nil, nil
	}
	a.appPulse()
	<-started
	response := make(chan int, 1)
	go func() { response <- call(a, req(a, "status", []byte("{}"))).Code }()
	select {
	case code := <-response:
		close(done)
		if code != 200 {
			t.Fatal(code)
		}
	case <-time.After(1500 * time.Millisecond):
		close(done)
		t.Fatal("background reader blocked radio")
	}
	a.takeScan(true)
}

// Exercise the production interlocks without enumerating any physical devices.
// The mock card and the backed-up volume supplier are private to the test.
func TestAppPhysicalInterlocksOnTemporaryCard(t *testing.T) {
	a, _, v := appFixture(t, "two")
	s := a.data
	enumerator := s.volumes
	a.radio.stop()
	s.demo = false
	v.Demo, v.Drive, v.ID, v.Key = false, "I:", "I:ABCDEF01", "SD-ABCDEF01"
	s.volumes = func() ([]Volume, error) { return []Volume{v}, nil }
	defer func() { a.takeScan(true); s.demo = true; s.volumes = enumerator }()
	found := appReport(t, a, v.ID)
	if found.Ticket == "" || found.Demo || len(found.Missing) != 2 {
		t.Fatal(found)
	}
	reqBody := AppRepairRequest{found.ID, found.Ticket}
	for _, state := range []struct{ on, auto bool }{{true, false}, {false, true}, {true, true}} {
		a.radio.Connected, a.radio.Auto = state.on, state.auto
		if resp := call(a, req(a, "apps/repair", pretty(reqBody))); resp.Code != 400 || !strings.Contains(resp.Body.String(), "停止串口") {
			t.Fatal("missing interlock", resp.Code)
		}
	}
	a.radio.Connected, a.radio.Auto = false, false
	if w := call(a, req(a, "apps/demo", pretty(map[string]string{"Kind": "two"}))); w.Code != 400 {
		t.Fatal("demo insertion in production")
	}
	if runtime.GOOS == "windows" {
		release, err := claimCard(v.Key)
		must(t, err)
		resp := call(a, req(a, "apps/repair", pretty(reqBody)))
		release()
		if resp.Code != 400 || !strings.Contains(resp.Body.String(), "另一窗口") {
			t.Fatal("second writer", resp.Code)
		}
		found = appReport(t, a, v.ID)
		reqBody.Ticket = found.Ticket
	}
	for _, name := range found.Missing {
		if _, e := os.Stat(filepath.Join(v.dir, appDir, name)); !os.IsNotExist(e) {
			t.Fatal("unexpected write", name)
		}
	}
	var resp appView
	must(t, json.Unmarshal(requestOK(t, a, "apps/repair", reqBody), &resp))
	if resp.Last == nil || !resp.Last.Verified || resp.Last.Demo || resp.Last.CardKey != v.Key || len(resp.Last.FileSHA256) != 2 {
		t.Fatal("report", resp.Last)
	}
	for _, name := range []string{"ACARS.BIN", "RTTY.BIN"} {
		if resp.Last.FileSHA256[appDir+name] != base.Files[appDir+name] {
			t.Fatal("wrong receipt", name)
		}
	}
}
