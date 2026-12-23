/* TCP sockets for milang (POSIX). A socket is a handle whose last error is
 * read with min_ok / min_error. Received data comes back as sized bytes
 * (ffi.bytes) together with a status out-parameter, so data and status
 * arrive in one call. Each socket buffers what it has read ahead (for
 * min_recv_until). */
#ifndef MI_NET_FFI_H
#define MI_NET_FFI_H

void *min_connect(const char *host, long port, long timeout_ms);
void *min_listen(const char *host, long port, long backlog);
void *min_accept(void *listener);
long min_ok(void *s);
const char *min_error(void *s);
long min_local_port(void *s);
const char *min_peer(void *s);
long min_set_timeout(void *s, long ms);

/* sends all n bytes: n, or -1 on error */
long min_send(void *s, const char *data, long n);
/* status: 0 ok (len 0 means the peer closed), -1 error */
const char *min_recv(void *s, long max, long *len, long *status);
/* up to and excluding delim; status 1 when the connection closed (or max
 * bytes were read) before delim: the bytes so far are returned */
const char *min_recv_until(void *s, const char *delim, long dlen, long max, long *len, long *status);
/* exactly n bytes, fewer only if the peer closed (status 1) */
const char *min_recv_exact(void *s, long n, long *len, long *status);

long min_shutdown_write(void *s);
long min_close(void *s);
void min_free(void *s);

#endif
