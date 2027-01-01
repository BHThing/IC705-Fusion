package main

import (
	"archive/zip"
	"bytes"
	"encoding/csv"
	"fmt"
	"html"
	"html/template"
	"regexp"
	"strconv"
	"strings"
	"time"
)

var timeRE = regexp.MustCompile(`^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z$`)

func statusText(s string) string {
	return map[string]string{"pass": "通过", "fail": "失败", "error": "错误", "warn": "待复查", "na": "不适用", "pending": "未覆盖"}[s]
}
func envLabel(demo bool) string {
	if demo {
		return "模拟演练 · 非实机数据"
	}
	return "USB 实机测试"
}
func headerSummary(x *Run) string {
	var er, wr, pass, pending int
	for _, v := range x.Issues {
		if v.Level == "error" {
			er++
		} else {
			wr++
		}
	}
	for _, t := range x.Cases {
		switch t.Status {
		case "pass":
			pass++
		case "pending":
			pending++
		}
	}
	return fmt.Sprintf("%d 项通过  ·  %d 类错误  ·  %d 类待复查  ·  %d 项未覆盖", pass, er, wr, pending)
}

var reportT = template.Must(template.New("desk").Funcs(template.FuncMap{"state": statusText, "env": envLabel, "result": headerSummary, "join": func(a []string) string {
	if len(a) == 0 {
		return "无"
	}
	return strings.Join(a, "、")
}}).Parse(`<!doctype html>
{{define "sliceRows"}}{{range .}}<tr><td>{{.At}}</td><td>{{if .Online}}{{if .TX}}TX{{else}}RX{{end}}{{else}}离线{{end}}</td><td>{{if .Online}}{{.Frequency}} Hz · {{.Mode}} · FIL{{.Filter}}{{else}}—{{end}}</td><td>{{if .Online}}{{.Signal}} · {{.LongestMS}} ms{{else}}—{{end}}</td></tr>{{end}}{{end}}
<html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'">
<title>{{.Run.Title}} · IC-705 验证报告</title>
<style>body{max-width:980px;margin:42px auto;padding:0 24px;color:#192f42;font:14px/1.65 "Microsoft YaHei","Noto Sans CJK SC",sans-serif}header{border-top:5px solid #08786d;padding:18px 0 6px}header b{color:#08786d;letter-spacing:1px}h1{font-size:28px;line-height:1.28;margin:14px 0}h2{font-size:19px;margin:26px 0 9px}table{width:100%;border-collapse:collapse;font-size:13px}th,td{text-align:left;vertical-align:top;padding:8px 10px;border-bottom:1px solid #dfe7ed;overflow-wrap:anywhere}th{background:#edf4f6;white-space:nowrap}strong,.pass{color:#097669}.error,.fail{color:#ae3c2b}.warn{color:#996011}.small,footer{color:#53687b;font-size:12px}.summary{background:#edf6f6;font-weight:bold;padding:11px 15px}p,article,li,code{overflow-wrap:anywhere}article{border-left:3px solid #cfdae2;padding:0 12px;margin:16px 0;break-inside:avoid}code{font:12px/1.7 Consolas,monospace}footer{margin:28px 0;border-top:1px solid #adb9c4;padding-top:12px}tr{break-inside:avoid}@media print{body{margin:0;padding:0;font:11px/1.5 sans-serif}td,th{font-size:10px;padding:4px}h2{break-after:avoid}} </style>
{{with .Run}}<header><b>IC-705 STATION DESK &nbsp; / &nbsp; {{env .Demo}}</b><h1>{{.Title}}</h1>
<div>{{.ID}}　·　{{.Started}}　至　{{if .Ended}}{{.Ended}}{{else}}未正常结束或进行中{{end}}　{{.Reason}}</div></header>
<p class="summary">{{result .}}</p>
<table><tr><th>操作员版本标签</th><td>{{.Device.ReportedVersion}}</td><th>运行时自报标识</th><td>{{if .Device.RuntimeBanner}}{{.Device.RuntimeBanner}}{{else}}未读出{{end}}</td></tr>
<tr><th>设备</th><td>{{.Device.Device}}<br>{{.Device.USB}}</td><th>连接参数</th><td>{{.Device.Port}} · {{.Device.Baud}} bps · {{.Device.Address}}h<br>CI-V ID {{.Device.ID}}h</td></tr>
<tr><th>电脑系统</th><td>{{.Device.Host}}</td><th>驱动 / USB 修订</th><td>{{if .Device.Driver}}{{.Device.Driver}}{{else}}未读出{{end}}　{{.Device.USBRevision}}</td></tr>
<tr><th>采集</th><td>{{.OKCycles}} / {{.Cycles}} 轮在线 · {{.Elapsed}} 秒</td><th>通信</th><td>{{.Drops}} 次中断 · {{.Reconnects}} 次恢复</td></tr>
<tr><th>响应时间</th><td>P95 {{.P95MS}} ms · 峰值 {{.PeakMS}} ms</td><th>核心查询</th><td>{{.CoreReads}} 次 · {{.Slow}} 轮偏慢</td></tr>
{{if .FileName}}<tr><th>关联文件</th><td colspan="3">{{.FileName}} · 项目 {{.PackageVersion}}<br>原文件 SHA-256 <code>{{.FileSHA}}</code><br>当前内容索引 <code>{{.PackageFingerprint}}</code></td></tr>{{end}}</table>
<p class="small">版本标签和关联文件由操作员提供，CI-V ID 不代表固件版本。运行时标识独立取自 P2.5 控制台。导入文件不能证明它已在电台运行。</p>
{{end}}{{with .Comparison}}<h2>与基准版本比较</h2><p>{{.Base}} → {{.Current}} · P95 {{.BaselineP95}} → {{.CurrentP95}} ms<br>{{.Context}}</p>
{{if .SettingMatches}}<p>两轮均已读取 {{.SettingMatches}} 项原厂设置，其中 {{len .SettingChanges}} 项不同。</p>{{if .SettingChanges}}<table><tr><th>设置</th><th>基准</th><th>当前</th></tr>{{range .SettingChanges}}<tr><td>{{.Title}}</td><td>{{.Before}}</td><td>{{.After}}</td></tr>{{end}}</table>{{end}}{{end}}
<p>结果变差　{{join .Regressed}}<br>已改善　{{join .Improved}}<br>本轮未覆盖　{{join .Uncovered}}<br>新增异常　{{join .NewIssues}}</p>{{end}}
{{with .Run}}<h2>异常记录</h2>
{{range .Issues}}<article><b class="{{.Level}}">{{state .Level}}　{{.Code}} · {{.Title}}　× {{.Count}}</b><div class="small">{{.First}} — {{.Last}} · {{.Category}}</div>
{{.Evidence}}<br>{{.Next}}<br>{{if .State.Frequency}}最近状态　{{.State.Frequency}} Hz · {{.State.Mode}} · FIL{{.State.Filter}} · {{if .State.TX}}TX{{else}}RX{{end}}<br>{{end}}
{{if .Request}}<code>→ {{.Request}}<br>← {{if .Reply}}{{.Reply}}{{else}}未获得有效应答{{end}}</code>{{end}}
{{if or .Before .Following}}<details><summary>首次触发前后采样记录</summary><table><tr><th>时间</th><th>状态</th><th>频率与模式</th><th>S 表 / 最慢响应</th></tr>{{template "sliceRows" .Before}}<tr><th colspan="4">{{.First}} · 首次记录异常</th></tr>{{template "sliceRows" .Following}}</table></details>{{end}}</article>
{{else}}<p>本次采集范围内未记录异常。未覆盖项目仍需测试。</p>{{end}}
{{if .UnlistedEvents}}<p class="warn">达到 150 类异常上限，另有 {{.UnlistedEvents}} 条未列出。</p>{{end}}
<h2>功能验证</h2><table><tr><th>用例</th><th>方式</th><th>结果</th><th>验证条件与证据</th></tr>
{{range .Cases}}<tr><td>{{.ID}} · {{.Name}}</td><td>{{.Method}}</td><td class="{{.Status}}">{{state .Status}}</td><td>{{.How}}{{if .Detail}}<br><b>{{.Detail}}</b>{{end}}</td></tr>{{end}}</table>
{{range .Components}}<h2>原厂组件版本核对</h2><p>{{.When}} · {{.Source}} · {{.Summary}}</p><table><tr><th>组件</th><th>官方参考</th><th>人工录入</th><th>结果</th></tr>{{range .Fields}}<tr><td>{{.Name}}</td><td>{{.Expected}}</td><td>{{.Observed}}</td><td class="{{.Status}}">{{state .Status}}</td></tr>{{end}}</table>{{end}}
{{if .Visuals}}<h2>屏幕区域比对</h2><p class="small">起点为左上角。任一 RGB 通道差异超过 16 的像素计入变化。下列 SHA-256 对应 480 × 272 画面从左至右逐行的 RGBA 像素，原图未附入报告。</p>
{{range .Visuals}}<article><b class="{{.Status}}">{{state .Status}} · {{.Label}}　{{.Summary}}</b><br>{{.At}} · ({{.X}}, {{.Y}})　{{.Width}} × {{.Height}} · 差异范围 {{.Bounds}}<br>基准 {{.BaseSource}} <code>{{.Base}}</code><br>待测 {{.CurrentSource}} <code>{{.Current}}</code></article>{{end}}{{end}}
{{if .Notes}}<h2>人工复现记录</h2><ul>{{range .Notes}}<li>{{.}}</li>{{end}}</ul>{{end}}
{{if .Checks}}<h2>最近一次自检帧</h2><table><tr><th>项目</th><th>请求</th><th>回包</th><th>结果</th></tr>
{{range .Checks}}<tr><td>{{.Title}}</td><td><code>{{.Request}}</code></td><td><code>{{.Reply}}</code></td><td>{{.Value}}{{.Problem}} · {{.Millis}} ms</td></tr>{{end}}</table>{{end}}
{{if .Meters}}<h2>扩展仪表</h2><table><tr><th>项目</th><th>回包</th><th>读数</th></tr>{{range .Meters}}<tr><td>{{.Code}} · {{.Title}}</td><td><code>{{.Reply}}</code></td><td>{{.Value}}{{.Problem}}</td></tr>{{end}}</table>{{end}}
{{with .Setup}}<h2>原厂设置快照</h2><p>{{.At}} · {{.Count}} / 22 项已读取</p><table><tr><th>设置</th><th>读数</th><th>CI-V 指令</th><th>回包</th></tr>{{range .Values}}<tr><td>{{.Title}}</td><td>{{.Value}}{{.Problem}}</td><td><code>{{.Code}}</code></td><td><code>{{.Reply}}</code></td></tr>{{end}}</table>{{end}}
{{if .Changes}}<h2>轮次内设置变化</h2><ul>{{range .Changes}}<li>{{.}}</li>{{end}}</ul>{{end}}
{{with .P2}}<h2>P2.5 运行状态</h2>{{with .Clock}}<p>校时状态　{{.Summary}}</p>{{end}}{{with .Home}}<p>主页　{{.Tuning}}<br>接收参数　{{.Receive}}</p>{{end}}{{with .Panel}}<p>接收面板　{{.Tuning}}<br>滤波器　{{.Filter}}</p>{{end}}<p>{{.Time}} · {{.Banner}}{{if .LabelAt}}<br>卡内标题　{{.Label}} · {{.LabelNote}} · {{.LabelAt}}<br>LANG.TXT SHA-256 <code>{{.LabelSHA}}</code>{{end}}<br>堆余量 {{.Free}} / {{.Total}} B · 历史最低 {{.Minimum}} B · LVGL {{.Frames}} 轮 · 最慢 {{.WorstMS}} ms<br>DSP {{.DSP}} · {{.Answered}} / {{.Polls}} 次响应 · {{.Words}} 状态字<br>USB 复位 {{.Resets}} 次 · CI-V NG {{.NG}} 次 · 音频 {{.Audio}} · 卡日志 {{.CardLog}}{{with .Live}}<br>开机读数　{{.Summary}}<br>USB 断开后停止监测。此记录无法验证关机后的电流、亮灯与停充。{{end}}</p>{{end}}
{{with .Logs}}<h2>另附 SD 日志线索</h2><p>{{.Records}} 行 · {{.Errors}} 错误 · {{.Warnings}} 警告 · {{.Fatal}} 严重故障关键字<br>{{.Message}}</p>
<table><tr><th>文件与行号</th><th>运行秒数</th><th>级别</th><th>模块与摘要</th></tr>{{range .Findings}}<tr><td>{{.File}} #{{.Line}}</td><td>{{.Elapsed}}</td><td>{{.Level}}</td><td>{{.Tag}} · {{.Detail}}</td></tr>{{end}}</table>{{end}}
<footer>Station Desk {{.Tool}} · 所有报告时间为 UTC。响应时间 P95 取最近 500 次以内成功的核心查询。保留最近 3600 个采样点，已滚动移除 {{.LostSamples}} 点。minutes.csv 包含最近 {{len .Minutes}} 个有采样的 UTC 分钟汇总，已移除 {{.LostMinutes}} 段。<br>通信异常须结合硬件、接口与现场操作复核。本工具不自动发射，不对射频性能进行认证。</footer>{{end}}
</html>`))

