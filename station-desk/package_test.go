package main

import (
	"archive/zip"
	"bytes"
	"encoding/json"
	"maps"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func must(t *testing.T, err error) {
	t.Helper()
	if err != nil {
		t.Fatal(err)
	}
}
func packageFixture(t *testing.T, variable string) *Package {
	t.Helper()
	fn := os.Getenv(variable)
	if fn == "" {
		t.Skip("Set " + variable + " to the original P2.4 zip for this integration test")
	}
	b, e := os.ReadFile(fn)
	must(t, e)
	p, e := readBundle(filepath.Base(fn), b)
	must(t, e)
	return p
}
func TestP2Full(t *testing.T) {
	p := packageFixture(t, "FULLZIP")
	if len(p.View.Files) != 48 || p.View.Meta.Version != "P2.4" {
		t.Fatal("full package")
	}
}
func TestP2Metadata(t *testing.T) {
	p := packageFixture(t, "SDZIP")
	if p.View.Meta.Version != "P2.4" || p.View.Changes != 0 || len(p.data) != 48 || len(p.docs) != 16 {
		t.Fatal(p.View.Meta, p.View.Changes)
	}
	ed := EditRequest{p.View.ID, Metadata{"P2.4-DEV", "Operator", "SD 测试\n校验 42 个条目"}, map[string]string{}}
	for rel := range p.data {
		if isApp(rel) {
			ed.Versions[rel] = "0.2-rc1"
		}
	}
	q, e := p.edit(ed)
	must(t, e)
	if q.View.Changes != 43 || q.View.ID == p.View.ID || getTitle(q.data[langFile]) != ed.Meta.Version || getTitle(p.data[langFile]) != "P2.4" {
		t.Fatal("edit")
	}
	for rel, b := range q.data {
		if isApp(rel) {
			orig := p.data[rel]
			if appTag(b) != "0.2-rc1" || !bytes.Equal(orig[112:], b[112:]) || !bytes.Equal(orig[:88], b[:88]) || !bytes.Equal(orig[104:108], b[104:108]) {
				t.Fatal(rel)
			}
		} else if rel != langFile && !bytes.Equal(b, p.data[rel]) {
			t.Fatal(rel)
		}
	}
	out, n, e := q.output()
	must(t, e)
	if dest := os.Getenv("P2_TEST_RESULT"); dest != "" {
		must(t, os.WriteFile(dest, out, 0600))
	}
	roundtrip, e := readBundle(n, out)
	must(t, e)
	if !maps.Equal(hashes(q.data), hashes(roundtrip.data)) || q.View.Meta != roundtrip.View.Meta || !maps.Equal(hashes(p.docs), hashes(q.docs)) {
		t.Fatal("round-trip")
	}
	for _, v := range []string{"", "%n", "中", "0.1\n", "1/1", strings.Repeat("a", 16), "-a"} {
		ed.Versions[appDir+"SSTV.BIN"] = v
		if _, e := p.edit(ed); e == nil {
			t.Error("accepted invalid tag", v)
		}
	}
	ed.Versions = Table{bootFile: "2"}
	if _, e = p.edit(ed); e == nil {
		t.Error("allowed boot edits")
	}
	rel := appDir + "SSTV.BIN"
	mutated := bytes.Clone(q.data[rel])
	mutated[173] ^= 1
	if imageCheck(rel, mutated) != nil || verifyP2(rel, mutated) == nil {
		t.Error("unexpected header change passed canonical verification")
	}
	mutated[513] ^= 1
	if imageCheck(rel, mutated) == nil {
		t.Error("bad CRC accepted")
	}
	ed.Versions = nil
	ed.ID = "stale"
	if _, e = p.edit(ed); e == nil {
		t.Error("accepted stale edit")
	}
}
func fakeArchive(t *testing.T, names ...string) []byte {
	var buf bytes.Buffer
	w := zip.NewWriter(&buf)
	for _, n := range names {
		f, e := w.Create(n)
		must(t, e)
		_, e = f.Write([]byte("DEMO"))
		must(t, e)
	}
	must(t, w.Close())
	return buf.Bytes()
}
func TestArchiveRules(t *testing.T) {
	for _, names := range [][]string{{"../705E140.dat"}, {"..\\705E140.dat"}, {"/705E140.dat"}, {"a/705E140.dat", "A/705E140.DAT"}, {"C:/705E140.dat"}, {"705E140.dat", "705J140.dat"}, {"705SDB40.dat"}, {"IC-7300.dat"}, {p2Index}, {"705E140.dat", p2Index}, {"no.DLL"}} {
		if _, e := readBundle("t.zip", fakeArchive(t, names...)); e == nil {
			t.Fatal(names)
		}
	}
}
func TestStockIsOpaque(t *testing.T) {
	b := []byte("this is not stock")
	p, e := readBundle("705E140.dat", b)
	must(t, e)
	if p.View.Verified || p.View.StageAllowed || p.View.Region != "E" || p.View.Firmware != "1.40" {
		t.Fatal("bad stock classification")
	}
	ed := EditRequest{p.View.ID, Metadata{"ops7", "", "内部归档测试"}, nil}
	q, e := p.edit(ed)
	must(t, e)
	if q.View.Firmware != "1.40" || sum(q.data[cardDir+"/705E140.dat"]) != sum(b) {
		t.Fatal("changed original")
	}
	out, n, e := q.output()
	must(t, e)
	if !json.Valid(out) || !strings.HasSuffix(n, ".json") || bytes.Contains(out, b) {
		t.Fatal("stock export")
	}
	must(t, p.loadProject(out))
	if p.View.Meta != ed.Meta {
		t.Fatal("sidecar lost data")
	}
	bad, e := readBundle("705J140.DAT", b)
	must(t, e)
	if bad.loadProject(out) == nil {
		t.Fatal("accepted foreign project")
	}
	ed.ID = p.View.ID
	ed.Versions = Table{cardDir + "/705E140.dat": "1.45"}
	if _, e = p.edit(ed); e == nil {
		t.Fatal("stock binary edits allowed")
	}
}
