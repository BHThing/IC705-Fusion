package main

// Digital app repair has its own add-only transaction. It cannot reach the
// installer, restore, DAT, settings or boot-file mutation paths.
import (
	_ "embed"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"maps"
	"path"
	"slices"
	"strings"
)

//go:embed reference/APPS-P25.json
var appCatalogJSON []byte

type appDescriptor struct {
	Title string
	Bytes uint64
}

var appCatalog = func() map[string]appDescriptor {
	var c map[string]appDescriptor
	if json.Unmarshal(appCatalogJSON, &c) != nil || len(c) != 42 {
		panic("invalid P2.5 app catalog")
	}
	for name, row := range c {
		if path.Base(name) != name || !strings.HasSuffix(name, ".BIN") || row.Bytes == 0 || row.Bytes > maxFile || row.Title == "" {
			panic("invalid P2.5 app descriptor")
		}
	}
	return c
}()

type AppCard struct {
	Volume
	State, Note, Checked, Ticket string
	Core, Apps                   int
	Missing, Issues              []string
	Need                         uint64
	// Only the server can decide whether a report still refers to this media.
	stamp string
}
type AppRepairRequest struct{ VolumeID, Ticket string }
type AppReceipt struct {
	CardKey                                                    string
	FileSHA256                                                 Table
	after                                                      AppCard
	VolumeID, Drive, Label, When, Build, SourceSHA256, Message string
	Added                                                      []string
	Demo, Verified                                             bool
	Matched                                                    int
}

func (s *Storage) appPackage() (*Package, error) {
	reader := s.appSource
	if reader == nil {
		reader = openBundledP2
	}
	src, e := reader()
	if e != nil {
		return nil, e
	}
	if src == nil || src.View.Kind != "fusion" || !src.View.Verified || src.View.SourceSHA256 != bundledDigest || !maps.Equal(hashes(src.data), base.Files) {
		return nil, errors.New("随附 P2.5 包不匹配。请重新解压 Station Desk 完整版")
	}
	for name, meta := range appCatalog {
		if uint64(len(src.data[appDir+name])) != meta.Bytes {
			return nil, errors.New("应用大小与发行清单不一致")
		}
	}
	return src, nil
}

func sameVolume(x, y Volume) bool {
	return x.ID == y.ID && x.Key == y.Key && x.dir == y.dir && x.Drive == y.Drive && x.Label == y.Label && x.FS == y.FS && x.Total == y.Total && x.Demo == y.Demo
}
func (s *Storage) sameCard(v Volume) error {
	got, err := s.resolve(v.ID)
	if err != nil || !sameVolume(v, got) {
		return errors.New("卡片已移除或更换，请重新检测")
	}
	return nil
}

// Check names only. Do not open personal media, configuration files or DATs.
func appFolderProblem(d disk) (string, error) {
	for _, rel := range []string{holdFile, offFile, cardDir + "/IC-705", appDir + "APPS"} {
		fi, err := d.info(rel)
		if err != nil {
			return "", err
		}
		if fi == nil {
			continue
		}
		switch rel {
		case holdFile:
			return "有未完成的写卡暂存文件 FUSION.HLD，请先从原备份恢复", nil
		case offFile:
			return "SD 启动已停用或启动文件冲突，请先在安装与恢复中核对", nil
		default:
			return "发现重复目录 " + rel + "，请先核对目录层级", nil
		}
	}
	folder, e := d.Open(cardDir)
	if e != nil {
		return "", e
	}
	defer folder.Close()
	names, e := folder.Readdirnames(4097)
	if e != nil && e != io.EOF {
		return "", e
	}
	if len(names) > 4096 {
		return "IC-705 根目录条目过多，请检查文件层级", nil
	}
	for _, name := range names {
		upper := strings.ToUpper(name)
		if strings.HasSuffix(upper, ".DAT") {
			return "检测到 DAT 更新文件，请先核对原厂更新状态", nil
		}
		if _, ok := appCatalog[upper]; ok {
			return "发现放在 IC-705 根目录的应用，请先检查 APPS 目录层级", nil
		}
	}
	return "", nil
}

