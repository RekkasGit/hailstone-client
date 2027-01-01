package main

import (
	"errors"
	"html"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"time"
)

const pickTitle = "Choose your EverQuest folder"

// Open a private, short-lived redirect file. Only its file URL is visible in the browser command line.
func browserEntry(address string) (string, func(), error) {
	dir, err := os.MkdirTemp("", "hailstone-open-")
	if err != nil {
		return "", nil, err
	}
	clean := func() { os.RemoveAll(dir) }
	file, err := filepath.Abs(filepath.Join(dir, "start.html"))
	if err == nil {
		page := `<!doctype html><meta name="referrer" content="no-referrer"><meta http-equiv="refresh" content="0;url=` + html.EscapeString(address) + `">`
		err = os.WriteFile(file, []byte(page), 0600)
	}
	if err != nil {
		clean()
		return "", nil, err
	}
	path := filepath.ToSlash(file)
	if !strings.HasPrefix(path, "/") {
		path = "/" + path
	}
	return (&url.URL{Scheme: "file", Path: path}).String(), clean, nil
}

// openBrowser shows the address in the browser the settings name. A Chromium one gets a window without tabs and an
// address bar (--app); it is also the kind the client is tested in.
func openBrowser(which, address string) error {
	entry, clean, err := browserEntry(address)
	if err != nil {
		return err
	}
	if err := startBrowser(which, entry); err != nil {
		clean()
		return err
	}
	time.AfterFunc(keyLives, clean)
	return nil
}

func startBrowser(which, address string) error {
	switch which {
	case "", "auto":
		for _, command := range appBrowsers() {
			if start(append(command, "--app="+address)...) == nil {
				return nil
			}
		}
	case "default":
	default:
		if _, err := os.Stat(which); err != nil {
			return errors.New("The browser that launcher.ini names is not there: " + which)
		}
		return start(browserAt(which, address)...)
	}
	if err := start(defaultBrowser(address)...); err != nil {
		return errors.New("No browser could be opened. Install Chrome or Edge, or name yours in launcher.ini (browser=).")
	}
	return nil
}

// start runs a program that goes on by itself.
func start(command ...string) error {
	c := exec.Command(command[0], command[1:]...)
	apart(c)
	if err := c.Start(); err != nil {
		return err
	}
	go c.Wait()
	return nil
}
