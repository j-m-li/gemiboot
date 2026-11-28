/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix Userland libc - <sys/socket.h> BSD socket wrappers via SYS_socketcall
 */

#include <sys/socket.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include "syscall_int.h"

#define __SC_SOCKET      1U
#define __SC_BIND        2U
#define __SC_CONNECT     3U
#define __SC_LISTEN      4U
#define __SC_ACCEPT      5U
#define __SC_GETSOCKNAME 6U
#define __SC_GETPEERNAME 7U
#define __SC_SOCKETPAIR  8U
#define __SC_SEND        9U
#define __SC_RECV        10U
#define __SC_SENDTO      11U
#define __SC_RECVFROM    12U
#define __SC_SHUTDOWN    13U
#define __SC_SETSOCKOPT  14U
#define __SC_GETSOCKOPT  15U

static int do_socketcall(unsigned int call,
                         unsigned int a0, unsigned int a1, unsigned int a2,
                         unsigned int a3, unsigned int a4, unsigned int a5)
{
    unsigned int args[6];
    args[0] = a0;
    args[1] = a1;
    args[2] = a2;
    args[3] = a3;
    args[4] = a4;
    args[5] = a5;
    return __libc_syscall_ret(__oksinix_int80(__NR_socketcall,
                                              call,
                                              (unsigned int)(uintptr_t)args,
                                              0U, 0U, 0U));
}

int socket(int domain, int type, int protocol)
{
    return do_socketcall(__SC_SOCKET,
                         (unsigned int)domain,
                         (unsigned int)type,
                         (unsigned int)protocol, 0U, 0U, 0U);
}

int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen)
{
    return do_socketcall(__SC_BIND,
                         (unsigned int)sockfd,
                         (unsigned int)(uintptr_t)addr,
                         (unsigned int)addrlen, 0U, 0U, 0U);
}

int listen(int sockfd, int backlog)
{
    return do_socketcall(__SC_LISTEN,
                         (unsigned int)sockfd,
                         (unsigned int)backlog, 0U, 0U, 0U, 0U);
}

int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
    return do_socketcall(__SC_ACCEPT,
                         (unsigned int)sockfd,
                         (unsigned int)(uintptr_t)addr,
                         (unsigned int)(uintptr_t)addrlen, 0U, 0U, 0U);
}

int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen)
{
    return do_socketcall(__SC_CONNECT,
                         (unsigned int)sockfd,
                         (unsigned int)(uintptr_t)addr,
                         (unsigned int)addrlen, 0U, 0U, 0U);
}

ssize_t send(int sockfd, const void *buf, size_t len, int flags)
{
    return (ssize_t)do_socketcall(__SC_SEND,
                                  (unsigned int)sockfd,
                                  (unsigned int)(uintptr_t)buf,
                                  (unsigned int)len,
                                  (unsigned int)flags, 0U, 0U);
}

ssize_t recv(int sockfd, void *buf, size_t len, int flags)
{
    return (ssize_t)do_socketcall(__SC_RECV,
                                  (unsigned int)sockfd,
                                  (unsigned int)(uintptr_t)buf,
                                  (unsigned int)len,
                                  (unsigned int)flags, 0U, 0U);
}

ssize_t sendto(int sockfd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest_addr, socklen_t addrlen)
{
    return (ssize_t)do_socketcall(__SC_SENDTO,
                                  (unsigned int)sockfd,
                                  (unsigned int)(uintptr_t)buf,
                                  (unsigned int)len,
                                  (unsigned int)flags,
                                  (unsigned int)(uintptr_t)dest_addr,
                                  (unsigned int)addrlen);
}

ssize_t recvfrom(int sockfd, void *buf, size_t len, int flags,
                 struct sockaddr *src_addr, socklen_t *addrlen)
{
    return (ssize_t)do_socketcall(__SC_RECVFROM,
                                  (unsigned int)sockfd,
                                  (unsigned int)(uintptr_t)buf,
                                  (unsigned int)len,
                                  (unsigned int)flags,
                                  (unsigned int)(uintptr_t)src_addr,
                                  (unsigned int)(uintptr_t)addrlen);
}

int shutdown(int sockfd, int how)
{
    return do_socketcall(__SC_SHUTDOWN,
                         (unsigned int)sockfd,
                         (unsigned int)how, 0U, 0U, 0U, 0U);
}

int getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
    return do_socketcall(__SC_GETSOCKNAME,
                         (unsigned int)sockfd,
                         (unsigned int)(uintptr_t)addr,
                         (unsigned int)(uintptr_t)addrlen, 0U, 0U, 0U);
}

int getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
    return do_socketcall(__SC_GETPEERNAME,
                         (unsigned int)sockfd,
                         (unsigned int)(uintptr_t)addr,
                         (unsigned int)(uintptr_t)addrlen, 0U, 0U, 0U);
}

int getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen)
{
    return do_socketcall(__SC_GETSOCKOPT,
                         (unsigned int)sockfd,
                         (unsigned int)level,
                         (unsigned int)optname,
                         (unsigned int)(uintptr_t)optval,
                         (unsigned int)(uintptr_t)optlen, 0U);
}

int setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen)
{
    return do_socketcall(__SC_SETSOCKOPT,
                         (unsigned int)sockfd,
                         (unsigned int)level,
                         (unsigned int)optname,
                         (unsigned int)(uintptr_t)optval,
                         (unsigned int)optlen, 0U);
}

int socketpair(int domain, int type, int protocol, int sv[2])
{
    return do_socketcall(__SC_SOCKETPAIR,
                         (unsigned int)domain,
                         (unsigned int)type,
                         (unsigned int)protocol,
                         (unsigned int)(uintptr_t)sv, 0U, 0U);
}

/* ========================================================================= */
/* <arpa/inet.h> / <netinet/in.h> byte-order and IPv4 address helpers        */
/* ========================================================================= */

uint16_t htons(uint16_t hostshort)
{
    return (uint16_t)(((hostshort & 0x00FFU) << 8) | ((hostshort & 0xFF00U) >> 8));
}

uint16_t ntohs(uint16_t netshort)
{
    return htons(netshort);
}

uint32_t htonl(uint32_t hostlong)
{
    return ((hostlong & 0x000000FFUL) << 24) |
           ((hostlong & 0x0000FF00UL) << 8)  |
           ((hostlong & 0x00FF0000UL) >> 8)  |
           ((hostlong & 0xFF000000UL) >> 24);
}

uint32_t ntohl(uint32_t netlong)
{
    return htonl(netlong);
}

int inet_aton(const char *cp, struct in_addr *inp)
{
    unsigned char oct[4];
    int idx;
    in_addr_t addr;

    if (cp == NULL || *cp == '\0') {
        return 0;
    }
    for (idx = 0; idx < 4; idx++) {
        unsigned int v = 0U;
        int digits = 0;
        while (*cp >= '0' && *cp <= '9') {
            v = v * 10U + (unsigned int)(*cp - '0');
            if (v > 255U) {
                return 0;
            }
            digits++;
            cp++;
        }
        if (digits == 0) {
            return 0;
        }
        oct[idx] = (unsigned char)v;
        if (idx < 3) {
            if (*cp != '.') {
                return 0;
            }
            cp++;
        }
    }
    if (*cp != '\0') {
        return 0;
    }
    addr = ((in_addr_t)oct[3] << 24) |
           ((in_addr_t)oct[2] << 16) |
           ((in_addr_t)oct[1] << 8)  |
           (in_addr_t)oct[0];
    if (inp != NULL) {
        inp->s_addr = addr;
    }
    return 1;
}

in_addr_t inet_addr(const char *cp)
{
    struct in_addr a;
    if (!inet_aton(cp, &a)) {
        return INADDR_NONE;
    }
    return a.s_addr;
}

const char *inet_ntop(int af, const void *src, char *dst, socklen_t size)
{
    const unsigned char *b = (const unsigned char *)src;
    char tmp[INET_ADDRSTRLEN];
    int n;

    if (af != AF_INET) {
        errno = EINVAL;
        return NULL;
    }
    if (src == NULL || dst == NULL) {
        errno = EFAULT;
        return NULL;
    }
    n = sprintf(tmp, "%u.%u.%u.%u",
                (unsigned int)b[0], (unsigned int)b[1],
                (unsigned int)b[2], (unsigned int)b[3]);
    if (n < 0 || (socklen_t)(n + 1) > size) {
        errno = ENOSPC;
        return NULL;
    }
    memcpy(dst, tmp, (size_t)(n + 1));
    return dst;
}

char *inet_ntoa(struct in_addr in)
{
    static char buf[INET_ADDRSTRLEN];
    (void)inet_ntop(AF_INET, &in, buf, (socklen_t)sizeof(buf));
    return buf;
}

int inet_pton(int af, const char *src, void *dst)
{
    struct in_addr a;
    if (af != AF_INET) {
        errno = EINVAL;
        return -1;
    }
    if (!inet_aton(src, &a)) {
        return 0;
    }
    if (dst != NULL) {
        memcpy(dst, &a, sizeof(a));
    }
    return 1;
}
