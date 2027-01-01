package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"maps"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func rejectPreview(t *testing.T, s *Storage, r PlanRequest, p *Package) {
	t.Helper()
	if got, e := s.prepare(r, p); e == nil {
		t.Fatalf("unexpected plan %+v", got)
	}
}
func provisionReq(v Volume, p *Package) PlanRequest {
	return PlanRequest{VolumeID: v.ID, PackageID: p.View.ID, Action: "provision", CheckedBoot: true}
}
func factoryReq(v Volume) PlanRequest {
	return PlanRequest{VolumeID: v.ID, FactoryID: "DEMO140.dat", Region: "E", Action: "factory"}
}
func runSetup(t *testing.T, s *Storage, req PlanRequest, pkg *Package) *Result {
	t.Helper()
	p, e := s.prepare(req, pkg)
	must(t, e)
	r, e := s.execute(p, confirm(p), pkg, noProgress)
	must(t, e)
	return r
}
func assertUserData(t *testing.T, v Volume) {
	t.Helper()
	for rel, part := range map[string]string{cardDir + "/Picture/KEEP.TXT": "personal image", settingsDir + "/DEMO.icf": "EXERCISE ONLY"} {
		b, e := os.ReadFile(filepath.Join(v.dir, rel))
		must(t, e)
		if !bytes.Contains(b, []byte(part)) {
			t.Fatal("personal file changed")
		}
	}
}
func TestInstallLockedByDefault(t *testing.T) {
	s, c, old := fixtures(t)
	p := packageFixture(t, "SDZIP")
	q := provisionReq(c, p)
	q.CheckedBoot = false
	rejectPreview(t, s, q, p)
	q.CheckedBoot = true
	rejectPreview(t, s, provisionReq(old, p), p)
	for _, v := range []Volume{
		{FS: "exFAT", Total: 8 << 30, Free: 4 << 30},
		{FS: "FAT32", Total: 64 << 30, Free: 4 << 30},
		{FS: "FAT32", Free: 4 << 30},
		{FS: "FAT32", Total: 8 << 30, Free: 1 << 20},
	} {
		cc := c
		cc.Free, cc.Total, cc.FS = v.Free, v.Total, v.FS
		s.volumes = func() ([]Volume, error) { return []Volume{cc}, nil }
		rejectPreview(t, s, q, p)
	}
	s.volumes = func() ([]Volume, error) { return []Volume{c}, nil }
	d, e := openDisk(c.dir)
	must(t, e)
	defer d.Close()
	for _, n := range []string{appDir + "KEEP.BIN", langFile, cardDir + "/OTHER.dat", holdFile, bootFile, offFile, mainFile} {
		b := []byte("existing program")
		must(t, d.publish(n, b, ""))
		rejectPreview(t, s, q, p)
		must(t, d.removeExact(n, sum(b)))
	}
	if len(s.history()) != 0 {
		t.Fatal("blocked operation had side effects")
	}
	assertUserData(t, c)
}
func TestNewApplicationCardAndUndo(t *testing.T) {
	s, c, _ := fixtures(t)
	p := packageFixture(t, "SDZIP")
	p, e := p.edit(EditRequest{p.View.ID, Metadata{Version: "P2.3-test"}, map[string]string{appDir + "SSTV.BIN": "1.0x"}})
	must(t, e)
	order := []string{}
	d, e := openDisk(c.dir)
	must(t, e)
	defer d.Close()
	s.beforeWrite = func(k string) error {
		order = append(order, k)
		if e := d.expect(bootFile, ""); e != nil {
			return e
		}
		return d.expect(holdFile, base.Files[bootFile])
	}
	r := runSetup(t, s, provisionReq(c, p), p)
	s.beforeWrite = nil
	if len(order) != 48 || order[47] != bootFile || r.Verified != 48 || r.Changes != 48 || !maps.Equal(r.Files, hashes(p.data)) {
		t.Fatal("publish order or contents")
	}
	if v := inspectVolume(c, p); v.State != "fusion" || v.Matched != 48 || v.Held {
		t.Fatal("provision readback")
	}
	rejectPreview(t, s, provisionReq(c, p), p)
	// Changed data is protected. The undo step cannot erase later edits.
	must(t, d.publish(langFile, []byte("user change"), r.Files[langFile]))
	rejectPreview(t, s, PlanRequest{VolumeID: c.ID, Action: "restore", BackupID: r.BackupID}, nil)
	must(t, d.publish(langFile, p.data[langFile], sum([]byte("user change"))))
	must(t, d.publish(appDir+"LOCAL.TXT", []byte("preserve"), ""))
	perform(t, s, c, nil, "restore", r.BackupID)
	must(t, d.expect(appDir+"LOCAL.TXT", sum([]byte("preserve"))))
	if v := inspectVolume(c, p); v.State != "stock" || v.Present != 0 || v.Held {
		t.Fatal("undo")
	}
	assertUserData(t, c)
}
func TestNewCardFaultRecovery(t *testing.T) {
	s, c, _ := fixtures(t)
	p := packageFixture(t, "SDZIP")
	n := 0
	s.beforeWrite = func(k string) error {
		n++
		if n == 6 {
			return errors.New("injected")
		}
		return nil
	}
	plan, e := s.prepare(provisionReq(c, p), p)
	must(t, e)
	if _, e = s.execute(plan, confirm(plan), p, noProgress); e == nil || !strings.Contains(e.Error(), "injected") {
		t.Fatal(e)
	}
	v := inspectVolume(c, p)
	if v.State != "held" || v.Active || v.Present != 5 {
		t.Fatal("unexpected boot after fault", v)
	}
	h := s.history()
	if len(h) != 1 || h[0].Action != "provision" {
		t.Fatal("missing undo", h)
	}
	n = 3
	restore := preview(t, s, c, nil, "restore", h[0].ID)
	if _, e = s.execute(restore, confirm(restore), nil, noProgress); e == nil {
		t.Fatal("second interruption")
	}
	s.beforeWrite = nil
	perform(t, s, c, nil, "restore", h[0].ID)
	if v = inspectVolume(c, p); v.State != "stock" || v.Present != 0 || v.Held {
		t.Fatal("cannot resume undo")
	}
	assertUserData(t, c)
}
func TestNewCardLastFileFault(t *testing.T) {
	s, c, _ := fixtures(t)
	p := packageFixture(t, "SDZIP")
	s.beforeWrite = func(k string) error {
		if k == bootFile {
			return errors.New("before publication")
		}
		return nil
	}
	plan, e := s.prepare(provisionReq(c, p), p)
	must(t, e)
	if _, e = s.execute(plan, confirm(plan), p, noProgress); e == nil {
		t.Fatal("injection ignored")
	}
	if v := inspectVolume(c, p); v.State != "held" || v.Active || v.Matched != 47 {
		t.Fatal("boot prematurely published")
	}
	s.beforeWrite = nil
	perform(t, s, c, nil, "restore", s.history()[0].ID)
	assertUserData(t, c)
}
func TestFactoryRejectsUntrustedOrChanged(t *testing.T) {
	s, c, old := fixtures(t)
	r := factoryReq(c)
	rejectPreview(t, s, r, nil)
	p, e := readBundle("705E140.dat", bytes.Repeat([]byte{0x17}, 4096))
	must(t, e)
	if _, e = s.saveFactory(p); e == nil {
		t.Fatal("unknown bytes saved")
	}
	item, e := s.saveFactory(demoDAT())
	must(t, e)
	item2, e := s.saveFactory(demoDAT())
	must(t, e)
	if item != item2 || !item.Valid || !item.Demo {
		t.Fatal("factory identity")
	}
	rejectPreview(t, s, factoryReq(old), nil)
	for _, name := range []string{"", "../DEMO140.dat", "705J140.dat", "705E141.dat", "./DEMO140.dat"} {
		q := r
		q.FactoryID = name
		rejectPreview(t, s, q, nil)
	}
	for _, region := range []string{"", "J", "E/J"} {
		q := r
		q.Region = region
		rejectPreview(t, s, q, nil)
	}
	d, e := openDisk(c.dir)
	must(t, e)
	defer d.Close()
	for _, n := range []string{cardDir + "/OTHER.DAT", cardDir + "/DEMO140.dat"} {
		data := []byte("old card file")
		must(t, d.publish(n, data, ""))
		rejectPreview(t, s, r, nil)
		must(t, d.removeExact(n, sum(data)))
	}
	p2, e := s.prepare(r, nil)
	must(t, e)
	must(t, os.WriteFile(filepath.Join(s.factoryDir(), item.Name), []byte("changed"), 0600))
	if _, e = s.execute(p2, confirm(p2), nil, noProgress); e == nil {
		t.Fatal("corrupt source")
	}
	if _, e = s.saveFactory(demoDAT()); e == nil {
		t.Fatal("vault overwrite")
	}
	lib, e := s.factoryList()
	must(t, e)
	if len(lib.Items) != 1 || lib.Items[0].Valid || lib.Items[0].Issue == "" {
		t.Fatal("bad vault not reported")
	}
	if len(s.history()) != 0 {
		t.Fatal("corruption changed card")
	}
	must(t, d.expect(cardDir+"/"+item.Name, ""))
	real := &Storage{backups: s.backups}
	if _, e = real.saveFactory(demoDAT()); e == nil {
		t.Fatal("simulation in real mode")
	}
	if _, _, e = real.readFactory(item.Name); e == nil {
		t.Fatal("simulation returned in real mode")
	}
}
func TestFactoryOneClickFromP2(t *testing.T) {
	s, c, _ := fixtures(t)
	p := packageFixture(t, "SDZIP")
	r := runSetup(t, s, provisionReq(c, p), p)
	item, e := s.saveFactory(demoDAT())
	must(t, e)
	q := factoryReq(c)
	res := runSetup(t, s, q, p)
	if res.Verified != 3 || res.Changes != 3 || res.Files[offFile] != base.Files[bootFile] || res.Files[bootFile] != "" || res.Files[cardDir+"/"+item.Name] != item.SHA256 {
		t.Fatal("wrong recovery result")
	}
	if v := inspectVolume(c, p); v.State != "off" || v.Present != 47 || len(v.ExistingDAT) != 1 {
		t.Fatal(v)
	}
	matching, e := s.prepare(q, p)
	must(t, e)
	if !matching.Noop {
		t.Fatal("same source re-written")
	}
	rejectPreview(t, s, PlanRequest{Action: "resume", VolumeID: c.ID, CheckedBoot: true}, nil)
	perform(t, s, c, nil, "restore", res.BackupID)
	if v := inspectVolume(c, p); v.State != "off" || len(v.ExistingDAT) != 0 {
		t.Fatal("undo reactivated SD")
	}
	perform(t, s, c, nil, "resume", "")
	perform(t, s, c, nil, "restore", r.BackupID)
	assertUserData(t, c)
}
func TestFactoryFailAfterSwitch(t *testing.T) {
	s, c, _ := fixtures(t)
	p := packageFixture(t, "SDZIP")
	d, e := openDisk(c.dir)
	must(t, e)
	defer d.Close()
	for _, k := range []string{bootFile, mainFile} {
		must(t, d.publish(k, p.data[k], ""))
	}
	_, e = s.saveFactory(demoDAT())
	must(t, e)
	q := factoryReq(c)
	s.beforeWrite = func(k string) error { return errors.New("disk full") }
	plan, e := s.prepare(q, p)
	must(t, e)
	if _, e = s.execute(plan, confirm(plan), p, noProgress); e == nil || !strings.Contains(e.Error(), "已停用") {
		t.Fatal("fault not surfaced", e)
	}
	if v := inspectVolume(c, nil); v.State != "off" || len(v.ExistingDAT) > 0 {
		t.Fatal("wrong fall-back state")
	}
	s.beforeWrite = nil
	res := runSetup(t, s, q, nil)
	perform(t, s, c, nil, "restore", res.BackupID)
	if inspectVolume(c, nil).State != "off" {
		t.Fatal("unexpected boot changed")
	}
	assertUserData(t, c)
}
func TestBundledApplication(t *testing.T) {
	file := os.Getenv("SDZIP")
	if file == "" {
		t.Skip("Set SDZIP to the original P2.3 SD package")
	}
	root := t.TempDir()
	if _, e := openP2Beside(root); e == nil {
		t.Fatal("missing bundled file")
	}
	raw, e := os.ReadFile(file)
	must(t, e)
	must(t, os.MkdirAll(filepath.Join(root, "Fusion"), 0700))
	dest := filepath.Join(root, "Fusion", bundledName)
	must(t, os.WriteFile(dest, raw, 0600))
	p, e := openP2Beside(root)
	must(t, e)
	if p.View.Kind != "fusion" || p.View.SourceSHA256 != bundledDigest || !maps.Equal(hashes(p.data), base.Files) {
		t.Fatal("invalid source")
	}
	raw[len(raw)/2] ^= 1
	must(t, os.WriteFile(dest, raw, 0600))
	if _, e = openP2Beside(root); e == nil {
		t.Fatal("tampered P2.3 accepted")
	}
}
func TestSetupAPI(t *testing.T) {
	a := demoStation(t)
	var out SetupStatus
	must(t, json.Unmarshal(requestOK(t, a, "setup/status", struct{}{}), &out))
	if len(out.Factory.Items) != 0 || out.FactoryIssue != "" {
		t.Fatal("initial setup")
	}
	saved := requestOK(t, a, "setup/save", map[string]bool{"Sample": true, "Confirm": true})
	var f FactoryItem
	must(t, json.Unmarshal(saved, &f))
	if !f.Valid || !f.Demo || f.Version != "1.40" {
		t.Fatal("demo not accepted")
	}
	if call(a, req(a, "setup/save", []byte("{}"))).Code != 400 {
		t.Fatal("no opt-in")
	}
	if call(a, req(a, "setup/import", []byte("bad"))).Code != 400 {
		t.Fatal("demo import")
	}
	var p Plan
	must(t, json.Unmarshal(requestOK(t, a, "card/plan", factoryReq(Volume{ID: "SIM-1"})), &p))
	if p.Noop || p.Factory == nil || *p.Factory != f || !p.Demo {
		t.Fatal("plan mismatch")
	}
	var r Result
	must(t, json.Unmarshal(requestOK(t, a, "card/run", confirm(&p)), &r))
	if r.Demo != true || r.Changes != 1 || r.Files[cardDir+"/DEMO140.dat"] != f.SHA256 {
		t.Fatal("result mismatch")
	}
	if call(a, req(a, "card/run", pretty(confirm(&p)))).Code != 400 {
		t.Fatal("confirmation replay")
	}
}
func TestSettingsArchive(t *testing.T) {
	s, c, _ := fixtures(t)
	d, e := openDisk(c.dir)
	must(t, e)
	defer d.Close()
	old := inspectVolume(c, nil)
	if old.Settings.Count != 1 {
		t.Fatal(old)
	}
	must(t, d.publish(settingsDir+"/新建.ICF", []byte("personal"), ""))
	must(t, d.publish(settingsDir+"/NOT.ICF.TXT", []byte("not included"), ""))
	if _, _, e = s.exportSettings(settingsRequest{c.ID, old.Settings.Stamp}, noProgress); e == nil {
		t.Fatal("stale setting list")
	}
	src := inspectVolume(c, nil)
	if src.Settings.Count != 2 || src.Settings.Issue != "" {
		t.Fatal(src.Settings)
	}
	b, name, e := s.exportSettings(settingsRequest{c.ID, src.Settings.Stamp}, noProgress)
	must(t, e)
	entries, e := zipFiles(b)
	must(t, e)
	if len(entries) != 3 || !strings.HasPrefix(name, "DEMO-") || entries["DEMO/新建.ICF.txt"] == nil {
		t.Fatal("invalid archive")
	}
	m, e := unzipOne(entries["IC705-SETTINGS.json"], 8192)
	must(t, e)
	var info settingsManifest
	must(t, json.Unmarshal(m, &info))
	if info.Files["DEMO/新建.ICF.txt"] != sum([]byte("personal")) || !info.Demo {
		t.Fatal("hash differs")
	}
	must(t, d.publish(settingsDir+"/EMPTY.icf", []byte{}, ""))
	src = inspectVolume(c, nil)
	if src.Settings.Issue == "" {
		t.Fatal("empty settings not reported")
	}
	if _, _, e = s.exportSettings(settingsRequest{c.ID, src.Settings.Stamp}, noProgress); e == nil {
		t.Fatal("empty settings exported")
	}
	assertUserData(t, c)
}
func TestSettingsOnOrdinaryCard(t *testing.T) {
	s, c, _ := fixtures(t)
	c.Demo = false
	c.Key = "SD-01"
	c.ID = "E:SD-01"
	c.Drive = "E:"
	plain := &Storage{backups: s.backups, volumes: func() ([]Volume, error) { return []Volume{c}, nil }}
	src := inspectVolume(c, nil)
	b, name, e := plain.exportSettings(settingsRequest{c.ID, src.Settings.Stamp}, noProgress)
	must(t, e)
	entries, e := zipFiles(b)
	must(t, e)
	if len(entries) != 2 || !strings.HasPrefix(name, "IC705-Settings") || entries[settingsDir+"/DEMO.icf"] == nil {
		t.Fatal("original folder lost")
	}
}
func TestFactoryReceiptForgery(t *testing.T) {
	s, c, _ := fixtures(t)
	_, e := s.saveFactory(demoDAT())
	must(t, e)
	res := runSetup(t, s, factoryReq(c), nil)
	file := filepath.Join(s.backups, res.BackupID, receiptName)
	raw, e := os.ReadFile(file)
	must(t, e)
	var receipt Receipt
	must(t, json.Unmarshal(raw, &receipt))
	receipt.Old[cardDir+"/Picture/KEEP.TXT"] = ""
	receipt.New[cardDir+"/Picture/KEEP.TXT"] = sum([]byte("personal image placeholder"))
	must(t, os.WriteFile(file, pretty(receipt), 0600))
	rejectPreview(t, s, PlanRequest{Action: "restore", VolumeID: c.ID, BackupID: res.BackupID}, nil)
	assertUserData(t, c)
}
func TestAuditAndDisabledProvisionUndo(t *testing.T) {
	s, c, _ := fixtures(t)
	p := packageFixture(t, "SDZIP")
	p, e := p.edit(EditRequest{p.View.ID, Metadata{Version: "P2.4-check"}, map[string]string{appDir + "SSTV.BIN": "1.0x"}})
	must(t, e)
	r := runSetup(t, s, provisionReq(c, p), p)
	req := auditRequest{VolumeID: c.ID}
	read, e := s.audit(req, noProgress)
	must(t, e)
	if len(read.Files) != 48 || read.Matched != 46 || read.Edited != 2 || read.Failed != 0 || read.Missing != 0 || read.InternalFlashVerified {
		t.Fatal("unexpected audit")
	}
	_, e = s.saveFactory(demoDAT())
	must(t, e)
	f := runSetup(t, s, factoryReq(c), p)
	if !f.Verification.ReadbackOK || f.Verification.InternalFlashVerified || f.Verification.Factory == nil || f.Verification.Factory.Region != "E" || f.Verification.CardState != "off" {
		t.Fatal("factory receipt scope")
	}
	read, e = s.audit(req, noProgress)
	must(t, e)
	if read.Matched+read.Edited != 48 || read.State != "off" || len(read.Stock) != 1 || !read.Stock[0].Valid {
		t.Fatal("inactive P2.3 not recognized")
	}
	d, e := openDisk(c.dir)
	must(t, e)
	defer d.Close()
	s.beforeWrite = func(k string) error { return d.expect(bootFile, "") }
	perform(t, s, c, nil, "restore", r.BackupID)
	read, e = s.audit(req, noProgress)
	must(t, e)
	if len(read.Files) != 0 || len(read.Stock) != 1 || !read.Stock[0].Valid || read.State != "stock" {
		t.Fatal("rollback should leave DAT only")
	}
	must(t, d.expect(offFile, ""))
	must(t, d.expect(holdFile, ""))
	perform(t, s, c, nil, "restore", f.BackupID)
	assertUserData(t, c)
}
func TestAuditDetailsAndNoWrites(t *testing.T) {
	s, c, _ := fixtures(t)
	p := packageFixture(t, "SDZIP")
	d, e := openDisk(c.dir)
	must(t, e)
	defer d.Close()
	for _, k := range []string{bootFile, mainFile} {
		must(t, d.publish(k, p.data[k], ""))
	}
	must(t, d.publish(langFile, []byte("changed"), ""))
	must(t, d.publish(cardDir+"/DEMO140.dat", []byte("changed"), ""))
	must(t, d.publish(cardDir+"/unrelated.DAT", []byte("do not read"), ""))
	aud, e := s.audit(auditRequest{c.ID}, noProgress)
	must(t, e)
	if aud.Matched != 2 || aud.Failed != 1 || aud.Missing != 45 || aud.OtherDAT != 1 || len(aud.Stock) != 1 || aud.Stock[0].Valid || aud.Stock[0].Issue == "" {
		t.Fatal("incorrect audit detail")
	}
	if len(s.history()) != 0 {
		t.Fatal("audit changed local history")
	}
	must(t, d.expect(langFile, sum([]byte("changed"))))
	must(t, d.expect(cardDir+"/unrelated.DAT", sum([]byte("do not read"))))
	if _, e = s.audit(auditRequest{"X:"}, noProgress); e == nil {
		t.Fatal("unlisted card")
	}
	assertUserData(t, c)
}
func TestFactoryPreexistingDATOnActiveCard(t *testing.T) {
	s, c, _ := fixtures(t)
	p := packageFixture(t, "SDZIP")
	d, e := openDisk(c.dir)
	must(t, e)
	defer d.Close()
	for _, k := range []string{bootFile, mainFile} {
		must(t, d.publish(k, p.data[k], ""))
	}
	item, e := s.saveFactory(demoDAT())
	must(t, e)
	k := cardDir + "/" + item.Name
	must(t, d.publish(k, demoDAT().data[k], ""))
	result := runSetup(t, s, factoryReq(c), nil)
	if result.Changes != 2 || result.Verification.CardState != "off" {
		t.Fatal("wrong recovery changes")
	}
	no, e := s.prepare(PlanRequest{VolumeID: c.ID, BackupID: result.BackupID, Action: "restore"}, nil)
	must(t, e)
	if !no.Noop {
		t.Fatal("existing DAT would be removed")
	}
	must(t, d.expect(k, item.SHA256))
	assertUserData(t, c)
}
func TestRealLibraryRejectsDummyData(t *testing.T) {
	s, c, _ := fixtures(t)
	real := &Storage{backups: s.backups}
	if _, e := real.checkFactory("705E140.dat", make([]byte, knownDAT["705E140.DAT"].Bytes)); e == nil {
		t.Fatal("unverified bytes even though size matches")
	}
	if _, e := real.checkFactory("705J141.dat", []byte("unsupported")); e == nil {
		t.Fatal("unverified reference")
	}
	if len(real.factoryNames()) != 3 {
		t.Fatal("unexpected stock coverage")
	}
	a := demoStation(t)
	before := a.data
	a.data = real
	defer func() { a.data = before }()
	bad := req(a, "setup/import", bytes.Repeat([]byte("corrupted"), 256))
	bad.Header.Set("X-File-Name", "705E140.dat")
	if call(a, bad).Code != 400 {
		t.Fatal("imported bad file")
	}
	lib, e := real.factoryList()
	must(t, e)
	if len(lib.Items) != 0 {
		t.Fatal("real library contaminated")
	}
	assertUserData(t, c)
}
