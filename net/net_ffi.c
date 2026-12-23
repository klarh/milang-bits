#define _POSIX_C_SOURCE 200809L
#include "net_ffi.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <signal.h>

struct MinSock {
    int fd;
    char err[256];
    char *rb; long rlen, rcap;   /* read-ahead buffer */
};

static MinSock *mk(int fd) {
    MinSock *s = calloc(1, sizeof *s);
    s->fd = fd;
    return s;
}
static void seterr(MinSock *s, const char *what) {
    snprintf(s->err, sizeof s->err, "%s: %s", what, strerror(errno));
}
static void ignore_sigpipe(void) {
    static int done = 0;
    if (!done) { signal(SIGPIPE, SIG_IGN); done = 1; }
}

static struct addrinfo *resolve(MinSock *s, const char *host, long port, int passive) {
    struct addrinfo hints, *res = NULL;
    char ps[16];
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (passive) hints.ai_flags = AI_PASSIVE;
    snprintf(ps, sizeof ps, "%ld", port);
    int rc = getaddrinfo(host[0] ? host : NULL, ps, &hints, &res);
    if (rc != 0) { snprintf(s->err, sizeof s->err, "resolve %s: %s", host, gai_strerror(rc)); return NULL; }
    return res;
}

MinSock *min_connect(const char *host, long port, long timeout_ms) {
    ignore_sigpipe();
    MinSock *s = mk(-1);
    struct addrinfo *res = resolve(s, host, port, 0), *ai;
    if (!res) return s;
    for (ai = res; ai; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) { seterr(s, "socket"); continue; }
        int rc;
        if (timeout_ms > 0) {
            int fl = fcntl(fd, F_GETFL, 0);
            fcntl(fd, F_SETFL, fl | O_NONBLOCK);
            rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
            if (rc < 0 && errno == EINPROGRESS) {
                struct pollfd p = { fd, POLLOUT, 0 };
                rc = poll(&p, 1, (int)timeout_ms);
                if (rc == 0) { errno = ETIMEDOUT; rc = -1; }
                else if (rc > 0) {
                    int e = 0; socklen_t el = sizeof e;
                    getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &el);
                    if (e) { errno = e; rc = -1; } else rc = 0;
                }
            }
            fcntl(fd, F_SETFL, fl);
        } else rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc == 0) { s->fd = fd; s->err[0] = 0; break; }
        seterr(s, "connect");
        close(fd);
    }
    freeaddrinfo(res);
    return s;
}

MinSock *min_listen(const char *host, long port, long backlog) {
    ignore_sigpipe();
    MinSock *s = mk(-1);
    struct addrinfo *res = resolve(s, host, port, 1), *ai;
    if (!res) return s;
    for (ai = res; ai; ai = ai->ai_next) {
        int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) { seterr(s, "socket"); continue; }
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        if (bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && listen(fd, (int)backlog) == 0) {
            s->fd = fd; s->err[0] = 0; break;
        }
        seterr(s, "listen");
        close(fd);
    }
    freeaddrinfo(res);
    return s;
}

MinSock *min_accept(MinSock *lp) {
    MinSock *l = lp;
    MinSock *s = mk(-1);
    if (l->fd < 0) { snprintf(s->err, sizeof s->err, "accept: not listening"); return s; }
    int fd;
    do fd = accept(l->fd, NULL, NULL); while (fd < 0 && errno == EINTR);
    if (fd < 0) seterr(s, "accept"); else s->fd = fd;
    return s;
}

long min_ok(MinSock *s) { return ((MinSock *)s)->fd >= 0 && ((MinSock *)s)->err[0] == 0; }
const char *min_error(MinSock *s) { MinSock *m = s; return m->err[0] ? m->err : (m->fd < 0 ? "socket is closed" : ""); }

long min_local_port(MinSock *sp) {
    MinSock *s = sp;
    struct sockaddr_storage a; socklen_t al = sizeof a;
    if (s->fd < 0 || getsockname(s->fd, (struct sockaddr *)&a, &al) < 0) return -1;
    if (a.ss_family == AF_INET) return ntohs(((struct sockaddr_in *)&a)->sin_port);
    if (a.ss_family == AF_INET6) return ntohs(((struct sockaddr_in6 *)&a)->sin6_port);
    return -1;
}

const char *min_peer(MinSock *sp) {
    static char out[INET6_ADDRSTRLEN + 16];
    MinSock *s = sp;
    struct sockaddr_storage a; socklen_t al = sizeof a;
    char ip[INET6_ADDRSTRLEN] = "";
    int port = 0;
    out[0] = 0;
    if (s->fd < 0 || getpeername(s->fd, (struct sockaddr *)&a, &al) < 0) return out;
    if (a.ss_family == AF_INET) {
        inet_ntop(AF_INET, &((struct sockaddr_in *)&a)->sin_addr, ip, sizeof ip);
        port = ntohs(((struct sockaddr_in *)&a)->sin_port);
        snprintf(out, sizeof out, "%s:%d", ip, port);
    } else if (a.ss_family == AF_INET6) {
        inet_ntop(AF_INET6, &((struct sockaddr_in6 *)&a)->sin6_addr, ip, sizeof ip);
        port = ntohs(((struct sockaddr_in6 *)&a)->sin6_port);
        snprintf(out, sizeof out, "[%s]:%d", ip, port);
    }
    return out;
}

