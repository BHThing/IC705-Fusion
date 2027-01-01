package main

import (
	"errors"
	"fmt"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
)

type SetupStatus struct {
	Factory      FactoryList
	FactoryIssue string
	IncludesP2   bool
	P2Bytes      int
	P2SHA256     string
}

func (a *station) setupRoute(action string, w http.ResponseWriter, r *http.Request) (any, error) {
	switch action {
	case "setup/status":
		s := SetupStatus{P2Bytes: bundledSize, P2SHA256: bundledDigest}
		exe, e := os.Executable()
		if e == nil {
			dir, e := openDisk(filepath.Dir(exe))
			if e == nil {
				info, e := dir.info("Fusion/" + bundledName)
				s.IncludesP2 = e == nil && info != nil && info.Mode().IsRegular() && info.Size() == bundledSize
				dir.Close()
			}
		}
		s.Factory, e = a.data.factoryList()
		if e != nil {
			s.FactoryIssue = e.Error()
		}
		return s, nil
	case "setup/import":
		if a.data.demo {
			return nil, errors.New("演练请使用模拟恢复文件，不读取实际 DAT")
		}
		name, e := url.PathUnescape(r.Header.Get("X-File-Name"))
		if e != nil {
			return nil, errors.New("文件名格式不支持")
		}
		b, e := binaryBody(w, r, 32<<20)
		if e != nil {
			return nil, e
		}
		a.note("核对本地 DAT 指纹", 0, 1)
		p, e := readBundle(name, b)
		if e != nil {
			return nil, e
		}
		a.active = nil
		return a.data.saveFactory(p)
	case "setup/save":
		var req struct {
			ID              string
			Confirm, Sample bool
		}
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		if !req.Confirm {
			return nil, errors.New("请确认保存原始 DAT")
		}
		a.active = nil
		if req.Sample && a.data.demo {
			return a.data.saveFactory(demoDAT())
		}
		if req.Sample || a.pkg == nil || a.pkg.View.ID != req.ID {
			return nil, errors.New("原厂工作副本已切换，请重新核对")
		}
		return a.data.saveFactory(a.pkg)
	case "setup/audit":
		if !a.data.demo && (a.radio.Connected || a.radio.Auto) {
			return nil, errors.New("请停止连接，正常关机后取卡")
		}
		var req auditRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		return a.data.audit(req, a.note)
	case "setup/settings":
		if !a.data.demo && (a.radio.Connected || a.radio.Auto) {
			return nil, errors.New("请停止连接，正常关机后取卡")
		}
		var req settingsRequest
		if e := decode(w, r, &req); e != nil {
			return nil, e
		}
		raw, name, e := a.data.exportSettings(req, a.note)
		if e != nil {
			return nil, e
		}
		w.Header().Set("Content-Type", "application/zip")
		w.Header().Set("Content-Disposition", fmt.Sprintf(`attachment; filename="%s"`, name))
		w.Header().Set("X-Download-Name", name)
		w.Header().Set("Content-Length", fmt.Sprint(len(raw)))
		_, _ = w.Write(raw)
		return nil, nil
	}
	return nil, errors.New("未知的安装与恢复操作")
}

// Recheck the side-by-side distribution at plan and execution. This leaves
// any unsaved changes in the package editor intact.
func (a *station) planPackage(req *PlanRequest) (*Package, error) {
	if !req.Bundled {
		return a.pkg, nil
	}
	if req.Action != "provision" && req.Action != "install" {
		return nil, errors.New("此操作无法使用随附 SD 程序")
	}
	a.note("复核随附 P2.3 发行包", 0, 1)
	p, e := openBundledP2()
	if e != nil {
		return nil, e
	}
	if req.PackageID != "" && req.PackageID != p.View.ID {
		return nil, errors.New("随附 P2.3 包已变化")
	}
	req.PackageID = p.View.ID
	return p, nil
}
