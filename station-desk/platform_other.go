//go:build !windows

package main

// For CI and local UI development. No real serial devices or mounted drives
// are ever exposed by the non-Windows build.
import (
	"errors"
	"fmt"
	"io"
	"os"
	"syscall"
)

func serialPorts() ([]Port, error) { return []Port{}, nil }
func openPort(Port, int) (io.ReadWriteCloser, error) {
	return nil, errors.New("仅 Windows 版支持真实串口")
}
func removable() ([]Volume, error) { return []Volume{}, nil }
func special(fi os.FileInfo) bool  { return fi.Mode()&os.ModeSymlink != 0 }
func freeSpace(name string) (uint64, error) {
	var stat syscall.Statfs_t
	if e := syscall.Statfs(name, &stat); e != nil {
		return 0, e
	}
	return uint64(stat.Bavail) * uint64(stat.Bsize), nil
}
func openUI(s string) error { fmt.Println(s); return nil }
func showError(s string)    { fmt.Fprintln(os.Stderr, s) }
func configureOS()          {}

func syncFolder(d *os.Root, n string) error {
	f, e := d.Open(n)
	if e != nil {
		return e
	}
	defer f.Close()
	return f.Sync()
}

func openConsolePort(Port) (io.ReadWriteCloser, error) {
	return nil, errors.New("仅 Windows 版支持串口诊断")
}
func platformBuild() string            { return "开发测试环境" }
func claimCard(string) (func(), error) { return func() {}, nil }

// The non-Windows backend uses temporary test directories only. Link creates a
// new name atomically without replacing a concurrently created file.
func (d disk) moveNew(src, dst string) error {
	if err := d.Link(src, dst); err != nil {
		return err
	}
	return d.Remove(src)
}
