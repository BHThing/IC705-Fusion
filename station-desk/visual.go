package main

// These images only live in the workspace in memory. Persist measurements and
// content IDs in the report, never a screenshot, GPS location or filename.
import (
	"bytes"
	"errors"
	"fmt"
	"image"
	"image/color"
	"image/draw"
	"image/png"
	"math/bits"
	"net/http"
	"strings"
)

type Capture struct {
	Source, SHA, At string
	PNG             []byte
	pixels          *image.RGBA
}
type VisualRequest struct {
	ID, Base, Current, Label     string
	X, Y, Width, Height, LimitBP int
}
type VisualResult struct {
	VisualRequest
	Status, At, Summary, Bounds, BaseSource, CurrentSource string
	Changed, Total                                         int
}

var screenRect = image.Rect(0, 0, lcdWidth, lcdHeight)
var badImage = errors.New("仅支持 480 × 272 的有效 PNG 或未压缩 BMP 截图")

func from565(v uint16) color.RGBA {
	r, g, b := byte(v>>11), byte(v>>5&63), byte(v&31)
	return color.RGBA{r<<3 | r>>2, g<<2 | g>>4, b<<3 | b>>2, 255}
}
func framebuffer(data []byte) (*image.RGBA, error) {
	if len(data) != lcdBytes {
		return nil, errSequence
	}
	m := image.NewRGBA(screenRect)
	for i := 0; i < len(data); i += 2 {
		pix := from565(le.Uint16(data[i:]))
		j := i * 2
		m.Pix[j], m.Pix[j+1], m.Pix[j+2], m.Pix[j+3] = pix.R, pix.G, pix.B, 255
	}
	return m, nil
}
func importCapture(data []byte) (*Capture, error) {
	if len(data) > 2<<20 || len(data) < 40 {
		return nil, badImage
	}
	if string(data[:2]) == "BM" {
		img, e := readBMP(data)
		if e != nil {
			return nil, e
		}
		return newCapture(img, "导入 BMP")
	}
	src := bytes.NewReader(data)
	cfg, e := png.DecodeConfig(src)
	if e != nil || cfg.Width != lcdWidth || cfg.Height != lcdHeight {
		return nil, badImage
	}
	img, e := png.Decode(bytes.NewReader(data))
	if e != nil || img.Bounds() != screenRect {
		return nil, badImage
	}
	m := image.NewRGBA(screenRect)
	draw.Draw(m, screenRect, img, image.Point{}, draw.Src)
	if !m.Opaque() {
		return nil, errors.New("截图包含透明像素，请使用电台原始截图")
	}
	return newCapture(m, "导入 PNG")
}

