package main

// Only the documented Fusion P2.1 SD app metadata is writable. Icom update
// images are opaque, and must match a local reference before SD staging.
import (
	"archive/zip"
	"bytes"
	"crypto/sha256"
	_ "embed"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"hash/crc32"
	"io"
	"io/fs"
	"path"
	"regexp"
	"slices"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"
)

const (
	cardDir    = "IC-705"
	bootFile   = cardDir + "/BOOT.BIN"
	mainFile   = cardDir + "/APP.BIN"
	langFile   = cardDir + "/LANG.TXT"
	appDir     = cardDir + "/APPS/"
	holdFile   = cardDir + "/FUSION.HLD"
	offFile    = cardDir + "/FUSBOOT.OFF"
	p2Format   = "IC705-FUSION-SD-1"
	p2Index    = "FUSION-SHA256.json"
	sidecar    = "STATION.json"
	maxUpload  = 96 << 20
	maxFile    = 16 << 20
	tagPattern = `^[A-Za-z0-9][A-Za-z0-9._+-]{0,14}$`
	origTitle  = "OTHERS_FUSION_TITLE=IC-705 Fusion P2.1   /   SD 卡开发版"
)

var (
	tagRE   = regexp.MustCompile(tagPattern)
	datRE   = regexp.MustCompile(`(?i)^705([a-z])([0-9])([0-9]{2})\.dat$`)
	titleRE = regexp.MustCompile(`(?m)^OTHERS_FUSION_TITLE=IC-705 Fusion ([A-Za-z0-9][A-Za-z0-9._+\-]{0,14})   /   SD 卡开发版$`)
	shaRE   = regexp.MustCompile(`^[0-9a-f]{64}$`)
	le      = binary.LittleEndian
)

type Table map[string]string
type fileSet map[string][]byte
type fusionIndex struct {
	Format string `json:"format"`
	Files  Table  `json:"files"`
}

//go:embed reference/FUSION-SHA256.json
var indexJSON []byte

//go:embed reference/P2-EXTRAS.json
var extrasJSON []byte
var base fusionIndex
var extras Table

func init() {
	if json.Unmarshal(indexJSON, &base) != nil || base.Format != p2Format || len(base.Files) != 48 || json.Unmarshal(extrasJSON, &extras) != nil || len(extras) != 16 {
		panic("reference data")
	}
}

// Community-file reference digests from ShackBox tools/shackbox_setup.py.
// A match is a file identity check, never a claim of manufacturer signature validation.
type knownData struct {
	Bytes int
	SHA   string
}

var knownDAT = map[string]knownData{
	"705E140.DAT": {12279020, "132383f8388641d02d0fadaccf9878d01a1960fa77a028328f0eb33dcfbc147b"},
	"705E141.DAT": {12279020, "707d40103806f15d757767c0859315200a58322b6f0e32a3e7c87d8467db74c6"},
	"705J140.DAT": {12259086, "2522f62211ad5fdb313e793f94bb0574a22327660bdbde47ba9124f424114e45"},
}

