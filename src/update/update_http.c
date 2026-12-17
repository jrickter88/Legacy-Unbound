/* gdl_http_get and gdl_http_post (gdl_update.h): WinHTTP on Windows,
 * libcurl elsewhere (GDL_HAVE_CURL; the Switch's switch-curl), Java's
 * HttpURLConnection on Android (NativeHttp.java, over JNI), none without
 * any of them. A get's redirects are followed here, one hop at a time,
 * so the token is added only on a hop to https://api.github.com. A post
 * (the problem reports, src/report) follows none. */
#include "gdl_update.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#elif defined(GDL_HAVE_CURL)
#include <curl/curl.h>
#elif defined(__ANDROID__)
#include <SDL_system.h>
#include <jni.h>
#endif

#if defined(_WIN32) || defined(GDL_HAVE_CURL) || defined(__ANDROID__)
#define HAVE_HTTP 1
#endif

#define MAX_HOPS 8
#define MAX_BODY (8u << 20)

/* scheme, host (lower case) and port of an absolute http(s) URL; 0 on
 * success. */
static int url_parts(const char *url, char *scheme, size_t ns, char *host, size_t nh, int *port)
{
    const char *p = strstr(url, "://"), *h, *e;
    size_t n, i;

    if (!p || (size_t)(p - url) >= ns)
        return -1;
    memcpy(scheme, url, (size_t)(p - url));
    scheme[p - url] = 0;
    for (i = 0; scheme[i]; i++)
        scheme[i] = (char)tolower((unsigned char)scheme[i]);
    if (strcmp(scheme, "http") != 0 && strcmp(scheme, "https") != 0)
        return -1;
    h = p + 3;
    e = h + strcspn(h, "/?#");
    /* user:pass@ is never used here; refuse it rather than parse it. */
    if (memchr(h, '@', (size_t)(e - h)))
        return -1;
    *port = strcmp(scheme, "https") == 0 ? 443 : 80;
    {
        const char *colon = memchr(h, ':', (size_t)(e - h));
        n = (size_t)((colon ? colon : e) - h);
        if (colon)
            *port = atoi(colon + 1);
    }
    if (n == 0 || n >= nh)
        return -1;
    for (i = 0; i < n; i++)
        host[i] = (char)tolower((unsigned char)h[i]);
    host[n] = 0;
    return 0;
}

int gdl_http_token_allowed(const char *url)
{
    char scheme[8], host[256];
    int port;

    return url && url_parts(url, scheme, sizeof scheme, host, sizeof host, &port) == 0 &&
           !strcmp(scheme, "https") && !strcmp(host, "api.github.com") && port == 443;
}

#ifdef HAVE_HTTP
/* A Location header against the URL it came from. */
static void resolve(const char *base, const char *loc, char *out, size_t n)
{
    if (strstr(loc, "://")) {
        snprintf(out, n, "%s", loc);
    } else if (loc[0] == '/' && loc[1] == '/') {
        const char *p = strstr(base, "://");
        snprintf(out, n, "%.*s:%s", p ? (int)(p - base) : 4, p ? base : "http", loc);
    } else if (loc[0] == '/') {
        const char *p = strstr(base, "://");
        size_t hl = p ? (size_t)(p + 3 - base) + strcspn(p + 3, "/?#") : 0;
        snprintf(out, n, "%.*s%s", (int)hl, base, loc);
    } else {
        const char *q = base + strcspn(base, "?#"), *s = q;
        while (s > base && s[-1] != '/')
            s--;
        snprintf(out, n, "%.*s%s", (int)(s - base), base, loc);
    }
}

/* Where a response's body goes. */
typedef struct Sink {
    FILE *f;
    char *buf;
    size_t len, cap;
    long long got, total;
    GdlHttpProgress progress;
    void *user;
    int cancelled, too_big, io_error;
    size_t max;     /* the body's limit in memory (MAX_BODY when 0) */
    int any_status; /* keep the body whatever the status (a post's error text) */
} Sink;

/* What one request sends besides the URL: the method, more header lines
 * ("Name: value\r\n" each), a body and the user agent's name. */
typedef struct Req {
    const char *method;
    const char *headers;
    const void *data;
    size_t ndata;
    const char *agent;
    /* One answer header to read back (NULL: none): its value into
     * header_out ("" when the answer has none). */
    const char *want_header;
    char *header_out;
    size_t header_n;
} Req;