func probeAppCard(v Volume, progress Progress) (report AppCard) {
	report = AppCard{Volume: v, State: "blocked", Checked: nowUTC(), Missing: []string{}, Issues: []string{}}
	finish := func(note string) AppCard { report.Note = note; return report }
	if !strings.EqualFold(v.FS, "FAT32") || v.Total == 0 || v.Total > 32<<30 {
		report.State = "other"
		return finish("需要电台可用的 FAT32 卡，建议 16 或 32 GB")
	}
	d, e := openDisk(v.dir)
	if e != nil {
		report.State = "error"
		return finish("无法打开介质，请检查读卡器")
	}
	defer d.Close()
	root, e := d.info(cardDir)
	if e != nil {
		return finish("IC-705 目录不安全或不可读")
	}
	if root == nil || !root.IsDir() {
		report.State = "other"
		return finish("未找到卡根目录下的 IC-705 文件夹")
	}
	problem, e := appFolderProblem(d)
	if e != nil {
		return finish("无法核对卡上路径 · " + e.Error())
	}
	if problem != "" {
		return finish(problem)
	}
	boot, e := d.info(bootFile)
	if e != nil {
		return finish(e.Error())
	}
	main, e := d.info(mainFile)
	if e != nil {
		return finish(e.Error())
	}
	if boot == nil && main == nil {
		report.State = "other"
		return finish("普通 IC-705 卡，未检测到 Fusion")
	}
	if boot == nil || main == nil {
		return finish("缺少 BOOT.BIN 或 APP.BIN，需要检查完整固件")
	}
	apps, e := d.info(cardDir + "/APPS")
	if e != nil || apps != nil && !apps.IsDir() {
		return finish("APPS 路径不是可用目录")
	}
	var readBytes uint64
	done := 0
	check := func(rel string) (string, error) {
		done++
		progress("核对 "+path.Base(rel), done, len(base.Files))
		data, e := d.read(rel)
		if e != nil {
			return "", e
		}
		readBytes += uint64(len(data))
		if readBytes > 128<<20 {
			return "", errors.New("程序文件总大小异常，已停止读取")
		}
		return fileHash(data), nil
	}
	for _, rel := range keys(base.Files) {
		if isApp(rel) {
			continue
		}
		h, e := check(rel)
		if e != nil {
			return finish("读取失败 · " + rel + " · " + e.Error())
		}
		if h != base.Files[rel] {
			report.Issues = append(report.Issues, rel)
		} else {
			report.Core++
		}
	}
	if report.Core != 6 {
		return finish("系统文件与 P2.5 不一致，请先备份并核对完整版本")
	}
	for _, name := range keys(appCatalog) {
		rel := appDir + name
		expected, ok := base.Files[rel]
		if !ok || expected == "" {
			return finish("内置应用清单不完整")
		}
		h, e := check(rel)
		if e != nil {
			return finish("读取失败 · " + rel + " · " + e.Error())
		}
		switch h {
		case "":
			report.Missing = append(report.Missing, name)
			report.Need += appCatalog[name].Bytes
		case expected:
			report.Apps++
		default:
			report.Issues = append(report.Issues, rel)
		}
	}
	if len(report.Issues) > 0 {
		return finish("已有应用校验不符。请核对版本或自定义修改，补件不会覆盖它们")
	}
	if len(report.Missing) == 0 {
		report.State = "complete"
		return finish("42 个应用与 6 个系统文件全部匹配")
	}
	// One cluster of slack per app plus space for directory entries.
	if v.Free < report.Need+uint64(len(report.Missing)+2)*(64<<10) {
		return finish("可用空间不足，请清理空间后重新检测")
	}
	report.State = "missing"
	report.Ticket = nonce()
	report.Note = fmt.Sprintf("缺少 %d 个应用，已有文件全部匹配", len(report.Missing))
	return report
}

