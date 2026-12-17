#!/usr/bin/env python3
"""A stand-in for the report service (server/report, docs/report.md and
docs/cross-save.md), standard library only, so a machine with no Go (the
Mac) can test the game's own online features against it.

    python3 tools/scripts/mock_report_server.py [--port 0] [--bits 8] [--log FILE] [--secs N]

It answers what the game and the launcher send:

    GET    /v1/challenge        the proof of work ({"challenge","bits","expires"})
    POST   /v1/report           a .lur bundle with X-LU-Challenge, X-LU-Nonce -> {"code"}
    POST   /v1/sync             a .lus with the proof of work -> {"code","shown","expires","downloads"}
    GET    /v1/sync/<code>      the .lus (X-LU-Downloads-Left)
    DELETE /v1/sync/<code>
    PUT    /v1/key/<key>        If-Match: <revision>; a .lus -> {"revision"}, 409 when stale
    GET    /v1/key/<key>        the .lus, X-LU-Revision
    DELETE /v1/key/<key>
    POST   /v1/pair             {"key"} with the proof of work -> {"code","shown","expires"}
    GET    /v1/pair/<code>      {"key"}, once

and checks each request as the Go service does: the proof of work (one
use per challenge), every rule of the .lur bundle (bundle.go's
ParseBundle: the manifest's keys once each, format 1, a released version,
a known platform, plain text, allowed file names, each gzip member's size
and text) and of the .lus frame (sync.go's CheckLus), and the codes as
NormCode reads them. The platform list, the file names, the version rule,
the limits and the code alphabet are read from the Go source each start,
so the two can't drift. Unknown manifest keys are ignored, as the
service's json.Unmarshal ignores them; a key given twice is refused.

Kept in memory only; no limits per address. Every request goes to --log
as a JSON line: method, path, status, and for a report its platform,
version and files, or the error the service would send. Prints
"listening PORT" once up; stops on stdin closing, after --secs, or on
Ctrl+C.
"""

import argparse
import hashlib
import json
import os
import re
import secrets
import struct
import sys
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GO = os.path.join(ROOT, "server", "report")


def go_rules():
    """What the Go service checks, read from its source."""
    def src(name):
        with open(os.path.join(GO, name), encoding="utf-8") as f:
            return f.read()
    bundle, store, sync = src("bundle.go"), src("store.go"), src("sync.go")

    def block(text, start):
        i = text.index(start)
        return text[i:text.index("\n", text.index("}", i))]
    r = {}
    r["platforms"] = set(re.findall(r'"([a-z0-9]+)":\s*true', block(bundle, "var Platforms")))
    r["fixed"] = set(re.findall(r'"([^"]+)":\s*true', block(bundle, "fixedName =")))
    names = bundle[bundle.index("nameRE = "):]
    names = names[:names.index("\n\t}")]
    r["names"] = [re.compile(p) for p in re.findall(r"regexp\.MustCompile\(`([^`]+)`\)", names)]
    r["version"] = re.compile(re.search(r"versionRE = regexp\.MustCompile\(`([^`]+)`\)", bundle).group(1))
    consts = {}
    for k, v in re.findall(r"\n\t(\w+)\s*=\s*([0-9][0-9 *]*)(?=\n)", bundle):
        n = 1
        for f in v.split("*"):
            n *= int(f)
        consts[k] = n
    for k in ("MaxManifest", "MaxBody", "MaxUnpacked", "MaxFiles", "MaxOSLen", "MaxDescription"):
        r[k] = consts[k]
    r["alphabet"] = re.search(r'CodeAlphabet = "([0-9A-Z]+)"', store).group(1)
    r["record"] = 16 + int(re.search(r"CharRecord = 16 \+ (0x[0-9A-Fa-f]+)", sync).group(1), 16)
    if not r["platforms"] or not r["fixed"] or len(r["names"]) < 3:
        raise SystemExit("mock_report_server: couldn't read the rules from server/report")
    return r


RULES = None


class Bad(Exception):
    """A rule the request broke; its text is the service's."""
    def __init__(self, status, msg):
        super().__init__(msg)
        self.status = status


def plain(s, mx, multiline):
    if len(s) > mx:
        return False
    for c in s:
        o = ord(c)
        if o < 0x20 or o == 0x7f or 0x80 <= o < 0xa0:
            if not multiline or c not in "\n\t":
                return False
    return True


