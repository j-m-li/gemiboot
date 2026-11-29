/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix - Standalone Ring-3 RFC 854 Telnet client (/mnt/TELNET.ELF)
 * Built with Oksinix cc.elf and linked against user/libc.a.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>

#define TELNET_LINE_MAX 128
#define TELNET_MAX_ARGS 16

/* Matches kernel struct key_event from include/ps2.h */
struct tn_key_event {
    uint8_t scancode;
    char    ascii;
    int     released;
    int     shift;
    int     ctrl;
    int     alt;
    int     extended;
};

static int tn_kbd_fd = -1;

static void tn_flush(void)
{
    fflush(stdout);
    /* Trigger VGA console redraw via ANSI show-cursor sequence (suppressed on COM1) */
    (void)write(1, "\x1b[?25h", 6U);
}

static int tn_parse_port(const char *s, uint16_t *out_port)
{
    uint32_t val = 0U;
    if (s == NULL || *s == '\0') {
        return -1;
    }
    while (*s != '\0') {
        if (*s < '0' || *s > '9') {
            return -1;
        }
        val = val * 10U + (uint32_t)(*s - '0');
        if (val > 65535U) {
            return -1;
        }
        s++;
    }
    if (val == 0U) {
        return -1;
    }
    *out_port = (uint16_t)val;
    return 0;
}

static int32_t tn_dns_skip_name(const uint8_t *pkt, uint32_t len, uint32_t pos)
{
    int steps = 0;
    while (pos < len && steps < 64) {
        uint8_t lab = pkt[pos];
        if (lab == 0U) {
            return (int32_t)(pos + 1U);
        }
        if ((lab & 0xC0U) == 0xC0U) {
            return (pos + 2U <= len) ? (int32_t)(pos + 2U) : -1;
        }
        pos += 1U + (uint32_t)lab;
        steps++;
    }
    return -1;
}

static in_addr_t tn_get_dns_ip(void)
{
    char buf[256];
    int fd;
    ssize_t n;
    char *p;

    fd = open("/etc/resolv.conf", O_RDONLY);
    if (fd >= 0) {
        n = read(fd, buf, sizeof(buf) - 1U);
        (void)close(fd);
        if (n > 0) {
            buf[n] = '\0';
            p = buf;
            while (*p != '\0') {
                char *line = p;
                while (*p != '\0' && *p != '\n' && *p != '\r') {
                    p++;
                }
                if (*p != '\0') {
                    *p++ = '\0';
                }
                while (*line == ' ' || *line == '\t') {
                    line++;
                }
                if (strncmp(line, "nameserver", 10U) == 0 &&
                    (line[10] == ' ' || line[10] == '\t')) {
                    char *ip_str = line + 10;
                    char *end;
                    struct in_addr addr;
                    while (*ip_str == ' ' || *ip_str == '\t') {
                        ip_str++;
                    }
                    end = ip_str;
                    while (*end != '\0' && *end != ' ' && *end != '\t' && *end != '#') {
                        end++;
                    }
                    *end = '\0';
                    if (inet_aton(ip_str, &addr)) {
                        return addr.s_addr;
                    }
                }
            }
        }
    }
    return inet_addr("10.0.2.3");
}

