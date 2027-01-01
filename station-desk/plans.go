package main

import (
	"errors"
	"fmt"
	"maps"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"time"
)

const journalFormat = "STATION-BACKUP-1"
const receiptName = "receipt.json"

type Receipt struct {
	Schema, ID, Volume, When, Action, Label string
	Old, New                                Table
}
type Backup struct{ ID, Volume, When, Action, Label string }
type PlanRequest struct {
	VolumeID, PackageID, Action, BackupID, Region, FactoryID string
	CheckedBoot, Bundled                                     bool
}
type Confirmation struct {
	ID, Phrase     string
	Confirm, Ready bool
}
type Change struct{ Path, Old, New string }
type Plan struct {
	ID, Phrase, Action, Drive, Label, Volume, Title, Notice, Effect, BackupID, Expires string
	Factory                                                                            *FactoryItem
	Demo, Noop                                                                         bool
	Changes                                                                            []Change
	Need, BackupBytes                                                                  uint64
	Files                                                                              int
	req                                                                                PlanRequest
	prev, target                                                                       Table
	hold, disabled                                                                     string
	fingerprint                                                                        string
	receipt                                                                            *Receipt
}
type Result struct {
	Action, Title, Message, When, Volume, BackupID, BackupPath string
	Demo                                                       bool
	Verified, Changes                                          int
	Files                                                      Table
	Verification                                               CardVerification
}

var receiptID = regexp.MustCompile(`^[0-9]{8}-[0-9]{6}-[a-f0-9]{8}$`)