def top_keys_once(raw):
    """The manifest is one JSON object, no key twice (topKeysOnce)."""
    def hook(pairs):
        keys = [k for k, _ in pairs]
        if len(keys) != len(set(keys)):
            raise Bad(400, "bad report: the report's header has a key twice")
        return dict(pairs)
    try:
        v = json.loads(raw, object_pairs_hook=hook)
    except Bad:
        raise
    except ValueError:
        raise Bad(400, "bad report: the report's header is not valid")
    if not isinstance(v, dict):
        raise Bad(400, "bad report: the report's header is not valid")
    return v


def parse_manifest(raw):
    R = RULES
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError:
        raise Bad(400, "bad report: the report's header is not UTF-8")
    m = top_keys_once(text)

    def field(k, typ, default):
        v = m.get(k, default)
        if v is None:
            return default
        if not isinstance(v, typ) or (typ is int and isinstance(v, bool)):
            raise Bad(400, "bad report: the report's header is not valid")
        return v
    fmt = field("format", int, 0)
    version, platform = field("version", str, ""), field("platform", str, "")
    os_, gpu, desc = field("os", str, ""), field("gpu", str, ""), field("description", str, "")
    files = field("files", list, [])
    out = []
    for f in files:
        if not isinstance(f, dict):
            raise Bad(400, "bad report: the report's header is not valid")
        name = f.get("name") or ""
        size, gz = f.get("size") or 0, f.get("gz") or 0
        if not isinstance(name, str) or not isinstance(size, int) or not isinstance(gz, int):
            raise Bad(400, "bad report: the report's header is not valid")
        out.append((name, size, gz))
    if fmt != 1:
        raise Bad(400, "bad report: the report's format is not 1")
    if not R["version"].match(version) or version.endswith("\n"):
        raise Bad(400, "bad report: reports come from released versions only")
    if platform not in R["platforms"]:
        raise Bad(400, "bad report: unknown platform")
    if not plain(os_, R["MaxOSLen"], False):
        raise Bad(400, "bad report: the system name is too long or not plain text")
    if not plain(gpu, R["MaxOSLen"], False):
        raise Bad(400, "bad report: the graphics name is too long or not plain text")
    if not plain(desc, R["MaxDescription"], True):
        raise Bad(400, "bad report: the description is longer than %d characters or not plain text"
                  % R["MaxDescription"])
    if not 1 <= len(out) <= R["MaxFiles"]:
        raise Bad(400, "bad report: a report has 1 to %d files" % R["MaxFiles"])
    seen = set()
    for name, size, gz in out:
        if name not in R["fixed"] and not any(p.match(name) and p.match(name).end() == len(name)
                                               for p in R["names"]):
            raise Bad(400, "bad report: a file name is not allowed")
        if name in seen:
            raise Bad(400, "bad report: a file is in the report twice")
        seen.add(name)
        if size < 0 or size > R["MaxUnpacked"] or gz < 1 or gz > R["MaxBody"]:
            raise Bad(400, "bad report: a file's size is out of range")
    return {"version": version, "platform": platform, "os": os_, "files": out}


def check_member(name, size, seg):
    d = zlib.decompressobj(16 + zlib.MAX_WBITS)
    try:
        data = d.decompress(seg, size + 1)
        if len(data) <= size and not d.unconsumed_tail and not d.eof:
            data += d.flush()
    except zlib.error:
        raise Bad(400, "bad report: %s is damaged" % name)
    if len(data) != size:
        raise Bad(400, "bad report: %s is not the size the header says" % name)
    if not d.eof:
        raise Bad(400, "bad report: %s is damaged" % name)
    if d.unused_data:
        raise Bad(400, "bad report: %s has extra bytes after it" % name)
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        raise Bad(400, "bad report: %s is not plain text" % name)
    if any(ord(c) < 0x20 and c not in "\n\r\t" for c in text):
        raise Bad(400, "bad report: %s is not plain text" % name)


