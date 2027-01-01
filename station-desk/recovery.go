package main

import (
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
)

// A factory source is always an unmodified, on-disk DAT. The selected
// development workspace and the recovery library are deliberately separate.
type FactoryItem struct {
	Name, Version, Region, SHA256, Issue string
	Bytes                                int
	Demo, Valid                          bool
}
type FactoryList struct {
	Home  string
	Items []FactoryItem
}

func (s *Storage) factoryDir() string { return filepath.Join(filepath.Dir(s.backups), "Factory") }
func (s *Storage) factoryNames() []string {
	if s.demo {
		return []string{"DEMO140.dat"}
	}
	list := []string{}
	for _, k := range keys(knownDAT) {
		list = append(list, strings.TrimSuffix(k, ".DAT")+".dat")
	}
	return list
}
func (s *Storage) checkFactory(name string, raw []byte) (FactoryItem, error) {
	item := FactoryItem{Name: name, Demo: s.demo, Bytes: len(raw), SHA256: sum(raw)}
	if s.demo {
		if name != "DEMO140.dat" || !s.datTrusted(cardDir+"/"+name, item.SHA256) {
			return item, errors.New("演练只允许使用内置模拟数据")
		}
		item.Region = "E"
		item.Version = "1.40"
	} else {
		ref, ok := knownDAT[strings.ToUpper(name)]
		if !ok || len(raw) != ref.Bytes || !s.datTrusted(cardDir+"/"+name, item.SHA256) {
			return item, errors.New("原厂 DAT 名称、长度或 SHA-256 不符合已知参考，停止使用")
		}
		m := datRE.FindStringSubmatch(strings.ToUpper(name))
		if len(m) != 4 {
			return item, errors.New("原厂文件名无效")
		}
		item.Region = m[1]
		item.Version = m[2] + "." + m[3]
	}
	item.Valid = true
	return item, nil
}
func (s *Storage) saveFactory(p *Package) (FactoryItem, error) {
	if p == nil || p.View.Kind != "stock" || !p.View.StageAllowed || len(p.data) != 1 {
		return FactoryItem{}, errors.New("需要 Icom 官网原始 DAT 或 ZIP。只接收参考值匹配的 1.40 E / J 或 1.41 E")
	}
	name := p.View.DataName
	raw := p.data[cardDir+"/"+name]
	item, err := s.checkFactory(name, raw)
	if err != nil {
		return item, err
	}
	dir := s.factoryDir()
	if e := os.MkdirAll(dir, 0700); e != nil {
		return item, e
	}
	v, e := openDisk(dir)
	if e != nil {
		return item, e
	}
	defer v.Close()
	h, e := v.hash(name)
	if e != nil {
		return item, e
	}
	if h != "" && h != item.SHA256 {
		return item, errors.New("恢复库内的同名文件内容异常，已拒绝覆盖。请先移至其他位置检查")
	}
	if h == "" {
		if e = v.publish(name, raw, ""); e != nil {
			return item, e
		}
	}
	return item, v.expect(name, item.SHA256)
}
func (s *Storage) factoryList() (FactoryList, error) {
	out := FactoryList{Home: s.factoryDir(), Items: []FactoryItem{}}
	if s.demo {
		out.Home = "临时演练库，退出演练时清除"
	}
	d, e := openDisk(s.factoryDir())
	if errors.Is(e, os.ErrNotExist) {
		return out, nil
	}
	if e != nil {
		return out, e
	}
	defer d.Close()
	for _, name := range s.factoryNames() {
		b, e := d.read(name)
		if e == nil && b == nil {
			continue
		}
		item := FactoryItem{Name: name, Demo: s.demo}
		if e == nil {
			item, e = s.checkFactory(name, b)
		}
		if e != nil {
			item.Issue = e.Error()
		}
		out.Items = append(out.Items, item)
	}
	return out, nil
}
func (s *Storage) readFactory(name string) (FactoryItem, []byte, error) {
	allowed := false
	for _, n := range s.factoryNames() {
		if n == name {
			allowed = true
			break
		}
	}
	if !allowed {
		return FactoryItem{}, nil, errors.New("请从本机原厂恢复库选择已核验的文件")
	}
	d, e := openDisk(s.factoryDir())
	if e != nil {
		return FactoryItem{}, nil, errors.New("请先在此电脑保存一份原厂恢复文件")
	}
	defer d.Close()
	b, e := d.read(name)
	if e != nil {
		return FactoryItem{}, nil, e
	}
	if b == nil {
		return FactoryItem{}, nil, errors.New("所选原厂恢复文件已不在库中")
	}
	item, e := s.checkFactory(name, b)
	return item, b, e
}

