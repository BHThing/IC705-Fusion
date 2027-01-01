package main

import (
	"archive/zip"
	"bytes"
	"errors"
	"fmt"
	"io"
	"path/filepath"
	"slices"
	"strings"
	"time"
)

const settingsDir = cardDir + "/Setting"
const limitSettings = 64 << 20

// This is an offline copy, not a settings parser. Do not copy other personal data.
type SettingsInfo struct {
	Count int
	Bytes int64
	Issue string
	Stamp string
}
type savedSetting struct {
	Name          string
	Size, Changed int64
}

func findSettings(d disk) ([]savedSetting, error) {
	info, err := d.info(settingsDir)
	if err != nil {
		return nil, err
	}
	if info == nil {
		return nil, nil
	}
	if !info.IsDir() {
		return nil, errors.New("Setting 不是目录")
	}
	dir, err := d.Open(settingsDir)
	if err != nil {
		return nil, err
	}
	defer dir.Close()
	list, err := dir.ReadDir(4097)
	if err != nil && err != io.EOF {
		return nil, err
	}
	if len(list) > 4096 {
		return nil, errors.New("设置目录条目超过 4096，请人工备份")
	}
	var entries []savedSetting
	seen := map[string]bool{}
	var size int64
	for _, f := range list {
		n := f.Name()
		if !strings.HasSuffix(strings.ToLower(n), ".icf") {
			continue
		}
		key := strings.ToUpper(n)
		if !goodText(n, 128, false) || len(n) <= 4 || strings.ContainsAny(n, `\/:*?"<>|`) || strings.TrimSpace(n) != n || strings.HasPrefix(n, ".") || !filepath.IsLocal(n) || seen[key] {
			return nil, errors.New("设置文件名重复或无法安全保存，请人工核对 Setting 目录")
		}
		seen[key] = true
		fi, err := d.info(settingsDir + "/" + n)
		if err != nil {
			return nil, err
		}
		if fi == nil || !fi.Mode().IsRegular() || fi.Size() <= 0 || fi.Size() > maxFile {
			return nil, fmt.Errorf("无法安全读取设置文件 · %s", n)
		}
		size += fi.Size()
		if len(entries) >= 128 || size > limitSettings {
			return nil, errors.New("设置文件超过 128 份或 64 MiB，请改用完整的人工备份")
		}
		entries = append(entries, savedSetting{n, fi.Size(), fi.ModTime().UnixNano()})
	}
	slices.SortFunc(entries, func(a, b savedSetting) int { return strings.Compare(a.Name, b.Name) })
	return entries, nil
}
func summarizeSettings(d disk) SettingsInfo {
	list, err := findSettings(d)
	if err != nil {
		return SettingsInfo{Issue: err.Error()}
	}
	s := SettingsInfo{Count: len(list), Stamp: sum(pretty(list))}
	for _, f := range list {
		s.Bytes += f.Size
	}
	return s
}

type settingsRequest struct{ VolumeID, Stamp string }
type settingsManifest struct {
	Format, Volume, When string
	Demo                 bool
	Files                Table
	Note                 string
}

func (s *Storage) exportSettings(req settingsRequest, progress Progress) ([]byte, string, error) {
	v, e := s.resolve(req.VolumeID)
	if e != nil {
		return nil, "", e
	}
	d, e := openDisk(v.dir)
	if e != nil {
		return nil, "", e
	}
	defer d.Close()
	c, e := checkCard(v, d, nil)
	if e != nil {
		return nil, "", e
	}
	if c.Settings.Issue != "" {
		return nil, "", errors.New(c.Settings.Issue)
	}
	if c.Settings.Count == 0 {
		return nil, "", errors.New("没有找到 .icf 文件，请先在电台上保存设置")
	}
	list, e := findSettings(d)
	if e != nil {
		return nil, "", e
	}
	if len(list) == 0 || req.Stamp != sum(pretty(list)) || req.Stamp != c.Settings.Stamp {
		return nil, "", errors.New("设置清单已变化，请重新扫描")
	}
	var buf bytes.Buffer
	z := zip.NewWriter(&buf)
	m := settingsManifest{"IC705-SETTINGS-1", v.Key, nowUTC(), s.demo, Table{}, "仅含 Setting 下的设置文件。请对照 SHA-256。内容未解析，需在相应电台上核验。"}
	prefix := "IC705-Settings-"
	if s.demo {
		prefix = "DEMO-Settings-"
		m.Note = "演练占位文件，禁止导入电台。"
	}
	add := func(name string, b []byte) error {
		h := &zip.FileHeader{Name: name, Method: zip.Deflate}
		h.SetMode(0600)
		w, err := z.CreateHeader(h)
		if err != nil {
			return err
		}
		_, err = w.Write(b)
		return err
	}
	check := Table{}
	for i, f := range list {
		progress("复制电台设置", i, len(list))
		k := settingsDir + "/" + f.Name
		raw, err := d.read(k)
		if err != nil {
			return nil, "", err
		}
		if int64(len(raw)) != f.Size {
			return nil, "", errors.New("读取中设置文件已变化")
		}
		check[k] = sum(raw)
		dest := k
		if s.demo {
			dest = "DEMO/" + f.Name + ".txt"
		}
		m.Files[dest] = check[k]
		if e = add(dest, raw); e != nil {
			return nil, "", e
		}
	}
	if e = add("IC705-SETTINGS.json", pretty(m)); e != nil {
		return nil, "", e
	}
	if e = z.Close(); e != nil {
		return nil, "", e
	}
	progress("复读设置与压缩包", 0, 1)
	if e = d.verify(check); e != nil {
		return nil, "", e
	}
	if summarizeSettings(d).Stamp != req.Stamp {
		return nil, "", errors.New("设置目录已变化，请重新扫描")
	}
	vol, err := s.resolve(req.VolumeID)
	if err != nil || vol.Key != v.Key || vol.dir != v.dir {
		return nil, "", errors.New("备份中检测到换卡")
	}
	items, err := zipFiles(buf.Bytes())
	if err != nil {
		return nil, "", err
	}
	for name, h := range m.Files {
		b, e := unzipOne(items[name], maxFile)
		if e != nil || sum(b) != h {
			return nil, "", errors.New("设置副本复读失败")
		}
	}
	b, e := unzipOne(items["IC705-SETTINGS.json"], 128<<10)
	if e != nil || !bytes.Equal(b, pretty(m)) {
		return nil, "", errors.New("设置清单复读失败")
	}
	return buf.Bytes(), prefix + time.Now().Format("20060102-150405") + ".zip", nil
}
