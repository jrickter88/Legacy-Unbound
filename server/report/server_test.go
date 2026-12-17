package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/json"
	"io"
	"log"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"
)

func TestMain(m *testing.M) {
	log.SetOutput(io.Discard)
	os.Exit(m.Run())
}

var t0 = time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)

type clock struct {
	mu sync.Mutex
	t  time.Time
}

func (c *clock) now() time.Time { c.mu.Lock(); defer c.mu.Unlock(); return c.t }
func (c *clock) add(d time.Duration) {
	c.mu.Lock()
	c.t = c.t.Add(d)
	c.mu.Unlock()
}

type rig struct {
	t   *testing.T
	s   *Server
	clk *clock
	dir string
}

func testLimits() Limits {
	l := DefaultLimits()
	l.Bits = 4
	return l
}

func newRig(t *testing.T, lim Limits, cap int64) *rig {
	dir := t.TempDir()
	clk := &clock{t: t0}
	st, err := OpenStore(filepath.Join(dir, "reports"), cap)
	if err != nil {
		t.Fatal(err)
	}
	al, err := LoadAlerter(filepath.Join(dir, "alerts.json"), filepath.Join(dir, "outbox"), clk.now)
	if err != nil {
		t.Fatal(err)
	}
	return &rig{t: t, s: NewServer(lim, st, al, clk.now), clk: clk, dir: dir}
}

func (r *rig) do(method, path, from string, hdr map[string]string, body []byte) (int, map[string]any) {
	req := httptest.NewRequest(method, path, bytes.NewReader(body))
	req.RemoteAddr = from
	for k, v := range hdr {
		req.Header.Set(k, v)
	}
	w := httptest.NewRecorder()
	r.s.ServeHTTP(w, req)
	var out map[string]any
	_ = json.Unmarshal(w.Body.Bytes(), &out)
	return w.Code, out
}

func (r *rig) challenge(from string) (string, int) {
	code, out := r.do("GET", "/v1/challenge", from, nil, nil)
	if code != 200 {
		r.t.Fatalf("challenge: %d %v", code, out)
	}
	ch := out["challenge"].(string)
	if len(ch) != 32 || strings.Trim(ch, "0123456789abcdef") != "" {
		r.t.Fatalf("challenge %q", ch)
	}
	return ch, int(out["bits"].(float64))
}

// send asks for a challenge, solves it and posts body.
func (r *rig) send(from string, body []byte) (int, map[string]any) {
	ch, bits := r.challenge(from)
	return r.post(from, ch, Solve(ch, bits), body)
}

func (r *rig) post(from, ch, nonce string, body []byte) (int, map[string]any) {
	return r.do("POST", "/v1/report", from, map[string]string{"X-LU-Challenge": ch, "X-LU-Nonce": nonce,
		"Content-Type": "application/octet-stream"}, body)
}

func errMsg(out map[string]any) string { s, _ := out["error"].(string); return s }

func TestInfo(t *testing.T) {
	r := newRig(t, testLimits(), 0)
	code, out := r.do("GET", "/v1/info", "192.0.2.1:5000", nil, nil)
	if code != 200 || out["version"] != versionRE.String() || out["reports"] != true {
		t.Fatalf("%d %v", code, out)
	}
	plats, _ := out["platforms"].([]any)
	if len(plats) != len(Platforms) {
		t.Fatalf("platforms %v", plats)
	}
	for _, p := range plats {
		if !Platforms[p.(string)] {
			t.Fatalf("platform %v isn't one", p)
		}
	}
	r.s.SetEnabled(false)
	if code, out := r.do("GET", "/v1/info", "192.0.2.1:5000", nil, nil); code != 200 || out["reports"] != false {
		t.Fatalf("with reports off: %d %v", code, out)
	}
	if code, _ := r.do("POST", "/v1/info", "192.0.2.1:5000", nil, nil); code != 404 {
		t.Fatalf("POST /v1/info: %d", code)
	}
}

func TestReportStored(t *testing.T) {
	r := newRig(t, testLimits(), 0)
	b := build(okFiles(), nil)
	code, out := r.send("192.0.2.1:5000", b)
	if code != 200 {
		t.Fatalf("%d %v", code, out)
	}
	c := out["code"].(string)
	if !ValidCode(c) {
		t.Fatalf("code %q", c)
	}
	got, err := os.ReadFile(filepath.Join(r.dir, "reports", c, "report.lur"))
	if err != nil || !bytes.Equal(got, b) {
		t.Fatalf("stored bundle differs: %v", err)
	}
	var m Meta
	mb, _ := os.ReadFile(filepath.Join(r.dir, "reports", c, "meta.json"))
	if err := json.Unmarshal(mb, &m); err != nil || m.Code != c || m.Platform != "windows" || m.Version != "1.2.3" ||
		m.Size != int64(len(b)) || !m.Received.Equal(t0) {
		t.Fatalf("meta %s", mb)
	}
	if strings.Contains(string(mb), "192.0.2") {
		t.Fatal("the address was stored")
	}
}

