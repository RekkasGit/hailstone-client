package main

import (
	"errors"
	"fmt"
	"io/fs"
	"net/http"
	"net/netip"
	"os"
	"strings"
	"time"
)

// One launcher runs for a folder. launcher.run has its address and what to show it; a second start asks the first to
// open the page again. True: one runs and did. Otherwise the file is this launcher's.
func handOver(path, host, again string) (bool, error) {
	for try := 0; try < 20; try++ {
		file, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o600)
		if err == nil {
			_, err = fmt.Fprintf(file, "%s %s\n", host, again)
			return false, errors.Join(err, file.Close())
		}
		if !errors.Is(err, fs.ErrExist) {
			return false, err
		}
		text, _ := os.ReadFile(path)
		other, key, whole := strings.Cut(strings.TrimSpace(string(text)), " ")
		if !whole && try < 10 { // being written
			time.Sleep(100 * time.Millisecond)
			continue
		}
		if whole && ownAddress(other) && askAgain(other, key) {
			return true, nil
		}
		if err := os.Remove(path); err != nil && !errors.Is(err, fs.ErrNotExist) { // of one that did not end by itself
			return false, err
		}
	}
	return false, errors.New(path + " cannot be written")
}

// ownAddress is whether host is exactly "127.0.0.1:<port>". launcher.run is the launcher's own file, but a prefix test
// would take "127.0.0.1:1@other.example" for it, and the session cookie would go there.
func ownAddress(host string) bool {
	at, err := netip.ParseAddrPort(host)
	return err == nil && at.Addr() == netip.AddrFrom4([4]byte{127, 0, 0, 1}) && at.Port() != 0
}

func askAgain(host, key string) bool {
	request, err := http.NewRequest(http.MethodGet, "http://"+host+"/again", nil)
	if err != nil {
		return false
	}
	request.Header.Set("X-Hailstone-Again", key)
	client := http.Client{Timeout: 10 * time.Second, Transport: &http.Transport{}} // never through a proxy
	answer, err := client.Do(request)
	if err != nil {
		return false
	}
	answer.Body.Close()
	return answer.StatusCode == http.StatusNoContent
}