def parse_bundle(b):
    """bundle.go's ParseBundle."""
    R = RULES
    if len(b) < 8 or b[:4] != b"LUR1":
        raise Bad(400, "bad report: not a report file")
    if len(b) > R["MaxBody"]:
        raise Bad(400, "bad report: the report is too big")
    n = struct.unpack("<I", b[4:8])[0]
    if n == 0 or n > R["MaxManifest"]:
        raise Bad(400, "bad report: the report's header has a bad length")
    if len(b) - 8 < n:
        raise Bad(400, "bad report: the report is cut short")
    m = parse_manifest(b[8:8 + n])
    rest = b[8 + n:]
    if sum(f[2] for f in m["files"]) != len(rest):
        raise Bad(400, "bad report: the report's file sizes don't add up")
    if sum(f[1] for f in m["files"]) > R["MaxUnpacked"]:
        raise Bad(400, "bad report: the report's files are too big unpacked")
    for name, size, gz in m["files"]:
        if rest[:2] != b"\x1f\x8b":
            raise Bad(400, "bad report: %s is not gzip data" % name)
        check_member(name, size, rest[:gz])
        rest = rest[gz:]
    return m


def fnv1a(b):
    h = 0x811c9dc5
    for c in b:
        h = ((h ^ c) * 0x01000193) & 0xffffffff
    return h


def check_lus(b):
    """sync.go's CheckLus."""
    head, fixed, rec = 16, 16 + 32 + 8 * 8, RULES["record"]
    if len(b) < fixed or len(b) > fixed + 8 * rec or b[:4] != b"LUSV" or struct.unpack("<H", b[4:6])[0] != 1:
        return False
    n = b[6]
    if n > 8 or len(b) != fixed + n * rec or b[7] & ~1 or struct.unpack("<I", b[12:16])[0] != 0:
        return False
    if fnv1a(b[head:]) != struct.unpack("<I", b[8:12])[0]:
        return False
    slots = set()
    for i in range(n):
        r = b[fixed + i * rec:fixed + (i + 1) * rec]
        if (r[:4] != b"GDLC" or struct.unpack("<H", r[4:6])[0] != 1 or r[6] != 0 or r[7] >= 8 or r[7] in slots
                or struct.unpack("<I", r[8:12])[0] != rec - 16 or fnv1a(r[16:]) != struct.unpack("<I", r[12:16])[0]):
            return False
        slots.add(r[7])
    return True


def norm_code(s, n):
    """sync.go's NormCode."""
    out = []
    for c in s.upper():
        if c in " -":
            continue
        c = {"O": "0", "I": "1", "L": "1"}.get(c, c)
        if ord(c) > 127 or c not in RULES["alphabet"]:
            return ""
        out.append(c)
    return "".join(out) if len(out) == n else ""


def random_code(n):
    return "".join(RULES["alphabet"][b & 31] for b in secrets.token_bytes(n))


def leading_zeros(h):
    n = 0
    for b in h:
        if b == 0:
            n += 8
            continue
        return n + 8 - b.bit_length()
    return n


class State:
    def __init__(self, bits):
        self.bits = bits
        self.lock = threading.Lock()
        self.challenges = {}   # challenge -> expiry
        self.reports = {}      # LU code -> bundle
        self.once = {}         # code -> [lus, downloads]
        self.keys = {}         # key -> [lus, revision]
        self.pairs = {}        # code -> (key, expiry)

    def use(self, ch, nonce):
        with self.lock:
            exp = self.challenges.pop(ch or "", None)
        if exp is None or time.time() >= exp or not re.fullmatch(r"[0-9]{1,20}", nonce or "") \
                or int(nonce) >= 1 << 64:
            return False
        return leading_zeros(hashlib.sha256(("%s:%s" % (ch, nonce)).encode()).digest()) >= self.bits