func TestProofOfWork(t *testing.T) {
	lim := testLimits()
	lim.Bits = 8
	r := newRig(t, lim, 0)
	b := build(okFiles(), nil)
	from := "192.0.2.1:1"
	// Wrong nonce: find one that fails.
	ch, bits := r.challenge(from)
	if bits != 8 {
		t.Fatalf("bits %d", bits)
	}
	good := Solve(ch, bits)
	badN := "0"
	for n := uint64(0); ; n++ {
		if s := uitoa(n); LeadingZeros(sha256.Sum256([]byte(ch+":"+s))) < bits {
			badN = s
			break
		}
	}
	if code, out := r.post(from, ch, badN, b); code != 403 {
		t.Fatalf("wrong nonce: %d %v", code, out)
	}
	// The challenge is gone after a wrong try, even with the right nonce.
	if code, _ := r.post(from, ch, good, b); code != 403 {
		t.Fatalf("challenge reused after a failure: %d", code)
	}
	// Used once, not twice.
	ch, _ = r.challenge(from)
	good = Solve(ch, bits)
	if code, out := r.post(from, ch, good, b); code != 200 {
		t.Fatalf("right nonce: %d %v", code, out)
	}
	if code, _ := r.post(from, ch, good, b); code != 403 {
		t.Fatalf("reused challenge: %d", code)
	}
	// Expired.
	ch, _ = r.challenge(from)
	good = Solve(ch, bits)
	r.clk.add(121 * time.Second)
	if code, _ := r.post(from, ch, good, b); code != 403 {
		t.Fatalf("expired challenge: %d", code)
	}
	// Unknown, empty, and bad nonces.
	for _, h := range [][2]string{{"00000000000000000000000000000000", "1"}, {"", ""}} {
		if code, _ := r.post(from, h[0], h[1], b); code != 403 {
			t.Fatalf("challenge %q: %d", h[0], code)
		}
	}
	for _, n := range []string{"-1", "+5", "1e3", "18446744073709551616", "abc", " 1"} {
		ch, _ = r.challenge("192.0.2.9:1")
		if code, _ := r.post("192.0.2.9:1", ch, n, b); code != 403 {
			t.Fatalf("nonce %q: %d", n, code)
		}
	}
}

func TestChallengeLimits(t *testing.T) {
	lim := testLimits()
	lim.MaxChallenges = 5
	r := newRig(t, lim, 0)
	var first string
	for i := 0; i < 30; i++ {
		ch, _ := r.challenge("192.0.2.1:1")
		if i == 0 {
			first = ch
		}
	}
	if code, out := r.do("GET", "/v1/challenge", "192.0.2.1:1", nil, nil); code != 429 {
		t.Fatalf("31st challenge in an hour: %d %v", code, out)
	}
	if n := r.s.Challenges.Outstanding(); n != 5 {
		t.Fatalf("%d outstanding, want 5", n)
	}
	// The oldest went first.
	if code, _ := r.post("192.0.2.1:1", first, Solve(first, 4), build(okFiles(), nil)); code != 403 {
		t.Fatalf("dropped challenge used: %d", code)
	}
	r.clk.add(time.Hour)
	r.challenge("192.0.2.1:1")
	// Expired ones leave the table.
	r.clk.add(3 * time.Minute)
	r.challenge("192.0.2.2:1")
	if n := r.s.Challenges.Outstanding(); n != 1 {
		t.Fatalf("%d outstanding after expiry, want 1", n)
	}
}