/* Minimal RFC 1035 UDP DNS A-record resolver over BSD sockets */
static int tn_resolve_host(const char *host, struct in_addr *out_ip)
{
    uint8_t qbuf[256];
    uint8_t rbuf[512];
    uint32_t qpos = 12U;
    const char *p;
    struct sockaddr_in dns_dst;
    struct sockaddr_in src;
    socklen_t slen;
    in_addr_t dns_ip;
    int sock;
    int wait;

    if (host == NULL || host[0] == '\0') {
        return -1;
    }
    if (inet_aton(host, out_ip)) {
        return 0;
    }
    if (strcmp(host, "localhost") == 0) {
        out_ip->s_addr = htonl(INADDR_LOOPBACK);
        return 0;
    }

    memset(qbuf, 0, sizeof(qbuf));
    qbuf[0] = 0x54U;
    qbuf[1] = 0x4EU; /* TXID "TN" */
    qbuf[2] = 0x01U; /* RD=1 */
    qbuf[5] = 0x01U; /* QDCOUNT=1 */

    p = host;
    while (*p != '\0') {
        const char *seg = p;
        uint32_t sl = 0U;
        while (*p != '\0' && *p != '.') {
            p++;
            sl++;
        }
        if (sl == 0U || sl > 63U || qpos + 1U + sl + 6U >= (uint32_t)sizeof(qbuf)) {
            return -1;
        }
        qbuf[qpos++] = (uint8_t)sl;
        while (sl-- > 0U) {
            qbuf[qpos++] = (uint8_t)*seg++;
        }
        if (*p == '.') {
            p++;
        }
    }
    qbuf[qpos++] = 0U;
    qbuf[qpos++] = 0U; qbuf[qpos++] = 1U; /* QTYPE=A */
    qbuf[qpos++] = 0U; qbuf[qpos++] = 1U; /* QCLASS=IN */

    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        return -1;
    }

    dns_ip = tn_get_dns_ip();
    memset(&dns_dst, 0, sizeof(dns_dst));
    dns_dst.sin_family      = AF_INET;
    dns_dst.sin_port        = htons(53U);
    dns_dst.sin_addr.s_addr = dns_ip;

    if (sendto(sock, qbuf, qpos, 0,
               (const struct sockaddr *)&dns_dst, (socklen_t)sizeof(dns_dst)) < 0) {
        (void)close(sock);
        return -1;
    }

    for (wait = 0; wait < 150; wait++) {
        ssize_t n;
        uint16_t qdcount;
        uint16_t ancount;
        uint16_t i;
        int32_t rpos;

        if (wait == 50) {
            (void)sendto(sock, qbuf, qpos, 0,
                         (const struct sockaddr *)&dns_dst, (socklen_t)sizeof(dns_dst));
        }

        slen = (socklen_t)sizeof(src);
        n = recvfrom(sock, rbuf, sizeof(rbuf), MSG_DONTWAIT,
                     (struct sockaddr *)&src, &slen);
        if (n < 0) {
            (void)usleep(10000UL);
            continue;
        }
        if (n < 12 || src.sin_addr.s_addr != dns_ip || src.sin_port != htons(53U) ||
            rbuf[0] != 0x54U || rbuf[1] != 0x4EU ||
            (rbuf[2] & 0x80U) == 0U || (rbuf[2] & 0x78U) != 0U ||
            (rbuf[2] & 0x02U) != 0U) {
            continue;
        }
        if ((rbuf[3] & 0x0FU) != 0U) {
            (void)close(sock);
            return -1;
        }
        qdcount = (uint16_t)(((uint16_t)rbuf[4] << 8) | (uint16_t)rbuf[5]);
        ancount = (uint16_t)(((uint16_t)rbuf[6] << 8) | (uint16_t)rbuf[7]);
        rpos = 12;
        for (i = 0U; i < qdcount && rpos >= 0 && (uint32_t)rpos < (uint32_t)n; i++) {
            rpos = tn_dns_skip_name(rbuf, (uint32_t)n, (uint32_t)rpos);
            if (rpos < 0 || (uint32_t)rpos + 4U > (uint32_t)n) {
                rpos = -1;
                break;
            }
            rpos += 4;
        }
        if (rpos < 0) {
            continue;
        }
        for (i = 0U; i < ancount && (uint32_t)rpos < (uint32_t)n; i++) {
            uint16_t rtype, rclass, rdlen;
            rpos = tn_dns_skip_name(rbuf, (uint32_t)n, (uint32_t)rpos);
            if (rpos < 0 || (uint32_t)rpos + 10U > (uint32_t)n) {
                break;
            }
            rtype  = (uint16_t)(((uint16_t)rbuf[rpos] << 8) | (uint16_t)rbuf[rpos + 1]);
            rclass = (uint16_t)(((uint16_t)rbuf[rpos + 2] << 8) | (uint16_t)rbuf[rpos + 3]);
            rdlen  = (uint16_t)(((uint16_t)rbuf[rpos + 8] << 8) | (uint16_t)rbuf[rpos + 9]);
            rpos += 10;
            if ((uint32_t)rpos + (uint32_t)rdlen > (uint32_t)n) {
                break;
            }
            if (rtype == 1U && rclass == 1U && rdlen == 4U) {
                memcpy(&out_ip->s_addr, &rbuf[rpos], 4U);
                (void)close(sock);
                return 0;
            }
            rpos += (int32_t)rdlen;
        }
    }

    (void)close(sock);
    return -1;
}

