package main

import (
	"bytes"
	"encoding/hex"
	"errors"
	"fmt"
	"hash/crc32"
	"io"
	"io/fs"
	"os"
	"path"
	"path/filepath"
	"slices"
	"strings"
)

// All paths used for I/O are program-generated allowlisted relative names.
// The clients only see drive IDs. The OS root handles pin each directory.
type Volume struct {
	ID, Key, Drive, Label, FS string
	Free, Total               uint64
	Demo                      bool
	dir                       string
}
type Card struct {
	Volume
	State, Message    string
	ExistingDAT       []string
	Present, Matched  int
	Settings          SettingsInfo
	FusionMedia       bool
	MediaNote         string
	Active, Off, Held bool
}

func volumeOK(v Volume) bool {
	switch strings.ToUpper(v.FS) {
	case "FAT", "FAT32", "EXFAT":
		return true
	}
	return false
}

type disk struct{ *os.Root }

func openDisk(dir string) (disk, error) {
	info, e := os.Lstat(dir)
	if e != nil {
		return disk{}, e
	}
	if !info.IsDir() || special(info) {
		return disk{}, errors.New("拒绝打开链接或非目录")
	}
	r, e := os.OpenRoot(dir)
	return disk{r}, e
}
func (d disk) info(rel string) (os.FileInfo, error) {
	if rel == "." || !fs.ValidPath(rel) || strings.ContainsAny(rel, "\\:\x00") {
		return nil, errors.New("无效的相对路径")
	}
	parts := strings.Split(rel, "/")
	for i := range parts {
		f, e := d.Lstat(strings.Join(parts[:i+1], "/"))
		if errors.Is(e, os.ErrNotExist) {
			return nil, nil
		}
		if e != nil {
			return nil, e
		}
		if special(f) || f.Mode()&os.ModeSymlink != 0 {
			return nil, fmt.Errorf("拒绝符号链接或重解析点 · %s", rel)
		}
		if i == len(parts)-1 {
			return f, nil
		}
		if !f.IsDir() {
			return nil, fmt.Errorf("目录被文件占用 · %s", rel)
		}
	}
	return nil, errors.New("路径缺失")
}
func (d disk) read(rel string) ([]byte, error) {
	info, e := d.info(rel)
	if e != nil || info == nil {
		return nil, e
	}
	if !info.Mode().IsRegular() || info.Size() > maxFile {
		return nil, fmt.Errorf("文件类型不受支持或超过 16 MiB · %s", rel)
	}
	f, e := d.Open(rel)
	if e != nil {
		return nil, e
	}
	defer f.Close()
	b, e := io.ReadAll(io.LimitReader(f, maxFile+1))
	if e != nil {
		return nil, e
	}
	if int64(len(b)) != info.Size() {
		return nil, fmt.Errorf("读取时文件已变动 · %s", rel)
	}
	if b == nil {
		b = []byte{}
	}
	return b, nil
}
func fileHash(b []byte) string {
	if b == nil {
		return ""
	}
	return sum(b)
}
func (d disk) hash(rel string) (string, error) { b, e := d.read(rel); return fileHash(b), e }
func (d disk) expect(rel, sha string) error {
	got, e := d.hash(rel)
	if e != nil {
		return e
	}
	if got != sha {
		return fmt.Errorf("%s 在检查后被修改，操作已停止", rel)
	}
	return nil
}
func (d disk) syncDir(rel string) error {
	return syncFolder(d.Root, rel)
}
func (d disk) rename(src, dst, hash string) error {
	if hash == "" {
		return errors.New("源文件缺失")
	}
	if e := d.expect(src, hash); e != nil {
		return e
	}
	if e := d.expect(dst, ""); e != nil {
		return e
	}
	if e := d.Rename(src, dst); e != nil {
		return e
	}
	if e := d.syncDir(path.Dir(dst)); e != nil {
		return e
	}
	return d.expect(dst, hash)
}
func (d disk) removeExact(rel, old string) error {
	if old == "" {
		return errors.New("移除前需要已有文件的校验值")
	}
	if e := d.expect(rel, old); e != nil {
		return e
	}
	if e := d.Remove(rel); e != nil {
		return e
	}
	if e := d.syncDir(path.Dir(rel)); e != nil {
		return e
	}
	return d.expect(rel, "")
}
func (d disk) publish(rel string, b []byte, old string) error {
	return d.publishChecked(rel, b, old, nil)
}