func TestAddressLimits(t *testing.T) {
	r := newRig(t, testLimits(), 0)
	b := build(okFiles(), nil)
	a := "192.0.2.1:1"
	want := func(what string, code int) {
		t.Helper()
		body := b
		if what == "junk" {
			body = []byte("junk")
		}
		if got, out := r.send(a, body); got != code {
			t.Fatalf("%s: %d %v, want %d", what, got, out, code)
		}
	}
	for i := 0; i < 3; i++ {
		want("hour 0", 200)
	}
	if code, out := r.send(a, b); code != 429 || !strings.Contains(errMsg(out), "too many") {
		t.Fatalf("4th in an hour: %d %v", code, out)
	}
	// Another address isn't held back.
	if code, _ := r.send("192.0.2.2:1", b); code != 200 {
		t.Fatalf("another address: %d", code)
	}
	// A bad bundle with a solved challenge counts too.
	r.clk.add(time.Hour)
	want("junk", 400)
	want("hour 1", 200)
	want("hour 1", 200)
	want("4th in hour 1", 429)
	r.clk.add(time.Hour)
	for i := 0; i < 3; i++ {
		want("hour 2", 200)
	}
	r.clk.add(time.Hour)
	want("10th in a day", 200)
	want("11th in a day", 429)
	// A day after the first ones, those three are out of the count.
	r.clk.add(21 * time.Hour)
	want("next day", 200)
	// Sweeping forgets addresses with nothing in the last day.
	r.clk.add(25 * time.Hour)
	r.s.Sweep()
	if n := r.s.RepRates.Len(); n != 0 {
		t.Fatalf("%d addresses after a sweep", n)
	}
}

func TestDailyLimitTooFull(t *testing.T) {
	lim := testLimits()
	lim.ReportsDay = 0
	lim.ReportsHour = 0
	lim.GlobalDay = 4
	r := newRig(t, lim, 0)
	b := build(okFiles(), nil)
	for i := 0; i < 4; i++ {
		if code, _ := r.send("192.0.2.1:1", b); code != 200 {
			t.Fatalf("report %d: %d", i, code)
		}
	}
	code, out := r.send("192.0.2.3:1", b)
	if code != 429 || !strings.Contains(errMsg(out), "today") {
		t.Fatalf("past the day's limit: %d %v", code, out)
	}
	r.clk.add(12 * time.Hour) // the next UTC day
	if code, _ := r.send("192.0.2.3:1", b); code != 200 {
		t.Fatalf("next day: %d", code)
	}
}

func TestAddressTableFull(t *testing.T) {
	lim := testLimits()
	lim.MaxAddrs = 2
	r := newRig(t, lim, 0)
	r.challenge("192.0.2.1:1")
	r.challenge("192.0.2.2:1")
	if code, out := r.do("GET", "/v1/challenge", "192.0.2.3:1", nil, nil); code != 429 ||
		!strings.Contains(errMsg(out), "busy") {
		t.Fatalf("full table: %d %v", code, out)
	}
}

func TestConcurrencyLimit(t *testing.T) {
	r := newRig(t, testLimits(), 0)
	for i := 0; i < 8; i++ {
		r.s.slots <- struct{}{}
	}
	ch, bits := r.challenge("192.0.2.1:1")
	if code, out := r.post("192.0.2.1:1", ch, Solve(ch, bits), build(okFiles(), nil)); code != 503 ||
		!strings.Contains(errMsg(out), "busy") {
		t.Fatalf("9th upload at once: %d %v", code, out)
	}
	<-r.s.slots
	// The challenge wasn't used by the refusal.
	if code, out := r.post("192.0.2.1:1", ch, Solve(ch, bits), build(okFiles(), nil)); code != 200 {
		t.Fatalf("after a slot freed: %d %v", code, out)
	}
}

// slowBody hands out a body larger than the limit and counts what is read.
type slowBody struct{ read, size int }

func (s *slowBody) Read(p []byte) (int, error) {
	if s.read >= s.size {
		return 0, io.EOF
	}
	n := len(p)
	if n > s.size-s.read {
		n = s.size - s.read
	}
	s.read += n
	return n, nil
}

func TestTooBig(t *testing.T) {
	r := newRig(t, testLimits(), 0)
	ch, bits := r.challenge("192.0.2.1:1")
	body := &slowBody{size: 64 << 20}
	req := httptest.NewRequest("POST", "/v1/report", body)
	req.ContentLength = -1 // chunked: the length isn't known up front
	req.RemoteAddr = "192.0.2.1:1"
	req.Header.Set("X-LU-Challenge", ch)
	req.Header.Set("X-LU-Nonce", Solve(ch, bits))
	w := httptest.NewRecorder()
	r.s.ServeHTTP(w, req)
	if w.Code != 413 {
		t.Fatalf("%d %s", w.Code, w.Body)
	}
	if body.read > MaxBody+64<<10 {
		t.Fatalf("read %d bytes of the body", body.read)
	}
	// Said up front.
	ch, bits = r.challenge("192.0.2.2:1")
	req = httptest.NewRequest("POST", "/v1/report", strings.NewReader("x"))
	req.ContentLength = MaxBody + 1
	req.RemoteAddr = "192.0.2.2:1"
	req.Header.Set("X-LU-Challenge", ch)
	req.Header.Set("X-LU-Nonce", Solve(ch, bits))
	w = httptest.NewRecorder()
	r.s.ServeHTTP(w, req)
	if w.Code != 413 {
		t.Fatalf("Content-Length past the limit: %d", w.Code)
	}
}