func reportArchive(r *Run, c *Comparison) ([]byte, error) {
	var b, table, doc bytes.Buffer
	w := zip.NewWriter(&b)
	put := func(n string, data []byte) error {
		h := &zip.FileHeader{Name: n, Method: zip.Deflate}
		h.SetModTime(time.Now().UTC())
		h.SetMode(0644)
		f, e := w.CreateHeader(h)
		if e != nil {
			return e
		}
		_, e = f.Write(data)
		return e
	}
	if e := reportT.Execute(&doc, struct {
		Run        *Run
		Comparison *Comparison
	}{r, c}); e != nil {
		return nil, e
	}
	if e := put("report.html", doc.Bytes()); e != nil {
		return nil, e
	}
	if e := put("report.json", pretty(r)); e != nil {
		return nil, e
	}
	if c != nil {
		if e := put("comparison.json", pretty(c)); e != nil {
			return nil, e
		}
	}
	cw := csv.NewWriter(&table)
	cw.UseCRLF = true
	_ = cw.Write([]string{"UTC", "Online", "Hz", "Mode", "Filter", "TX", "S_raw", "slowest_ms"})
	for _, p := range r.Points {
		mode := ""
		for _, v := range modes {
			if v == p.Mode {
				mode = v
			}
		}
		at := ""
		if timeRE.MatchString(p.At) {
			at = p.At
		}
		_ = cw.Write([]string{at, strconv.FormatBool(p.Online), fmt.Sprint(p.Frequency), mode, fmt.Sprint(p.Filter), strconv.FormatBool(p.TX), fmt.Sprint(p.Signal), fmt.Sprint(p.LongestMS)})
	}
	cw.Flush()
	if e := cw.Error(); e != nil {
		return nil, e
	}
	if e := put("samples.csv", table.Bytes()); e != nil {
		return nil, e
	}
	mins, e := minuteTable(r)
	if e != nil {
		return nil, e
	}
	if e = put("minutes.csv", mins); e != nil {
		return nil, e
	}
	var md strings.Builder
	safe := func(t string) string { return html.EscapeString(strings.ReplaceAll(clipped(t, 640), "```", "'''")) }
	fmt.Fprintf(&md, "# IC-705 · %s\n\n%s　%s　%s\n\n%s\n\n", safe(r.Title), envLabel(r.Demo), safe(r.Device.ReportedVersion), safe(r.Started), headerSummary(r))
	fmt.Fprintf(&md, "设备　%s · %s · %d bps · %sh\n\n", safe(r.Device.Device), safe(r.Device.Port), r.Device.Baud, safe(r.Device.Address))
	for _, f := range r.Issues {
		fmt.Fprintf(&md, "## [%s] %s · %s\n\n- 分类　%s　× %d\n- 首次　%s　最近　%s\n- 观察　%s\n- 后续验证　%s\n", safe(f.Code), statusText(f.Level), safe(f.Title), safe(f.Category), f.Count, safe(f.First), safe(f.Last), safe(f.Evidence), safe(f.Next))
		if f.Request != "" {
			fmt.Fprintf(&md, "- 指令　%s\n- 回包　%s\n", safe(f.Request), safe(f.Reply))
		}
		fmt.Fprintln(&md)
	}
	if len(r.Issues) == 0 {
		fmt.Fprintln(&md, "未记录到异常。剩余用例请参阅 report.html。")
	}
	if e := put("issues.md", []byte(md.String())); e != nil {
		return nil, e
	}
	if e := w.Close(); e != nil {
		return nil, e
	}
	return b.Bytes(), nil
}