const bundledName = "IC705-Fusion-P2.4-SD.zip"
const bundledDigest = "b3c413b49df203a12e3e60c10df9ec26a35d76f213269eba0eff150dc7e5b2cb"
const bundledSize = 20369191

func openP2Beside(dir string) (*Package, error) {
	d, e := openDisk(dir)
	if e != nil {
		return nil, e
	}
	defer d.Close()
	k := "Fusion/" + bundledName
	i, e := d.info(k)
	if e != nil {
		return nil, e
	}
	if i == nil {
		return nil, errors.New("请将完整版解压到电脑并保留 Fusion 子目录，也可手动选择 P2.4 SD ZIP")
	}
	if !i.Mode().IsRegular() || i.Size() != bundledSize {
		return nil, errors.New("随附 P2.4 包类型或大小异常，请检查完整解压的原包")
	}
	f, e := d.Open(k)
	if e != nil {
		return nil, e
	}
	defer f.Close()
	raw, e := io.ReadAll(io.LimitReader(f, bundledSize+1))
	if e != nil || len(raw) != bundledSize || sum(raw) != bundledDigest {
		return nil, errors.New("随附 P2.4 ZIP 校验不通过，请更换为原始发行包")
	}
	p, e := readBundle(bundledName, raw)
	if e != nil {
		return nil, e
	}
	if !p.View.Verified || p.View.Kind != "fusion" || len(p.data) != len(base.Files) {
		return nil, errors.New("随附 P2.4 文件清单不完整")
	}
	return p, nil
}
func openBundledP2() (*Package, error) {
	exe, e := os.Executable()
	if e != nil {
		return nil, e
	}
	return openP2Beside(filepath.Dir(exe))
}

func requireSingleDAT(c Card, name string) error {
	if len(c.ExistingDAT) > 1 || len(c.ExistingDAT) == 1 && !strings.EqualFold(c.ExistingDAT[0], name) {
		return errors.New("IC-705 根目录已有其他 DAT，防止电台误选，请先另行备份并移走或改用独立卡")
	}
	return nil
}