func TestBadBundleSays(t *testing.T) {
	r := newRig(t, testLimits(), 0)
	code, out := r.send("192.0.2.1:1", build(okFiles(), func(m map[string]any) { m["version"] = "dev" }))
	if code != 400 || errMsg(out) != "bad report: reports come from released versions only" {
		t.Fatalf("%d %v", code, out)
	}
	ch, bits := r.challenge("192.0.2.1:1")
	code, _ = r.do("POST", "/v1/report", "192.0.2.1:1", map[string]string{"X-LU-Challenge": ch,
		"X-LU-Nonce": Solve(ch, bits), "Content-Type": "text/plain"}, build(okFiles(), nil))
	if code != 400 {
		t.Fatalf("text/plain: %d", code)
	}
}

func TestStoreFull(t *testing.T) {
	b := build(okFiles(), nil)
	r := newRig(t, testLimits(), int64(len(b))*2+400) // room for two with their meta.json
	var codes []string
	for i := 0; i < 2; i++ {
		code, out := r.send("192.0.2.1:1", b)
		if code != 200 {
			t.Fatalf("report %d: %d %v", i, code, out)
		}
		codes = append(codes, out["code"].(string))
	}
	code, out := r.send("192.0.2.2:1", b)
	if code != 507 || errMsg(out) != "the report store is full" {
		t.Fatalf("full store: %d %v", code, out)
	}
	for _, c := range codes {
		if _, err := os.Stat(filepath.Join(r.dir, "reports", c, "report.lur")); err != nil {
			t.Fatalf("an old report went: %v", err)
		}
	}
	// A refusal for a full store doesn't count against the day's limit.
	if r.s.Global.n != 2 {
		t.Fatalf("day count %d", r.s.Global.n)
	}
	// The count comes back from the folder after a restart.
	st, err := OpenStore(filepath.Join(r.dir, "reports"), 1)
	if err != nil || st.Used() != r.s.Store.Used() {
		t.Fatalf("recount %d vs %d: %v", st.Used(), r.s.Store.Used(), err)
	}
}

func TestPrune(t *testing.T) {
	r := newRig(t, testLimits(), 0)
	b := build(okFiles(), nil)
	_, out := r.send("192.0.2.1:1", b)
	old := out["code"].(string)
	r.clk.add(20 * 24 * time.Hour)
	_, out = r.send("192.0.2.1:1", b)
	young := out["code"].(string)
	// Leftovers of a crash mid-write go when the store opens.
	inc := filepath.Join(r.dir, "reports", ".incoming-LU-00000-00000")
	_ = os.Mkdir(inc, 0o700)
	if _, err := OpenStore(filepath.Join(r.dir, "reports"), 0); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(inc); !os.IsNotExist(err) {
		t.Fatal("a half-written report stayed")
	}
	other := filepath.Join(r.dir, "reports", "not-a-report")
	_ = os.Mkdir(other, 0o700)
	n, err := Prune(filepath.Join(r.dir, "reports"), 30*24*time.Hour, t0.Add(31*24*time.Hour))
	if err != nil || n != 1 {
		t.Fatalf("pruned %d: %v", n, err)
	}
	if _, err := os.Stat(filepath.Join(r.dir, "reports", old)); !os.IsNotExist(err) {
		t.Fatal("the 31-day-old report stayed")
	}
	for _, p := range []string{filepath.Join(r.dir, "reports", young), other} {
		if _, err := os.Stat(p); err != nil {
			t.Fatalf("%s went: %v", p, err)
		}
	}
}

func TestKillSwitchAndPaths(t *testing.T) {
	r := newRig(t, testLimits(), 0)
	ch, bits := r.challenge("192.0.2.1:1")
	r.s.SetEnabled(false)
	if code, out := r.do("GET", "/v1/challenge", "192.0.2.1:1", nil, nil); code != 503 || errMsg(out) != "reports are off" {
		t.Fatalf("challenge while off: %d %v", code, out)
	}
	if code, out := r.post("192.0.2.1:1", ch, Solve(ch, bits), build(okFiles(), nil)); code != 503 ||
		errMsg(out) != "reports are off" {
		t.Fatalf("report while off: %d %v", code, out)
	}
	r.s.SetEnabled(true)
	for _, c := range [][2]string{{"GET", "/"}, {"GET", "/v1/report"}, {"POST", "/v1/challenge"}, {"GET", "/v1/reports"},
		{"GET", "/v1/report/LU-00000-00000"}, {"PUT", "/v1/report"}, {"GET", "/v1/challenge/"}, {"DELETE", "/v1/report"},
		{"GET", "/../etc/passwd"}} {
		if code, _ := r.do(c[0], c[1], "192.0.2.1:1", nil, nil); code != 404 {
			t.Fatalf("%s %s: %d", c[0], c[1], code)
		}
	}
}