// Only the missing-app workflow has an exclusive commit. Regular installations
// keep their existing replace-with-backup semantics.
func (d disk) publishNewApp(rel string, b []byte, guard func() error) error {
	meta, ok := appCatalog[path.Base(rel)]
	if !ok || rel != appDir+path.Base(rel) || uint64(len(b)) != meta.Bytes || base.Files[rel] != sum(b) || guard == nil {
		return errors.New("只允许补齐发行清单中的应用")
	}
	if e := guard(); e != nil {
		return e
	}
	return d.publishChecked(rel, b, "", guard)
}
func (d disk) publishChecked(rel string, b []byte, old string, guard func() error) error {
	if b == nil || len(b) > maxFile {
		return fmt.Errorf("无效写入 · %s", rel)
	}
	if e := d.expect(rel, old); e != nil {
		return e
	}
	parent := path.Dir(rel)
	if parent != "." {
		if e := d.MkdirAll(parent, 0700); e != nil {
			return e
		}
		if f, e := d.info(parent); e != nil || f == nil || !f.IsDir() {
			return fmt.Errorf("无效目录 · %s", parent)
		}
	}
	tmp := path.Join(parent, "SD"+strings.ToUpper(nonce()[:6])+".TMP")
	f, e := d.OpenFile(tmp, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if e != nil {
		return e
	}
	moved := false
	defer func() {
		if !moved {
			_ = d.Remove(tmp)
		}
	}()
	n, e := f.Write(b)
	if e == nil && n != len(b) {
		e = io.ErrShortWrite
	}
	if e == nil {
		e = f.Sync()
	}
	ce := f.Close()
	if e != nil {
		return e
	}
	if ce != nil {
		return ce
	}
	h := sum(b)
	if e = d.expect(tmp, h); e != nil {
		return e
	}
	if e = d.expect(rel, old); e != nil {
		return e
	}
	if guard != nil {
		if e = guard(); e != nil {
			return e
		}
		if e = d.expect(tmp, h); e != nil {
			return e
		}
		if e = d.moveNew(tmp, rel); e != nil {
			return e
		}
	} else if e = d.Rename(tmp, rel); e != nil {
		return e
	}
	moved = true
	if e = d.syncDir(parent); e != nil {
		return e
	}
	return d.expect(rel, h)
}
func (d disk) current(paths []string) (Table, uint64, error) {
	out := Table{}
	var total uint64
	for _, rel := range paths {
		b, e := d.read(rel)
		if e != nil {
			return nil, 0, e
		}
		total += uint64(len(b))
		if total > 128<<20 {
			return nil, 0, errors.New("待备份文件合计超过 128 MiB，请检查卡上内容")
		}
		out[rel] = fileHash(b)
	}
	return out, total, nil
}
func (d disk) verify(tab Table) error {
	for _, rel := range keys(tab) {
		if e := d.expect(rel, tab[rel]); e != nil {
			return e
		}
	}
	return nil
}
func checkCard(v Volume, d disk, p *Package) (Card, error) {
	c := Card{Volume: v, State: "invalid"}
	c.FusionMedia = strings.EqualFold(v.FS, "FAT32") && v.Total > 0 && v.Total <= 32<<30
	if !c.FusionMedia {
		c.MediaNote = "P2.6 需要电台格式化的 FAT32 卡，建议使用实际容量不超过 32 GB 的 microSDHC"
	}
	if !volumeOK(v) {
		return c, errors.New("仅支持电台格式化的 FAT、FAT32 或 exFAT 卡")
	}
	dir, err := d.info(cardDir)
	if err != nil {
		return c, err
	}
	if dir == nil || !dir.IsDir() {
		return c, errors.New("未找到 IC-705 文件夹，请在电台上准备专用卡")
	}
	folder, err := d.Open(cardDir)
	if err != nil {
		return c, err
	}
	list, err := folder.ReadDir(4097)
	folder.Close()
	if err != nil && err != io.EOF {
		return c, err
	}
	if len(list) > 4096 {
		return c, errors.New("IC-705 根目录条目过多")
	}
	for _, ent := range list {
		if strings.HasSuffix(strings.ToLower(ent.Name()), ".dat") && len(c.ExistingDAT) < 30 {
			c.ExistingDAT = append(c.ExistingDAT, ent.Name())
		}
	}
	slices.Sort(c.ExistingDAT)
	c.Settings = summarizeSettings(d)
	boot, e := d.read(bootFile)
	if e != nil {
		return c, e
	}
	off, e := d.read(offFile)
	if e != nil {
		return c, e
	}
	held, e := d.read(holdFile)
	if e != nil {
		return c, e
	}
	app, e := d.read(mainFile)
	if e != nil {
		return c, e
	}
	c.Active = boot != nil
	c.Off = off != nil
	c.Held = held != nil
	if p != nil {
		for _, k := range keys(p.data) {
			h, e := d.hash(k)
			if e != nil {
				return c, e
			}
			if h != "" {
				c.Present++
			}
			if h == sum(p.data[k]) {
				c.Matched++
			}
		}
	}
	switch {
	case c.Held:
		c.State = "held"
		c.Message = "发现 FUSION.HLD，先从电脑备份恢复。请勿启动开发版"
	case c.Off && c.Active:
		return c, errors.New("BOOT.BIN 与 FUSBOOT.OFF 同时存在，需人工检查")
	case c.Off:
		if e := imageCheck(bootFile, off); e != nil {
			return c, e
		}
		c.State = "off"
		c.Message = "SD 启动已停用"
	case c.Active:
		if e := imageCheck(bootFile, boot); e != nil {
			return c, e
		}
		if e := imageCheck(mainFile, app); e != nil {
			return c, e
		}
		c.State = "shackbox"
		c.Message = "找到 ShackBox 程序文件，需确认曾成功冷启动"
		if sum(boot) == base.Files[bootFile] && sum(app) == base.Files[mainFile] {
			c.State = "fusion"
			c.Message = "Fusion P2.6 启动程序和主程序匹配"
		} else if sum(boot) == base.Files[bootFile] && sum(app) == "1b34c9b9d6e9a2a9081ac62ccf4703051eb765d25cc1919ba4700fb6c5b257f4" {
			c.Message = "识别到上一版 Fusion P2.5 的引导和主程序。可先备份再升级至 P2.6"
		} else if sum(boot) == base.Files[bootFile] && sum(app) == "48fa8028a4d54c1b1f4d9b34a13073b55653194344595dc1fa6b12b8e5da37ba" {
			c.Message = "识别到上一版 Fusion P2.4 的引导和主程序。可先备份再升级至 P2.6"
		} else if sum(boot) == base.Files[bootFile] && sum(app) == "9276b355a5eab3a87a66abab91d4b377db31ca882aa3583331d1d543d4bb6d6d" {
			c.Message = "识别到上一版 Fusion P2.3 的引导和主程序。可先备份再升级至 P2.6"
		} else if sum(boot) == base.Files[bootFile] && sum(app) == "96136085d477e6b02b499af7f1fe2e6ff98ae031f4549d5a0c2760d5347c370f" {
			c.Message = "识别到上一版 Fusion P2.2 的引导和主程序。可先备份再升级至 P2.6"
		} else if sum(boot) == base.Files[bootFile] && sum(app) == "619637c35cd7e9b076dd6f320488825ecf5cddffdcd6b0b938e3d3a67cd155f6" {
			c.Message = "识别到上一版 Fusion P2.1 的引导和主程序。可先备份再升级至 P2.6"
		} else if sum(boot) == base.Files[bootFile] && sum(app) == "f991e961c80a165ade0b9148c11832097f05ec35a0e8a9bbef5b0e6333d15503" {
			c.Message = "识别到上一版 Fusion P2 的引导和主程序。可先备份再升级至 P2.6"
		}
	case app != nil:
		return c, errors.New("只有 APP.BIN，未找到有效 BOOT.BIN，请检查备份")
	default:
		c.State = "stock"
		c.Message = "普通 IC-705 卡，未检测到 SD 启动程序"
	}
	return c, nil
}
func inspectVolume(v Volume, p *Package) (card Card) {
	card = Card{Volume: v, State: "invalid"}
	d, err := openDisk(v.dir)
	if err == nil {
		defer d.Close()
		card, err = checkCard(v, d, p)
	}
	if err != nil {
		card.State = "invalid"
		card.Message = err.Error()
	}
	return card
}

type Storage struct {
	demo      bool
	directory string
	backups   string
	volumes   func() ([]Volume, error)
	// In-memory fault injection is used exclusively by Go tests.
	beforeWrite func(string) error
	appSource   func() (*Package, error)
	demoApps    *Volume
}

func realStorage() (*Storage, error) {
	home := os.Getenv("LOCALAPPDATA")
	if !filepath.IsAbs(home) {
		var e error
		home, e = os.UserConfigDir()
		if e != nil {
			return nil, e
		}
	}
	return &Storage{backups: filepath.Join(home, "IC705-StationDesk", "Backups"), volumes: removable}, nil
}
func (s *Storage) close() {
	if s != nil && s.demo && strings.HasPrefix(filepath.Base(s.directory), "IC705-Desk-Sim-") {
		_ = os.RemoveAll(s.directory)
	}
}
func (s *Storage) resolve(id string) (Volume, error) {
	vols, e := s.volumes()
	if e != nil {
		return Volume{}, e
	}
	for _, v := range vols {
		if v.ID == id && v.Demo == s.demo {
			if !v.Demo && strings.EqualFold(filepath.VolumeName(s.backups), v.Drive) {
				return Volume{}, errors.New("备份与 SD 卡不能位于同一盘")
			}
			return v, nil
		}
	}
	return Volume{}, errors.New("找不到同一张卡，请重新扫描")
}
func simulatedImage(boot bool) []byte {
	data := make([]byte, 768)
	copy(data, "IC705SDB")
	copy(data[512:], "SIMULATION ONLY. NO EXECUTABLE CODE.")
	addr := uint32(0x20100000)
	if boot {
		addr = 0x20700000
	}
	for i, n := range []uint32{1, addr, uint32(len(data) - 512), addr, crc32.ChecksumIEEE(data[512:])} {
		le.PutUint32(data[8+i*4:], n)
	}
	le.PutUint32(data[28:], crc32.ChecksumIEEE(data[:28]))
	return data
}
func mockStorage() (*Storage, error) {
	dir, e := os.MkdirTemp("", "IC705-Desk-Sim-")
	if e != nil {
		return nil, e
	}
	s := &Storage{demo: true, directory: dir, backups: filepath.Join(dir, "Backups")}
	var vols []Volume
	success := false
	defer func() {
		if !success {
			s.close()
		}
	}()
	for i, name := range []string{"备用卡", "开发卡"} {
		key := fmt.Sprintf("SIM-%d", i+1)
		v := Volume{ID: key, Key: key, Drive: key, Label: name, FS: "FAT32", Free: 2 << 30, Total: 8 << 30, Demo: true, dir: filepath.Join(dir, key)}
		if e = os.MkdirAll(filepath.Join(v.dir, cardDir, "Picture"), 0700); e != nil {
			return nil, e
		}
		if e = os.MkdirAll(filepath.Join(v.dir, settingsDir), 0700); e != nil {
			return nil, e
		}
		files := fileSet{cardDir + "/Picture/KEEP.TXT": []byte("personal image placeholder"),
			settingsDir + "/DEMO.icf": []byte("EXERCISE ONLY. Not IC-705 settings. Never import.\n")}
		if i == 1 {
			files[bootFile] = simulatedImage(true)
			files[mainFile] = simulatedImage(false)
			files[cardDir+"/LOG.TXT"] = []byte("    0.123 I   BOOT Demo card only\n    5.450 W   CARD write delay\n   18.421 E    DSP not answering\n   18.701 E   MAIN watchdog reset\n")
		}
		for rel, data := range files {
			if e = os.WriteFile(filepath.Join(v.dir, rel), data, 0600); e != nil {
				return nil, e
			}
		}
		vols = append(vols, v)
	}
	s.volumes = func() ([]Volume, error) {
		if s.demoApps != nil {
			return append(slices.Clone(vols), *s.demoApps), nil
		}
		return vols, nil
	}
	success = true
	return s, nil
}
func demoDAT() *Package {
	raw := bytes.Repeat([]byte("DEMO ONLY. NO FIRMWARE. "), 64)
	p := &Package{View: PackageView{Kind: "stock", Name: "模拟原厂包 · 无固件数据", DataName: "DEMO140.dat", Region: "E", Firmware: "1.40", SourceSHA256: sum(raw), LastSaved: nowUTC(), Reference: "只可在虚拟卡练习，不含 Icom 固件", StageAllowed: true, Meta: Metadata{Version: "1.40"}},
		data: fileSet{cardDir + "/DEMO140.dat": raw}}
	p.describe()
	return p
}
func validDigest(s string) bool {
	if len(s) != 64 {
		return false
	}
	_, e := hex.DecodeString(s)
	return e == nil && s == strings.ToLower(s)
}