func sum(b []byte) string { d := sha256.Sum256(b); return hex.EncodeToString(d[:]) }
func hashes(files fileSet) Table {
	r := Table{}
	for k, d := range files {
		r[k] = sum(d)
	}
	return r
}
func keys[T any](m map[string]T) []string {
	a := make([]string, 0, len(m))
	for k := range m {
		a = append(a, k)
	}
	slices.Sort(a)
	return a
}
func pretty(v any) []byte { b, _ := json.MarshalIndent(v, "", "  "); return append(b, '\n') }
func strictJSON(b []byte, v any) error {
	d := json.NewDecoder(bytes.NewReader(b))
	d.DisallowUnknownFields()
	if err := d.Decode(v); err != nil {
		return err
	}
	if d.Decode(new(any)) != io.EOF {
		return errors.New("JSON 尾部有多余数据")
	}
	return nil
}
func stem(rel string) string { return strings.TrimSuffix(path.Base(rel), ".BIN") }
func isApp(rel string) bool  { return strings.HasPrefix(rel, appDir) }
func imageCheck(rel string, b []byte) error {
	if rel != bootFile && rel != mainFile && !isApp(rel) {
		return nil
	}
	addr := uint32(0x20010400)
	if rel == bootFile {
		addr = 0x20700000
	} else if rel == mainFile {
		addr = 0x20100000
	}
	if len(b) <= 512 || string(b[:8]) != "IC705SDB" || le.Uint32(b[8:]) != 1 || le.Uint32(b[12:]) != addr || int(le.Uint32(b[16:])) != len(b)-512 ||
		le.Uint32(b[20:]) != addr || le.Uint32(b[24:]) != crc32.ChecksumIEEE(b[512:]) || le.Uint32(b[28:]) != crc32.ChecksumIEEE(b[:28]) {
		return fmt.Errorf("%s 的 ShackBox 格式、地址、长度或 CRC 不匹配", rel)
	}
	if isApp(rel) && (string(b[64:72]) != "SBXAPP1\x00" || strings.TrimRight(string(b[72:88]), "\x00") != stem(rel) || le.Uint32(b[108:]) != crc32.ChecksumIEEE(b[64:108])) {
		return fmt.Errorf("应用名或应用信息 CRC 错误 · %s", rel)
	}
	return nil
}
func appTag(b []byte) string { return strings.TrimRight(string(b[88:104]), "\x00") }
func writeTag(b []byte, tag string) {
	clear(b[88:104])
	copy(b[88:104], tag)
	le.PutUint32(b[108:], crc32.ChecksumIEEE(b[64:108]))
}
func getTitle(b []byte) string {
	m := titleRE.FindAllSubmatch(b, 2)
	if len(m) != 1 {
		return ""
	}
	return string(m[0][1])
}
func withTitle(b []byte, tag string) []byte {
	return titleRE.ReplaceAllLiteral(b, []byte(strings.Replace(origTitle, " P2.1 ", " "+tag+" ", 1)))
}
func verifyP2(rel string, data []byte) error {
	if len(data) == 0 || len(data) > maxFile || base.Files[rel] == "" {
		return fmt.Errorf("不在 P2.1 文件清单内或长度有误 · %s", rel)
	}
	if err := imageCheck(rel, data); err != nil {
		return err
	}
	// Normalize only the two user-editable fields, then pin every byte to P2.
	normalized := data
	switch {
	case isApp(rel):
		if !tagRE.MatchString(appTag(data)) {
			return fmt.Errorf("无效的版本字段 · %s", rel)
		}
		normalized = bytes.Clone(data)
		writeTag(normalized, "0.1")
	case rel == langFile:
		if getTitle(data) == "" {
			return errors.New("找不到唯一的 P2.1 版本标题")
		}
		normalized = withTitle(data, "P2.1")
	}
	if sum(normalized) != base.Files[rel] {
		return fmt.Errorf("超出 P2.1 允许的元数据变动 · %s", rel)
	}
	return nil
}

// Metadata for a local project is bound to the exact set of SD files.
type Metadata struct{ Version, Author, Notes string }
type record struct {
	Format, Kind, ContentID, SourceSHA256, UpdatedUTC string
	Meta                                              Metadata
}
type EditRequest struct {
	ID       string
	Meta     Metadata
	Versions map[string]string
}
type FileRow struct {
	Path, Kind, Version, SHA256             string
	Bytes                                   int
	HeaderCRC, DataCRC, AppCRC, Load, Flags string
	Changed                                 bool
}
type PackageView struct {
	ID, Name, Kind, Region, Firmware, DataName, SourceSHA256, Reference, LastSaved string
	Verified, StageAllowed                                                         bool
	Bytes, Changes                                                                 int
	Meta                                                                           Metadata
	Files                                                                          []FileRow
}
type Package struct {
	View       PackageView
	data, docs fileSet
}

