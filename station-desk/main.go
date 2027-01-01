package main

import (
	"context"
	"flag"
	"fmt"
	"net"
	"net/http"
	"os"
	"os/signal"
	"time"
)

func (a *station) idleExpired(now time.Time) bool {
	if a.pending.Load() != 0 {
		return false
	}
	idle := now.Unix() - a.lastActivity.Load()
	if a.detached.Load() {
		return idle > 10
	}
	if idle <= 180 {
		return false
	}
	// A minimized browser may suspend its timers. Respect explicit durations
	// even during that suspension. A browser pagehide or Quit takes precedence.
	a.mutex.Lock()
	defer a.mutex.Unlock()
	return !a.bench.live || a.bench.file.Duration == 0
}
func run() error {
	demo := flag.Bool("demo", false, "Start in the isolated demonstration workspace")
	headless := flag.Bool("no-open", false, "Print the loopback launch URL to stdout, for testing only")
	flag.Parse()
	configureOS()
	ln, e := net.Listen("tcp4", "127.0.0.1:0")
	if e != nil {
		return e
	}
	defer ln.Close()
	station, e := newStation(ln.Addr().String(), *demo)
	if e != nil {
		return e
	}
	defer func() { station.mutex.Lock(); defer station.mutex.Unlock(); station.dispose() }()
	srv := http.Server{Handler: station, ReadHeaderTimeout: 4 * time.Second, ReadTimeout: 120 * time.Second, IdleTimeout: 30 * time.Second, MaxHeaderBytes: 16 << 10}
	done := make(chan error, 1)
	station.appPulse()
	go func() { done <- srv.Serve(ln) }()
	target := "http://" + station.host + "/#" + station.token
	if *headless {
		fmt.Println(target)
	} else if e = openUI(target); e != nil {
		_ = srv.Close()
		return e
	}
	sig := make(chan os.Signal, 1)
	signal.Notify(sig, os.Interrupt)
	defer signal.Stop(sig)
	ticker := time.NewTicker(2 * time.Second)
	defer ticker.Stop()
	for {
		select {
		case <-ticker.C:
			if station.idleExpired(time.Now()) {
				station.shutdown()
			} else {
				station.tick()
				station.appPulse()
			}
		case <-sig:
			station.shutdown()
		case <-station.stopping:
			// No deadline here. An SD commit must run to completion even if
			// the browser disappears or the operator closes an idle window.
			return srv.Shutdown(context.Background())
		case e = <-done:
			if e != http.ErrServerClosed {
				return e
			}
			return nil
		}
	}
}
func main() {
	if e := run(); e != nil {
		showError("无法启动 IC-705 Station Desk\n" + e.Error())
		os.Exit(1)
	}
}