// IC-705 screen capture dimensions, BITMAPINFOHEADER or later. Reject RLE,
// truncated files, inconsistent offsets, invalid masks and embedded images.
func readBMP(d []byte) (*image.RGBA, error) {
	if len(d) < 54 || string(d[:2]) != "BM" {
		return nil, badImage
	}
	off, head := int(le.Uint32(d[10:])), int(le.Uint32(d[14:]))
	h := int(int32(le.Uint32(d[22:])))
	if (head != 40 && head != 52 && head != 56 && head != 108 && head != 124) || off < 14+head || off > len(d) || le.Uint32(d[18:]) != lcdWidth || (h != lcdHeight && h != -lcdHeight) || le.Uint16(d[26:]) != 1 {
		return nil, badImage
	}
	depth, codec := int(le.Uint16(d[28:])), le.Uint32(d[30:])
	if depth != 8 && depth != 16 && depth != 24 && depth != 32 {
		return nil, badImage
	}
	if codec != 0 && (codec != 3 || depth != 16 && depth != 32) {
		return nil, badImage
	}
	stride := ((lcdWidth*depth + 31) / 32) * 4
	if off+stride*lcdHeight > len(d) {
		return nil, badImage
	}
	palette := 14 + head
	colors := int(le.Uint32(d[46:]))
	if depth == 8 {
		if colors == 0 {
			colors = 256
		}
		if colors > 256 || palette+4*colors > off {
			return nil, badImage
		}
	}
	masks := [3]uint32{0x7c00, 0x3e0, 0x1f}
	if codec == 3 {
		if off < 66 {
			return nil, badImage
		}
		var used uint32
		for i := range masks {
			mask := le.Uint32(d[54+i*4:])
			m := mask >> bits.TrailingZeros32(mask)
			if mask == 0 || mask>>depth != 0 || m > 255 || m&(m+1) != 0 || mask&used != 0 {
				return nil, badImage
			}
			masks[i] = mask
			used |= mask
		}
	}
	scale := func(v, mask uint32) byte {
		shift := bits.TrailingZeros32(mask)
		return byte(((v & mask) >> shift) * 255 / (mask >> shift))
	}
	out := image.NewRGBA(screenRect)
	for y := 0; y < lcdHeight; y++ {
		row := y
		if h > 0 {
			row = lcdHeight - 1 - y
		}
		src := d[off+row*stride:]
		for x := 0; x < lcdWidth; x++ {
			p := src[x*depth/8:]
			switch {
			case depth == 8:
				if int(p[0]) >= colors {
					return nil, badImage
				}
				q := d[palette+4*int(p[0]):]
				out.SetRGBA(x, y, color.RGBA{q[2], q[1], q[0], 255})
			case depth == 16 || codec == 3:
				v := uint32(le.Uint16(p))
				if depth == 32 {
					v = le.Uint32(p)
				}
				out.SetRGBA(x, y, color.RGBA{scale(v, masks[0]), scale(v, masks[1]), scale(v, masks[2]), 255})
			default:
				out.SetRGBA(x, y, color.RGBA{p[2], p[1], p[0], 255})
			}
		}
	}
	return out, nil
}
func newCapture(m *image.RGBA, source string) (*Capture, error) {
	if m == nil || m.Bounds() != screenRect || m.Stride != 4*lcdWidth || !m.Opaque() {
		return nil, badImage
	}
	var buf bytes.Buffer
	if e := png.Encode(&buf, m); e != nil {
		return nil, e
	}
	return &Capture{SHA: sum(m.Pix), At: nowUTC(), Source: source, PNG: buf.Bytes(), pixels: m}, nil
}
func testPattern(changed bool) (*Capture, error) {
	// Simulated test target, no vendor UI imagery.
	m := image.NewRGBA(screenRect)
	for x, c := range []color.RGBA{{237, 243, 243, 255}, {201, 209, 59, 255}, {37, 192, 192, 255}, {29, 155, 90, 255}, {167, 63, 131, 255}, {207, 83, 60, 255}, {53, 85, 180, 255}, {43, 55, 72, 255}} {
		draw.Draw(m, image.Rect(x*60, 0, (x+1)*60, 210), image.NewUniform(c), image.Point{}, draw.Src)
		g := uint8(20 + 30*x)
		draw.Draw(m, image.Rect(x*60, 210, (x+1)*60, 272), image.NewUniform(color.RGBA{g, g, g, 255}), image.Point{}, draw.Src)
	}
	if changed {
		draw.Draw(m, image.Rect(310, 42, 388, 94), image.NewUniform(color.RGBA{10, 29, 53, 255}), image.Point{}, draw.Src)
	}
	return newCapture(m, "演练 · 测试图案")
}
func compareRegions(pair [2]*Capture, q VisualRequest) (VisualResult, error) {
	var v VisualResult
	a, b := pair[0], pair[1]
	if a == nil || b == nil || a.SHA != q.Base || b.SHA != q.Current {
		return v, errors.New("两张画面已变更或不完整，请重新选择")
	}
	if q.X < 0 || q.Y < 0 || q.X >= lcdWidth || q.Y >= lcdHeight || q.Width <= 0 || q.Height <= 0 || q.Width > lcdWidth-q.X || q.Height > lcdHeight-q.Y || q.LimitBP < 0 || q.LimitBP > 10000 || !goodText(q.Label, 48, false) {
		return v, errors.New("请检查区域范围、容差和说明")
	}
	q.Label = strings.TrimSpace(q.Label)
	v = VisualResult{VisualRequest: q, At: nowUTC(), BaseSource: a.Source, CurrentSource: b.Source, Status: "pass", Bounds: "无", Total: q.Width * q.Height}
	left, top, right, bottom := lcdWidth, lcdHeight, -1, -1
	for y := q.Y; y < q.Y+q.Height; y++ {
		for x := q.X; x < q.X+q.Width; x++ {
			k := 4 * (y*lcdWidth + x)
			for ch := k; ch < k+3; ch++ {
				d := int(a.pixels.Pix[ch]) - int(b.pixels.Pix[ch])
				if d > 16 || d < -16 {
					v.Changed++
					left, top, right, bottom = min(left, x), min(top, y), max(right, x), max(bottom, y)
					break
				}
			}
		}
	}
	if v.Changed != 0 {
		v.Bounds = fmt.Sprintf("(%d, %d) – (%d, %d)", left, top, right, bottom)
	}
	if v.Changed*10000 > v.Total*q.LimitBP {
		v.Status = "warn"
	}
	v.Summary = fmt.Sprintf("变化 %.2f%% · %d / %d 像素 · 容差 %.2f%%", 100*float64(v.Changed)/float64(v.Total), v.Changed, v.Total, float64(q.LimitBP)/100)
	return v, nil
}
func (b *Bench) compareVisual(q VisualRequest) (VisualResult, error) {
	v, e := compareRegions(b.pair, q)
	if e != nil || q.ID == "" {
		return v, e
	}
	x := b.file
	if x == nil || x.ID != q.ID || len(x.Visuals) >= 60 {
		return VisualResult{}, errors.New("本轮记录已变更或比对次数达到 60 次，请单独比对")
	}
	x.Visuals = append(x.Visuals, v)
	x.test("A05", v.Status, strings.TrimSpace(v.Label+" "+v.Summary))
	if v.Status == "warn" {
		x.issue("warn", "SCREEN", "屏幕比对", "画面差异超过设定容差", strings.TrimSpace(v.Label+" "+v.Summary+" · "+v.Bounds), "在同一页面和设置下复测，排除时钟、频谱和动态读数再判定", nil)
	}
	x.Updated = nowUTC()
	b.save()
	return v, nil
}
func (a *station) screenRoute(action string, w http.ResponseWriter, r *http.Request) (any, error) {
	b := a.bench
	var c *Capture
	var e error
	index := 1
	switch action {
	case "bench/screen-base", "bench/screen-current":
		data, err := binaryBody(w, r, 2<<20)
		if err != nil {
			return nil, err
		}
		if action == "bench/screen-base" {
			index = 0
		}
		c, e = importCapture(data)
	case "bench/screen-grab":
		var q struct {
			Session string
			Confirm bool
		}
		if err := decode(w, r, &q); err != nil {
			return nil, err
		}
		if !q.Confirm {
			return nil, errors.New("请确认抓取一次画面")
		}
		rr := a.radio
		if err := rr.readyForProduct(q.Session); err != nil {
			return nil, err
		}
		if rr.console.mock {
			c, e = testPattern(false)
		} else {
			a.note("只读获取 P2.4 屏幕", 0, 1)
			data, err := rr.obtain(displayPixels)
			if err != nil {
				if rr.ConsoleError != "" {
					b.consoleFault(err)
				}
				return nil, err
			}
			img, err := framebuffer(data)
			if err != nil {
				return nil, err
			}
			c, e = newCapture(img, "Fusion P2.4 · USB")
		}
	case "bench/screen-preset":
		if !a.data.demo {
			return nil, errors.New("仅限演练模式")
		}
		if b.pair[0], e = testPattern(false); e == nil {
			b.pair[1], e = testPattern(true)
		}
		if e != nil {
			return nil, e
		}
		return b.pair, nil
	case "bench/screen-promote":
		if b.pair[1] == nil {
			return nil, errors.New("请先选择待测画面")
		}
		b.pair[0] = b.pair[1]
		b.pair[1] = nil
		return b.pair, nil
	case "bench/screen-reset":
		b.pair = [2]*Capture{}
		return b.pair, nil
	case "bench/screen-view":
		return b.pair, nil
	case "bench/screen-compare":
		var q VisualRequest
		if err := decode(w, r, &q); err != nil {
			return nil, err
		}
		return b.compareVisual(q)
	default:
		return nil, errors.New("未知的画面操作")
	}
	if e != nil {
		return nil, e
	}
	b.pair[index] = c
	return b.pair, nil
}