func goodText(s string, limit int, lines bool) bool {
	if !utf8.ValidString(s) || utf8.RuneCountInString(s) > limit {
		return false
	}
	for _, r := range s {
		if (unicode.IsControl(r) && (!lines || (r != '\n' && r != '\r' && r != '\t'))) || unicode.In(r, unicode.Cf) {
			return false
		}
	}
	return true
}
func (m Metadata) valid() bool {
	return tagRE.MatchString(m.Version) && goodText(m.Author, 48, false) && goodText(m.Notes, 1200, true)
}
func (p *Package) describe() {
	v := &p.View
	v.Bytes, v.Changes = 0, 0
	v.Files = nil
	for _, rel := range keys(p.data) {
		b := p.data[rel]
		row := FileRow{Path: rel, Bytes: len(b), SHA256: sum(b), Kind: "资源"}
		if v.Kind == "stock" {
			row.Kind = "Icom DAT"
			row.Version = v.Firmware
		} else {
			if rel == mainFile || rel == bootFile || isApp(rel) {
				row.Kind = "主程序"
				if rel == bootFile {
					row.Kind = "启动程序"
				}
				row.Load = fmt.Sprintf("0x%08X", le.Uint32(b[12:]))
				row.HeaderCRC = fmt.Sprintf("%08X", le.Uint32(b[28:]))
				row.DataCRC = fmt.Sprintf("%08X", le.Uint32(b[24:]))
				if isApp(rel) {
					row.Kind = "应用"
					row.Version = appTag(b)
					row.AppCRC = fmt.Sprintf("%08X", le.Uint32(b[108:]))
					row.Flags = fmt.Sprintf("0x%08X", le.Uint32(b[104:]))
				}
			} else if rel == langFile {
				row.Kind = "语言"
				row.Version = getTitle(b)
			}
			if row.SHA256 != base.Files[rel] {
				v.Changes++
				row.Changed = true
			}
		}
		v.Bytes += len(b)
		v.Files = append(v.Files, row)
	}
	v.ID = sum(pretty(struct {
		Data   Table
		Meta   Metadata
		Source string
	}{hashes(p.data), v.Meta, v.SourceSHA256}))
}
func (p *Package) project() record {
	return record{"STATION-DESK-1", p.View.Kind, sum(pretty(hashes(p.data))), p.View.SourceSHA256, p.View.LastSaved, p.View.Meta}
}
func (p *Package) loadProject(raw []byte) error {
	var m record
	if len(raw) > 16384 || strictJSON(raw, &m) != nil || m.Format != "STATION-DESK-1" || m.Kind != p.View.Kind || !shaRE.MatchString(m.SourceSHA256) || m.ContentID != p.project().ContentID || !m.Meta.valid() {
		return errors.New("项目记录与当前固件不对应或字段无效")
	}
	if _, err := time.Parse(time.RFC3339, m.UpdatedUTC); err != nil {
		return errors.New("项目时间无效")
	}
	if p.View.Kind == "fusion" && m.Meta.Version != getTitle(p.data[langFile]) {
		return errors.New("工程版本与语言文件不一致")
	}
	p.View.Meta = m.Meta
	p.View.LastSaved = m.UpdatedUTC
	p.describe()
	return nil
}
func (p *Package) edit(r EditRequest) (*Package, error) {
	if p == nil || r.ID != p.View.ID {
		return nil, errors.New("包已切换，请重新载入编辑页")
	}
	if !r.Meta.valid() {
		return nil, errors.New("版本为 1–15 位字母数字及 . _ + -，首位为字母或数字。作者最多 48 字，说明最多 1200 字")
	}
	cp := *p
	cp.data = fileSet{}
	for k, b := range p.data {
		cp.data[k] = b
	}
	if p.View.Kind == "fusion" {
		cp.data[langFile] = withTitle(p.data[langFile], r.Meta.Version)
		if err := verifyP2(langFile, cp.data[langFile]); err != nil {
			return nil, err
		}
	}
	for rel, t := range r.Versions {
		if p.View.Kind != "fusion" || !isApp(rel) || p.data[rel] == nil || !tagRE.MatchString(t) {
			return nil, fmt.Errorf("此字段不可修改或版本格式不符 · %s", rel)
		}
		if appTag(p.data[rel]) == t {
			continue
		}
		b := bytes.Clone(p.data[rel])
		writeTag(b, t)
		if err := verifyP2(rel, b); err != nil {
			return nil, err
		}
		cp.data[rel] = b
	}
	cp.View.Meta = r.Meta
	cp.View.LastSaved = nowUTC()
	cp.describe()
	return &cp, nil
}
func nowUTC() string { return time.Now().UTC().Format(time.RFC3339) }
func (p *Package) output() ([]byte, string, error) {
	if p.View.Kind == "stock" {
		return pretty(p.project()), p.View.DataName + "." + p.View.Meta.Version + ".json", nil
	}
	var b bytes.Buffer
	w := zip.NewWriter(&b)
	put := func(name string, d []byte) error {
		h := &zip.FileHeader{Name: "IC705-Fusion-P2.1-SD/" + name, Method: zip.Deflate}
		h.SetModTime(time.Date(2026, 1, 1, 0, 0, 0, 0, time.UTC))
		h.SetMode(0644)
		f, err := w.CreateHeader(h)
		if err != nil {
			return err
		}
		_, err = f.Write(d)
		return err
	}
	for _, files := range []fileSet{p.data, p.docs, {p2Index: pretty(fusionIndex{p2Format, hashes(p.data)}), sidecar: pretty(p.project())}} {
		for _, k := range keys(files) {
			if err := put(k, files[k]); err != nil {
				return nil, "", err
			}
		}
	}
	if err := w.Close(); err != nil {
		return nil, "", err
	}
	name := "IC705-Fusion-" + p.View.Meta.Version + "-SD.zip"
	back, err := readBundle(name, b.Bytes())
	if err != nil {
		return nil, "", err
	}
	if back.project().ContentID != p.project().ContentID || back.View.Meta != p.View.Meta {
		return nil, "", errors.New("导出后复核失败")
	}
	return b.Bytes(), name, nil
}

