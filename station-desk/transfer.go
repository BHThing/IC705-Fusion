package main

// These are the only binary transfers. Their wire names are constants.
// Never accept a command string, device filename or destination path from the browser.
import (
	"bytes"
	"errors"
	"fmt"
	"hash/crc32"
	"io"
	"strconv"
	"strings"
	"time"
)

const lcdWidth, lcdHeight = 480, 272
const lcdBytes = lcdWidth * lcdHeight * 2

type product uint8

const (
	displayPixels product = iota + 1
	releaseText
)

var errPrivate = errors.New("电台未提供画面。请确认 LCD 已开启，已退出密码界面且当前程序支持截图")
var errUnavailable = errors.New("电台未提供 LANG.TXT，请检查卡片和当前版本的只读接口")
var errSequence = errors.New("P2.4 传输长度、提示符或完整性检查不通过")

func (c *p2Console) transfer(which product) ([]byte, error) {
	var request string
	switch which {
	case displayPixels:
		request = "shot\r"
	case releaseText:
		request = "get LANG.TXT\r"
	default:
		return nil, errSequence
	}
	if c == nil || c.mock || c.wire == nil {
		return nil, errors.New("未连接实际诊断口")
	}
	n, e := c.wire.Write([]byte(request))
	if e != nil {
		return nil, e
	}
	if n != len(request) {
		return nil, io.ErrShortWrite
	}
	// The echo, prior log lines and a split CRLF are allowed before the header.
	// Once in binary mode, ignore ALL textual delimiters until the exact payload
	// size has arrived. A pixel or a line of the language file may look like one.
	buf := make([]byte, 0, 320<<10)
	chunk := make([]byte, 16<<10)
	offset, start, count := 0, 0, 0
	deadline := time.Now().Add(12 * time.Second)
	idle := time.Now().Add(3500 * time.Millisecond)
	prompt := []byte("ic705> ")
	for time.Now().Before(deadline) && time.Now().Before(idle) {
		n, e = c.wire.Read(chunk)
		if e != nil {
			return nil, e
		}
		if n == 0 {
			time.Sleep(time.Millisecond * 2)
			continue
		}
		idle = time.Now().Add(3500 * time.Millisecond)
		buf = append(buf, chunk[:n]...)
		if len(buf) > 640<<10 {
			return nil, errSequence
		}
		for start == 0 {
			j := bytes.IndexByte(buf[offset:], '\n')
			if j < 0 {
				if bytes.HasSuffix(buf, prompt) {
					if which == displayPixels {
						return nil, errPrivate
					}
					return nil, errUnavailable
				}
				if len(buf) > 64<<10 {
					return nil, errSequence
				}
				break
			}
			line := strings.TrimSpace(string(buf[offset : offset+j]))
			offset += j + 1
			if offset > 64<<10 {
				return nil, errSequence
			}
			if line == strings.TrimSpace(request) {
				continue
			}
			if which == displayPixels && strings.HasPrefix(line, "shot ") {
				if line != "shot 480 272 RGB565 261120" {
					return nil, errSequence
				}
				count = lcdBytes
				start = offset
			} else if which == releaseText && strings.HasPrefix(line, "get LANG.TXT ") {
				f := strings.Fields(line)
				if len(f) != 5 || f[2] != f[4] || f[3] != "0" {
					return nil, errSequence
				}
				count, e = strconv.Atoi(f[2])
				if e != nil || count <= 0 || count > 512<<10 || strconv.Itoa(count) != f[2] {
					return nil, errSequence
				}
				start = offset
			}
		}
		if start == 0 || len(buf) < start+count {
			continue
		}
		tail := buf[start+count:]
		if len(tail) > 96 {
			return nil, errSequence
		}
		if !bytes.HasSuffix(tail, prompt) {
			continue
		}
		end := strings.TrimSpace(string(tail[:len(tail)-len(prompt)]))
		data := buf[start : start+count]
		expected := ""
		if which == releaseText {
			expected = fmt.Sprintf("crc %08x", crc32.ChecksumIEEE(data))
		}
		if expected != end {
			return nil, errSequence
		}
		return data, nil
	}
	return nil, errors.New("P2.4 数据传输超时或被中断")
}
func (r *Radio) readyForProduct(session string) error {
	if !r.Connected || session == "" || r.Session != session || r.line == nil || r.console == nil || r.P2 == nil || r.Reading.TX {
		return errors.New("请在接收状态连接已确认的 Fusion P2.4 诊断口")
	}
	v := r.Reading
	if chk := r.line.readOne(3, &v); !chk.OK || v.TX {
		return errors.New("未确认接收状态，本次未请求画面或文件")
	}
	return nil
}
func (r *Radio) obtain(which product) ([]byte, error) {
	raw, e := r.console.transfer(which)
	if e != nil && !errors.Is(e, errPrivate) && !errors.Is(e, errUnavailable) {
		r.ConsoleError = e.Error() + "。诊断口已关闭，请核对后重新连接"
		r.endConsole()
	}
	return raw, e
}
func (r *Radio) readLabel(session string) error {
	if e := r.readyForProduct(session); e != nil {
		return e
	}
	p := r.P2
	p.LabelAt = nowUTC()
	p.Label, p.LabelSHA, p.LabelNote = "", "", ""
	if r.console.mock {
		p.Label, p.LabelSHA, p.LabelNote = "P2.4", base.Files[langFile], "模拟 P2.4 基准文件"
		return nil
	}
	raw, e := r.obtain(releaseText)
	if errors.Is(e, errUnavailable) {
		p.LabelNote = e.Error()
		return nil
	}
	if e != nil {
		return e
	}
	p.LabelSHA = sum(raw)
	if verifyP2(langFile, raw) != nil {
		p.LabelNote = "LANG.TXT 未通过 P2.4 内容校验，未采用文件中的版本标题"
		return nil
	}
	p.Label = getTitle(raw)
	p.LabelNote = "LANG.TXT 已核验"
	return nil
}

func (x *Run) checkLabel(p P2Status) {
	if p.LabelAt == "" {
		return
	}
	msg := p.LabelNote
	if p.Label != "" {
		msg = "卡内标题 " + p.Label + " · " + msg
	}
	status := "pass"
	switch {
	case p.Label == "":
		status = "warn"
		x.issue("warn", "P2-LABEL", "版本核对", "未能确认卡内发布标题", msg, "核对 SD 卡文件与 P2.4 基线，检查对应软件版本", nil)
	case x.ExpectedLabelSHA != "" && x.ExpectedLabelSHA != p.LabelSHA:
		status = "warn"
		msg += " · 与关联包中的 LANG.TXT 不一致"
		x.issue("warn", "P2-PACKAGE", "版本核对", "卡内标题文件与关联包不同", msg, "复核本轮关联包、卡片和发布号。标题不同不一定代表程序不同", nil)
	case x.ExpectedLabelSHA != "":
		msg += " · 与关联包中的 LANG.TXT 一致"
	}
	x.test("P05", status, msg)
}