func (s *Storage) repairApps(seen AppCard, progress Progress) (receipt *AppReceipt, err error) {
	if seen.Demo != s.demo || seen.State != "missing" || len(seen.Missing) == 0 || seen.Ticket == "" {
		return nil, errors.New("当前卡片没有可执行的补件清单，请重新检测")
	}
	if !s.demo {
		release, e := claimCard(seen.Key)
		if e != nil {
			return nil, e
		}
		defer release()
	}
	if e := s.sameCard(seen.Volume); e != nil {
		return nil, e
	}
	progress("校验随附 Fusion P2.5 原包", 0, 1)
	pkg, e := s.appPackage()
	if e != nil {
		return nil, e
	}
	v, e := s.resolve(seen.ID)
	if e != nil || !sameVolume(v, seen.Volume) {
		return nil, errors.New("检测到换卡，请重新检测")
	}
	fresh := probeAppCard(v, progress)
	if fresh.State != "missing" || !slices.Equal(fresh.Missing, seen.Missing) {
		return nil, fmt.Errorf("卡片内容在检测后改变，请重新检测 · %s", fresh.Note)
	}
	if e = s.sameCard(v); e != nil {
		return nil, e
	}
	d, e := openDisk(v.dir)
	if e != nil {
		return nil, e
	}
	defer d.Close()
	receipt = &AppReceipt{CardKey: v.Key, FileSHA256: Table{}, VolumeID: v.ID, Drive: v.Drive, Label: v.Label, Build: version, Demo: s.demo, Added: []string{}, SourceSHA256: bundledDigest}
	defer func() {
		receipt.When = nowUTC()
		if err != nil {
			receipt.Message = fmt.Sprintf("补件已停止，已回读 %d 个应用。%s。重新检测后可接着补齐", len(receipt.Added), err)
		}
	}()
	// Only write fresh, allowlisted names. Already committed apps stay valid if
	// the reader is unplugged, and the next scan requests only the remainder.
	for i, name := range fresh.Missing {
		rel := appDir + name
		progress("补齐 "+name, i+1, len(fresh.Missing))
		body := pkg.data[rel]
		if len(body) == 0 || sum(body) != base.Files[rel] {
			return receipt, errors.New("应用内容校验失败 · " + name)
		}
		if s.beforeWrite != nil {
			if e = s.beforeWrite(rel); e != nil {
				return receipt, e
			}
		}
		guard := func() error {
			if e := s.sameCard(v); e != nil {
				return e
			}
			if issue, e := appFolderProblem(d); e != nil {
				return e
			} else if issue != "" {
				return errors.New(issue)
			}
			return nil
		}
		if e = d.publishNewApp(rel, body, guard); e != nil {
			return receipt, fmt.Errorf("%s · %w", name, e)
		}
		receipt.Added = append(receipt.Added, name)
		receipt.FileSHA256[rel] = base.Files[rel]
	}
	progress("复核全部 48 个文件", 0, 48)
	if e = s.sameCard(v); e != nil {
		return receipt, e
	}
	after := probeAppCard(v, func(label string, n, total int) { progress("写后复核 · "+label, n, total) })
	receipt.Matched = after.Core + after.Apps
	if after.State != "complete" || receipt.Matched != 48 {
		return receipt, fmt.Errorf("最终复核未通过 · %s", after.Note)
	}
	final, e := s.resolve(v.ID)
	if e != nil || !sameVolume(v, final) {
		return receipt, errors.New("完成时无法核对原卡，请重新检测")
	}
	after.Volume = final
	after.stamp = appStamp(final)
	if after.stamp == "error" {
		return receipt, errors.New("无法确认介质状态，请重新检测")
	}
	receipt.after = after
	receipt.Verified = true
	receipt.Message = fmt.Sprintf("已补齐 %d 个应用，48/48 文件复核通过", len(receipt.Added))
	return receipt, nil
}
