//go:build windows

package main

// No WMI, Powershell, external CH340 guesses, registry modifications, or
// network services. Only present ports in the Windows Ports device class.
import (
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"syscall"
	"unsafe"
)

var kernel = syscall.NewLazyDLL("kernel32.dll")

func systemLibrary(name string) *syscall.LazyDLL {
	var buf [512]uint16
	n, _, _ := kernel.NewProc("GetSystemDirectoryW").Call(uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	if n == 0 || n >= uintptr(len(buf)) {
		panic("GetSystemDirectoryW")
	}
	return syscall.NewLazyDLL(filepath.Join(syscall.UTF16ToString(buf[:]), name))
}

var setup = systemLibrary("setupapi.dll")
var (
	classDevs   = setup.NewProc("SetupDiGetClassDevsW")
	enumInfo    = setup.NewProc("SetupDiEnumDeviceInfo")
	property    = setup.NewProc("SetupDiGetDeviceRegistryPropertyW")
	instanceID  = setup.NewProc("SetupDiGetDeviceInstanceIdW")
	deviceKey   = setup.NewProc("SetupDiOpenDevRegKey")
	destroyList = setup.NewProc("SetupDiDestroyDeviceInfoList")
	getState    = kernel.NewProc("GetCommState")
	setState    = kernel.NewProc("SetCommState")
	setTimeouts = kernel.NewProc("SetCommTimeouts")
	clearLine   = kernel.NewProc("EscapeCommFunction")
	volumeInfo  = kernel.NewProc("GetVolumeInformationW")
	driveType   = kernel.NewProc("GetDriveTypeW")
	diskSpace   = kernel.NewProc("GetDiskFreeSpaceExW")
	logical     = kernel.NewProc("GetLogicalDrives")
)

type deviceInfo struct {
	Size     uint32
	Class    syscall.GUID
	DevInst  uint32
	Reserved uintptr
}

var portsClass = syscall.GUID{Data1: 0x4d36e978, Data2: 0xe325, Data3: 0x11ce, Data4: [8]byte{0xbf, 0xc1, 8, 0, 0x2b, 0xe1, 3, 0x18}}
var comSuffix = regexp.MustCompile(`(?i)\((COM[1-9][0-9]{0,3})\)\s*$`)

func u16(s string) *uint16 {
	p, e := syscall.UTF16PtrFromString(s)
	if e != nil {
		panic("invalid Windows path")
	}
	return p
}
func deviceValue(list uintptr, d *deviceInfo, kind uintptr) string {
	var data [1024]uint16
	var ok uintptr
	if kind == 0xffff {
		ok, _, _ = instanceID.Call(list, uintptr(unsafe.Pointer(d)), uintptr(unsafe.Pointer(&data[0])), uintptr(len(data)), 0)
	} else {
		ok, _, _ = property.Call(list, uintptr(unsafe.Pointer(d)), kind, 0, uintptr(unsafe.Pointer(&data[0])), unsafe.Sizeof(data), 0)
	}
	if ok == 0 {
		return ""
	}
	return syscall.UTF16ToString(data[:])
}
func portName(list uintptr, d *deviceInfo, label string) string {
	key, _, _ := deviceKey.Call(list, uintptr(unsafe.Pointer(d)), 1, 0, 1, 1)
	if key != uintptr(syscall.InvalidHandle) {
		defer syscall.RegCloseKey(syscall.Handle(key))
		var data [64]uint16
		size := uint32(unsafe.Sizeof(data))
		var typ uint32
		if syscall.RegQueryValueEx(syscall.Handle(key), u16("PortName"), nil, &typ, (*byte)(unsafe.Pointer(&data[0])), &size) == nil && typ == syscall.REG_SZ {
			return strings.ToUpper(syscall.UTF16ToString(data[:]))
		}
	}
	if parts := comSuffix.FindStringSubmatch(label); len(parts) == 2 {
		return strings.ToUpper(parts[1])
	}
	return ""
}
func serialPorts() ([]Port, error) {
	list, _, e := classDevs.Call(uintptr(unsafe.Pointer(&portsClass)), 0, 0, 2)
	if list == uintptr(syscall.InvalidHandle) {
		return nil, e
	}
	defer destroyList.Call(list)
	ports := []Port{}
	for i := uintptr(0); i < 1024; i++ {
		var item deviceInfo
		item.Size = uint32(unsafe.Sizeof(item))
		ok, _, err := enumInfo.Call(list, i, uintptr(unsafe.Pointer(&item)))
		if ok == 0 {
			if err == syscall.Errno(259) {
				break
			}
			return nil, err
		}
		label := deviceValue(list, &item, 12)
		desc := deviceValue(list, &item, 0)
		if label == "" {
			label = desc
		}
		name := portName(list, &item, label)
		if !portRE.MatchString(name) {
			continue
		}
		hw := deviceValue(list, &item, 1)
		instance := deviceValue(list, &item, 0xffff)
		p := classify(name, label+" "+desc, hw, instance)
		p.Label = label
		p.Driver = driverVersion(list, &item)
		ports = append(ports, p)
	}
	slices.SortFunc(ports, func(a, b Port) int { return strings.Compare(a.Name, b.Name) })
	return ports, nil
}

// Win32 DCB layout, not a C bitfield. fBinary only, 8N1. Both modem
// outputs are disabled on CI-V, including after a previous client.
type dcb struct {
	Length, Rate, Flags                            uint32
	Reserved, OnLimit, OffLimit                    uint16
	Bits, Parity, Stop, On, Off, Error, EOF, Event byte
	Reserved1                                      uint16
}
type timeouts struct{ Interval, ReadPerByte, Read, WritePerByte, Write uint32 }
type comWire struct{ h syscall.Handle }

func (c *comWire) Read(b []byte) (int, error) {
	var n uint32
	e := syscall.ReadFile(c.h, b, &n, nil)
	return int(n), e
}
func (c *comWire) Write(b []byte) (int, error) {
	var n uint32
	e := syscall.WriteFile(c.h, b, &n, nil)
	return int(n), e
}
func (c *comWire) Close() error { return syscall.CloseHandle(c.h) }
func openPort(p Port, baud int) (io.ReadWriteCloser, error) {
	return openWindowsPort(p, baud, false)
}
func openConsolePort(p Port) (io.ReadWriteCloser, error) { return openWindowsPort(p, 115200, true) }
func openWindowsPort(p Port, baud int, console bool) (io.ReadWriteCloser, error) {
	if !portRE.MatchString(p.Name) || (!console && p.Blocked) || (console && (!p.Console || !p.Blocked)) {
		return nil, errors.New("端口不可用")
	}
	h, e := syscall.CreateFile(u16(`\\.\`+p.Name), syscall.GENERIC_READ|syscall.GENERIC_WRITE, 0, nil, syscall.OPEN_EXISTING, 0, 0)
	if e != nil {
		return nil, e
	}
	success := false
	defer func() {
		if !success {
			_ = syscall.CloseHandle(h)
		}
	}()
	clearLine.Call(uintptr(h), 6)
	clearLine.Call(uintptr(h), 4) // CLRDTR, CLRRTS
	var cfg dcb
	cfg.Length = uint32(unsafe.Sizeof(cfg))
	if ok, _, err := getState.Call(uintptr(h), uintptr(unsafe.Pointer(&cfg))); ok == 0 {
		return nil, err
	}
	cfg.Rate = uint32(baud)
	cfg.Flags = 1
	if console {
		cfg.Flags |= 0x10
	} // DTR only on a separately confirmed P2.6 console.
	cfg.Bits = 8
	cfg.Parity = 0
	cfg.Stop = 0
	if ok, _, err := setState.Call(uintptr(h), uintptr(unsafe.Pointer(&cfg))); ok == 0 {
		return nil, err
	}
	t := timeouts{Interval: 0xffffffff, Read: 40, Write: 450}
	if ok, _, err := setTimeouts.Call(uintptr(h), uintptr(unsafe.Pointer(&t))); ok == 0 {
		return nil, err
	}
	success = true
	return &comWire{h}, nil
}

func diskCapacity(name string) (uint64, uint64, error) {
	var avail, capacity uint64
	ok, _, err := diskSpace.Call(uintptr(unsafe.Pointer(u16(name))), uintptr(unsafe.Pointer(&avail)), uintptr(unsafe.Pointer(&capacity)), 0)
	if ok == 0 {
		return 0, 0, err
	}
	return avail, capacity, nil
}
func freeSpace(name string) (uint64, error) {
	avail, _, err := diskCapacity(name)
	return avail, err
}
func removable() ([]Volume, error) {
	mask, _, err := logical.Call()
	if mask == 0 {
		return nil, err
	}
	result := []Volume{}
	for i := 0; i < 26; i++ {
		if mask&(1<<i) == 0 {
			continue
		}
		drive := fmt.Sprintf("%c:", 'A'+i)
		root := drive + `\`
		if strings.EqualFold(drive, filepath.VolumeName(os.Getenv("SystemRoot"))) || strings.EqualFold(drive, os.Getenv("SystemDrive")) {
			continue
		}
		ptr := u16(root)
		if typ, _, _ := driveType.Call(uintptr(unsafe.Pointer(ptr))); typ != 2 {
			continue
		}
		var name [260]uint16
		var fs [32]uint16
		var serial uint32
		ok, _, _ := volumeInfo.Call(uintptr(unsafe.Pointer(ptr)), uintptr(unsafe.Pointer(&name[0])), uintptr(len(name)), uintptr(unsafe.Pointer(&serial)), 0, 0, uintptr(unsafe.Pointer(&fs[0])), uintptr(len(fs)))
		if ok == 0 || serial == 0 {
			continue
		}
		free, capacity, e := diskCapacity(root)
		if e != nil {
			continue
		}
		result = append(result, Volume{ID: fmt.Sprintf("%s%08X", drive, serial), Key: fmt.Sprintf("SD-%08X", serial), Drive: drive, Label: syscall.UTF16ToString(name[:]), FS: syscall.UTF16ToString(fs[:]), Free: free, Total: capacity, dir: root})
	}
	return result, nil
}
func special(fi os.FileInfo) bool {
	a, ok := fi.Sys().(*syscall.Win32FileAttributeData)
	return !ok || a.FileAttributes&syscall.FILE_ATTRIBUTE_REPARSE_POINT != 0
}
func openUI(url string) error {
	for _, env := range []string{"ProgramFiles(x86)", "ProgramFiles"} {
		dir := os.Getenv(env)
		if !filepath.IsAbs(dir) {
			continue
		}
		exe := filepath.Join(dir, `Microsoft\Edge\Application\msedge.exe`)
		if st, e := os.Stat(exe); e == nil && st.Mode().IsRegular() {
			cmd := exec.Command(exe, "--app="+url, "--window-size=1280,854", "--no-first-run")
			if cmd.Start() == nil {
				_ = cmd.Process.Release()
				return nil
			}
		}
	}
	shell := systemLibrary("shell32.dll").NewProc("ShellExecuteW")
	ret, _, _ := shell.Call(0, uintptr(unsafe.Pointer(u16("open"))), uintptr(unsafe.Pointer(u16(url))), 0, 0, 1)
	if ret <= 32 {
		return errors.New("请安装 Edge 或指定默认浏览器")
	}
	return nil
}
func showError(s string) {
	systemLibrary("user32.dll").NewProc("MessageBoxW").Call(0, uintptr(unsafe.Pointer(u16(s))), uintptr(unsafe.Pointer(u16("IC-705 Station Desk"))), 0x10)
}
func configureOS() {
	// Avoid system modal "no disk" prompts when enumerating empty readers.
	kernel.NewProc("SetErrorMode").Call(0x0001 | 0x8000)
}

func syncFolder(_ *os.Root, _ string) error { return nil }

// DEVPKEY_Device_DriverVersion is independent from the radio firmware.
type devPropKey struct {
	FMTID syscall.GUID
	PID   uint32
}

var getDeviceProperty = setup.NewProc("SetupDiGetDevicePropertyW")
var driverVersionKey = devPropKey{syscall.GUID{Data1: 0xa8b865dd, Data2: 0x2e3d, Data3: 0x4094, Data4: [8]byte{0xad, 0x97, 0xe5, 0x93, 0xa7, 0x0c, 0x75, 0xd6}}, 3}

func driverVersion(list uintptr, d *deviceInfo) string {
	if getDeviceProperty.Find() != nil {
		return ""
	}
	var v [100]uint16
	var typ uint32
	ok, _, _ := getDeviceProperty.Call(list, uintptr(unsafe.Pointer(d)), uintptr(unsafe.Pointer(&driverVersionKey)), uintptr(unsafe.Pointer(&typ)), uintptr(unsafe.Pointer(&v[0])), unsafe.Sizeof(v), 0, 0)
	if ok == 0 || typ != 0x12 {
		return ""
	}
	return clipped(syscall.UTF16ToString(v[:]), 64)
}
func platformBuild() string {
	type verInfo struct {
		Size, Major, Minor, Build, Platform uint32
		Service                             [128]uint16
	}
	var v verInfo
	v.Size = uint32(unsafe.Sizeof(v))
	fn := systemLibrary("ntdll.dll").NewProc("RtlGetVersion")
	if fn.Find() == nil {
		ok, _, _ := fn.Call(uintptr(unsafe.Pointer(&v)))
		if ok == 0 {
			return fmt.Sprintf("Windows %d.%d.%d x64", v.Major, v.Minor, v.Build)
		}
	}
	return "Windows x64"
}

// Keep a named kernel object alive for the duration of a physical card
// commit. Even if two copies of the app are open, only one may commit.
func claimCard(key string) (func(), error) {
	h, _, e := kernel.NewProc("CreateMutexW").Call(0, 0, uintptr(unsafe.Pointer(u16(`Local\StationDeskIC705-`+sum([]byte(key))[:24]))))
	if h == 0 {
		return nil, e
	}
	release := func() { _ = syscall.CloseHandle(syscall.Handle(h)) }
	if e == syscall.Errno(183) {
		release()
		return nil, errors.New("另一窗口正在操作这张卡，请等待完成再重新预检")
	}
	return release, nil
}

// MoveFileEx without MOVEFILE_REPLACE_EXISTING fails atomically if another
// program has created the destination after our last check. Both names are
// generated locally in the same APPS folder, on the same removable volume.
func (d disk) moveNew(src, dst string) error {
	base := filepath.Join(d.Name(), cardDir, "APPS")
	folder, e := os.Open(base)
	if e != nil {
		return e
	}
	defer folder.Close()
	f, e := folder.Stat()
	if e != nil {
		return e
	}
	check, e := d.info(cardDir + "/APPS")
	if e != nil || check == nil || !check.IsDir() || !os.SameFile(f, check) {
		return errors.New("目标目录发生变化")
	}
	a, b := u16(filepath.Join(d.Name(), src)), u16(filepath.Join(d.Name(), dst))
	ok, _, code := kernel.NewProc("MoveFileExW").Call(uintptr(unsafe.Pointer(a)), uintptr(unsafe.Pointer(b)), 8)
	if ok == 0 {
		return code
	}
	return nil
}