func TestConfigFile(t *testing.T) {
	p := filepath.Join(t.TempDir(), "config.json")
	c, err := LoadConfig(p)
	if err != nil || c != DefaultConfig() {
		t.Fatalf("missing file: %+v %v", c, err)
	}
	_ = os.WriteFile(p, []byte(`{"enabled":false,"digest_minutes":15}`), 0o600)
	c, err = LoadConfig(p)
	if err != nil || c.Enabled || c.DigestMinutes != 15 || c.AbusePerDay != 100 || !c.GitHub {
		t.Fatalf("%+v %v", c, err)
	}
	_ = os.WriteFile(p, []byte(`{"enabled":`), 0o600)
	if _, err := LoadConfig(p); err == nil {
		t.Fatal("broken file read")
	}
}

func TestClientAddr(t *testing.T) {
	cases := []struct{ remote, xff, want string }{
		{"192.0.2.1:5", "", "192.0.2.1"},
		{"192.0.2.1:5", "198.51.100.7", "192.0.2.1"}, // not from the proxy: ignored
		{"127.0.0.1:5", "203.0.113.1, 198.51.100.7", "198.51.100.7"},
		{"127.0.0.1:5", "junk", "127.0.0.1"},
		{"127.0.0.1:5", "2001:db8:1:2:3:4:5:6", "2001:db8:1:2::"},
		{"[2001:db8::1]:5", "", "2001:db8::"},
	}
	for _, c := range cases {
		req := httptest.NewRequest("GET", "/", nil)
		req.RemoteAddr = c.remote
		if c.xff != "" {
			req.Header.Set("X-Forwarded-For", c.xff)
		}
		if got := ClientAddr(req).String(); got != c.want {
			t.Fatalf("%s %q: %s, want %s", c.remote, c.xff, got, c.want)
		}
	}
}

func TestCodes(t *testing.T) {
	seen := map[string]bool{}
	for i := 0; i < 20000; i++ {
		c := NewCode()
		if len(c) != 14 || !ValidCode(c) || c[:3] != "LU-" || c[8] != '-' {
			t.Fatalf("code %q", c)
		}
		for _, r := range c[3:8] + c[9:] {
			if !strings.ContainsRune(CodeAlphabet, r) {
				t.Fatalf("code %q has %c", c, r)
			}
		}
		if seen[c] {
			t.Fatalf("code %q twice", c)
		}
		seen[c] = true
	}
	for _, c := range []string{"LU-0000-00000", "LU-0000I-00000", "lu-00000-00000", "LU-00000-0000U", "LU-00000-00000/"} {
		if ValidCode(c) {
			t.Fatalf("%q valid", c)
		}
	}
}

func TestHTTPEndToEnd(t *testing.T) {
	r := newRig(t, testLimits(), 0)
	ts := httptest.NewServer(r.s)
	defer ts.Close()
	resp, err := http.Get(ts.URL + "/v1/challenge")
	if err != nil {
		t.Fatal(err)
	}
	var ch struct {
		Challenge string `json:"challenge"`
		Bits      int    `json:"bits"`
		Expires   int    `json:"expires"`
	}
	_ = json.NewDecoder(resp.Body).Decode(&ch)
	resp.Body.Close()
	if ch.Expires != 120 || ch.Bits != 4 || resp.Header.Get("Content-Type") != "application/json" {
		t.Fatalf("%+v %v", ch, resp.Header)
	}
	req, _ := http.NewRequest("POST", ts.URL+"/v1/report", bytes.NewReader(build(okFiles(), nil)))
	req.Header.Set("X-LU-Challenge", ch.Challenge)
	req.Header.Set("X-LU-Nonce", Solve(ch.Challenge, ch.Bits))
	req.Header.Set("Content-Type", "application/octet-stream")
	resp, err = http.DefaultClient.Do(req)
	if err != nil {
		t.Fatal(err)
	}
	b, _ := io.ReadAll(resp.Body)
	resp.Body.Close()
	if resp.StatusCode != 200 || !strings.Contains(string(b), `"code":"LU-`) {
		t.Fatalf("%d %s", resp.StatusCode, b)
	}
}
