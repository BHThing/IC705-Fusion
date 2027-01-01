package main

import (
	"bytes"
	"errors"
	"fmt"
	"hash/crc32"
	"image/color"
	"testing"
)

type tinyWire struct {
	*bytes.Reader
	tx []byte
}

func (w *tinyWire) Read(p []byte) (int, error)  { return w.Reader.Read(p[:min(3, len(p))]) }
func (w *tinyWire) Write(p []byte) (int, error) { w.tx = append(w.tx, p...); return len(p), nil }
func (w *tinyWire) Close() error                { return nil }

func TestBoundedTransfers(t *testing.T) {
	data := []byte("an embedded ic705> \x00\n string")
	line := fmt.Sprintf("get LANG.TXT %d 0 %d\r\n", len(data), len(data))
	tail := fmt.Sprintf("crc %08x\r\nic705> ", crc32.ChecksumIEEE(data))
	valid := []byte("get LANG.TXT\r\n" + line + string(data) + tail)
	w := &tinyWire{Reader: bytes.NewReader(valid)}
	con := &p2Console{wire: w}
	got, e := con.transfer(releaseText)
	must(t, e)
	if !bytes.Equal(got, data) || string(w.tx) != "get LANG.TXT\r" {
		t.Fatal("mismatched bytes")
	}
	for _, msg := range []string{"get LANG.TXT 9000000 0 9000000\r\n", "get LANG.TXT 256 1 255\r\n", "get LANG.TXT 240 0 230\r\n", line + string(data) + "crc 00000000\r\nic705> ", line + string(data[:5])} {
		w.Reset([]byte(msg))
		if _, e = con.transfer(releaseText); e == nil {
			t.Fatal(msg)
		}
	}
	w.Reset([]byte("shot\r\nerror: hidden while a password is typed\r\nic705> "))
	if _, e = con.transfer(displayPixels); !errors.Is(e, errPrivate) {
		t.Fatal(e)
	}
	w.Reset([]byte("shot 480 272 RGB565 100\r\n"))
	if _, e = con.transfer(displayPixels); !errors.Is(e, errSequence) {
		t.Fatal(e)
	}
	before := len(w.tx)
	if _, e = con.transfer(9); e == nil || len(w.tx) != before {
		t.Fatal("invalid command sent")
	}
	w.Reset([]byte("error: LANG.TXT: not found\r\nic705> "))
	if _, e = con.transfer(releaseText); !errors.Is(e, errUnavailable) {
		t.Fatal(e)
	}
}
func TestScreenFormats(t *testing.T) {
	ref, e := testPattern(false)
	must(t, e)
	img, e := importCapture(ref.PNG)
	must(t, e)
	if img.SHA != ref.SHA {
		t.Fatal("PNG round trip")
	}
	if _, e := importCapture(img.PNG[:80]); e == nil {
		t.Fatal("invalid PNG")
	}
	if _, e := framebuffer(make([]byte, lcdBytes-1)); e == nil {
		t.Fatal("invalid size")
	}
	data := make([]byte, lcdBytes)
	le.PutUint16(data, 0xf800)
	le.PutUint16(data[2:], 0x7e0)
	le.PutUint16(data[4:], 0x1f)
	lcd, e := framebuffer(data)
	must(t, e)
	if lcd.RGBAAt(0, 0).R != 255 || lcd.RGBAAt(1, 0).G != 255 || lcd.RGBAAt(2, 0).B != 255 {
		t.Fatal("RGB565")
	}
	for _, depth := range []int{8, 16, 24, 32} {
		offset := 54
		if depth == 8 {
			offset += 1024
		}
		if depth == 16 {
			offset += 12
		}
		row := lcdWidth * depth / 8
		d := make([]byte, offset+row*lcdHeight)
		copy(d, "BM")
		le.PutUint32(d[2:], uint32(len(d)))
		le.PutUint32(d[10:], uint32(offset))
		le.PutUint32(d[14:], 40)
		le.PutUint32(d[18:], 480)
		le.PutUint32(d[22:], 272)
		le.PutUint16(d[26:], 1)
		le.PutUint16(d[28:], uint16(depth))
		end := len(d) - row
		switch depth {
		case 8:
			d[end] = 1
			d[60] = 255
		case 16:
			le.PutUint32(d[30:], 3)
			le.PutUint32(d[54:], 0xf800)
			le.PutUint32(d[58:], 0x7e0)
			le.PutUint32(d[62:], 31)
			le.PutUint16(d[end:], 0xf800)
		default:
			d[end+2] = 255
		}
		img, e := importCapture(d)
		must(t, e)
		if img.pixels.RGBAAt(0, 0) != (color.RGBA{255, 0, 0, 255}) || img.pixels.RGBAAt(0, 271).R != 0 {
			t.Fatal(depth)
		}
		le.PutUint32(d[22:], ^uint32(271))
		img, e = importCapture(d)
		must(t, e)
		if img.pixels.RGBAAt(0, 271).R != 255 {
			t.Fatal("top-down")
		}
		if _, e := importCapture(d[:len(d)-1]); e == nil {
			t.Fatal("missing row")
		}
		le.PutUint32(d[10:], 0xfffffff0)
		if _, e := importCapture(d); e == nil {
			t.Fatal("bad offset")
		}
	}
}
func TestChangedPixels(t *testing.T) {
	a, e := testPattern(false)
	must(t, e)
	c, e := testPattern(true)
	must(t, e)
	pair := [2]*Capture{a, c}
	q := VisualRequest{Width: 480, Height: 272, LimitBP: 100, Base: a.SHA, Current: c.SHA}
	v, e := compareRegions(pair, q)
	must(t, e)
	if v.Changed != 78*52 || v.Status != "warn" || v.Bounds != "(310, 42) – (387, 93)" {
		t.Fatal(v)
	}
	q.LimitBP = 311
	v, e = compareRegions(pair, q)
	must(t, e)
	if v.Status != "pass" {
		t.Fatal(v)
	}
	q.Width = 310
	q.LimitBP = 0
	v, e = compareRegions(pair, q)
	must(t, e)
	if v.Changed != 0 || v.Status != "pass" {
		t.Fatal(v)
	}
	q.X = 171
	if _, e = compareRegions(pair, q); e == nil {
		t.Fatal("bad bounds")
	}
	q.X = 0
	q.Current = a.SHA
	if _, e = compareRegions(pair, q); e == nil {
		t.Fatal("changed capture")
	}
}
func TestP2LabelResult(t *testing.T) {
	p := P2Status{Label: "P2.4", LabelAt: nowUTC(), LabelSHA: base.Files[langFile]}
	x := Run{Cases: templates(), ExpectedLabelSHA: p.LabelSHA}
	x.checkLabel(p)
	if x.item("P05").Status != "pass" || len(x.Issues) != 0 {
		t.Fatal(x.Issues)
	}
	x.ExpectedLabelSHA = sum([]byte("v2"))
	x.checkLabel(p)
	if x.item("P05").Status != "warn" || x.Issues[0].Code != "P2-PACKAGE" {
		t.Fatal(x.Issues)
	}
	r := newRadio(true)
	must(t, r.connect(Connection{Safe: true, Address: "A4", Baud: 19200}))
	defer r.stop()
	must(t, r.startConsole(OpenP2{Confirm: true, Session: r.Session, ReadLabel: true}, true))
	if r.P2.Label != "P2.4" {
		t.Fatal("missing simulated label")
	}
	if r.readyForProduct("stale") == nil {
		t.Fatal("stale session")
	}
	r.Reading.TX = true
	if r.readyForProduct(r.Session) == nil {
		t.Fatal("should block TX")
	}
}
