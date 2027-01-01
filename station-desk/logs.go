package main

import (
	"bufio"
	"bytes"
	"errors"
	"fmt"
	"regexp"
	"strings"
	"unicode/utf8"
)

type LogFinding struct {
	File                        string
	Line                        int
	Elapsed, Level, Tag, Detail string
}
type LogSummary struct {
	Files                                               []string
	Records, Errors, Warnings, Fatal, Filtered, Skipped int
	Findings                                            []LogFinding
	Message                                             string
}

var (
	logRE     = regexp.MustCompile(`^\s*([0-9]{1,9}\.[0-9]{3})\s+([EWID])\s+([A-Za-z0-9_./:+-]{1,28})\s+(.+)$`)
	fatalRE   = regexp.MustCompile(`(?i)\b(hard\s*fault|fatal exception|data abort|prefetch abort|kernel panic|panic|assert(ion)? failed|watchdog reset|stack overflow|undefined instruction|crash dump|malloc failed|out of memory)\b`)
	privateRE = regexp.MustCompile(`(?i)(pass(word|phrase|wd)?\s*[:=]|password|passphrase|api[ _-]?key|authorization|access[_ -]?token|bearer |token\s*[:=]|call[ _-]?sign|mycall|ssid|wi-?fi|latitude|longitude|NMEA|https?://|\$G[A-Z]...[,]|\b(?:[0-9]{1,3}\.){3}[0-9]{1,3}\b|[0-9A-F]{2}(?::[0-9A-F]{2}){5}|(?:^|\s)[+-]?\d{1,3}\.\d{4,}\s*[, ]\s*[+-]?\d{1,3}\.\d{4,})`)
	logNameRE = regexp.MustCompile(`(?i)^LOG[1-3]?\.TXT$`)
)

func clipped(s string, limit int) string {
	s = strings.Join(strings.Fields(strings.ToValidUTF8(s, "�")), " ")
	if utf8.RuneCountInString(s) > limit {
		return string([]rune(s)[:limit]) + "…"
	}
	return s
}
func cleanLogLine(text string) string {
	if privateRE.MatchString(text) {
		return "[可能含敏感信息，已隐藏]"
	}
	return clipped(text, 260)
}
func (log *LogSummary) addFile(name string, b []byte) error {
	if !logNameRE.MatchString(name) || len(b) > 1<<20 || bytes.IndexByte(b, 0) >= 0 {
		return errors.New("只接收 1 MiB 以内的 LOG.TXT 或 LOG1–3.TXT 文本日志")
	}
	log.Files = append(log.Files, strings.ToUpper(name))
	reader := bufio.NewScanner(bytes.NewReader(bytes.TrimPrefix(b, []byte{0xef, 0xbb, 0xbf})))
	line := 0
	for reader.Scan() {
		line++
		s := strings.TrimSpace(reader.Text())
		if s == "" {
			continue
		}
		m := logRE.FindStringSubmatch(s)
		if m == nil {
			log.Skipped++
			continue
		}
		log.Records++
		level := m[2]
		if level != "W" && level != "E" {
			continue
		}
		if level == "W" {
			log.Warnings++
		} else {
			log.Errors++
		}
		if fatalRE.MatchString(m[4]) {
			level = "F"
			log.Fatal++
		}
		detail := cleanLogLine(m[4])
		tag := m[3]
		if privateRE.MatchString(tag + " " + m[4]) {
			log.Filtered++
			detail = "[可能含敏感信息，已隐藏]"
			tag = "…"
		}
		f := LogFinding{strings.ToUpper(name), line, m[1], level, tag, detail}
		// Retain a bounded set, keeping the latest critical findings.
		log.Findings = append(log.Findings, f)
		if len(log.Findings) > 100 {
			index := 0
			for i, v := range log.Findings {
				if v.Level == "W" {
					index = i
					break
				}
				if v.Level != "F" && log.Findings[index].Level == "F" {
					index = i
				}
			}
			log.Findings = append(log.Findings[:index], log.Findings[index+1:]...)
		}
	}
	if e := reader.Err(); e != nil {
		return errors.New("日志行过长或读取失败")
	}
	log.Message = "仅按 P2.5 时间戳和 E/W 级别归类，保留至多 100 条线索。时间是设备启动后的秒数，历史日志不能直接归因于本轮固件。"
	if log.Records == 0 {
		log.Message = "未识别到 P2.5 格式的日志行，不能判断有无错误。"
	}
	return nil
}
func (s *Storage) scanLogs(volume string) (LogSummary, error) {
	var summary LogSummary
	v, e := s.resolve(volume)
	if e != nil {
		return summary, e
	}
	d, e := openDisk(v.dir)
	if e != nil {
		return summary, e
	}
	defer d.Close()
	if !volumeOK(v) {
		return summary, errors.New("仅支持 IC-705 FAT 或 exFAT 卡")
	}
	for _, k := range []string{"LOG3.TXT", "LOG2.TXT", "LOG1.TXT", "LOG.TXT"} {
		b, e := d.read(cardDir + "/" + k)
		if e != nil {
			return summary, e
		}
		if b != nil {
			if e = summary.addFile(k, b); e != nil {
				return summary, fmt.Errorf("%s · %w", k, e)
			}
		}
	}
	if len(summary.Files) == 0 {
		return summary, errors.New("未找到 IC-705/LOG.TXT 或 LOG1–3.TXT")
	}
	return summary, nil
}

// Only lines emitted after the initial banner/diagnostic backlog are
// considered live. The radio supplies its own uptime, not a UTC timestamp.
func collectP2(l *LogSummary, raw string) {
	_ = l.addFile("LOG.TXT", []byte(strings.ReplaceAll(raw, "\r", "\n")))
	for i := range l.Findings {
		l.Findings[i].File = "P2.5 USB"
	}
}
