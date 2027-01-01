package main

import (
	"bytes"
	"errors"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func fixtures(t *testing.T) (*Storage, Volume, Volume) {
	t.Helper()
	s, e := mockStorage()
	must(t, e)
	t.Cleanup(s.close)
	vols, e := s.volumes()
	must(t, e)
	var a, b = vols[0], vols[1]
	d, e := openDisk(a.dir)
	must(t, e)
	defer d.Close()
	_, e = checkCard(a, d, nil)
	must(t, e)
	if inspectVolume(a, nil).State != "stock" || inspectVolume(b, nil).State != "shackbox" {
		t.Fatalf("bad setup %+v %+v", inspectVolume(a, nil), inspectVolume(b, nil))
	}
	return s, a, b
}
func confirm(p *Plan) Confirmation { return Confirmation{p.ID, p.Phrase, true, true} }
func preview(t *testing.T, s *Storage, v Volume, p *Package, action, id string) *Plan {
	t.Helper()
	req := PlanRequest{Action: action, VolumeID: v.ID, BackupID: id}
	if p != nil {
		req.PackageID = p.View.ID
		req.Region = p.View.Region
	}
	plan, e := s.prepare(req, p)
	must(t, e)
	if plan.Noop {
		t.Fatal("expected modifications")
	}
	return plan
}
func perform(t *testing.T, s *Storage, v Volume, p *Package, action, id string) *Result {
	t.Helper()
	plan := preview(t, s, v, p, action, id)
	result, e := s.execute(plan, confirm(plan), p, noProgress)
	must(t, e)
	return result
}
func TestDemoStageAndUndo(t *testing.T) {
	s, a, b := fixtures(t)
	pkg := demoDAT()
	if _, e := s.prepare(PlanRequest{VolumeID: a.ID, Action: "stage", PackageID: pkg.View.ID, Region: "J"}, pkg); e == nil {
		t.Fatal("wrong region")
	}
	if _, e := s.prepare(PlanRequest{VolumeID: b.ID, Action: "stage", PackageID: pkg.View.ID, Region: "E"}, pkg); e == nil {
		t.Fatal("active SD allowed")
	}
	p := preview(t, s, a, pkg, "stage", "")
	c := confirm(p)
	c.Phrase = "000000"
	if _, e := s.execute(p, c, pkg, noProgress); e == nil {
		t.Fatal("bad confirmation")
	}
	r, e := s.execute(p, confirm(p), pkg, noProgress)
	must(t, e)
	if !r.Demo || len(s.history()) != 1 || r.Verified != 1 || inspectVolume(a, pkg).Matched != 1 {
		t.Fatal("not staged")
	}
	same, e := s.prepare(p.req, pkg)
	must(t, e)
	if !same.Noop {
		t.Fatal("same files")
	}
	if _, e = s.execute(p, confirm(p), pkg, noProgress); e == nil {
		t.Fatal("stale plan")
	}
	if _, e = s.prepare(PlanRequest{VolumeID: b.ID, Action: "restore", BackupID: r.BackupID}, nil); e == nil {
		t.Fatal("different volume")
	}
	perform(t, s, a, nil, "restore", r.BackupID)
	if inspectVolume(a, pkg).Matched != 0 {
		t.Fatal("undo")
	}
	rel := filepath.Join(a.dir, cardDir, "DEMO140.dat")
	must(t, os.WriteFile(rel, []byte("my other file"), 0600))
	if _, e = s.prepare(p.req, pkg); e == nil {
		t.Fatal("unrecognized contents")
	}
	if _, e = s.prepare(PlanRequest{VolumeID: a.ID, Action: "restore", BackupID: r.BackupID}, nil); e == nil {
		t.Fatal("user changes would be erased")
	}
	if _, e = s.prepare(PlanRequest{VolumeID: a.ID, Action: "restore", BackupID: "../abc"}, nil); e == nil {
		t.Fatal("path traversal")
	}
	fake, e := readBundle("705E140.dat", []byte("test unknown official file"))
	must(t, e)
	if _, e = s.prepare(PlanRequest{VolumeID: a.ID, PackageID: fake.View.ID, Action: "stage", Region: "E"}, fake); e == nil {
		t.Fatal("unverified dat staged")
	}
	s.demo = false
	t.Cleanup(func() { s.demo = true })
	if s.datTrusted(cardDir+"/DEMO140.dat", pkg.View.SourceSHA256) {
		t.Fatal("demo DAT on a real device")
	}
}
func TestStockReceiptRejection(t *testing.T) {
	s, a, _ := fixtures(t)
	pkg := demoDAT()
	r := perform(t, s, a, pkg, "stage", "")
	rp := filepath.Join(s.backups, r.BackupID, receiptName)
	b, e := os.ReadFile(rp)
	must(t, e)
	invalid := bytes.ReplaceAll(b, []byte(cardDir+"/DEMO140.dat"), []byte("../other/path.txt"))
	must(t, os.WriteFile(rp, invalid, 0600))
	if _, e = s.prepare(PlanRequest{VolumeID: a.ID, Action: "restore", BackupID: r.BackupID}, nil); e == nil {
		t.Fatal("bad receipt accepted")
	}
}
func TestFusionInstallRestore(t *testing.T) {
	s, a, v := fixtures(t)
	pkg := packageFixture(t, "SDZIP")
	req := PlanRequest{VolumeID: a.ID, Action: "install", PackageID: pkg.View.ID}
	if _, e := s.prepare(req, pkg); e == nil {
		t.Fatal("stock conversion permitted")
	}
	sc := func() Card { return inspectVolume(v, pkg) }
	r := perform(t, s, v, pkg, "install", "")
	if len(r.Files) != 48 || sc().State != "fusion" || sc().Matched != 48 || sc().Held {
		t.Fatalf("install %+v", sc())
	}
	req.VolumeID = v.ID
	same, e := s.prepare(req, pkg)
	must(t, e)
	if !same.Noop {
		t.Fatal("unchanged reinstall")
	}
	perform(t, s, v, nil, "stock", "")
	if sc().State != "off" {
		t.Fatal("switch")
	}
	if _, e = s.prepare(req, pkg); e == nil {
		t.Fatal("disabled boot")
	}
	perform(t, s, v, nil, "resume", "")
	if sc().State != "fusion" {
		t.Fatal("resume")
	}
	updated, e := pkg.edit(EditRequest{pkg.View.ID, Metadata{"P2.6-LAB", "", ""}, map[string]string{appDir + "SSTV.BIN": "1.0"}})
	must(t, e)
	r2 := perform(t, s, v, updated, "install", "")
	if r2.Changes != 2 || inspectVolume(v, updated).Matched != 48 {
		t.Fatal("metadata update failed")
	}
	if _, e = s.prepare(PlanRequest{VolumeID: v.ID, Action: "restore", BackupID: r.BackupID}, nil); e == nil {
		t.Fatal("skipped over newer changes")
	}
	perform(t, s, v, nil, "restore", r2.BackupID)
	if sc().Matched != 48 {
		t.Fatal("restore previous P2.6")
	}
	perform(t, s, v, nil, "restore", r.BackupID)
	card := sc()
	if card.State != "shackbox" || card.Present != 2 || card.Held {
		t.Fatal("restore original", card)
	}
	b, e := os.ReadFile(filepath.Join(v.dir, cardDir, "Picture", "KEEP.TXT"))
	must(t, e)
	if string(b) != "personal image placeholder" {
		t.Fatal("user files")
	}
}
func TestInterruptedFusion(t *testing.T) {
	s, _, v := fixtures(t)
	pkg := packageFixture(t, "SDZIP")
	p := preview(t, s, v, pkg, "install", "")
	s.beforeWrite = func(rel string) error {
		if rel == appDir+"APRS.BIN" || rel == appDir+"ARDOP.BIN" {
			return errors.New("test failure")
		}
		return nil
	}
	_, e := s.execute(p, confirm(p), pkg, noProgress)
	if e == nil || !strings.Contains(e.Error(), "test failure") {
		t.Fatalf("missing interruption %v", e)
	}
	if c := inspectVolume(v, nil); c.State != "held" || c.Active {
		t.Fatal("mixed boot files", c)
	}
	s.beforeWrite = nil
	history := s.history()
	if len(history) != 1 {
		t.Fatal(history)
	}
	id := history[0].ID
	r := preview(t, s, v, nil, "restore", id)
	bad := filepath.Join(s.backups, id, bootFile)
	must(t, os.WriteFile(bad, []byte("damaged"), 0600))
	if _, e = s.execute(r, confirm(r), nil, noProgress); e == nil {
		t.Fatal("corrupt backup accepted")
	}
	must(t, os.WriteFile(bad, simulatedImage(true), 0600))
	perform(t, s, v, nil, "restore", id)
	if v := inspectVolume(v, pkg); v.State != "shackbox" || v.Present != 2 || v.Held {
		t.Fatal("bad recovery", v)
	}
}
func TestStaleDriveAndFile(t *testing.T) {
	s, a, _ := fixtures(t)
	pkg := demoDAT()
	p := preview(t, s, a, pkg, "stage", "")
	original := s.volumes
	s.volumes = func() ([]Volume, error) { v := a; v.Key = "SIM-NEW"; return []Volume{v}, nil }
	if _, e := s.execute(p, confirm(p), pkg, noProgress); e == nil {
		t.Fatal("drive changed")
	}
	s.volumes = original
	must(t, os.WriteFile(filepath.Join(a.dir, cardDir, "DEMO140.dat"), []byte("abc"), 0600))
	if _, e := s.execute(p, confirm(p), pkg, noProgress); e == nil {
		t.Fatal("stale contents")
	}
	d, e := openDisk(a.dir)
	must(t, e)
	defer d.Close()
	for _, rel := range []string{"../x", "/a", "d:/win", "a\\b", "x/./y", "./y", "x/../y", "."} {
		if _, e := d.info(rel); e == nil {
			t.Fatal(rel)
		}
	}
}

func TestRefuseLink(t *testing.T) {
	_, a, _ := fixtures(t)
	dir := t.TempDir()
	must(t, os.WriteFile(filepath.Join(dir, "file"), []byte("original"), 0600))
	link := filepath.Join(a.dir, cardDir, "LINK")
	if e := os.Symlink(dir, link); e != nil {
		t.Skip("Symlink creation unavailable", e)
	}
	info, e := os.Lstat(link)
	if os.IsNotExist(e) {
		t.Skip("Host returned success but no symlink exists (Wine stub)")
	}
	must(t, e)
	t.Log("mode", info.Mode(), "special", special(info))
	d, e := openDisk(a.dir)
	must(t, e)
	defer d.Close()
	if _, e = d.read(cardDir + "/LINK/file"); e == nil {
		t.Fatal("symlink traversal permitted")
	}
	if e = d.publish(cardDir+"/LINK/file", []byte("x"), sum([]byte("original"))); e == nil {
		t.Fatal("symlink write permitted")
	}
	b, e := os.ReadFile(filepath.Join(dir, "file"))
	must(t, e)
	if string(b) != "original" {
		t.Fatal("data lost")
	}
}