static const Req get_req = {"GET", NULL, NULL, 0, NULL};

static int sink_write(Sink *s, const void *data, size_t n)
{
    if (s->f) {
        if (fwrite(data, 1, n, s->f) != n) {
            s->io_error = 1;
            return -1;
        }
    } else {
        if (s->len + n + 1 > (s->max ? s->max : MAX_BODY)) {
            s->too_big = 1;
            return -1;
        }
        if (s->len + n + 1 > s->cap) {
            size_t cap = s->cap ? s->cap : 16384;
            char *nb;
            while (cap < s->len + n + 1)
                cap *= 2;
            nb = (char *)realloc(s->buf, cap);
            if (!nb) {
                s->too_big = 1;
                return -1;
            }
            s->buf = nb;
            s->cap = cap;
        }
        memcpy(s->buf + s->len, data, n);
        s->len += n;
        s->buf[s->len] = 0;
    }
    s->got += (long long)n;
    if (s->progress && s->progress(s->user, s->got, s->total)) {
        s->cancelled = 1;
        return -1;
    }
    return 0;
}

#endif

#ifdef _WIN32

static wchar_t *wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = n > 0 ? (wchar_t *)malloc(sizeof(wchar_t) * (size_t)n) : NULL;
    if (w)
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

/* One request. *status, and *location for a redirect. */
static int one_hop(HINTERNET ses, const Req *rq, const char *url, const char *accept, const char *token, Sink *sink,
                   int *status, char *location, size_t nloc, char *err, int errsz)
{
    URL_COMPONENTS uc;
    wchar_t *wurl = wide(url), host[256], *path = NULL, *hdr = NULL, *verb = wide(rq->method);
    HINTERNET con = NULL, req = NULL;
    DWORD st = 0, sz = sizeof st, pol = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    char hdrs[2048];
    int rc = -1;

    location[0] = 0;
    memset(&uc, 0, sizeof uc);
    uc.dwStructSize = sizeof uc;
    uc.lpszHostName = host;
    uc.dwHostNameLength = sizeof host / sizeof host[0];
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!wurl || !WinHttpCrackUrl(wurl, 0, 0, &uc)) {
        snprintf(err, (size_t)errsz, "not a URL: %s", url);
        goto done;
    }
    {
        /* The path and query, as one string. */
        size_t n = uc.dwUrlPathLength + uc.dwExtraInfoLength;
        path = (wchar_t *)malloc(sizeof(wchar_t) * (n + 2));
        if (!path)
            goto done;
        memcpy(path, uc.lpszUrlPath, sizeof(wchar_t) * uc.dwUrlPathLength);
        memcpy(path + uc.dwUrlPathLength, uc.lpszExtraInfo, sizeof(wchar_t) * uc.dwExtraInfoLength);
        path[n] = 0;
        if (n == 0) {
            path[0] = L'/';
            path[1] = 0;
        }
    }
    con = WinHttpConnect(ses, host, uc.nPort, 0);
    req = con && verb ? WinHttpOpenRequest(con, verb, path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                   uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
              : NULL;
    if (!req) {
        snprintf(err, (size_t)errsz, "couldn't open a request to %s (error %lu)", url, GetLastError());
        goto done;
    }
    WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &pol, sizeof pol);
    snprintf(hdrs, sizeof hdrs, "Accept: %s\r\n", accept ? accept : "*/*");
    if (token && gdl_http_token_allowed(url))
        snprintf(hdrs + strlen(hdrs), sizeof hdrs - strlen(hdrs), "Authorization: Bearer %s\r\n", token);
    if (rq->headers)
        snprintf(hdrs + strlen(hdrs), sizeof hdrs - strlen(hdrs), "%s", rq->headers);
    hdr = wide(hdrs);
    if (!hdr ||
        !WinHttpSendRequest(req, hdr, (DWORD)-1L, rq->ndata ? (LPVOID)rq->data : WINHTTP_NO_REQUEST_DATA,
                            (DWORD)rq->ndata, (DWORD)rq->ndata, 0) ||
        !WinHttpReceiveResponse(req, NULL)) {
        snprintf(err, (size_t)errsz, "no answer from %ls (error %lu)", host, GetLastError());
        goto done;
    }
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &st, &sz, WINHTTP_NO_HEADER_INDEX);
    *status = (int)st;
    if (rq->want_header && rq->header_out && rq->header_n) {
        wchar_t *wn = wide(rq->want_header), val[512];
        DWORD vs = sizeof val;
        rq->header_out[0] = 0;
        if (wn && WinHttpQueryHeaders(req, WINHTTP_QUERY_CUSTOM, wn, val, &vs, WINHTTP_NO_HEADER_INDEX))
            WideCharToMultiByte(CP_UTF8, 0, val, -1, rq->header_out, (int)rq->header_n, NULL, NULL);
        free(wn);
    }
    if (st >= 300 && st < 400 && !sink->any_status) {
        wchar_t loc[2048];
        DWORD ls = sizeof loc;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &ls,
                                WINHTTP_NO_HEADER_INDEX))
            WideCharToMultiByte(CP_UTF8, 0, loc, -1, location, (int)nloc, NULL, NULL);
        rc = 0;
        goto done;
    }
    if (st != 200 && !sink->any_status) {
        rc = 0;
        goto done;
    }
    {
        DWORD cl = 0, cs = sizeof cl, avail, got;
        char buf[16384];
        sink->total = WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                          WINHTTP_HEADER_NAME_BY_INDEX, &cl, &cs, WINHTTP_NO_HEADER_INDEX)
                          ? (long long)cl
                          : -1;
        for (;;) {
            if (!WinHttpQueryDataAvailable(req, &avail)) {
                snprintf(err, (size_t)errsz, "the download from %ls broke off (error %lu)", host, GetLastError());
                goto done;
            }
            if (avail == 0)
                break;
            if (avail > sizeof buf)
                avail = sizeof buf;
            if (!WinHttpReadData(req, buf, avail, &got)) {
                snprintf(err, (size_t)errsz, "the download from %ls broke off (error %lu)", host, GetLastError());
                goto done;
            }
            if (got == 0)
                break;
            if (sink_write(sink, buf, got) != 0)
                goto done;
        }
    }
    rc = 0;
