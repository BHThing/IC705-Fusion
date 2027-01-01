package main

import (
	"errors"
	"fmt"
	"io"
	"maps"
	"strings"
)

// Provision creates an additional application card for an already compatible
// target. Neither a card's contents nor CI-V can prove that the radio boots SD.
func (s *Storage) prepareNewCard(d disk, c Card, p *Plan) error {
	if !p.req.CheckedBoot {
		return errors.New("先确认同一台电台已实际从兼容的 ShackBox 卡冷启动。出厂 1.40 不具备这个入口")
	}
	if c.State != "stock" || c.Active || c.Off || c.Held {
		return errors.New("新卡制备只适用于没有 SD 程序的备用卡")
	}
	if len(c.ExistingDAT) != 0 {
		return errors.New("这张卡上还有 DAT，请先保留原卡，另选备用卡")
	}
	for _, key := range keys(p.prev) {
		if p.prev[key] != "" {
			return fmt.Errorf("已有文件受保护 · %s。请使用另一张备用卡", key)
		}
	}
	folder := strings.TrimSuffix(appDir, "/")
	info, e := d.info(folder)
	if e != nil {
		return e
	}
	if info != nil {
		if !info.IsDir() {
			return errors.New("APPS 已被文件占用")
		}
		f, e := d.Open(folder)
		if e != nil {
			return e
		}
		defer f.Close()
		list, e := f.ReadDir(1)
		if e != nil && e != io.EOF {
			return e
		}
		if len(list) > 0 {
			return errors.New("APPS 目录内已有文件，请保留此卡并选择另一张备用卡")
		}
	}
	p.Title = "首次制作 Fusion SD 卡"
	p.Notice = "仅限这台电台已验证兼容 SD 冷启动，且已保留原可用卡和本机专用资源。原厂 1.40 无法直接启动。"
	p.Effect = "新增 48 个 P2.3 程序与资源，启动文件最后生效。保留现有照片与设置。此操作不安装机内引导，不替代原卡的 FPGA、校准或个人数据。"
	return nil
}

// While HLD is present no new BOOT.BIN has been published. A failure at
// any point can be unwound using only the verified journal and matching files.
func (s *Storage) provision(d disk, p *Plan, pkg *Package, progress Progress) error {
	if pkg == nil || !p.req.CheckedBoot || !maps.Equal(hashes(pkg.data), p.target) {
		return errors.New("制卡资格或源包已变化")
	}
	if e := d.verify(p.prev); e != nil {
		return e
	}
	if e := d.expect(offFile, ""); e != nil {
		return e
	}
	if e := d.publish(holdFile, pkg.data[bootFile], ""); e != nil {
		return e
	}
	files := maps.Clone(p.target)
	delete(files, bootFile)
	for i, k := range keys(files) {
		progress("新增 · "+k, i+1, p.Files)
		if s.beforeWrite != nil {
			if e := s.beforeWrite(k); e != nil {
				return e
			}
		}
		if e := d.publish(k, pkg.data[k], ""); e != nil {
			return e
		}
	}
	progress("复读应用、字库和资源", p.Files-1, p.Files)
	if e := d.verify(files); e != nil {
		return e
	}
	if e := d.expect(offFile, ""); e != nil {
		return e
	}
	if s.beforeWrite != nil {
		if e := s.beforeWrite(bootFile); e != nil {
			return e
		}
	}
	progress("最后启用启动文件", p.Files, p.Files)
	return d.rename(holdFile, bootFile, base.Files[bootFile])
}
func checkProvisionUndo(d disk, c Card, p *Plan, r *Receipt) error {
	var e error
	if c.Off {
		p.disabled, e = d.hash(offFile)
		if e != nil {
			return e
		}
		if p.disabled != base.Files[bootFile] || c.Active || c.Held || r.New[bootFile] != p.disabled {
			return errors.New("停用的启动文件不属于首次制卡记录")
		}
	}
	p.hold, e = d.hash(holdFile)
	if e != nil {
		return e
	}
	if p.hold != "" && (p.hold != base.Files[bootFile] || p.prev[bootFile] != "") {
		return errors.New("启动暂存状态不属于本次制卡")
	}
	present := false
	for k, got := range p.prev {
		if got == "" {
			continue
		}
		present = true
		if got != r.New[k] {
			return fmt.Errorf("文件已变化，禁止撤销 · %s", k)
		}
		b, e := d.read(k)
		if e != nil {
			return e
		}
		if e = verifyP2(k, b); e != nil {
			return e
		}
	}
	if present && p.hold == "" && p.disabled == "" && p.prev[bootFile] == "" {
		return errors.New("启动记录缺失，已禁止删除其他文件")
	}
	p.Title = "撤销首次制作的 P2.3 卡"
	p.Notice = "仅清理本次制卡新增且内容仍匹配的 P2.3 文件。原有设置、照片和其他目录不受影响。"
	p.Effect = "先停用这张卡的启动文件，再逐项核对和移除。电台内部状态保持不变。"
	if p.disabled != "" {
		p.Effect = "从停用状态直接移除匹配的 P2.3 文件，不重新启用开发版。设置、个人文件与已有 DAT 均保留。"
	}
	return nil
}
func (s *Storage) undoProvision(d disk, p *Plan, progress Progress) error {
	if e := d.expect(offFile, p.disabled); e != nil {
		return e
	}
	if e := d.expect(holdFile, p.hold); e != nil {
		return e
	}
	if p.disabled != "" {
		if e := d.rename(offFile, holdFile, p.disabled); e != nil {
			return e
		}
	}
	if p.prev[bootFile] != "" {
		if e := d.rename(bootFile, holdFile, base.Files[bootFile]); e != nil {
			return e
		}
	}
	for i, k := range keys(p.prev) {
		if k == bootFile || p.prev[k] == "" {
			continue
		}
		progress("撤销新增文件 · "+k, i+1, p.Files)
		if s.beforeWrite != nil {
			if e := s.beforeWrite(k); e != nil {
				return e
			}
		}
		if e := d.removeExact(k, p.prev[k]); e != nil {
			return e
		}
	}
	if e := d.verify(p.target); e != nil {
		return e
	}
	return d.removeExact(holdFile, base.Files[bootFile])
}
