package main

import (
	"errors"
	"fmt"
	"maps"
	"time"
)

type Progress func(string, int, int)

func noProgress(string, int, int) {}
func (s *Storage) execute(p *Plan, c Confirmation, pkg *Package, progress Progress) (result *Result, err error) {
	if p == nil || c.ID != p.ID || !c.Confirm || !c.Ready || c.Phrase != p.Phrase || p.Demo != s.demo {
		return nil, errors.New("需要确认目标卡、操作条件和核对码")
	}
	expiry, e := time.Parse(time.RFC3339, p.Expires)
	if e != nil || time.Now().After(expiry) {
		return nil, errors.New("五分钟预检已失效，请重新核对")
	}
	if !s.demo {
		release, e := claimCard(p.Volume)
		if e != nil {
			return nil, e
		}
		defer release()
	}
	progress("复核原文件和目标卡", 0, 1)
	fresh, e := s.prepare(p.req, pkg)
	if e != nil {
		return nil, e
	}
	if fresh.fingerprint != p.fingerprint || p.Noop {
		return nil, errors.New("预检后状态已变化或无需写入，请刷新")
	}
	v, e := s.resolve(p.req.VolumeID)
	if e != nil {
		return nil, e
	}
	if v.Key != p.Volume || v.Label != p.Label {
		return nil, errors.New("检测到换卡")
	}
	d, e := openDisk(v.dir)
	if e != nil {
		return nil, e
	}
	defer d.Close()
	if e = d.verify(p.prev); e != nil {
		return nil, e
	}
	id := p.BackupID
	if p.Action == "stage" || p.Action == "install" || p.Action == "provision" || p.Action == "factory" {
		id, e = s.snapshot(d, p, progress)
		if e != nil {
			return nil, fmt.Errorf("电脑备份失败，尚未写卡 · %w", e)
		}
		defer func() {
			if err != nil {
				err = fmt.Errorf("%w。记录 %s 已保留，请重新扫描，勿启动未完成的开发版", err, id)
			}
		}()
	}
	msg := ""
	switch p.Action {
	case "factory":
		if e = s.applyFactory(v, d, p, progress); e != nil {
			return nil, e
		}
		msg = "恢复卡已复读通过。电台尚未更新。请安全弹出，按 Icom 官方说明在电台上选择 " + p.Factory.Name + " 并确认。"
	case "provision":
		if e = s.provision(d, p, pkg, progress); e != nil {
			return nil, e
		}
		msg = "已制备并复读 P2.2 的 48 个文件。仅适用于已能 SD 冷启动的电台，未修改机内固件。"
	case "stock", "resume":
		src, dst := bootFile, offFile
		msg = "已停用 SD 启动，冷启动后请核对实际系统。"
		if p.Action == "resume" {
			src, dst = dst, src
			msg = "已重新启用 Fusion SD 启动。"
		}
		progress("切换启动文件名", 0, 1)
		if e = d.rename(src, dst, p.prev[src]); e != nil {
			return nil, e
		}
	case "stage":
		progress("复制原厂文件并校验", 0, 1)
		for k, b := range pkg.data {
			if sum(b) != p.target[k] || !s.datTrusted(k, p.target[k]) {
				return nil, errors.New("原厂文件发生变化")
			}
			if e = d.publish(k, b, ""); e != nil {
				return nil, e
			}
		}
		msg = "原厂文件已原样写入 microSD。电台尚未更新，请安全弹出卡，按电台上的步骤完成。"
	case "restore":
		r, bak, err := s.readBackup(id)
		if err != nil {
			return nil, err
		}
		defer bak.Close()
		if r.Action != p.receipt.Action || !maps.Equal(r.Old, p.target) || !maps.Equal(r.New, p.receipt.New) || r.Volume != v.Key {
			return nil, errors.New("备份记录已改变")
		}
		if r.Action == "provision" {
			if e = s.undoProvision(d, p, progress); e != nil {
				return nil, e
			}
			msg = "已撤销首次制卡。其他个人文件已保留，电台内部状态未变。"
		} else if r.Action == "stage" || r.Action == "factory" {
			progress("核对并移除新增的 DAT", 0, 1)
			for k, hash := range r.New {
				if e = d.removeExact(k, hash); e != nil {
					return nil, e
				}
			}
			msg = "已撤销本次 DAT 文件复制，电台内的固件未变。"
		} else {
			if e = checkOld(bak, r.Old); e != nil {
				return nil, e
			}
			if e = s.updateFusion(d, p, bak.read, progress); e != nil {
				return nil, e
			}
			msg = "已恢复更新前的 SD 程序文件。请安全弹出卡。"
		}
	case "install":
		if e = s.updateFusion(d, p, func(k string) ([]byte, error) { return pkg.data[k], nil }, progress); e != nil {
			return nil, e
		}
		msg = "Fusion P2.2 程序文件已更新并核对。安全弹出后，仅在已有 ShackBox 启动环境的电台上冷启动。"
	default:
		return nil, errors.New("不能执行此操作")
	}
	progress("最终复读", 0, 1)
	if e = d.verify(p.target); e != nil {
		return nil, fmt.Errorf("最终校验未通过 · %w", e)
	}
	if p.Demo {
		msg = "演练通过。仅操作临时模拟卡，未连接或修改实际设备。"
	}
	verified, e := s.finalCheck(v, d, p)
	if e != nil {
		return nil, fmt.Errorf("最终状态与预期不符 · %w", e)
	}
	progress("校验完成", 1, 1)
	return &Result{Action: p.Action, Title: p.Title, Message: msg, When: nowUTC(), Volume: p.Volume, BackupID: id, BackupPath: s.finishPaths(id), Demo: p.Demo, Verified: p.Files, Changes: len(p.Changes), Files: p.target, Verification: verified}, nil
}