done:
    if (req)
        WinHttpCloseHandle(req);
    if (con)
        WinHttpCloseHandle(con);
    free(wurl);
    free(path);
    free(hdr);
    free(verb);
    return rc;
}

static HINTERNET session(const char *agent)
{
    char ua[96];
    wchar_t *w;
    HINTERNET s;

    snprintf(ua, sizeof ua, "%s/%s", agent ? agent : "gdl-port-updater", gdl_version());
    w = wide(ua);
    /* WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY (4): Windows 8.1 and later. */
    s = WinHttpOpen(w, 4, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s)
        s = WinHttpOpen(w, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    free(w);
    if (s)
        WinHttpSetTimeouts(s, 15000, 15000, 30000, 60000);
    return s;
}

int gdl_http_available(void)
{
    return 1;
}

void gdl_http_cleanup(void)
{
    /* WinHTTP sessions are closed after each get. */
}

#elif defined(GDL_HAVE_CURL)

typedef struct CurlHop {
    CURL *c;
    Sink *sink;
    int failed;
    const Req *rq;
} CurlHop;

/* The one answer header asked for (Req's want_header), case ignored. */
static size_t curl_header(char *p, size_t size, size_t n, void *u)
{
    CurlHop *h = (CurlHop *)u;
    size_t len = size * n, k = strlen(h->rq->want_header);

    if (len > k && p[k] == ':') {
        size_t i;
        for (i = 0; i < k && tolower((unsigned char)p[i]) == tolower((unsigned char)h->rq->want_header[i]); i++)
            ;
        if (i == k) {
            const char *v = p + k + 1, *e = p + len;
            while (v < e && (*v == ' ' || *v == '\t'))
                v++;
            while (e > v && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' '))
                e--;
            snprintf(h->rq->header_out, h->rq->header_n, "%.*s", (int)(e - v), v);
        }
    }
    return len;
}

static size_t curl_write(char *p, size_t size, size_t n, void *u)
{
    CurlHop *h = (CurlHop *)u;
    long code = 0;

    curl_easy_getinfo(h->c, CURLINFO_RESPONSE_CODE, &code);
    if (code != 200 && !h->sink->any_status)
        return size * n; /* a redirect's or an error's body */
    if (h->sink->total < 0) {
        curl_off_t cl = -1;
        if (curl_easy_getinfo(h->c, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl) == CURLE_OK && cl >= 0)
            h->sink->total = (long long)cl;
    }
    if (sink_write(h->sink, p, size * n) != 0)
        return 0;
    return size * n;
}