// The PC can prepare a recovery card. It never writes internal flash or
// reports a factory reinstall as completed.
func (s *Storage) factoryPlan(d disk, c Card, p *Plan) (fileSet, error) {
	req := p.req
	if c.State != "stock" && c.State != "off" && c.State != "fusion" {
		return nil, errors.New("请使用普通 IC-705 卡或已识别的 P2.4 卡。其他启动文件请保留并改用独立卡")
	}
	item, raw, e := s.readFactory(req.FactoryID)
	if e != nil {
		return nil, e
	}
	if req.Region == "" || req.Region != item.Region {
		return nil, errors.New("需要核实电台实际销售地区，未知或不匹配时不能准备恢复卡")
	}
	if e = requireSingleDAT(c, item.Name); e != nil {
		return nil, e
	}
	k := cardDir + "/" + item.Name
	p.target = Table{k: item.SHA256}
	if c.Active {
		p.target[bootFile] = ""
		p.target[offFile] = base.Files[bootFile]
	}
	p.prev, p.BackupBytes, e = d.current(keys(p.target))
	if e != nil {
		return nil, e
	}
	if p.prev[k] != "" && p.prev[k] != item.SHA256 {
		return nil, errors.New("卡上同名 DAT 内容不符，已阻止覆盖")
	}
	if len(c.ExistingDAT) == 1 && p.prev[k] == "" {
		return nil, errors.New("卡上 DAT 大小写或路径异常，请人工核对")
	}
	if c.Active && (p.prev[bootFile] != base.Files[bootFile] || p.prev[offFile] != "") {
		return nil, errors.New("启动文件与 P2.4 基线不符")
	}
	if c.Off {
		if e = d.expect(offFile, base.Files[bootFile]); e != nil {
			return nil, errors.New("停用的启动文件不属于 P2.4，请改用普通卡")
		}
	}
	p.Title = "准备原厂恢复卡 · " + item.Version + " " + item.Region
	p.Effect = "保存电脑记录，原样复制并复读 " + item.Name + "。"
	if c.Active {
		p.Effect = "先备份并停用 P2.4 的 SD 启动，再原样准备 " + item.Name + "。若中途失败，保持停用并重新扫描。"
	}
	p.Notice = "核对地区和版本，已备份设置及存储频道。电脑不会改写电台。必须由电台接受并在机身确认，不保证可重装同版本或降级。"
	p.Factory = &item
	return fileSet{k: raw}, nil
}

// Factory transactions may only turn OFF a known P2.4 loader. Undoing this
// receipt only undoes a new DAT. Any later SD activation is a separate plan.
func (s *Storage) validateFactoryReceipt(r *Receipt) error {
	fail := errors.New("原厂恢复记录无效")
	if len(r.New) != 1 && len(r.New) != 3 {
		return fail
	}
	var found string
	for k, h := range r.New {
		if k == bootFile || k == offFile {
			continue
		}
		old, ok := r.Old[k]
		if !ok || found != "" || !s.datTrusted(k, h) || (old != "" && old != h) {
			return fail
		}
		found = k
	}
	if found == "" {
		return fail
	}
	if len(r.New) == 3 {
		prior, hadOff := r.Old[offFile]
		post, hasBoot := r.New[bootFile]
		if !hadOff || !hasBoot || prior != "" || post != "" || r.New[offFile] != base.Files[bootFile] || r.Old[bootFile] != base.Files[bootFile] {
			return fail
		}
	} else if r.Old[found] != "" {
		return fail
	}
	r.New = Table{found: r.New[found]}
	r.Old = Table{found: r.Old[found]}
	return nil
}
func (s *Storage) applyFactory(v Volume, d disk, p *Plan, progress Progress) error {
	item, raw, e := s.readFactory(p.req.FactoryID)
	if e != nil {
		return e
	}
	if p.Factory == nil || item != *p.Factory || item.Region != p.req.Region {
		return errors.New("原厂恢复文件已变化")
	}
	if e = d.verify(p.prev); e != nil {
		return e
	}
	k := cardDir + "/" + item.Name
	disabled := false
	if p.prev[bootFile] != "" {
		progress("停用已识别的 P2.4 启动文件", 0, 2)
		if e = d.rename(bootFile, offFile, base.Files[bootFile]); e != nil {
			return e
		}
		disabled = true
	}
	if e = d.expect(bootFile, ""); e != nil {
		return e
	}
	progress("复制并复核 "+item.Name, 1, 2)
	if p.prev[k] == "" {
		if s.beforeWrite != nil {
			e = s.beforeWrite(k)
		}
		if e == nil {
			e = d.publish(k, raw, "")
		}
		if e != nil && disabled {
			return fmt.Errorf("已停用 SD 启动，恢复文件未确认完成，请重新扫描 · %w", e)
		}
		if e != nil {
			return e
		}
	}
	if e = d.expect(k, item.SHA256); e != nil {
		return e
	}
	card, e := checkCard(v, d, nil)
	if e != nil {
		return e
	}
	if card.State != "stock" && card.State != "off" {
		return errors.New("复核时启动状态异常，请勿使用此卡")
	}
	return requireSingleDAT(card, item.Name)
}