func (s *Storage) updateFusion(d disk, p *Plan, source func(string) ([]byte, error), progress Progress) error {
	if e := d.verify(p.prev); e != nil {
		return e
	}
	if e := d.expect(offFile, ""); e != nil {
		return e
	}
	if e := d.expect(holdFile, p.hold); e != nil {
		return e
	}
	if p.prev[bootFile] == "" && p.hold == "" {
		return errors.New("卡上没有启动文件")
	}
	held := p.hold
	if held == "" {
		held = p.prev[bootFile]
		if e := d.rename(bootFile, holdFile, held); e != nil {
			return e
		}
	} else if p.prev[bootFile] != "" {
		if e := d.removeExact(bootFile, p.prev[bootFile]); e != nil {
			return e
		}
	}
	apply := func(rel string) error {
		if s.beforeWrite != nil {
			if e := s.beforeWrite(rel); e != nil {
				return e
			}
		}
		old := p.prev[rel]
		if rel == bootFile {
			old = ""
		}
		if p.target[rel] == "" {
			return d.removeExact(rel, old)
		}
		b, e := source(rel)
		if e != nil {
			return e
		}
		if fileHash(b) != p.target[rel] {
			return fmt.Errorf("源文件有变化 · %s", rel)
		}
		return d.publish(rel, b, old)
	}
	for i, k := range keys(p.target) {
		if k == bootFile || p.target[k] == p.prev[k] {
			continue
		}
		progress("写入 · "+k, i+1, p.Files)
		if e := apply(k); e != nil {
			return e
		}
	}
	nonBoot := maps.Clone(p.target)
	delete(nonBoot, bootFile)
	progress("复读应用和资源", 0, 1)
	if e := d.verify(nonBoot); e != nil {
		return e
	}
	if e := d.expect(holdFile, held); e != nil {
		return e
	}
	progress("发布启动文件", 0, 1)
	if e := apply(bootFile); e != nil {
		return e
	}
	if e := d.verify(p.target); e != nil {
		return e
	}
	return d.removeExact(holdFile, held)
}
