package main

import (
	"errors"
	"fmt"
	"regexp"
	"strings"
)

// Reference values are from Icom's 1.40 and 1.41 release pages. These are
// independent of CI-V model ID, Windows USB driver version and the package.
type VersionField struct{ Name, Expected, Observed, Status string }
type VersionResult struct {
	When, Target, Status, Summary, Source string
	Checked, Matched                      int
	Fields                                []VersionField
}
type VersionRequest struct {
	ID, Target string
	Observed   []string
}

var componentRE = regexp.MustCompile("^[0-9A-Za-z._+-]{1,48}$")

func verifyVersions(req VersionRequest) (VersionResult, error) {
	v := VersionResult{Target: req.Target, When: nowUTC(), Source: "操作员按 Version 页面录入"}
	if req.Target != "1.40" && req.Target != "1.41" || len(req.Observed) != 9 {
		return v, errors.New("请选择官方参考版本，再核对九项组件")
	}
	expected := [9]string{req.Target, "1.01", "1.12", "1.00", "1.01", "1.11", "13196", "1.12 / 2.01", "2.0.0.0_2.2.0.7_3.17.0.4"}
	for i, name := range []string{"Main CPU", "Sub CPU", "DSP Program", "DSP Data", "FPGA", "DV DSP", "GPS", "Bluetooth", "WLAN"} {
		value := strings.TrimSpace(req.Observed[i])
		item := VersionField{name, expected[i], value, "pending"}
		if value != "" {
			if !componentRE.MatchString(value) {
				return v, fmt.Errorf("请核对 %s 的格式，未读取的项目留空", name)
			}
			v.Checked++
			if (i == 7 && (value == "1.12" || value == "2.01")) || (i != 7 && value == expected[i]) {
				item.Status = "pass"
				v.Matched++
			} else {
				item.Status = "warn"
			}
		}
		v.Fields = append(v.Fields, item)
	}
	if v.Checked == 0 {
		return v, errors.New("请填写电台实际显示的版本，未知项目留空")
	}
	v.Status = "pending"
	if v.Matched < v.Checked {
		v.Status = "warn"
	} else if v.Matched == 9 {
		v.Status = "pass"
	}
	v.Summary = fmt.Sprintf("官方 %s · %d 项相符，%d 项不同，%d 项未录入", v.Target, v.Matched, v.Checked-v.Matched, 9-v.Checked)
	return v, nil
}
func (b *Bench) versions(req VersionRequest) (VersionResult, error) {
	v, err := verifyVersions(req)
	if err != nil || req.ID == "" {
		return v, err
	}
	x := b.file
	if x == nil || x.ID != req.ID || len(x.Components) >= 12 {
		return VersionResult{}, errors.New("轮次已变更或已保存 12 次核对记录")
	}
	x.Components = append(x.Components, v)
	if c := x.item("A06"); c != nil && (c.Status == "pending" || v.Status != "pending") {
		x.test("A06", v.Status, v.Summary)
	}
	for _, item := range v.Fields {
		if item.Status == "warn" {
			x.issue("warn", "VERSION", "组件核对", item.Name+" 与参考版本不同", "手动记录 "+item.Observed+"，官方 "+v.Target+" 对应 "+item.Expected, "复核版本页、地区、选择的官方基准和录入内容，避免以单项差异断定升级失败", nil)
		}
	}
	x.Updated = nowUTC()
	b.save()
	return v, nil
}
