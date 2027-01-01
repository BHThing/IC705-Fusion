package main

import (
	"errors"
	"strings"
)

// Limits what success can mean. A card read-back neither observes the radio
// nor identifies which internal image the operator chose to run.
type CardVerification struct {
	Scope, CardState, RadioStatus, Next string
	ReadbackOK, InternalFlashVerified   bool
	Factory                             *FactoryItem
}

func (s *Storage) finalCheck(v Volume, d disk, p *Plan) (CardVerification, error) {
	ver := CardVerification{Scope: "microSD", RadioStatus: "未核对机身", Factory: p.Factory}
	c, e := checkCard(v, d, nil)
	if e != nil {
		return ver, e
	}
	ver.CardState = c.State
	if c.Held {
		return ver, errors.New("暂存文件尚在，请按本次记录检查")
	}
	switch p.Action {
	case "stage", "factory":
		if p.Factory == nil || len(c.ExistingDAT) != 1 || !strings.EqualFold(c.ExistingDAT[0], p.Factory.Name) ||
			(c.State != "off" && c.State != "stock") {
			return ver, errors.New("卡上的更新文件或启动状态不符合预期，请勿使用")
		}
		if e = d.expect(cardDir+"/"+p.Factory.Name, p.Factory.SHA256); e != nil {
			return ver, e
		}
		ver.Next = "安全弹出后，按 Icom 官方说明在电台确认更新，重启后核对 Version。"
	case "install", "provision", "resume":
		if c.State != "fusion" || len(c.ExistingDAT) != 0 {
			return ver, errors.New("卡上 P2.6 状态或 DAT 数量异常，请勿启动")
		}
		ver.Next = "在已验证的兼容电台上冷启动，核对 P2.6 标题、应用和接收功能。"
	case "stock":
		if c.State != "off" {
			return ver, errors.New("P2.6 未停用")
		}
		ver.Next = "已停用 SD 启动，确认原厂路径可用后冷启动，检查实际系统。"
	case "restore":
		if p.receipt.Action == "provision" && c.State != "stock" {
			return ver, errors.New("首次制卡尚未完全撤销")
		}
		ver.Next = "仅撤销卡上的变更。请核对文件与机身实际状态。"
	}
	current, e := s.resolve(p.req.VolumeID)
	if e != nil || current.Key != v.Key || current.dir != v.dir || current.FS != v.FS || current.Total != v.Total || current.Label != v.Label {
		return ver, errors.New("写卡结束时介质状态改变，请重新扫描复核")
	}
	ver.ReadbackOK = true
	if s.demo {
		ver.Scope = "模拟 microSD"
		ver.RadioStatus = "演练，未操作设备"
		ver.Next = "不要将演练数据用于真实电台。"
	}
	return ver, nil
}

type AuditFile struct {
	Path, Status, SHA256, Issue string
	Bytes                       int
}
type CardAudit struct {
	Volume, When, State, Label, Source, Note string
	Demo, InternalFlashVerified              bool
	Files                                    []AuditFile
	Matched, Edited, Missing, Failed         int
	Stock                                    []FactoryItem
	OtherDAT                                 int
}
type auditRequest struct{ VolumeID string }

// Audit only the fixed SD program paths and names in the local reference.
// This never reads arbitrary DAT files, settings contents, pictures or logs.
func (s *Storage) audit(req auditRequest, progress Progress) (CardAudit, error) {
	v, e := s.resolve(req.VolumeID)
	if e != nil {
		return CardAudit{}, e
	}
	d, e := openDisk(v.dir)
	if e != nil {
		return CardAudit{}, e
	}
	defer d.Close()
	c, e := checkCard(v, d, nil)
	if e != nil {
		return CardAudit{}, e
	}
	out := CardAudit{Volume: v.Key, When: nowUTC(), State: c.State, Label: v.Label, Source: "SD 只读复核", Demo: s.demo, Stock: []FactoryItem{}, Files: []AuditFile{}, Note: "只检查卡上的程序和已知官方文件。不能判定电台是否已完成启动、更新或移除引导。"}
	paths := keys(base.Files)
	if c.Active || c.Off || c.Held {
		var read int64
		for i, rel := range paths {
			k := rel
			if k == bootFile {
				if c.Off {
					k = offFile
				} else if c.Held && !c.Active {
					k = holdFile
				}
			}
			progress("复核 P2.6 程序与资源", i+1, len(paths))
			b, e := d.read(k)
			if e != nil {
				return CardAudit{}, e
			}
			read += int64(len(b))
			if read > 128<<20 {
				return CardAudit{}, errors.New("卡上程序总量超出 P2.6 范围，已停止读取")
			}
			r := AuditFile{Path: k, Bytes: len(b), SHA256: fileHash(b)}
			switch {
			case b == nil:
				out.Missing++
				r.Status = "missing"
			case r.SHA256 == base.Files[rel]:
				out.Matched++
				r.Status = "match"
			default:
				if e = verifyP2(rel, b); e != nil {
					out.Failed++
					r.Status = "changed"
					r.Issue = e.Error()
				} else {
					out.Edited++
					r.Status = "metadata"
				}
			}
			out.Files = append(out.Files, r)
		}
	}
	out.OtherDAT = len(c.ExistingDAT)
	for _, n := range s.factoryNames() {
		b, e := d.read(cardDir + "/" + n)
		if e != nil {
			return CardAudit{}, e
		}
		if b == nil {
			continue
		}
		item, e := s.checkFactory(n, b)
		if e != nil {
			item.Issue = e.Error()
		}
		out.Stock = append(out.Stock, item)
		out.OtherDAT--
	}
	if out.OtherDAT < 0 {
		out.OtherDAT = 0
	}
	now, e := s.resolve(req.VolumeID)
	if e != nil || now.Key != v.Key || now.dir != v.dir || now.Total != v.Total || now.Label != v.Label {
		return CardAudit{}, errors.New("验卡期间检测到换卡")
	}
	return out, nil
}