long min_set_timeout(MinSock *sp, long ms) {
    MinSock *s = sp;
    struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    if (s->fd < 0) return -1;
    if (setsockopt(s->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) < 0 ||
        setsockopt(s->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) < 0) { seterr(s, "timeout"); return -1; }
    return 0;
}

long min_send(MinSock *sp, const char *data, long n) {
    MinSock *s = sp;
    if (s->fd < 0) { snprintf(s->err, sizeof s->err, "send: socket is closed"); return -1; }
    long sent = 0;
    while (sent < n) {
        ssize_t k = send(s->fd, data + sent, (size_t)(n - sent), 0);
        if (k < 0) { if (errno == EINTR) continue; seterr(s, "send"); return -1; }
        sent += k;
    }
    return sent;
}

/* Read more into the read-ahead buffer: bytes read, 0 at end, -1 error */
static long fill(MinSock *s, long want) {
    if (want < 4096) want = 4096;
    if (s->rlen + want > s->rcap) {
        s->rcap = s->rlen + want;
        s->rb = realloc(s->rb, (size_t)s->rcap);
    }
    ssize_t k;
    do k = recv(s->fd, s->rb + s->rlen, (size_t)want, 0); while (k < 0 && errno == EINTR);
    if (k < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) snprintf(s->err, sizeof s->err, "recv: timed out");
        else seterr(s, "recv");
        return -1;
    }
    s->rlen += k;
    return k;
}

/* Hand out the first n buffered bytes (valid until the next call) */
static char *out; static long outcap;
static const char *take(MinSock *s, long n, long *len) {
    if (n > outcap) { outcap = n; out = realloc(out, (size_t)(outcap ? outcap : 1)); }
    if (n > 0) memcpy(out, s->rb, (size_t)n);
    memmove(s->rb, s->rb + n, (size_t)(s->rlen - n));
    s->rlen -= n;
    *len = n;
    return out ? out : "";
}

static int check_open(MinSock *s, long *len, long *status) {
    *len = 0;
    if (s->fd >= 0) return 1;
    snprintf(s->err, sizeof s->err, "recv: socket is closed");
    *status = -1;
    return 0;
}

const char *min_recv(MinSock *sp, long max, long *len, long *status) {
    MinSock *s = sp;
    *status = 0;
    if (!check_open(s, len, status)) return "";
    if (max <= 0) max = 65536;
    if (s->rlen == 0 && fill(s, max) < 0) { *status = -1; return ""; }
    return take(s, s->rlen < max ? s->rlen : max, len);
}

static long find(const char *h, long hn, const char *d, long dn) {
    if (dn == 0) return 0;
    for (long i = 0; i + dn <= hn; i++)
        if (h[i] == d[0] && memcmp(h + i, d, (size_t)dn) == 0) return i;
    return -1;
}

const char *min_recv_until(MinSock *sp, const char *delim, long dlen, long max, long *len, long *status) {
    MinSock *s = sp;
    *status = 0;
    if (!check_open(s, len, status)) return "";
    long from = 0;
    for (;;) {
        long at = find(s->rb + from, s->rlen - from, delim, dlen);
        if (at >= 0) {
            at += from;
            const char *r = take(s, at, len);
            memmove(s->rb, s->rb + dlen, (size_t)(s->rlen - dlen));
            s->rlen -= dlen;
            return r;
        }
        if (max > 0 && s->rlen >= max) { *status = 1; return take(s, s->rlen, len); }
        from = s->rlen > dlen ? s->rlen - dlen + 1 : 0;
        long k = fill(s, 4096);
        if (k < 0) { *status = -1; return ""; }
        if (k == 0) { *status = 1; return take(s, s->rlen, len); }
    }
}

const char *min_recv_exact(MinSock *sp, long n, long *len, long *status) {
    MinSock *s = sp;
    *status = 0;
    if (!check_open(s, len, status)) return "";
    while (s->rlen < n) {
        long k = fill(s, n - s->rlen);
        if (k < 0) { *status = -1; return ""; }
        if (k == 0) { *status = 1; break; }
    }
    return take(s, s->rlen < n ? s->rlen : n, len);
}

long min_shutdown_write(MinSock *sp) {
    MinSock *s = sp;
    return s->fd >= 0 ? shutdown(s->fd, SHUT_WR) : -1;
}

long min_close(MinSock *sp) {
    MinSock *s = sp;
    if (s->fd < 0) return 0;
    int rc = close(s->fd);
    s->fd = -1;
    return rc;
}

void min_free(MinSock *sp) {
    MinSock *s = sp;
    if (s->fd >= 0) close(s->fd);
    free(s->rb);
    free(s);
}
