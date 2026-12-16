package main

// The report bundle (".lur"), as the game and the launcher send it:
//
//	"LUR1"                      4 bytes
//	manifest length L           uint32 little-endian, at most 65536
//	manifest                    L bytes of UTF-8 JSON
//	one gzip member per file    manifest.files in order, each exactly gz bytes
//
// Nothing may follow the last member. The service checks the bundle and
// keeps its bytes as they came; it never opens the files for anything else.

import (
	"bytes"
	"compress/gzip"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"regexp"
	"unicode/utf8"
)

const (
	Magic          = "LUR1"
	MaxManifest    = 65536
	MaxBody        = 2 * 1024 * 1024
	MaxUnpacked    = 8 * 1024 * 1024
	MaxFiles       = 24
	MaxOSLen       = 200
	MaxDescription = 2000
)

// Platforms the game ships on.
var Platforms = map[string]bool{"windows": true, "linux": true, "steamdeck": true, "mac": true, "switch": true, "android": true}

var (
	versionRE = regexp.MustCompile(`^[0-9]{1,4}(\.[0-9]{1,4}){1,3}$`)
	fixedName = map[string]bool{"report.txt": true, "gdl.log": true, "last-run.log": true, "previous-run.log": true, "gdl.ini": true,
		"netplay-stats.txt": true, "exit-state.txt": true, "missing.txt": true, "fatal.txt": true}
	nameRE = []*regexp.Regexp{
		regexp.MustCompile(`^crash-[0-9]{8}-[0-9]{6}\.txt$`),
		regexp.MustCompile(`^crash-tick[0-9]{1,20}\.txt$`),
		regexp.MustCompile(`^desync-[0-9]{1,10}-(host|join)\.txt$`),
	}
)

// AllowedName: whether a bundle may carry a file of this name.
func AllowedName(name string) bool {
	if fixedName[name] {
		return true
	}
	for _, re := range nameRE {
		if re.MatchString(name) {
			return true
		}
	}
	return false
}

// File is one entry of the manifest's file list.
type File struct {
	Name string `json:"name"`
	Size int64  `json:"size"`
	GZ   int64  `json:"gz"`
}

// Manifest is the bundle's JSON header. Keys it doesn't know are ignored.
type Manifest struct {
	Format      int    `json:"format"`
	Version     string `json:"version"`
	Platform    string `json:"platform"`
	OS          string `json:"os"`
	GPU         string `json:"gpu"`
	Description string `json:"description"`
	Files       []File `json:"files"`
}

// BadBundle is a rule the bundle broke; its text goes to the player.
type BadBundle struct{ Rule string }

func (e *BadBundle) Error() string { return "bad report: " + e.Rule }

func bad(format string, a ...any) error { return &BadBundle{fmt.Sprintf(format, a...)} }

// ParseBundle checks every rule of the format and returns the manifest. It
// unpacks each file only to count and check it, a block at a time.
func ParseBundle(b []byte) (*Manifest, error) {
	if len(b) < 8 || string(b[:4]) != Magic {
		return nil, bad("not a report file")
	}
	if len(b) > MaxBody {
		return nil, bad("the report is too big")
	}
	l := binary.LittleEndian.Uint32(b[4:8])
	if l == 0 || l > MaxManifest {
		return nil, bad("the report's header has a bad length")
	}
	if uint64(len(b)-8) < uint64(l) {
		return nil, bad("the report is cut short")
	}
	m, err := parseManifest(b[8 : 8+l])
	if err != nil {
		return nil, err
	}
	rest := b[8+l:]
	var sumGZ, sumSize int64
	for _, f := range m.Files {
		sumGZ += f.GZ
		sumSize += f.Size
	}
	if sumGZ != int64(len(rest)) {
		return nil, bad("the report's file sizes don't add up")
	}
	if sumSize > MaxUnpacked {
		return nil, bad("the report's files are too big unpacked")
	}
	for _, f := range m.Files {
		if err := checkMember(f, rest[:f.GZ]); err != nil {
			return nil, err
		}
		rest = rest[f.GZ:]
	}
	return m, nil
}

func parseManifest(raw []byte) (*Manifest, error) {
	if !utf8.Valid(raw) {
		return nil, bad("the report's header is not UTF-8")
	}
	if err := topKeysOnce(raw); err != nil {
		return nil, err
	}
	var m Manifest
	if err := json.Unmarshal(raw, &m); err != nil {
		return nil, bad("the report's header is not valid")
	}
	if m.Format != 1 {
		return nil, bad("the report's format is not 1")
	}
	if !versionRE.MatchString(m.Version) {
		return nil, bad("reports come from released versions only")
	}
	if !Platforms[m.Platform] {
		return nil, bad("unknown platform")
	}
	if !plainText(m.OS, MaxOSLen, false) {
		return nil, bad("the system name is too long or not plain text")
	}
	if !plainText(m.GPU, MaxOSLen, false) {
		return nil, bad("the graphics name is too long or not plain text")
	}
	if !plainText(m.Description, MaxDescription, true) {
		return nil, bad("the description is longer than %d characters or not plain text", MaxDescription)
	}
	if len(m.Files) < 1 || len(m.Files) > MaxFiles {
		return nil, bad("a report has 1 to %d files", MaxFiles)
	}
	seen := map[string]bool{}
	for _, f := range m.Files {
		if !AllowedName(f.Name) {
			return nil, bad("a file name is not allowed")
		}
		if seen[f.Name] {
			return nil, bad("a file is in the report twice")
		}
		seen[f.Name] = true
		if f.Size < 0 || f.Size > MaxUnpacked || f.GZ < 1 || f.GZ > MaxBody {
			return nil, bad("a file's size is out of range")
		}
	}
	return &m, nil
}