def handler(state, logf):
    class H(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, *a):
            pass

        def note(self, status, **extra):
            if logf:
                rec = dict(method=self.command, path=self.path, status=status,
                           agent=self.headers.get("User-Agent", ""), **extra)
                with state.lock:
                    logf.write(json.dumps(rec) + "\n")
                    logf.flush()

        def send(self, status, body, ctype="application/json", hdr=None, **extra):
            if isinstance(body, (dict, list)):
                body = (json.dumps(body) + "\n").encode()
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            for k, v in (hdr or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)
            self.note(status, **extra)

        def fail(self, status, msg):
            self.send(status, {"error": msg}, error=msg)

        def body(self, limit):
            n = int(self.headers.get("Content-Length") or 0)
            if n > limit:
                self.rfile.read(n)
                return None
            return self.rfile.read(n)

        def proof(self):
            if not state.use(self.headers.get("X-LU-Challenge"), self.headers.get("X-LU-Nonce")):
                self.fail(403, "the upload check failed, try again")
                return False
            return True

        def lus(self):
            b = self.body(128 << 10)
            if b is None:
                self.fail(413, "too big for a saves file")
                return None
            if not check_lus(b):
                self.fail(400, "not a saves file")
                return None
            return b

        def route(self):
            p, m = self.path.split("?")[0], self.command
            if p == "/v1/challenge" and m == "GET":
                ch = secrets.token_hex(16)
                with state.lock:
                    state.challenges[ch] = time.time() + 600
                return self.send(200, {"challenge": ch, "bits": state.bits, "expires": 600})
            if p == "/v1/report" and m == "POST":
                if not self.proof():
                    return
                ct = (self.headers.get("Content-Type") or "").split(";")[0].strip().lower()
                if self.headers.get("Content-Type") and ct != "application/octet-stream":
                    return self.fail(400, "bad report: not sent as a report file")
                b = self.body(RULES["MaxBody"])
                if b is None:
                    return self.fail(413, "the report is too big")
                try:
                    man = parse_bundle(b)
                except Bad as e:
                    return self.fail(e.status, str(e))
                code = "LU-%s-%s" % (random_code(5), random_code(5))
                with state.lock:
                    state.reports[code] = b
                return self.send(200, {"code": code}, report=dict(platform=man["platform"], version=man["version"],
                                                                  os=man["os"], files=[f[0] for f in man["files"]],
                                                                  bytes=len(b), code=code))
            if p == "/v1/sync" and m == "POST":
                if not self.proof():
                    return
                b = self.lus()
                if b is None:
                    return
                code = random_code(8)
                with state.lock:
                    state.once[code] = [b, 0]
                return self.send(200, {"code": code, "shown": code[:4] + "-" + code[4:],
                                       "expires": int(time.time()) + 72 * 3600, "downloads": 10},
                                 sync=dict(kind="once", bytes=len(b)))
            if p.startswith("/v1/sync/") and m in ("GET", "DELETE"):
                code = norm_code(p[len("/v1/sync/"):], 8)
                with state.lock:
                    it = state.once.get(code) if code else None
                    if it and m == "DELETE":
                        del state.once[code]
                    elif it:
                        it[1] += 1
                        if it[1] >= 10:
                            del state.once[code]
                if not it:
                    return self.fail(404, "no saves for that code: it may have expired")
                if m == "DELETE":
                    return self.send(204, b"", sync=dict(kind="once-delete"))
                return self.send(200, it[0], "application/octet-stream", {"X-LU-Downloads-Left": str(10 - it[1])},
                                 sync=dict(kind="once-get", bytes=len(it[0])))
            if p.startswith("/v1/key/") and m in ("PUT", "GET", "DELETE"):
                key = norm_code(p[len("/v1/key/"):], 20)
                if not key:
                    return self.fail(404, "no saves for that sync key")
                b = None
                if m == "PUT":
                    b = self.lus()
                    if b is None:
                        return
                with state.lock:
                    it = state.keys.get(key)
                    if m == "DELETE" and it:
                        del state.keys[key]
                if m == "DELETE":
                    return self.send(204, b"", sync=dict(kind="key-delete")) if it \
                        else self.fail(404, "no saves for that sync key")
                if m == "GET":
                    if not it:
                        return self.fail(404, "no saves for that sync key")
                    return self.send(200, it[0], "application/octet-stream", {"X-LU-Revision": str(it[1])},
                                     sync=dict(kind="key-get", revision=it[1], bytes=len(it[0])))
                want = (self.headers.get("If-Match") or "").strip().strip('"')
                if not re.fullmatch(r"[0-9]+", want):
                    return self.fail(428, "If-Match: the revision this push replaces (0 for a new sync key)")
                want, cur = int(want), it[1] if it else 0
                if not it and want != 0:
                    return self.fail(404, "no saves for that sync key: sync may have been turned off")
                if want != cur:
                    return self.send(409, it[0], "application/octet-stream", {"X-LU-Revision": str(cur)},
                                     sync=dict(kind="key-stale", revision=cur))
                with state.lock:
                    state.keys[key] = [b, cur + 1]
                return self.send(200, {"revision": cur + 1}, sync=dict(kind="key-put", revision=cur + 1))
            if p == "/v1/pair" and m == "POST":
                if not self.proof():
                    return
                b = self.body(1024)
                try:
                    v = json.loads(b or b"")
                    key = norm_code(v.get("key") or "", 20) if isinstance(v, dict) else ""
                except ValueError:
                    return self.fail(400, 'send {"key": "..."}')
                if not key or key not in state.keys:
                    return self.fail(404, "no saves for that sync key: push once first")
                code = random_code(8)
                with state.lock:
                    state.pairs[code] = (key, time.time() + 600)
                return self.send(200, {"code": code, "shown": code[:4] + "-" + code[4:],
                                       "expires": int(time.time()) + 600}, sync=dict(kind="pair"))
            if p.startswith("/v1/pair/") and m == "GET":
                code = norm_code(p[len("/v1/pair/"):], 8)
                with state.lock:
                    it = state.pairs.pop(code, None) if code else None
                if not it or time.time() >= it[1]:
                    return self.fail(404, "no pairing for that code: it lasts 10 minutes and works once")
                return self.send(200, {"key": it[0]}, sync=dict(kind="paired"))
            self.fail(404, "not found")

        do_GET = do_POST = do_PUT = do_DELETE = route
    return H


