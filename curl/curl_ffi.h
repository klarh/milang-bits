/* libcurl for milang: one blocking request per call. The response is a
 * handle; its body is read back byte by byte (it may contain NULs). */
#ifndef MI_CURL_FFI_H
#define MI_CURL_FFI_H

/* headers: request header lines joined with "\n" ("" for none).
 * timeout_ms 0 means no timeout. follow: follow redirects. */
void *miu_request(const char *method, const char *url, const char *body, long body_len,
                  const char *headers, long timeout_ms, long follow);
long miu_ok(void *res);
const char *miu_error(void *res);
long miu_status(void *res);
const char *miu_headers(void *res);
const char *miu_effective_url(void *res);
long miu_body_len(void *res);
long miu_body_byte(void *res, long i);
void miu_free(void *res);
const char *miu_escape(const char *s, long n);
const char *miu_unescape(const char *s, long n);
const char *miu_file_url(const char *path);
const char *miu_version(void);

#endif