static int tn_poll_key(struct tn_key_event *ev)
{
    uint8_t ch;
    if (tn_kbd_fd >= 0 &&
        read(tn_kbd_fd, ev, sizeof(*ev)) == (ssize_t)sizeof(*ev)) {
        return 1;
    }
    if (read(0, &ch, 1U) == 1) {
        memset(ev, 0, sizeof(*ev));
        ev->ascii = (char)ch;
        return 1;
    }
    return 0;
}

static int tn_tokenize_line(char *line, char **argv, int max_args)
{
    int argc = 0;
    char *p = line;

    while (*p != '\0' && argc < max_args - 1) {
        while (*p == ' ' || *p == '\t') {
            *p++ = '\0';
        }
        if (*p == '\0') {
            break;
        }
        argv[argc++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') {
            p++;
        }
    }
    argv[argc] = NULL;
    return argc;
}

static void telnet_session(const char *host, uint16_t port)
{
    struct in_addr ip;
    char ip_str[INET_ADDRSTRLEN];
    struct sockaddr_in dst;
    int sock;
    uint8_t rx_buf[256];
    uint8_t iac_tx[60];
    uint32_t iac_tx_len = 0U;
    char tx_line[256];
    uint32_t tx_len = 0U;
    int iac_state = 0;
    uint8_t iac_cmd = 0U;
    int running = 1;

    if (tn_resolve_host(host, &ip) < 0) {
        printf("telnet: cannot resolve host: %s\n", host);
        return;
    }
    if (inet_ntop(AF_INET, &ip, ip_str, (socklen_t)sizeof(ip_str)) == NULL) {
        strcpy(ip_str, "?");
    }

    printf("Trying %s:%u...\n", ip_str, (unsigned int)port);
    tn_flush();

    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        printf("telnet: socket() failed\n");
        return;
    }

    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port   = htons(port);
    dst.sin_addr   = ip;

    if (connect(sock, (const struct sockaddr *)&dst, (socklen_t)sizeof(dst)) < 0) {
        (void)close(sock);
        printf("telnet: unable to connect to remote host\n");
        return;
    }

    printf("Connected to %s (%s:%u).\nEscape character is '^]' or ESC.\n",
           host, ip_str, (unsigned int)port);
    tn_flush();

    while (running) {
        ssize_t n;
        int need_redraw = 0;
        struct tn_key_event ev;

        while ((n = recv(sock, rx_buf, sizeof(rx_buf), MSG_DONTWAIT)) > 0) {
            ssize_t i;
            for (i = 0; i < n; i++) {
                uint8_t b = rx_buf[i];
                if (iac_state == 0) {
                    if (b == 255U) {
                        iac_state = 1;
                    } else if (b == '\r') {
                        /* NVT CRLF -> ignore CR */
                    } else if ((b >= 32U && b <= 126U) || b == '\n' || b == '\t' || b == '\b') {
                        putchar((int)b);
                        need_redraw = 1;
                    }
                } else if (iac_state == 1) {
                    if (b == 255U) {
                        iac_state = 0;
                    } else if (b == 251U || b == 252U || b == 253U || b == 254U) {
                        iac_cmd = b;
                        iac_state = 2;
                    } else if (b == 250U) {
                        iac_state = 3;
                    } else {
                        iac_state = 0;
                    }
                } else if (iac_state == 2) {
                    /* RFC 854: refuse DO with WONT, WILL with DONT */
                    if ((iac_cmd == 253U || iac_cmd == 251U) &&
                        iac_tx_len + 3U <= (uint32_t)sizeof(iac_tx)) {
                        iac_tx[iac_tx_len++] = 255U;
                        iac_tx[iac_tx_len++] = (iac_cmd == 253U) ? 252U : 254U;
                        iac_tx[iac_tx_len++] = b;
                    }
                    iac_state = 0;
                } else if (iac_state == 3) {
                    if (b == 255U) {
                        iac_state = 4;
                    }
                } else {
                    iac_state = (b == 240U) ? 0 : 3;
                }
            }
        }
        if (iac_tx_len > 0U) {
            (void)send(sock, iac_tx, iac_tx_len, 0);
            iac_tx_len = 0U;
        }
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
            printf("\nConnection closed by foreign host.\n");
            running = 0;
            break;
        }

        while (tn_poll_key(&ev)) {
            if (ev.released) {
                continue;
            }
            if (ev.ascii == 27 || (ev.ctrl && ev.ascii == ']')) {
                printf("\nConnection closed.\n");
                running = 0;
                break;
            }
            if (ev.ctrl && ev.ascii >= 'a' && ev.ascii <= 'z') {
                uint8_t ctrl_ch = (uint8_t)(ev.ascii - 'a' + 1);
                if (send(sock, &ctrl_ch, 1U, 0) < 0) {
                    printf("\nConnection closed.\n");
                    running = 0;
                    break;
                }
            } else if (ev.ascii == '\n') {
                putchar('\n');
                tx_line[tx_len++] = '\r';
                tx_line[tx_len++] = '\n';
                if (send(sock, tx_line, tx_len, 0) < 0) {
                    printf("telnet: send error\n");
                    running = 0;
                    break;
                }
                tx_len = 0U;
                need_redraw = 1;
            } else if (ev.ascii == '\b' || ev.ascii == 127) {
                if (tx_len > 0U) {
                    tx_len--;
                    putchar('\b');
                    need_redraw = 1;
                }
            } else if (ev.ascii >= 32 && ev.ascii <= 126) {
                putchar((int)ev.ascii);
                tx_line[tx_len++] = ev.ascii;
                need_redraw = 1;
                if (tx_len >= (uint32_t)sizeof(tx_line) - 2U) {
                    if (send(sock, tx_line, tx_len, 0) < 0) {
                        printf("\ntelnet: send error\n");
                        running = 0;
                        break;
                    }
                    tx_len = 0U;
                }
            }
        }

        if (need_redraw) {
            tn_flush();
        } else {
            (void)usleep(5000UL);
        }
    }

    (void)close(sock);
    tn_flush();
}

