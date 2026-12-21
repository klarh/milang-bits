#include "curl_ffi.h"
#include <curl/curl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *p; size_t n, cap; } Buf;
typedef struct {
    Buf body, headers;
    long status;
    char *url;
    char err[CURL_ERROR_SIZE];
    int failed;
} MiuRes;

static void buf_add(Buf *b, const char *p, size_t n) {
    if (b->n + n + 1 > b->cap) {
        b->cap = (b->n + n + 1) * 2;
        b->p = realloc(b->p, b->cap);
    }
    memcpy(b->p + b->n, p, n);
    b->n += n;
    b->p[b->n] = '\0';
}
static size_t on_body(char *p, size_t sz, size_t nm, void *ud) {
    buf_add(&((MiuRes *)ud)->body, p, sz * nm);
    return sz * nm;
}
static size_t on_header(char *p, size_t sz, size_t nm, void *ud) {
    MiuRes *r = ud;
    /* A new status line (after a redirect or 100-continue) starts over */
    if (sz * nm >= 5 && memcmp(p, "HTTP/", 5) == 0) r->headers.n = 0;
    buf_add(&r->headers, p, sz * nm);
    return sz * nm;
}

void *miu_request(const char *method, const char *url, const char *body, long body_len,
                  const char *headers, long timeout_ms, long follow) {
    static int inited = 0;
    if (!inited) { curl_global_init(CURL_GLOBAL_DEFAULT); inited = 1; }
    MiuRes *r = calloc(1, sizeof *r);
    buf_add(&r->body, "", 0);
    buf_add(&r->headers, "", 0);
    CURL *c = curl_easy_init();
    if (!c) { strcpy(r->err, "curl_easy_init failed"); r->failed = 1; return r; }
    struct curl_slist *hl = NULL;
    char *hs = strdup(headers);
    for (char *line = strtok(hs, "\n"); line; line = strtok(NULL, "\n"))
        if (*line) hl = curl_slist_append(hl, line);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, r->err);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, r);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, r);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, follow ? 1L : 0L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    if (timeout_ms > 0) curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeout_ms);
    if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    if (strcmp(method, "GET") != 0) {
        if (strcmp(method, "HEAD") == 0) curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
        else curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    }
    if (body_len > 0 || strcmp(method, "POST") == 0 || strcmp(method, "PUT") == 0
        || strcmp(method, "PATCH") == 0) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, body_len);
        curl_easy_setopt(c, CURLOPT_COPYPOSTFIELDS, body);
    }
    CURLcode rc = curl_easy_perform(c);
    if (rc != CURLE_OK) {
        r->failed = 1;
        if (!r->err[0]) strncpy(r->err, curl_easy_strerror(rc), CURL_ERROR_SIZE - 1);
    }
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r->status);
    char *eff = NULL;
    curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff);
    r->url = strdup(eff ? eff : url);
    curl_slist_free_all(hl);
    free(hs);
    curl_easy_cleanup(c);
    return r;
}

long miu_ok(void *res) { return !((MiuRes *)res)->failed; }
const char *miu_error(void *res) { MiuRes *r = res; return r->failed ? r->err : ""; }
long miu_status(void *res) { return ((MiuRes *)res)->status; }
const char *miu_headers(void *res) { return ((MiuRes *)res)->headers.p; }
const char *miu_effective_url(void *res) { return ((MiuRes *)res)->url; }
long miu_body_len(void *res) { return (long)((MiuRes *)res)->body.n; }
long miu_body_byte(void *res, long i) {
    MiuRes *r = res;
    return i >= 0 && (size_t)i < r->body.n ? (unsigned char)r->body.p[i] : 0;
}
void miu_free(void *res) {
    MiuRes *r = res;
    free(r->body.p); free(r->headers.p); free(r->url); free(r);
}

/* The returned strings are copied by milang at once; one static buffer
 * per function is enough. */
static char *keep(char **slot, char *s) { free(*slot); *slot = s; return s ? s : ""; }

const char *miu_escape(const char *s, long n) {
    static char *last = NULL;
    char *e = curl_easy_escape(NULL, s, (int)n);
    char *copy = e ? strdup(e) : NULL;
    curl_free(e);
    return keep(&last, copy);
}
const char *miu_unescape(const char *s, long n) {
    static char *last = NULL;
    int outlen = 0;
    char *u = curl_easy_unescape(NULL, s, (int)n, &outlen);
    char *copy = u ? strdup(u) : NULL;
    curl_free(u);
    return keep(&last, copy);
}
const char *miu_file_url(const char *path) {
    static char *last = NULL;
    char full[PATH_MAX];
    if (!realpath(path, full)) return keep(&last, NULL);
    char *e = curl_easy_escape(NULL, full, 0);
    /* escape everything but the path separators */
    size_t cap = strlen(e) + 8;
    char *out = malloc(cap);
    strcpy(out, "file://");
    size_t o = 7;
    for (const char *p = e; *p; ) {
        if (strncmp(p, "%2F", 3) == 0) { p += 3; out[o++] = '/'; }
        else out[o++] = *p++;
        if (o + 4 >= cap) { cap *= 2; out = realloc(out, cap); }
    }
    out[o] = '\0';
    curl_free(e);
    return keep(&last, out);
}
const char *miu_version(void) { return curl_version(); }