def self_test():
    """The mock refuses what the service refuses (bundle_test.go's cases in
    short), and takes a good bundle and an empty .lus."""
    import gzip

    def bundle(man=None, files=(("report.txt", b"hello\n"),), raw=None, tail=b""):
        members = [gzip.compress(d) for _, d in files]
        m = dict(format=1, version="1.2.3", platform="mac", os="macOS 15", gpu="", description="",
                 files=[dict(name=n, size=len(d), gz=len(z)) for (n, d), z in zip(files, members)])
        m.update(man or {})
        j = raw if raw is not None else json.dumps(m).encode()
        return b"LUR1" + struct.pack("<I", len(j)) + j + b"".join(members) + tail

    def refused(b, why):
        try:
            parse_bundle(b)
        except Bad as e:
            if why not in str(e):
                raise SystemExit("self-test: FAIL: %r refused with %r, wanted %r" % (b[:40], str(e), why))
            return
        raise SystemExit("self-test: FAIL: took a bundle it should refuse (%s)" % why)
    parse_bundle(bundle())
    parse_bundle(bundle({"extra": "ignored"}))
    for plat in RULES["platforms"]:
        parse_bundle(bundle({"platform": plat}))
    refused(bundle({"platform": "ps2"}), "unknown platform")
    refused(bundle({"version": "dev"}), "released versions only")
    refused(bundle({"format": 2}), "format is not 1")
    refused(bundle(raw=b'{"format":1,"format":1}'), "a key twice")
    refused(bundle(files=(("secrets.txt", b"x"),)), "file name is not allowed")
    refused(bundle(files=(("gdl.log", b"\x00bin"),)), "not plain text")
    refused(bundle(tail=b"x"), "don't add up")
    refused(b"LUR2" + bundle()[4:], "not a report file")
    lus = b"LUSV" + struct.pack("<HBB", 1, 0, 0) + struct.pack("<I", fnv1a(bytes(96))) + bytes(4) + bytes(96)
    if not check_lus(lus) or check_lus(lus[:-1]) or check_lus(lus[:8] + b"\0\0\0\0" + lus[12:]):
        raise SystemExit("self-test: FAIL: the .lus frame check")
    if norm_code("abcd-efgo", 8) != "ABCDEFG0" or norm_code("abcd-efgu", 8):
        raise SystemExit("self-test: FAIL: the code reading")
    print("self-test: PASS")
    return 0


def main():
    global RULES
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--bits", type=int, default=8, help="proof-of-work bits (the service's are more)")
    ap.add_argument("--log")
    ap.add_argument("--secs", type=float)
    ap.add_argument("--rules", action="store_true", help="print the rules read from server/report and exit")
    ap.add_argument("--self-test", action="store_true", help="check the mock's own rules and exit")
    a = ap.parse_args()
    RULES = go_rules()
    if a.self_test:
        return self_test()
    if a.rules:
        print(json.dumps({k: sorted(v) if isinstance(v, set) else
                          [p.pattern for p in v] if k == "names" else
                          v.pattern if hasattr(v, "pattern") else v for k, v in RULES.items()}, indent=1))
        return 0
    logf = open(a.log, "a", encoding="utf-8") if a.log else None
    server = ThreadingHTTPServer((a.host, a.port), handler(State(a.bits), logf))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    print("listening %d" % server.server_address[1], flush=True)
    try:
        if a.secs:
            time.sleep(a.secs)
        else:
            sys.stdin.read()
    except KeyboardInterrupt:
        pass
    server.shutdown()
    return 0


if __name__ == "__main__":
    sys.exit(main())