func (s *Storage) datTrusted(rel, hash string) bool {
	name := strings.TrimPrefix(rel, cardDir+"/")
	if name == rel {
		return false
	}
	if s.demo && name == "DEMO140.dat" {
		return hash == demoDAT().View.SourceSHA256
	}
	ref, ok := knownDAT[strings.ToUpper(name)]
	return ok && hash == ref.SHA && rel == cardDir+"/"+strings.TrimSuffix(strings.ToUpper(name), ".DAT")+".dat"
}
func (s *Storage) readBackup(id string) (*Receipt, disk, error) {
	if !receiptID.MatchString(id) {
		return nil, disk{}, errors.New("请选择有效的电脑备份")
	}
	parent, err := openDisk(s.backups)
	if err != nil {
		return nil, disk{}, err
	}
	defer parent.Close()
	f, e := parent.info(id)
	if e != nil || f == nil || !f.IsDir() {
		return nil, disk{}, errors.New("找不到备份目录")
	}
	root, err := parent.OpenRoot(id)
	if err != nil {
		return nil, disk{}, err
	}
	d := disk{root}
	ok := false
	defer func() {
		if !ok {
			_ = d.Close()
		}
	}()
	b, e := d.read(receiptName)
	var r Receipt
	if e != nil || len(b) > 32768 || strictJSON(b, &r) != nil || r.ID != id || r.Schema != journalFormat || !goodText(r.Label, 100, false) || !goodText(r.Volume, 32, false) {
		return nil, disk{}, errors.New("备份记录无效或未写完")
	}
	if _, e = time.Parse(time.RFC3339, r.When); e != nil {
		return nil, disk{}, errors.New("备份时间错误")
	}
	if len(r.New) != len(r.Old) || len(r.New) == 0 {
		return nil, disk{}, errors.New("备份条目缺失")
	}
	if r.Action == "factory" {
		if e = s.validateFactoryReceipt(&r); e != nil {
			return nil, disk{}, e
		}
		ok = true
		return &r, d, nil
	}
	for rel, h := range r.New {
		old, found := r.Old[rel]
		if !found || !validDigest(h) || (old != "" && !validDigest(old)) {
			return nil, disk{}, errors.New("无效的备份哈希值")
		}
		switch r.Action {
		case "stage":
			if len(r.New) != 1 || old != "" || !s.datTrusted(rel, h) {
				return nil, disk{}, errors.New("不匹配的原厂写卡记录")
			}
		case "provision":
			if len(r.New) != len(base.Files) || base.Files[rel] == "" || old != "" || (!isApp(rel) && rel != langFile && h != base.Files[rel]) {
				return nil, disk{}, errors.New("首次制卡清单不符合 P2.6 基线")
			}
		case "install":
			if len(r.New) != len(base.Files) || base.Files[rel] == "" || ((rel == bootFile || rel == mainFile) && (old == "" || h != base.Files[rel])) {
				return nil, disk{}, errors.New("无效的融合版备份清单")
			}
		default:
			return nil, disk{}, errors.New("未知的备份类型")
		}
	}
	ok = true
	return &r, d, nil
}
func (s *Storage) history() []Backup {
	entries, e := os.ReadDir(s.backups)
	if e != nil {
		return []Backup{}
	}
	list := []Backup{}
	slices.Reverse(entries)
	for _, ent := range entries {
		if !ent.IsDir() || !receiptID.MatchString(ent.Name()) {
			continue
		}
		r, d, e := s.readBackup(ent.Name())
		if e != nil {
			continue
		}
		d.Close()
		list = append(list, Backup{r.ID, r.Volume, r.When, r.Action, r.Label})
		if len(list) >= 256 {
			break
		}
	}
	return list
}
func checkOld(d disk, tab Table) error {
	if e := d.verify(tab); e != nil {
		return e
	}
	for _, rel := range []string{bootFile, mainFile} {
		b, e := d.read(rel)
		if e != nil {
			return e
		}
		if e = imageCheck(rel, b); e != nil {
			return e
		}
	}
	return nil
}
func (s *Storage) prepare(req PlanRequest, pkg *Package) (*Plan, error) {
	v, e := s.resolve(req.VolumeID)
	if e != nil {
		return nil, e
	}
	d, e := openDisk(v.dir)
	if e != nil {
		return nil, e
	}
	defer d.Close()
	card, e := checkCard(v, d, nil)
	if e != nil {
		return nil, e
	}
	plan := &Plan{ID: nonce(), Phrase: strings.ToUpper(nonce()[:5]), Action: req.Action, Demo: s.demo, Drive: v.Drive, Volume: v.Key, Label: v.Label, req: req,
		Expires: time.Now().Add(5 * time.Minute).UTC().Format(time.RFC3339), Changes: []Change{}, prev: Table{}, target: Table{}}
	var source fileSet
	if req.Action == "stage" || req.Action == "install" || req.Action == "provision" {
		if pkg == nil || pkg.View.ID != req.PackageID {
			return nil, errors.New("请重新选择固件包")
		}
		source = pkg.data
		plan.target = hashes(source)
		plan.prev, plan.BackupBytes, e = d.current(keys(plan.target))
		if e != nil {
			return nil, e
		}
	}
	if req.Action == "install" || req.Action == "provision" || req.Action == "resume" {
		if !card.FusionMedia {
			return nil, errors.New(card.MediaNote)
		}
		if !req.CheckedBoot && !s.demo {
			return nil, errors.New("必须确认目标电台已验证兼容 SD 冷启动")
		}
		if len(card.ExistingDAT) != 0 {
			return nil, errors.New("卡上已有 DAT。为避免混用，请在备份后另行移走或撤销相关写卡记录")
		}
	}
	switch req.Action {
	case "factory":
		source, e = s.factoryPlan(d, card, plan)
		if e != nil {
			return nil, e
		}
	case "stage":
		if pkg.View.Kind != "stock" || !pkg.View.StageAllowed || len(plan.target) != 1 {
			return nil, errors.New("原厂文件没有通过参考校验，禁止写卡")
		}
		if req.Region == "" || req.Region != pkg.View.Region {
			return nil, errors.New("请按电台实际销售地区核对 E 或 J，地区不明或不匹配时不能写卡")
		}
		if card.State != "stock" && card.State != "off" {
			return nil, errors.New("请使用普通 IC-705 卡或已停用 SD 启动的卡")
		}
		if e = requireSingleDAT(card, pkg.View.DataName); e != nil {
			return nil, e
		}
		for rel, h := range plan.target {
			if !s.datTrusted(rel, h) {
				return nil, errors.New("未收录该文件的准确参考值")
			}
			if plan.prev[rel] != "" && plan.prev[rel] != h {
				return nil, errors.New("同名文件内容不同，拒绝覆盖。请先另行备份并移走冲突文件")
			}
		}
		item, err := s.checkFactory(pkg.View.DataName, source[cardDir+"/"+pkg.View.DataName])
		if err != nil {
			return nil, err
		}
		if item.Region != req.Region {
			return nil, errors.New("地区与已核验内容不一致")
		}
		plan.Factory = &item
		plan.BackupBytes = 0
		plan.Title = "准备原厂 " + pkg.View.Firmware + " · " + pkg.View.Region
		plan.Notice = "核对销售地区、原始来源与当前版本。写卡完成后只在电台上选择 " + pkg.View.DataName + "。"
		if len(card.ExistingDAT) > 0 {
			plan.Notice += " 卡内已有 DAT，请区分文件名。"
		}
		plan.Effect = "将原文件原样复制到 IC-705 文件夹，保存写入记录。电台尚未更新。"
	case "install", "provision":
		if pkg.View.Kind != "fusion" || !pkg.View.Verified || len(plan.target) != len(base.Files) {
			return nil, errors.New("需要通过校验的 Fusion P2.6 SD 包")
		}
		if req.Action == "install" && card.State != "shackbox" && card.State != "fusion" {
			return nil, errors.New("仅能更新已经能冷启动 ShackBox 的卡。原厂 1.40 不能直接使用 P2.6 SD 包")
		}
		for rel, b := range source {
			if e = verifyP2(rel, b); e != nil {
				return nil, e
			}
		}
		if req.Action == "provision" {
			if e = s.prepareNewCard(d, card, plan); e != nil {
				return nil, e
			}
			plan.Title += " · " + pkg.View.Meta.Version
			break
		}
		plan.Title = "更新 Fusion · " + pkg.View.Meta.Version
		plan.Notice = "请确认这张卡已在目标电台成功冷启动过 ShackBox。未验证过启动的卡请停止操作。"
		plan.Effect = "先备份到电脑，再更新开发版文件，最后恢复 BOOT.BIN。个人相册和电台设置不在更新范围。"
	case "stock", "resume":
		if req.Action == "stock" {
			if card.State != "fusion" {
				return nil, errors.New("仅能停用已识别的 Fusion P2.6 启动文件")
			}
			plan.prev = Table{bootFile: base.Files[bootFile], offFile: ""}
			plan.target = Table{bootFile: "", offFile: base.Files[bootFile]}
			plan.Title = "停用 Fusion SD 启动"
			plan.Notice = "前提是电台中原有的原厂启动路径仍然可用。"
			plan.Effect = "仅把 BOOT.BIN 改名为 FUSBOOT.OFF，下次冷启动走原厂启动路径。不会安装或更换原厂版本。"
		} else {
			if card.State != "off" {
				return nil, errors.New("没有可重新启用的 SD 启动文件")
			}
			for rel := range base.Files {
				from := rel
				if rel == bootFile {
					from = offFile
				}
				b, e := d.read(from)
				if e != nil {
					return nil, e
				}
				if e = verifyP2(rel, b); e != nil {
					return nil, e
				}
			}
			plan.prev = Table{offFile: base.Files[bootFile], bootFile: ""}
			plan.target = Table{offFile: "", bootFile: base.Files[bootFile]}
			plan.Title = "重新启用 Fusion"
			plan.Notice = "已按 P2.6 基线核对全部程序和资源。"
			plan.Effect = "仅恢复 BOOT.BIN 文件名。请确保目标电台仍具备 ShackBox 启动环境。"
		}
	case "restore":
		r, bak, err := s.readBackup(req.BackupID)
		if err != nil {
			return nil, err
		}
		defer bak.Close()
		if r.Volume != v.Key {
			return nil, errors.New("这份备份属于另一张卡")
		}
		plan.receipt = r
		plan.BackupID = r.ID
		plan.target = maps.Clone(r.Old)
		plan.prev, _, e = d.current(keys(r.Old))
		if e != nil {
			return nil, e
		}
		if r.Action == "provision" {
			if err = checkProvisionUndo(d, card, plan, r); err != nil {
				return nil, err
			}
		} else if r.Action == "stage" || r.Action == "factory" {
			if card.State != "stock" && card.State != "off" {
				return nil, errors.New("卡的启动状态已变化，请先核对卡片")
			}
			plan.Title = "撤销 DAT 写卡"
			plan.Notice = "只移除这次新增且内容完全匹配的原厂文件。"
			plan.Effect = "这项操作不会改变电台中已安装的固件。"
			if r.Action == "factory" {
				plan.Effect += " 已停用的 SD 启动保持停用。如仍具备兼容环境，需另行确认启用。"
			}
		} else {
			if len(card.ExistingDAT) > 0 {
				return nil, errors.New("还原旧程序前请先移走或撤销 DAT 写卡")
			}
			if card.Off {
				return nil, errors.New("请先重新启用 Fusion，再恢复以前的文件")
			}
			if err = checkOld(bak, r.Old); err != nil {
				return nil, fmt.Errorf("电脑备份损坏 · %w", err)
			}
			plan.hold, e = d.hash(holdFile)
			if e != nil {
				return nil, e
			}
			if plan.hold != "" && plan.hold != r.Old[bootFile] && plan.hold != r.New[bootFile] {
				return nil, errors.New("FUSION.HLD 不属于这次更新")
			}
			if plan.hold == "" && plan.prev[bootFile] == "" {
				return nil, errors.New("卡上缺少相应的引导文件")
			}
			plan.Title = "恢复更新前的 SD 程序"
			plan.Notice = "仅恢复备份覆盖的文件，移除这次更新新增且内容仍匹配的程序文件。"
			plan.Effect = "不会覆盖相册、通联记录或电台个人设置。"
		}
		for rel, got := range plan.prev {
			if got != r.Old[rel] && got != r.New[rel] && !(rel == bootFile && got == "" && plan.hold != "") {
				return nil, fmt.Errorf("检测到后续改动，已保护 %s", rel)
			}
			if got != r.Old[rel] && r.Old[rel] != "" {
				f, e := bak.info(rel)
				if e != nil || f == nil {
					return nil, fmt.Errorf("备份不完整 · %s", rel)
				}
				plan.Need += uint64(f.Size())
			}
		}
	default:
		return nil, errors.New("未知操作")
	}
	if e = d.verify(plan.prev); e != nil {
		return nil, e
	}
	for _, k := range keys(plan.target) {
		if plan.prev[k] == plan.target[k] {
			continue
		}
		plan.Changes = append(plan.Changes, Change{k, plan.prev[k], plan.target[k]})
		if source != nil {
			plan.Need += uint64(len(source[k]))
		}
	}
	if plan.disabled != "" {
		plan.Changes = append(plan.Changes, Change{offFile, plan.disabled, ""})
	}
	if plan.hold != "" {
		plan.Changes = append(plan.Changes, Change{holdFile, plan.hold, ""})
	}
	plan.Files = len(plan.target)
	plan.Noop = len(plan.Changes) == 0
	if plan.Noop {
		plan.Notice = "目标文件已经匹配，无需更改。"
		plan.Effect = "已完成校验，未写入文件。"
		plan.BackupBytes = 0
	}
	if !plan.Noop && plan.Need+(2<<20) > v.Free {
		return nil, errors.New("卡上可用空间不足，需额外保留 2 MiB 安全余量")
	}
	plan.fingerprint = sum(pretty(struct {
		Request                                              PlanRequest
		Volume, Label, Filesystem, Hold, Disabled, CardState string
		Capacity                                             uint64
		Factory                                              *FactoryItem
		Old, New                                             Table
		Receipt                                              *Receipt
	}{req, v.Key, v.Label, v.FS, plan.hold, plan.disabled, card.State, v.Total, plan.Factory, plan.prev, plan.target, plan.receipt}))
	return plan, nil
}
func (s *Storage) snapshot(d disk, p *Plan, progress func(string, int, int)) (string, error) {
	if e := os.MkdirAll(s.backups, 0700); e != nil {
		return "", e
	}
	dir, e := openDisk(s.backups)
	if e != nil {
		return "", e
	}
	defer dir.Close()
	available, e := freeSpace(s.backups)
	if e != nil {
		return "", e
	}
	if available < p.BackupBytes+(2<<20) {
		return "", errors.New("电脑本地备份空间不足")
	}
	id := time.Now().Format("20060102-150405-") + nonce()[:8]
	if e = dir.Mkdir(id, 0700); e != nil {
		return "", e
	}
	root, e := dir.OpenRoot(id)
	if e != nil {
		return "", e
	}
	defer root.Close()
	bk := disk{root}
	for i, rel := range keys(p.prev) {
		progress("备份 · "+rel, i, len(p.prev))
		if p.prev[rel] == "" {
			continue
		}
		b, e := d.read(rel)
		if e != nil {
			return "", e
		}
		if fileHash(b) != p.prev[rel] {
			return "", fmt.Errorf("备份期间文件变化 · %s", rel)
		}
		if e = bk.publish(rel, b, ""); e != nil {
			return "", e
		}
	}
	if e = bk.verify(p.prev); e != nil {
		return "", e
	}
	r := Receipt{journalFormat, id, p.Volume, nowUTC(), p.Action, p.Title, p.prev, p.target}
	if e = bk.publish(receiptName, pretty(r), ""); e != nil {
		return "", e
	}
	if e = dir.syncDir("."); e != nil {
		return "", e
	}
	return id, nil
}

func (s *Storage) finishPaths(id string) string {
	if id == "" || s.demo {
		return ""
	}
	return filepath.Join(s.backups, id)
}