int main(int argc, char **argv)
{
    uint16_t port = 23U;

    tn_kbd_fd = open("/dev/kbd", O_RDONLY);

    if (argc >= 2) {
        if (argc >= 3 && tn_parse_port(argv[2], &port) < 0) {
            printf("usage: telnet [host [port]]\n");
            if (tn_kbd_fd >= 0) {
                (void)close(tn_kbd_fd);
            }
            return 1;
        }
        telnet_session(argv[1], port);
        if (tn_kbd_fd >= 0) {
            (void)close(tn_kbd_fd);
        }
        return 0;
    }

    for (;;) {
        char line[TELNET_LINE_MAX];
        uint32_t line_len = 0U;
        char *targv[TELNET_MAX_ARGS];
        int targc;
        int done = 0;

        fputs("telnet> ", stdout);
        tn_flush();

        while (!done) {
            struct tn_key_event ev;
            int need_redraw = 0;

            while (tn_poll_key(&ev)) {
                if (ev.released) {
                    continue;
                }
                if (ev.ascii == 27 || (ev.ctrl && (ev.ascii == 'c' || ev.ascii == 'd' || ev.ascii == ']'))) {
                    putchar('\n');
                    if (tn_kbd_fd >= 0) {
                        (void)close(tn_kbd_fd);
                    }
                    return 0;
                }
                if (ev.ascii == '\n') {
                    putchar('\n');
                    line[line_len] = '\0';
                    done = 1;
                    break;
                } else if (ev.ascii == '\b' || ev.ascii == 127) {
                    if (line_len > 0U) {
                        line_len--;
                        putchar('\b');
                        need_redraw = 1;
                    }
                } else if (ev.ascii >= 32 && ev.ascii <= 126 && line_len + 1U < TELNET_LINE_MAX) {
                    line[line_len++] = ev.ascii;
                    putchar((int)ev.ascii);
                    need_redraw = 1;
                }
            }
            if (need_redraw) {
                tn_flush();
            } else {
                (void)usleep(5000UL);
            }
        }

        targc = tn_tokenize_line(line, targv, TELNET_MAX_ARGS);
        if (targc == 0) {
            continue;
        }
        if (strcmp(targv[0], "quit") == 0 || strcmp(targv[0], "q") == 0 ||
            strcmp(targv[0], "exit") == 0) {
            break;
        } else if (strcmp(targv[0], "open") == 0 && targc >= 2) {
            port = 23U;
            if (targc >= 3 && tn_parse_port(targv[2], &port) < 0) {
                printf("usage: open <host> [port]\n");
            } else {
                telnet_session(targv[1], port);
            }
        } else {
            printf("Commands: open <host> [port], quit\n");
        }
    }

    if (tn_kbd_fd >= 0) {
        (void)close(tn_kbd_fd);
    }
    return 0;
}