// topKeysOnce: the manifest is one JSON object, nothing after it, and no
// key of it comes twice.
func topKeysOnce(raw []byte) error {
	d := json.NewDecoder(bytes.NewReader(raw))
	if t, err := d.Token(); err != nil || t != json.Delim('{') {
		return bad("the report's header is not valid")
	}
	keys := map[string]bool{}
	for d.More() {
		t, err := d.Token()
		k, ok := t.(string)
		if err != nil || !ok {
			return bad("the report's header is not valid")
		}
		if keys[k] {
			return bad("the report's header has a key twice")
		}
		keys[k] = true
		var v json.RawMessage
		if err := d.Decode(&v); err != nil {
			return bad("the report's header is not valid")
		}
	}
	if _, err := d.Token(); err != nil {
		return bad("the report's header is not valid")
	}
	if _, err := d.Token(); err != io.EOF {
		return bad("the report's header has more after it")
	}
	return nil
}

// plainText: valid UTF-8, at most max characters, no control characters
// (newlines and tabs too when multiline).
func plainText(s string, max int, multiline bool) bool {
	if !utf8.ValidString(s) || utf8.RuneCountInString(s) > max {
		return false
	}
	for _, r := range s {
		if r < 0x20 || r == 0x7f || (r >= 0x80 && r < 0xa0) {
			if !multiline || (r != '\n' && r != '\t') {
				return false
			}
		}
	}
	return true
}

// checkMember: seg is one gzip member that unpacks to exactly f.Size bytes
// of text. At most f.Size+1 bytes are unpacked, a block at a time.
func checkMember(f File, seg []byte) error {
	br := bytes.NewReader(seg)
	zr, err := gzip.NewReader(br)
	if err != nil {
		return bad("%s is not gzip data", f.Name)
	}
	zr.Multistream(false)
	tc := &textCheck{}
	n, err := io.Copy(tc, io.LimitReader(zr, f.Size+1))
	if errors.Is(err, errText) {
		return bad("%s is not plain text", f.Name)
	}
	if err != nil {
		return bad("%s is damaged", f.Name)
	}
	if n != f.Size {
		return bad("%s is not the size the header says", f.Name)
	}
	// The member has to end here: its checksum is read and checked at EOF.
	var one [1]byte
	if k, err := zr.Read(one[:]); k != 0 || err != io.EOF {
		return bad("%s is damaged", f.Name)
	}
	if err := tc.Close(); err != nil {
		return bad("%s is not plain text", f.Name)
	}
	if br.Len() != 0 {
		return bad("%s has extra bytes after it", f.Name)
	}
	return nil
}

var errText = errors.New("not text")

// textCheck checks text written to it in pieces: valid UTF-8 (a character
// may span two writes), no NUL and no control characters but \r \n \t.
type textCheck struct {
	carry [utf8.UTFMax]byte
	nc    int
}

func (c *textCheck) Write(p []byte) (int, error) {
	n := len(p)
	if c.nc > 0 {
		for c.nc < utf8.UTFMax && len(p) > 0 && !utf8.FullRune(c.carry[:c.nc]) {
			c.carry[c.nc] = p[0]
			c.nc++
			p = p[1:]
		}
		if !utf8.FullRune(c.carry[:c.nc]) {
			return n, nil
		}
		r, size := utf8.DecodeRune(c.carry[:c.nc])
		if (r == utf8.RuneError && size <= 1) || size != c.nc {
			return 0, errText
		}
		c.nc = 0
	}
	for i := 0; i < len(p); {
		b := p[i]
		if b < utf8.RuneSelf {
			if b < 0x20 && b != '\n' && b != '\r' && b != '\t' {
				return 0, errText
			}
			i++
			continue
		}
		if !utf8.FullRune(p[i:]) {
			c.nc = copy(c.carry[:], p[i:])
			break
		}
		r, size := utf8.DecodeRune(p[i:])
		if r == utf8.RuneError && size <= 1 {
			return 0, errText
		}
		i += size
	}
	return n, nil
}

// Close: no character left half written.
func (c *textCheck) Close() error {
	if c.nc > 0 {
		return errText
	}
	return nil
}