static int curl_inited;

static int one_hop(void *unused, const Req *rq, const char *url, const char *accept, const char *token, Sink *sink,
                   int *status, char *location, size_t nloc, char *err, int errsz)
{
    CurlHop h;
    struct curl_slist *hl = NULL;
    char line[1024], ua[96];
    long code = 0;
    char *loc = NULL;
    CURLcode r;

    (void)unused;
    location[0] = 0;
    if (!curl_inited) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        curl_inited = 1;
    }
    h.c = curl_easy_init();
    h.sink = sink;
    h.failed = 0;
    h.rq = rq;
    if (!h.c) {
        snprintf(err, (size_t)errsz, "curl didn't start");
        return -1;
    }
    snprintf(line, sizeof line, "Accept: %s", accept ? accept : "*/*");
    hl = curl_slist_append(hl, line);
    if (token && gdl_http_token_allowed(url)) {
        snprintf(line, sizeof line, "Authorization: Bearer %s", token);
        hl = curl_slist_append(hl, line);
    }
    for (const char *p = rq->headers; p && *p;) {
        size_t k = strcspn(p, "\r\n");
        if (k > 0 && k < sizeof line) {
            memcpy(line, p, k);
            line[k] = 0;
            hl = curl_slist_append(hl, line);
        }
        p += k;
        p += strspn(p, "\r\n");
    }
    snprintf(ua, sizeof ua, "%s/%s", rq->agent ? rq->agent : "gdl-port-updater", gdl_version());
    curl_easy_setopt(h.c, CURLOPT_URL, url);
    curl_easy_setopt(h.c, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(h.c, CURLOPT_USERAGENT, ua);
    curl_easy_setopt(h.c, CURLOPT_HTTPHEADER, hl);
    curl_easy_setopt(h.c, CURLOPT_WRITEFUNCTION, curl_write);
    curl_easy_setopt(h.c, CURLOPT_WRITEDATA, &h);
    curl_easy_setopt(h.c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(h.c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(h.c, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(h.c, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    if (strcmp(rq->method, "POST") == 0 || strcmp(rq->method, "PUT") == 0) {
        curl_easy_setopt(h.c, CURLOPT_POST, 1L);
        curl_easy_setopt(h.c, CURLOPT_POSTFIELDS, rq->data ? (const char *)rq->data : "");
        curl_easy_setopt(h.c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)rq->ndata);
    }
    if (strcmp(rq->method, "GET") != 0 && strcmp(rq->method, "POST") != 0)
        curl_easy_setopt(h.c, CURLOPT_CUSTOMREQUEST, rq->method); /* PUT, DELETE */
    if (rq->want_header && rq->header_out && rq->header_n) {
        rq->header_out[0] = 0;
        curl_easy_setopt(h.c, CURLOPT_HEADERFUNCTION, curl_header);
        curl_easy_setopt(h.c, CURLOPT_HEADERDATA, &h);
    }
    r = curl_easy_perform(h.c);
    curl_easy_getinfo(h.c, CURLINFO_RESPONSE_CODE, &code);
    *status = (int)code;
    if (r != CURLE_OK && !(sink->cancelled || sink->too_big || sink->io_error)) {
        snprintf(err, (size_t)errsz, "%s: %s", url, curl_easy_strerror(r));
        curl_slist_free_all(hl);
        curl_easy_cleanup(h.c);
        return -1;
    }
    if (code >= 300 && code < 400 && curl_easy_getinfo(h.c, CURLINFO_REDIRECT_URL, &loc) == CURLE_OK && loc)
        snprintf(location, nloc, "%s", loc);
    curl_slist_free_all(hl);
    curl_easy_cleanup(h.c);
    return sink->cancelled || sink->too_big || sink->io_error ? -1 : 0;
}

static void *session(const char *agent)
{
    (void)agent;
    return (void *)1;
}

int gdl_http_available(void)
{
    return 1;
}

void gdl_http_cleanup(void)
{
    if (curl_inited) {
        curl_global_cleanup();
        curl_inited = 0;
    }
}

#elif defined(__ANDROID__)

/* org.legacyunbound.game.NativeHttp, through the activity's class loader:
 * FindClass on a thread the C started sees only the system's classes. A
 * global reference, kept. */
static jclass http_class(JNIEnv *env)
{
    static jclass cls;
    jobject act, loader;
    jclass c = NULL;

    if (cls)
        return cls;
    act = (jobject)SDL_AndroidGetActivity();
    if (!act)
        return NULL;
    loader = (*env)->CallObjectMethod(
        env, act, (*env)->GetMethodID(env, (*env)->GetObjectClass(env, act), "getClassLoader", "()Ljava/lang/ClassLoader;"));
    if (loader && !(*env)->ExceptionCheck(env)) {
        jmethodID load = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, loader), "loadClass",
                                             "(Ljava/lang/String;)Ljava/lang/Class;");
        c = (jclass)(*env)->CallObjectMethod(env, loader, load,
                                             (*env)->NewStringUTF(env, "org.legacyunbound.game.NativeHttp"));
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        c = NULL;
    }
    if (c)
        cls = (jclass)(*env)->NewGlobalRef(env, c);
    return cls;
}

/* A String field of a NativeHttp into out. */
static void http_string(JNIEnv *env, jobject h, const char *name, char *out, size_t n)
{
    jstring js = (jstring)(*env)->GetObjectField(env, h, (*env)->GetFieldID(env, (*env)->GetObjectClass(env, h), name,
                                                                            "Ljava/lang/String;"));
    const char *s = js ? (*env)->GetStringUTFChars(env, js, NULL) : NULL;

    snprintf(out, n, "%s", s ? s : "");
    if (s)
        (*env)->ReleaseStringUTFChars(env, js, s);
}

/* One request through NativeHttp. SDL_AndroidGetJNIEnv attaches a thread
 * the first time it asks and SDL detaches it when the thread exits; the
 * local frame frees this hop's references, which a thread attached from C
 * would otherwise keep until then. */
static int one_hop(void *unused, const Req *rq, const char *url, const char *accept, const char *token, Sink *sink,
                   int *status, char *location, size_t nloc, char *err, int errsz)
{
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jclass cls;
    jobject h;
    jbyteArray jbuf, jdata = NULL;
    jmethodID read_m, close_m;
    char hdrs[2048], ua[96], why[512];
    int rc = -1;

    (void)unused;
    location[0] = 0;
    if (!env || (*env)->PushLocalFrame(env, 32) != 0) {
        snprintf(err, (size_t)errsz, "no Java for HTTP");
        return -1;
    }
    cls = http_class(env);
    if (!cls) {
        snprintf(err, (size_t)errsz, "no Java for HTTP (NativeHttp)");
        goto out;
    }
    snprintf(hdrs, sizeof hdrs, "Accept: %s\r\n", accept ? accept : "*/*");
    if (token && gdl_http_token_allowed(url))
        snprintf(hdrs + strlen(hdrs), sizeof hdrs - strlen(hdrs), "Authorization: Bearer %s\r\n", token);
    if (rq->headers)
        snprintf(hdrs + strlen(hdrs), sizeof hdrs - strlen(hdrs), "%s", rq->headers);
    snprintf(ua, sizeof ua, "%s/%s", rq->agent ? rq->agent : "gdl-port-updater", gdl_version());
    if (rq->data && rq->ndata) {
        jdata = (*env)->NewByteArray(env, (jsize)rq->ndata);
        if (!jdata) {
            (*env)->ExceptionClear(env);
            snprintf(err, (size_t)errsz, "%.200s: out of memory", url);
            goto out;
        }
        (*env)->SetByteArrayRegion(env, jdata, 0, (jsize)rq->ndata, (const jbyte *)rq->data);
    } else if (strcmp(rq->method, "POST") == 0 || strcmp(rq->method, "PUT") == 0) {
        jdata = (*env)->NewByteArray(env, 0);
    }
    h = (*env)->CallStaticObjectMethod(
        env, cls,
        (*env)->GetStaticMethodID(env, cls, "open",
                                  "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[BLjava/lang/String;"
                                  "Ljava/lang/String;)Lorg/legacyunbound/game/NativeHttp;"),
        (*env)->NewStringUTF(env, rq->method), (*env)->NewStringUTF(env, url), (*env)->NewStringUTF(env, hdrs), jdata,
        (*env)->NewStringUTF(env, ua), rq->want_header ? (*env)->NewStringUTF(env, rq->want_header) : NULL);
    if ((*env)->ExceptionCheck(env) || !h) {
        (*env)->ExceptionClear(env);
        snprintf(err, (size_t)errsz, "%.200s: the Java request failed", url);
        goto out;
    }
    read_m = (*env)->GetMethodID(env, cls, "read", "([B)I");
    close_m = (*env)->GetMethodID(env, cls, "close", "()V");
    http_string(env, h, "error", why, sizeof why);
    if (why[0]) {
        snprintf(err, (size_t)errsz, "%.200s: %s", url, why);
        goto out;
    }
    *status = (int)(*env)->GetIntField(env, h, (*env)->GetFieldID(env, cls, "status", "I"));
    if (rq->want_header && rq->header_out && rq->header_n)
        http_string(env, h, "header", rq->header_out, rq->header_n);
    if (*status >= 300 && *status < 400 && !sink->any_status) {
        http_string(env, h, "location", location, nloc);
        rc = 0;
        goto done;
    }
    if (*status != 200 && !sink->any_status) {
        rc = 0;
        goto done;
    }
    sink->total = (long long)(*env)->GetLongField(env, h, (*env)->GetFieldID(env, cls, "length", "J"));
    jbuf = (*env)->NewByteArray(env, 16384);
    for (;;) {
        char buf[16384];
        jint got = jbuf ? (*env)->CallIntMethod(env, h, read_m, jbuf) : -2;
        if ((*env)->ExceptionCheck(env)) {
            (*env)->ExceptionClear(env);
            got = -2;
        }
        if (got == -1)
            break;
        if (got < 0) {
            http_string(env, h, "error", why, sizeof why);
            snprintf(err, (size_t)errsz, "the download from %.200s broke off (%s)", url, why);
            goto done;
        }
        (*env)->GetByteArrayRegion(env, jbuf, 0, got, (jbyte *)buf);
        if (sink_write(sink, buf, (size_t)got) != 0)
            goto done;
    }
    rc = 0;
done:
    (*env)->CallVoidMethod(env, h, close_m);
    (*env)->ExceptionClear(env);
out:
    (*env)->PopLocalFrame(env, NULL);
    return rc;
}

static void *session(const char *agent)
{
    (void)agent;
    return (void *)1;
}

int gdl_http_available(void)
{
    return 1;
}

void gdl_http_cleanup(void)
{
}

#else

int gdl_http_available(void)
{
    return 0;
}

void gdl_http_cleanup(void)
{
}

#endif

int gdl_http_get(const char *url, const char *accept, const char *token, const char *save_path, char **body,
                 size_t *len, GdlHttpProgress progress, void *user, char *err, int errsz)
{
#ifdef HAVE_HTTP
    char cur[2048], loc[2048], part[1100];
    Sink sink;
    int hop, status = 0, rc = -1;
#ifdef _WIN32
    HINTERNET ses = session(NULL);
#else
    void *ses = session(NULL);
#endif

    err[0] = 0;
    memset(&sink, 0, sizeof sink);
    sink.total = -1;
    sink.progress = progress;
    sink.user = user;
    if (body)
        *body = NULL;
    if (!ses) {
        snprintf(err, (size_t)errsz, "no HTTP session");
        return -1;
    }
    if (save_path) {
        snprintf(part, sizeof part, "%s.part", save_path);
        sink.f = fopen(part, "wb");
        if (!sink.f) {
            snprintf(err, (size_t)errsz, "couldn't write %s", part);
            goto out;
        }
    }
    snprintf(cur, sizeof cur, "%s", url);
    for (hop = 0; hop <= MAX_HOPS; hop++) {
        char scheme[8], host[256];
        int port;
        if (url_parts(cur, scheme, sizeof scheme, host, sizeof host, &port) != 0) {
            snprintf(err, (size_t)errsz, "not an http(s) URL: %.200s", cur);
            goto out;
        }
        if (one_hop(ses, &get_req, cur, accept, token, &sink, &status, loc, sizeof loc, err, errsz) != 0) {
            if (sink.cancelled)
                snprintf(err, (size_t)errsz, "cancelled");
            else if (sink.too_big)
                snprintf(err, (size_t)errsz, "%.200s sent more than %u MB", cur, MAX_BODY >> 20);
            else if (sink.io_error)
                snprintf(err, (size_t)errsz, "couldn't write %s", part);
            goto out;
        }
        if (status >= 300 && status < 400 && loc[0]) {
            char next[2048];
            resolve(cur, loc, next, sizeof next);
            snprintf(cur, sizeof cur, "%s", next);
            continue;
        }
        break;
    }
    if (hop > MAX_HOPS) {
        snprintf(err, (size_t)errsz, "too many redirects from %.200s", url);
        goto out;
    }
    if (status != 200) {
        snprintf(err, (size_t)errsz, "%.200s answered HTTP %d%s", cur, status,
                 status == 404 && !token ? " (a private repo needs GDL_UPDATE_TOKEN)" : "");
        goto out;
    }
    rc = 0;
out:
#ifdef _WIN32
    WinHttpCloseHandle(ses);
#endif
    if (sink.f) {
        if (fclose(sink.f) != 0 && rc == 0) {
            snprintf(err, (size_t)errsz, "couldn't write %s", part);
            rc = -1;
        }
        if (rc == 0) {
            remove(save_path);
            if (rename(part, save_path) != 0) {
                snprintf(err, (size_t)errsz, "couldn't rename %s", part);
                rc = -1;
            }
        }
        if (rc != 0)
            remove(part);
    }
    if (rc == 0 && body) {
        if (!sink.buf)
            sink.buf = (char *)calloc(1, 1);
        *body = sink.buf;
        if (len)
            *len = sink.len;
    } else {
        free(sink.buf);
    }
    return rc;
#else
    (void)url, (void)accept, (void)token, (void)save_path, (void)len, (void)progress, (void)user;
    if (body)
        *body = NULL;
    snprintf(err, (size_t)errsz, "this build has no HTTP (no libcurl)");
    return -1;
#endif
}

int gdl_http_post(const char *url, const char *headers, const void *data, size_t n, int *status, char **body,
                  size_t *len, char *err, int errsz)
{
    return gdl_http_request(data ? "POST" : "GET", url, headers, data, n, 64u << 10, NULL, NULL, 0, status, body,
                            len, err, errsz);
}

/* One request with no redirects, its answer's body kept whatever the
 * status. */
int gdl_http_request(const char *method, const char *url, const char *headers, const void *data, size_t n,
                     size_t max, const char *want_header, char *header_out, size_t header_n, int *status,
                     char **body, size_t *len, char *err, int errsz)
{
#ifdef HAVE_HTTP
    char scheme[8], host[256], loc[16];
    Req rq = {method, headers, data, n, "legacy-unbound", want_header, header_out, header_n};
    Sink sink;
    int port, rc = -1;
#ifdef _WIN32
    HINTERNET ses;
#else
    void *ses;
#endif

    err[0] = 0;
    *status = 0;
    if (body)
        *body = NULL;
    if (len)
        *len = 0;
    if (url_parts(url, scheme, sizeof scheme, host, sizeof host, &port) != 0) {
        snprintf(err, (size_t)errsz, "not an http(s) URL: %.200s", url);
        return -1;
    }
    if (!data)
        rq.ndata = 0;
    if (header_out && header_n)
        header_out[0] = 0;
    ses = session("legacy-unbound");
    if (!ses) {
        snprintf(err, (size_t)errsz, "no HTTP session");
        return -1;
    }
    memset(&sink, 0, sizeof sink);
    sink.total = -1;
    sink.max = max ? max : 64u << 10;
    sink.any_status = 1;
    if (one_hop(ses, &rq, url, "application/json", NULL, &sink, status, loc, sizeof loc, err, errsz) == 0)
        rc = 0;
    else if (sink.too_big)
        snprintf(err, (size_t)errsz, "%.200s answered with too much", url);
#ifdef _WIN32
    WinHttpCloseHandle(ses);
#endif
    if (rc == 0 && body) {
        if (!sink.buf)
            sink.buf = (char *)calloc(1, 1);
        *body = sink.buf;
        if (len)
            *len = sink.len;
    } else {
        free(sink.buf);
    }
    return rc;
#else
    (void)method, (void)url, (void)headers, (void)data, (void)n, (void)max, (void)want_header, (void)len;
    if (header_out && header_n)
        header_out[0] = 0;
    *status = 0;
    if (body)
        *body = NULL;
    snprintf(err, (size_t)errsz, "this build has no HTTP (no libcurl)");
    return -1;
#endif
}
