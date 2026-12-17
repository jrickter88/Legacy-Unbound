package main

// The two report endpoints, the invite page and cross-save's (sync.go).
// Everything else is 404; there is no way to list or read reports over
// HTTP.
//
//	GET  /v1/challenge  {"challenge","bits","expires"}
//	POST /v1/report     X-LU-Challenge, X-LU-Nonce; body: a bundle -> {"code"}
//	GET  /v1/info       {"platforms","version","reports","sync"}: what a report
//	                    must name (bundle.go's Platforms and version rule), and
//	                    whether reports and cross-save are on; read by
//	                    tools/rc_check.py before a release
//
// A report goes through, in order: the address's limits, a free upload
// slot, the challenge and its proof of work, the body read to at most 2 MB,
// the bundle's rules, the day's global limit, and the store.

import (
	"encoding/json"
	"errors"
	"io"
	"log"
	"mime"
	"net/http"
	"sort"
	"strings"
	"sync/atomic"
	"time"
)

// Server is the report service.
type Server struct {
	Lim        Limits
	Store      *Store
	Alert      *Alerter // nil: no alerts
	Now        func() time.Time
	Challenges *Challenges
	ChalRates  *Rates
	RepRates   *Rates
	Global     Daily
	Sync       *Sync // cross-save; nil: off
	enabled    atomic.Bool
	slots      chan struct{}
	accepted   atomic.Int64
}

// NewServer makes a server with lim's limits, on.
func NewServer(lim Limits, st *Store, al *Alerter, now func() time.Time) *Server {
	s := &Server{Lim: lim, Store: st, Alert: al, Now: now, Challenges: NewChallenges(lim.MaxChallenges),
		ChalRates: NewRates(lim.MaxAddrs), RepRates: NewRates(lim.MaxAddrs), slots: make(chan struct{}, lim.Uploads)}
	s.enabled.Store(true)
	return s
}

// SetEnabled is the kill switch.
func (s *Server) SetEnabled(on bool) { s.enabled.Store(on) }

// Enabled: whether reports are on.
func (s *Server) Enabled() bool { return s.enabled.Load() }

// Sweep forgets old rate entries (main.go, every minute).
func (s *Server) Sweep() {
	now := s.Now()
	s.ChalRates.Prune(now, time.Hour)
	s.RepRates.Prune(now, 24*time.Hour)
}

func reply(w http.ResponseWriter, status int, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("Cache-Control", "no-store")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(v)
}

func fail(w http.ResponseWriter, status int, msg string) {
	reply(w, status, map[string]string{"error": msg})
}

func (s *Server) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	switch {
	case strings.HasPrefix(r.URL.Path, "/join/") && (r.Method == http.MethodGet || r.Method == http.MethodHead):
		s.join(w, r) // invite links: not reports, so on while reports are off
	case r.URL.Path == "/v1/info" && r.Method == http.MethodGet:
		s.info(w) // on while reports are off: it says so
	case r.URL.Path == "/v1/challenge" && r.Method == http.MethodGet:
		// The same proof of work for reports and cross-save uploads.
		if !s.Enabled() && (s.Sync == nil || !s.Sync.Enabled()) {
			fail(w, 503, "reports are off")
			return
		}
		s.challenge(w, r)
	case r.URL.Path == "/v1/report" && r.Method == http.MethodPost:
		if !s.Enabled() {
			fail(w, 503, "reports are off")
			return
		}
		s.report(w, r)
	default:
		if s.Sync != nil && s.Sync.Serve(w, r, s) {
			return
		}
		fail(w, 404, "not found")
	}
}

// info: the rules a release's reports must meet, read-only.
func (s *Server) info(w http.ResponseWriter) {
	plats := make([]string, 0, len(Platforms))
	for p := range Platforms {
		plats = append(plats, p)
	}
	sort.Strings(plats)
	reply(w, 200, map[string]any{"platforms": plats, "version": versionRE.String(), "reports": s.Enabled(),
		"sync": s.Sync != nil && s.Sync.Enabled()})
}

func (s *Server) challenge(w http.ResponseWriter, r *http.Request) {
	now := s.Now()
	a := ClientAddr(r)
	ok, full := s.ChalRates.Allow(a, s.Lim.ChallengesHour, 0, now)
	if full {
		fail(w, 429, "busy, try again in a minute")
		return
	}
	if !ok {
		fail(w, 429, "too many reports from here, try again later")
		return
	}
	s.ChalRates.Note(a, now)
	ch := s.Challenges.Issue(s.Lim.Bits, s.Lim.ChallengeTTL, now)
	reply(w, 200, map[string]any{"challenge": ch, "bits": s.Lim.Bits, "expires": int(s.Lim.ChallengeTTL.Seconds())})
}

func (s *Server) report(w http.ResponseWriter, r *http.Request) {
	now := s.Now()
	a := ClientAddr(r)
	ok, full := s.RepRates.Allow(a, s.Lim.ReportsHour, s.Lim.ReportsDay, now)
	if full {
		fail(w, 429, "busy, try again in a minute")
		return
	}
	if !ok {
		fail(w, 429, "too many reports from here, try again later")
		return
	}
	select {
	case s.slots <- struct{}{}:
		defer func() { <-s.slots }()
	default:
		fail(w, 503, "busy, try again in a minute")
		return
	}
	if !s.Challenges.Use(r.Header.Get("X-LU-Challenge"), r.Header.Get("X-LU-Nonce"), now) {
		fail(w, 403, "the upload check failed, try again")
		return
	}
	// A solved challenge counts against the address, whatever the bundle.
	s.RepRates.Note(a, now)
	if ct := r.Header.Get("Content-Type"); ct != "" {
		if mt, _, err := mime.ParseMediaType(ct); err != nil || mt != "application/octet-stream" {
			fail(w, 400, "bad report: not sent as a report file")
			return
		}
	}
	if r.ContentLength > MaxBody {
		fail(w, 413, "the report is too big")
		return
	}
	body, err := io.ReadAll(http.MaxBytesReader(w, r.Body, MaxBody))
	if err != nil {
		var mbe *http.MaxBytesError
		if errors.As(err, &mbe) {
			fail(w, 413, "the report is too big")
		} else {
			fail(w, 400, "bad report: the upload broke off")
		}
		return
	}
	m, err := ParseBundle(body)
	if err != nil {
		var bb *BadBundle
		if errors.As(err, &bb) {
			fail(w, 400, bb.Error())
		} else {
			fail(w, 400, "bad report")
		}
		return
	}
	if !s.Global.Take(s.Lim.GlobalDay, now) {
		fail(w, 429, "the service has had all the reports it takes today, try again tomorrow")
		return
	}
	code, err := s.Store.Save(body, m, now)
	if err != nil {
		s.Global.Give(now)
		if errors.Is(err, ErrFull) {
			log.Printf("gdl-report: the store is full (%d bytes); refused a report", s.Store.Used())
			fail(w, 507, "the report store is full")
		} else {
			log.Printf("gdl-report: storing a report: %v", err)
			fail(w, 500, "the report couldn't be stored, try again later")
		}
		return
	}
	n := s.accepted.Add(1)
	log.Printf("gdl-report: stored %s (%s %s, %d bytes); %d since start", code, m.Platform, m.Version, len(body), n)
	if s.Alert != nil {
		s.Alert.Report(code, m.Platform, m.Version, int64(len(body)))
	}
	reply(w, 200, map[string]string{"code": code})
}
