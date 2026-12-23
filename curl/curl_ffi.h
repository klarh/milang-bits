/* libcurl for milang: one blocking request per call. The response is a
 * handle; its body comes back with miu_body as sized bytes (ffi.bytes), so
 * it may contain NULs. */
#ifndef MI_CURL_FFI_H
#define MI_CURL_FFI_H

/* headers: request header lines joined with "\n" ("" for none).
 * timeout_ms 0 means no timeout. follow: follow redirects. */
typedef struct MiuRes MiuRes;

MiuRes *miu_request(const char *method, const char *url, const char *body, long body_len,
                  const char *headers, long timeout_ms, long follow);
long miu_ok(MiuRes *res);
const char *miu_error(MiuRes *res);
long miu_status(MiuRes *res);
const char *miu_headers(MiuRes *res);
const char *miu_effective_url(MiuRes *res);
const char *miu_body(MiuRes *res, long *len);
void miu_free(MiuRes *res);
const char *miu_escape(const char *s, long n);
const char *miu_unescape(const char *s, long n);
const char *miu_file_url(const char *path);
const char *miu_version(void);

#endif
