package main

import (
	"errors"
	"fmt"
	"math"
	"slices"
	"strings"
	"time"
)

const reportSchema = "IC705-TEST-1"

type TestCase struct {
	ID, Name, Method, How, Status, Detail string
	Runs, Failures                        int
}
type Finding struct {
	Before, Following                                                         []Sample
	Level, Code, Category, Title, First, Last, Evidence, Request, Reply, Next string
	Count                                                                     int
	State                                                                     Reading
}
type Sample struct {
	At             string
	Frequency      int64
	Mode           string
	Filter, Signal int
	TX, Online     bool
	LongestMS      int64
}
type DeviceReport struct {
	Driver, USBRevision, Host                                               string
	Device, USB, Port, ID, Address, Profile, ReportedVersion, RuntimeBanner string
	Baud                                                                    int
}
type NoteRequest struct{ ID, Case, Status, Note string }
type StartRequest struct {
	Title, Version, Session string
	Seconds                 int
}
type Run struct {
	Components                                                        []VersionResult
	Minutes                                                           []Minute
	LostMinutes, UnlistedEvents                                       int
	FirstSetup, Setup                                                 *Settings
	Changes                                                           []string
	ExpectedLabelSHA                                                  string
	Visuals                                                           []VisualResult
	Target                                                            *Challenge
	PanelRecords                                                      []Challenge
	Excursions                                                        []Excursion
	Schema, ID, Tool, Title, Started, Updated, Ended, Reason          string
	Demo                                                              bool
	Duration, Elapsed                                                 int
	Device                                                            DeviceReport
	FileName, FileSHA, PackageVersion, PackageFingerprint             string
	Cycles, OKCycles, Drops, Reconnects, Slow, CoreReads, LostSamples int
	PeakMS, P95MS                                                     int64
	State                                                             Reading
	P2                                                                *P2Status
	Meters                                                            []Meter
	Checks                                                            []Check
	Control                                                           *Check
	Cases                                                             []TestCase
	Issues                                                            []Finding
	Points                                                            []Sample
	Logs                                                              *LogSummary
	Notes                                                             []string
	// A capture from before Start cannot pass a new check when TX, a lost
	// console or an unplug prevents obtaining a fresh sample.
	startP2    *P2Status
	startSetup *Settings
	// Transient counters are excluded from the exported JSON.
	latency             []int64
	lastP2              *P2Status
	lastMeter           string
	stalled, slowStreak int
	lastSeq             string
	lastObservation     time.Time
}