func readDAT(name string, raw []byte) (*Package, error) {
	m := datRE.FindStringSubmatch(strings.ToUpper(name))
	if m == nil || len(raw) < 4 || len(raw) > maxFile {
		return nil, errors.New("仅识别未改名的 IC-705 DAT，例如 705E140.dat。其他型号、引导补丁或裸二进制不可导入")
	}
	d := sum(raw)
	ref, ok := knownDAT[strings.ToUpper(name)]
	for k, item := range knownDAT {
		if d == item.SHA && strings.ToUpper(name) != k {
			return nil, fmt.Errorf("内容属于另一文件，请使用原名 %s", k)
		}
	}
	info := "没有匹配的本地参考值，仅可查看和记录"
	verified := ok && len(raw) == ref.Bytes && d == ref.SHA
	if ok && !verified {
		info = "长度或 SHA-256 不匹配，禁止写卡"
	}
	if verified {
		info = "与社区记录的原厂文件长度和 SHA-256 一致"
	}
	version := m[2] + "." + m[3]
	canon := strings.TrimSuffix(strings.ToUpper(name), ".DAT") + ".dat"
	p := &Package{View: PackageView{Kind: "stock", Region: m[1], Firmware: version, DataName: canon, Meta: Metadata{Version: version}, Verified: verified, StageAllowed: verified, Reference: info},
		data: fileSet{cardDir + "/" + canon: raw}}
	return p, nil
}
func zipFiles(data []byte) (map[string]*zip.File, error) {
	zr, err := zip.NewReader(bytes.NewReader(data), int64(len(data)))
	if err != nil || len(zr.File) == 0 || len(zr.File) > 512 {
		return nil, errors.New("ZIP 格式错误、为空或条目超过 512 个")
	}
	out := map[string]*zip.File{}
	seen := map[string]bool{}
	for _, f := range zr.File {
		name := strings.TrimSuffix(f.Name, "/")
		key := strings.ToUpper(name)
		if !fs.ValidPath(name) || name == "." || strings.ContainsAny(name, "\\:\x00") || len(name) > 512 || seen[key] || f.Flags&1 != 0 || (!f.Mode().IsDir() && !f.Mode().IsRegular()) {
			return nil, errors.New("ZIP 有不安全的路径、重复文件、加密条目或文件链接")
		}
		seen[key] = true
		if !f.FileInfo().IsDir() {
			out[name] = f
		}
	}
	return out, nil
}
func unzipOne(f *zip.File, limit int) ([]byte, error) {
	if f == nil || f.UncompressedSize64 > uint64(limit) {
		return nil, errors.New("ZIP 必需条目缺失或过大")
	}
	rc, err := f.Open()
	if err != nil {
		return nil, err
	}
	defer rc.Close()
	b, err := io.ReadAll(io.LimitReader(rc, int64(limit+1)))
	if err != nil || len(b) != int(f.UncompressedSize64) || len(b) > limit {
		return nil, fmt.Errorf("ZIP 校验失败 · %s", f.Name)
	}
	return b, nil
}
func openZIP(raw []byte, nested bool) (*Package, error) {
	all, err := zipFiles(raw)
	if err != nil {
		return nil, err
	}
	var inner, idx, dat string
	total := 0
	for name := range all {
		switch {
		case !nested && path.Base(name) == "IC705-Fusion-P2.1-SD.zip":
			inner = name
		case path.Base(name) == p2Index:
			idx = name
		case strings.HasSuffix(strings.ToLower(name), ".dat"):
			dat = name
		default:
			continue
		}
		total++
	}
	if total != 1 {
		return nil, errors.New("需有且仅有一个 IC-705 DAT、Fusion P2.1 SD 清单或完整包中的 P2.1 SD 子包")
	}
	if inner != "" {
		b, e := unzipOne(all[inner], 48<<20)
		if e != nil {
			return nil, e
		}
		return openZIP(b, true)
	}
	if dat != "" {
		b, e := unzipOne(all[dat], maxFile)
		if e != nil {
			return nil, e
		}
		return readDAT(path.Base(dat), b)
	}
	prefix := strings.TrimSuffix(idx, p2Index)
	b, err := unzipOne(all[idx], 32768)
	if err != nil {
		return nil, err
	}
	var manifest fusionIndex
	if strictJSON(b, &manifest) != nil || manifest.Format != p2Format || len(manifest.Files) != len(base.Files) {
		return nil, errors.New("不匹配 Fusion P2.1 SD 发行清单")
	}
	p := &Package{View: PackageView{Kind: "fusion", Firmware: "Fusion P2.1", Verified: true, StageAllowed: true, Reference: "P2.1 基线、文件清单、程序头和 CRC 一致"}, data: fileSet{}, docs: fileSet{}}
	n := 0
	for _, rel := range keys(base.Files) {
		d, e := unzipOne(all[prefix+rel], min(maxFile, (42<<20)-n))
		if e != nil {
			return nil, fmt.Errorf("%s · %w", rel, e)
		}
		n += len(d)
		if sum(d) != manifest.Files[rel] {
			return nil, fmt.Errorf("发行清单 SHA-256 不符 · %s", rel)
		}
		if e = verifyP2(rel, d); e != nil {
			return nil, e
		}
		p.data[rel] = d
	}
	// Preserve the original license, notices, utilities and guidance unchanged.
	for rel, expected := range extras {
		d, e := unzipOne(all[prefix+rel], 2<<20)
		if e != nil || sum(d) != expected {
			return nil, fmt.Errorf("P2.1 配套文件缺失或发生变化 · %s", rel)
		}
		p.docs[rel] = d
	}
	project := all[prefix+sidecar]
	if len(all) != len(p.data)+len(p.docs)+1+boolInt(project != nil) {
		return nil, errors.New("P2.1 发行包存在额外文件，请使用原始 SD 包或本软件导出的包")
	}
	p.View.Meta.Version = getTitle(p.data[langFile])
	if project != nil {
		data, e := unzipOne(project, 16384)
		if e != nil {
			return nil, e
		}
		if e = p.loadProject(data); e != nil {
			return nil, e
		}
	}
	return p, nil
}
func boolInt(v bool) int {
	if v {
		return 1
	}
	return 0
}
func readBundle(name string, data []byte) (*Package, error) {
	if len(data) > maxUpload || len(data) == 0 || !goodText(name, 220, false) || strings.ContainsAny(name, "/\\:") {
		return nil, errors.New("请选择不超过 96 MiB 的本机 ZIP 或 DAT 文件")
	}
	var p *Package
	var err error
	switch strings.ToLower(path.Ext(name)) {
	case ".dat":
		p, err = readDAT(name, data)
	case ".zip":
		p, err = openZIP(data, false)
	default:
		return nil, errors.New("仅支持 Icom .dat、官方 ZIP、Fusion P2.1 SD ZIP 或 P2.1 完整 ZIP")
	}
	if err != nil {
		return nil, err
	}
	p.View.Name = name
	p.View.SourceSHA256 = sum(data)
	if p.View.LastSaved == "" {
		p.View.LastSaved = nowUTC()
	}
	p.describe()
	return p, nil
}