func templates() []TestCase {
	list := []TestCase{}
	add := func(id, name, method, how string) {
		list = append(list, TestCase{ID: id, Name: name, Method: method, How: how, Status: "pending"})
	}
	for i, c := range checks {
		add(fmt.Sprintf("C%02d", i+1), c.Title, "自动", fmt.Sprintf("发送 %s，复核回包、格式和有效范围", hexLine(c.Cmd)))
	}
	add("C06", "连接稳定性", "自动", "持续轮询，记录超时、断线和重连。至少取得 3 轮数据")
	add("C07", "扩展仪表", "自动", "读取当前固件提供的静噪和仪表，未支持项单列")
	add("C08", "原厂设置快照", "自动", "在识别出的原厂端口读取 USB、截图、DV 和功率上限。比较相邻快照并提示设置变化")
	add("C09", "USB 键控复核", "自动", "读取原厂 USB SEND 和两项 USB Keying，检查是否均为 OFF")
	add("P01", "P2.6 运行信息", "P2.6", "读取独立控制台 info，核对系统标识与 CI-V 地址")
	add("P02", "接收 DSP", "P2.6", "在 RX 状态运行 rxcheck，检查 DSP 应答和状态字")
	add("P03", "界面任务与内存", "P2.6", "对比连续两次 info，检查 LVGL 计数和堆余量。不能替代触摸验证")
	add("P04", "USB 音频流", "P2.6", "音频流开启时比较丢包和欠载计数")
	add("P05", "P2.6 卡内发布版本", "P2.6", "读取 LANG.TXT 并核对内容。有关联 P2.6 包时比较此文件的 SHA-256，不能证明当前 CPU 版本或全卡内容")
	add("A01", "设置接收频率并回读", "操作", "在控制台确认设置另一个接收频率，程序读取实际值比较")
	add("A02", "设置模式并回读", "操作", "确认切换接收模式或 FIL，程序校验 ACK 和回读")
	add("A03", "前面板响应", "操作", "设定目标后在电台面板操作，电脑连续两次核对目标频率或模式。此项不发送设置帧")
	add("A04", "1 kHz 频率往返", "操作", "仅经确认后在接收 VFO 小幅调频，校验后尝试恢复原频率并再次读回")
	add("A05", "屏幕区域比对", "操作", "导入同一界面的两张 480 × 272 截图，选择检查区域。像素差超出容差时提示人工复核")
	add("A06", "原厂组件版本核对", "操作", "根据电台 Version 页手动录入，自动比对 Icom 公布的 9 项版本。未填完整时保持未覆盖")
	add("M01", "冷启动、版本与回退", "人工", "按启动路径分别冷启动，核对实际版本、设置及返回原厂路径")
	add("M02", "中英文、触控与频率输入", "人工", "切换界面语言并操作波段寄存器、直接输入和多功能仪表")
	add("M03", "ST-4001A/I 无线传图", "人工", "手机传入两张图片，核对接收完成、卡内文件与重启后预览")
	add("M04", "相册与 SSTV", "人工", "测试多图选择、收图存卡、制式列表、预览。删除仅用测试副本")
	add("M05", "D-STAR 与 C4FM 图片", "人工", "按当前模式核对图片入口、格式选择与接收解码。未实现的标记未覆盖")
	add("M06", "天气与传播", "人工", "核对 HF、V/U 数据来源、更新时间、失联状态和频段颜色")
	add("M07", "FT8 / FT4 与 CW", "人工", "用已知录音比对解码、时钟、模式入口与返回路径")
	add("M08", "APRS、GPS 和卫星", "人工", "测试定位、地图、过境预报和收包，核对时间与显示频率")
	add("M09", "数字模式与 ACARS", "人工", "使用已知样本逐项核对 DMR、C4FM、P26、NXDN、M17、FreeDV 和 ACARS")
	add("M10", "其他现场问题", "人工", "记录触发步骤、期望和实际结果，可补充未列出的用例")
	add("P06", "开机电源与位置来源", "P2.6", "读取最近开机样本的电源、充电状态、界面语言及定位来源。USB 断开即停止取样，不能据此判定关机后是否充电。")
	add("M11", "扩展菜单及语言", "人工", "中文模式分别打开天气/传播、卫星、地图，退出后立即核对文字。记录最长黑屏时间、菜单是否保持中文和诊断口是否重连。")
	add("M12", "保存与切换固定坐标", "人工", "保存一次有效定位，切回实时 GPS，手动输入一组测试坐标。重新开机后核对位置来源、方向和地图。不要在报告中填写私人坐标。")
	add("P07", "滚轮、频差与滤波器读数", "P2.6", "对照接收状态中的当前值与编辑值。读数有效不等于验证了实体按键、实际发射频率或射频滤波指标。")
	add("P08", "校时来源与网络状态", "P2.6", "检查时间来源、GPS 和 NTP 设置、联网状态及上次查询结果。离线时不会标记网络校时成功。")
	add("P09", "联网后更新了 NTP 样本", "P2.6", "打开 NTP 自动校时后开始监测，再连接无线网络。记录本轮新增的有效网络回复。自动触发须在 M18 单独核实。")
	add("P10", "主页和接收参数", "P2.6", "读取 VFO、记忆、主拨盘锁定、仪表、频谱、陷波及降噪状态。使用 M19 验证实际操作。")
	add("M13", "先关机再插 DC", "人工", "停止 USB 监测并拔掉 USB。用原装未充满电池正常关机，关机后随时接 DC，也可等 5 分钟再测。接线前关闭 13.8 V 电源，接好后才打开。全程看护，记录橙灯、电量、与原厂同条件的电流及充满停充熄灯，缺少证据时选未覆盖。")
	add("M14", "DUP 与滚轮调频差", "人工", "保持发射关闭。FUNCTION 第 2 页点 DUP 选方向，长按约 1 秒或转 MULTI 进入频差，核对步长和预计 TX。用主旋钮反调，EXIT 取消，ENT 保存，重启复读。")
	add("M15", "滤波器与双 PBT", "人工", "短按切换 FIL，长按进入面板。用 BW 和主旋钮调带宽。按 TWIN PBT 选择两路，长按清零。长按 DEF 恢复，确认 FM 和 D-STAR 只切换固定档。")
	add("M16", "MULTI 功能分配", "人工", "VFO 每格 1 kHz。检查记忆模式跳过空频道，RIT 和 ΔTX 微调与清零。长按快捷菜单项目分配，再点右上角解除。")
	add("M17", "DC 保持连接关机", "人工", "先停止监测，拔 USB。使用未充满的原装电池，关机前应已在 Fusion 识别到 13.8 V DC。保持接通不拔插。正常长按 POWER 后松开，检查熄屏、恢复充电和橙灯。全程看护，记录电量、原厂同条件的电流、满电停充和熄灯，异常发热或循环重启立即中止。")
	add("M18", "网络、GPS 和手动校时", "人工", "点主页时钟。关闭 GPS 校时，开启自动 NTP，联入可信 Wi-Fi。不点立即校时，检查上次查询时间和 UTC。关闭自动后单次查询，再测断网保持、GPS 优先和手动时区。最后恢复原先设置。")
	add("M19", "主页键位及滚轮", "人工", "关闭发射。核对表头短按和长按、A/B、CALL、锁定、AF、MULTI 以及 M.SCOPE。用上边带 USB 和 USB-D 核对各自的带宽。主页直接转 TWIN PBT，点按切换两路，按住约 1 秒清零，检查频率未变。")
	return list
}
func newRun(r *Radio, p *Package, demo bool, req StartRequest) (*Run, error) {
	if !r.Connected || r.Session == "" || req.Session != r.Session {
		return nil, errors.New("请连接电台并核对当前会话")
	}
	req.Title = strings.TrimSpace(req.Title)
	req.Version = strings.TrimSpace(req.Version)
	if req.Title == "" || req.Version == "" || !goodText(req.Title, 64, false) || !goodText(req.Version, 40, false) {
		return nil, errors.New("请填写测试名称和本轮版本标签")
	}
	if req.Seconds < 0 || req.Seconds > 86400 || (req.Seconds != 0 && req.Seconds < 10) {
		return nil, errors.New("定时长度应为 10 秒到 24 小时，或手动结束")
	}
	t := nowUTC()
	x := &Run{Schema: reportSchema, ID: time.Now().Format("20060102-150405-") + nonce()[:8], Tool: version, Title: req.Title, Demo: demo, Started: t, Updated: t, Duration: req.Seconds,
		Cases: templates(), Points: []Sample{}, Issues: []Finding{},
		Device: DeviceReport{Driver: r.Device.Driver, USBRevision: r.Device.Revision, Host: platformBuild(), Device: r.Device.Label, USB: r.Device.USB, Port: r.Device.Name, ID: r.Reading.Address, Address: r.Address, Profile: r.Profile, ReportedVersion: req.Version, Baud: r.Baud}}
	if p != nil {
		x.FileName = p.View.Name
		x.FileSHA = p.View.SourceSHA256
		x.PackageVersion = p.View.Meta.Version
		x.PackageFingerprint = p.project().ContentID
		if p.View.Kind == "fusion" {
			x.ExpectedLabelSHA = sum(p.data[langFile])
		}
	}
	return x, nil
}
func (x *Run) item(id string) *TestCase {
	for i := range x.Cases {
		if x.Cases[i].ID == id {
			return &x.Cases[i]
		}
	}
	return nil
}
func (x *Run) test(id, status, detail string) {
	c := x.item(id)
	if c == nil {
		return
	}
	c.Runs++
	if status == "fail" {
		c.Failures++
	}
	if c.Status == "fail" && status != "fail" || c.Status == "warn" && status == "pass" {
		return
	}
	c.Status = status
	c.Detail = clipped(detail, 360)
}
func (x *Run) issue(level, code, category, title, why, next string, chk *Check) {
	now := nowUTC()
	for i := range x.Issues {
		f := &x.Issues[i]
		if f.Code == code && f.Title == title && f.Level == level {
			f.Last = now
			f.Count++
			return
		}
	}
	if len(x.Issues) >= 150 {
		x.UnlistedEvents++
		return
	}
	f := Finding{Before: slices.Clone(x.Points[max(0, len(x.Points)-4):]), Level: level, Code: code, Category: category, Title: title, First: now, Last: now, Count: 1, Evidence: clipped(why, 500), Next: next, State: x.State}
	if chk != nil {
		f.Request = chk.Request
		f.Reply = chk.Reply
	}
	x.Issues = append(x.Issues, f)
}
func (x *Run) note(req NoteRequest) error {
	if req.ID != x.ID || !goodText(req.Note, 600, true) {
		return errors.New("轮次不一致或说明过长")
	}
	c := x.item(req.Case)
	if c == nil || c.Method != "人工" {
		return errors.New("自动判定结果不可手工改写")
	}
	if req.Status != "pass" && req.Status != "fail" && req.Status != "na" && req.Status != "warn" {
		return errors.New("请选择实测结论")
	}
	if strings.TrimSpace(req.Note) == "" {
		return errors.New("请记录实际观察或未测原因")
	}
	if len(x.Notes) >= 100 {
		return errors.New("已记录 100 条，请开始下一轮")
	}
	note := cleanLogLine(req.Note)
	x.Notes = append(x.Notes, nowUTC()+" · "+c.Name+" · "+req.Status+" · "+note)
	x.test(req.Case, req.Status, note)
	if req.Status == "fail" || req.Status == "warn" {
		level := "error"
		if req.Status == "warn" {
			level = "warn"
		}
		x.issue(level, c.ID, "人工复现", c.Name, note, "按记录的步骤复测，保留屏幕和对照版本证据", nil)
	}
	x.Updated = nowUTC()
	return nil
}
func (x *Run) elapsed(t time.Time) int {
	start, e := time.Parse(time.RFC3339, x.Started)
	if e != nil {
		return 0
	}
	return max(0, int(t.Sub(start).Seconds()))
}
func (x *Run) observe(r *Radio, was bool, e error, record bool) {
	now := time.Now()
	x.Updated = nowUTC()
	x.Elapsed = x.elapsed(now)
	if !record {
		return
	}
	online := r.Connected
	if !x.lastObservation.IsZero() && now.Sub(x.lastObservation) > 9*time.Second {
		gap := int(now.Sub(x.lastObservation).Seconds())
		x.issue("warn", "GAP", "电脑采集", "采样出现间隔", fmt.Sprintf("相邻两轮相隔 %d 秒；期间的状态未知", gap), "检查电脑休眠、卡顿和耗时文件操作", nil)
		x.test("C06", "warn", "采样出现长间隔")
	}
	x.lastObservation = now
	x.Cycles++
	sample := Sample{At: x.Updated, Online: online}
	if was && !online {
		x.Drops++
		why := "连接已中断"
		if e != nil {
			why = e.Error()
		}
		x.issue("error", "LINK", "通信", "CI-V 连接中断", why, "检查 USB 线、串口占用、供电和电台重启记录。该事件本身不能证明固件崩溃", nil)
		x.test("C06", "fail", why)
	}
	if !was && online {
		x.Reconnects++
	}
	if online {
		rd := r.Reading
		x.State = rd
		sample.Frequency = rd.Frequency
		sample.Mode = rd.Mode
		sample.Filter = rd.Filter
		sample.Signal = rd.Signal
		sample.TX = rd.TX
		x.OKCycles++
		if x.OKCycles >= 3 {
			x.test("C06", "pass", "已获得至少 3 轮完整读数")
		}
		x.Checks = append([]Check(nil), r.Checks...)
	}
	if online || was {
		for _, k := range r.recent {
			id := ""
			for i, c := range checks {
				if c.Title == k.Title {
					id = fmt.Sprintf("C%02d", i+1)
					break
				}
			}
			if id == "" {
				continue
			}
			x.CoreReads++
			if k.OK {
				x.test(id, "pass", k.Value)
				x.latency = append(x.latency, k.Millis)
				sample.LongestMS = max(sample.LongestMS, k.Millis)
				x.PeakMS = max(x.PeakMS, k.Millis)
			} else {
				x.test(id, "fail", k.Problem)
				x.issue("error", id, "协议", k.Title+"读取异常", k.Problem, "复核回包、当前工作模式及同一电台在基准版本下的表现", &k)
			}
		}
		if len(x.latency) > 500 {
			x.latency = x.latency[len(x.latency)-500:]
		}
		if len(x.latency) > 0 {
			v := slices.Clone(x.latency)
			slices.Sort(v)
			x.P95MS = v[int(math.Ceil(float64(len(v))*.95))-1]
		}
		if sample.LongestMS >= 300 {
			x.Slow++
			x.slowStreak++
			if x.slowStreak == 3 {
				x.issue("warn", "SLOW", "通信", "连续 3 轮响应偏慢", "单次成功通信耗时 ≥ 300 ms", "检查共享 USB 总线和 CPU 占用，比较原厂基准", nil)
				x.test("C06", "warn", "连续多轮通信耗时偏高")
			}
		} else {
			x.slowStreak = 0
		}
	}
	if online && r.MeterTime != "" && r.MeterTime != x.lastMeter {
		x.lastMeter = r.MeterTime
		x.Meters = slices.Clone(r.Meters)
		n := 0
		for _, m := range r.Meters {
			if m.OK {
				n++
				continue
			}
			x.issue("warn", "METER-"+m.Code, "适配", m.Title+"未读到", m.Problem, "核实本版本对此可选指令的支持情况，未支持不等于系统故障", &Check{Request: m.Code, Reply: m.Reply})
		}
		st := "pass"
		if n == 0 || n != len(r.Meters) {
			st = "warn"
		}
		x.test("C07", st, fmt.Sprintf("本次扩展查询成功 %d / %d 项", n, len(r.Meters)))
	}
	if online && r.Setup != x.startSetup {
		x.observeSetup(r.Setup)
	}
	if online && r.P2 != nil && r.P2 != x.startP2 {
		x.observeP2(*r.P2)
	}
	x.addPoint(sample)
}
func (x *Run) observeP2(p P2Status) {
	if x.lastP2 != nil && p.Sequence == x.lastP2.Sequence && p.Time == x.lastP2.Time && p.DSPTime == x.lastP2.DSPTime && p.DSP == x.lastP2.DSP && p.LabelAt == x.lastP2.LabelAt && p.LabelSHA == x.lastP2.LabelSHA {
		return
	}
	prev := x.lastP2
	if prev == nil || prev.LabelAt != p.LabelAt || prev.LabelSHA != p.LabelSHA {
		x.checkLabel(p)
	}
	if prev != nil && prev.Sequence == p.Sequence && prev.Time == p.Time {
		x.lastP2 = &p
		x.P2 = &p
		return
	}
	for _, lf := range p.Incoming {
		level := "warn"
		if lf.Level == "F" || lf.Level == "E" {
			level = "error"
		}
		message := "开机后 " + lf.Elapsed + " 秒 · " + lf.Detail
		x.issue(level, "P2-"+lf.Level+"-"+lf.Tag, "P2.6 运行日志", "控制台 "+lf.Level+" · "+lf.Tag, message, "核对设备运行秒数与现场操作，结合 SD 日志复测。接收时间可能晚于发生时间", nil)
	}
	x.lastP2 = &p
	x.P2 = &p
	x.Device.RuntimeBanner = p.Banner
	x.test("P01", "pass", p.Banner)
	var prior *LiveSample
	if prev != nil {
		prior = prev.Live
	}
	x.observeLive(p.Live, prior)
	x.observePanel(p.Panel, p.PanelSeen)
	x.observeTimeHome(p, prev)
	if p.DSPTime != "" && (prev == nil || p.DSPTime != prev.DSPTime || p.DSP != prev.DSP) {
		s := "pass"
		detail := fmt.Sprintf("%s · %d/%d 应答，%d 状态字", p.DSP, p.Answered, p.Polls, p.Words)
		if p.DSP == "无应答" {
			s = "fail"
			x.issue("error", "DSP", "接收机", "DSP 无应答", detail, "在相同接收条件下重测，核对 DSP 启动日志和 SD 程序文件", &Check{Request: "rxcheck"})
		} else if p.DSP != "有应答" {
			s = "warn"
			x.issue("warn", "DSP-OFF", "接收机", "接收机尚未运行", detail, "核对接收模式及电台是否正在启动", nil)
		}
		x.test("P02", s, detail)
	}
	if p.CardLog == "写入已停止" {
		x.test("P01", "warn", p.CardLog)
		x.issue("warn", "CARD", "存储", "电台日志写卡已停止", p.CardLog, "备份后检查空间、文件系统和卡片状态", nil)
	}
	if p.Total > 0 && p.Free*100 < p.Total*3 {
		x.test("P03", "warn", "剩余堆内存低于 3%")
		x.issue("warn", "HEAP", "资源", "可用堆内存偏低", fmt.Sprintf("%d / %d 字节，小于 3%% 观察阈值", p.Free, p.Total), "比较同一页面连续多轮数据。单次低余量不能证明泄漏", nil)
	}
	if prev == nil || p.Time == prev.Time {
		return
	}
	if p.Frames < prev.Frames || p.Requests < prev.Requests {
		x.test("P03", "warn", "运行计数回退")
		x.issue("warn", "RESET", "运行状态", "检测到运行计数回退", "图形任务或 CI-V 计数比上一轮小", "核对是否手动重启、计数溢出或看门狗复位", nil)
		x.stalled = 0
		return
	}
	if p.Frames == prev.Frames {
		x.stalled++
		if x.stalled >= 3 {
			x.test("P03", "warn", "界面计数连续 3 次未增长")
			x.issue("warn", "UI-STALL", "界面", "界面刷新计数停滞", fmt.Sprintf("LVGL 轮次仍为 %d", p.Frames), "查看触摸是否有响应，核对睡眠状态和前台应用", nil)
		}
	} else {
		x.stalled = 0
		x.test("P03", "pass", fmt.Sprintf("界面轮次 +%d，可用堆 %d B", p.Frames-prev.Frames, p.Free))
	}
	if p.NG > prev.NG {
		x.issue("warn", "NG", "协议", "P2.6 拒绝指令计数增加", fmt.Sprintf("%d → %d", prev.NG, p.NG), "核对频率、模式与当前支持的指令", nil)
	}
	if p.Resets > prev.Resets {
		x.issue("warn", "USB-RESET", "通信", "USB 总线复位计数增加", fmt.Sprintf("%d → %d", prev.Resets, p.Resets), "排查线缆、更换端口或供电变化", nil)
	}
	if p.Audio == "ON, streaming" && prev.Audio == p.Audio {
		st := "pass"
		reason := fmt.Sprintf("丢包 %+d，欠载 %+d", p.Dropped-prev.Dropped, p.Underruns-prev.Underruns)
		if p.Dropped != prev.Dropped || p.Underruns != prev.Underruns {
			st = "warn"
			x.issue("warn", "AUDIO", "音频", "USB 音频异常计数有变化", reason, "复测同一采样率与缓冲设置，核对电脑负载", nil)
		}
		x.test("P04", st, reason)
	}
}
func (x *Run) trackControl(action string, c Check) {
	if c.Title != "设置频率" && c.Title != "设置模式" {
		return
	}
	id := "A01"
	if action == "mode" {
		id = "A02"
	}
	x.Control = &c
	if c.OK {
		x.test(id, "pass", "ACK 及回读一致 · "+c.Value)
	} else {
		x.test(id, "fail", c.Problem)
		x.issue("error", id, "控制回读", c.Title+"未通过", c.Problem, "检查过滤器、模式限制、前面板操作和指令回包，再复测", &c)
	}
}
