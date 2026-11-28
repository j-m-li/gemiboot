/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix - Standalone Ring-3 Unix Static Archiver (/mnt/AR.ELF)
 *
 * Supports standard GNU/SysV Unix ar archive format ("!<arch>\n") with
 * SysV "/" symbol table generation for ELF32 (i386) relocatable objects:
 *   ar r[c][s][v] <archive.a> <file1> [file2 ...]  - insert/replace members
 *   ar t[v] <archive.a> [member ...]               - list members
 *   ar x[v] <archive.a> [member ...]               - extract members
 *   ar d[v] <archive.a> <member ...>               - delete members
 *   ar p[v] <archive.a> [member ...]               - print members to stdout
 *   ar s[v] <archive.a>                            - rebuild symbol index
 */

typedef unsigned char  u8_t;
typedef unsigned short u16_t;
typedef unsigned int   u32_t;
typedef int            s32_t;

extern s32_t __oksinix_int80(u32_t nr, u32_t a1, u32_t a2, u32_t a3, u32_t a4, u32_t a5);

#define SYS_read    3U
#define SYS_write   4U
#define SYS_open    5U
#define SYS_close   6U

#define O_RDONLY    0x0000U
#define O_WRONLY    0x0001U
#define O_CREAT     0x0040U
#define O_TRUNC     0x0200U

#define ET_REL      1U
#define SHT_SYMTAB  2U
#define STB_GLOBAL  1U
#define STB_WEAK    2U
#define SHN_UNDEF   0U

#define MAX_MEMBERS   64
#define MAX_NAME_LEN  64
#define MAX_POOL      262144U
#define MAX_SYMS      1024
#define MAX_SYMSTR    16384U
#define MAX_OUT       327680U

struct elf32_ehdr {
    u8_t  e_ident[16];
    u16_t e_type;
    u16_t e_machine;
    u32_t e_version;
    u32_t e_entry;
    u32_t e_phoff;
    u32_t e_shoff;
    u32_t e_flags;
    u16_t e_ehsize;
    u16_t e_phentsize;
    u16_t e_phnum;
    u16_t e_shentsize;
    u16_t e_shnum;
    u16_t e_shstrndx;
};

struct elf32_shdr {
    u32_t sh_name;
    u32_t sh_type;
    u32_t sh_flags;
    u32_t sh_addr;
    u32_t sh_offset;
    u32_t sh_size;
    u32_t sh_link;
    u32_t sh_info;
    u32_t sh_addralign;
    u32_t sh_entsize;
};

struct elf32_sym {
    u32_t st_name;
    u32_t st_value;
    u32_t st_size;
    u8_t  st_info;
    u8_t  st_other;
    u16_t st_shndx;
};

struct member {
    char  name[MAX_NAME_LEN];
    u32_t off;     /* offset into data_pool */
    u32_t size;
    u32_t out_off; /* archive header offset in output file */
    int   deleted;
};

int main(int argc, char **argv);

static u8_t          data_pool[MAX_POOL];
static u32_t         data_pool_used = 0U;
static struct member members[MAX_MEMBERS];
static int           num_members = 0;

static u32_t         sym_member[MAX_SYMS];
static u32_t         sym_name_off[MAX_SYMS];
static u32_t         num_syms = 0U;
static char          sym_strs[MAX_SYMSTR];
static u32_t         sym_strs_used = 0U;

static u8_t          out_buf[MAX_OUT];
static u32_t         out_used = 0U;

static int sys_open(const char *path, u32_t flags, u32_t mode)
{
    return (int)__oksinix_int80(SYS_open, (u32_t)path, flags, mode, 0U, 0U);
}

static s32_t sys_read(int fd, void *buf, u32_t len)
{
    return __oksinix_int80(SYS_read, (u32_t)fd, (u32_t)buf, len, 0U, 0U);
}

static s32_t sys_write(int fd, const void *buf, u32_t len)
{
    return __oksinix_int80(SYS_write, (u32_t)fd, (u32_t)buf, len, 0U, 0U);
}

static int sys_close(int fd)
{
    return (int)__oksinix_int80(SYS_close, (u32_t)fd, 0U, 0U, 0U, 0U);
}

static u32_t u_strlen(const char *s)
{
    u32_t n = 0U;
    while (s[n] != '\0') n++;
    return n;
}

static int u_strcmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) { a++; b++; }
    return (int)(u8_t)*a - (int)(u8_t)*b;
}

static void u_memcpy(void *dst, const void *src, u32_t n)
{
    u8_t *d = (u8_t *)dst;
    const u8_t *s = (const u8_t *)src;
    while (n > 0U) { *d++ = *s++; n--; }
}

static void u_memset(void *dst, int val, u32_t n)
{
    u8_t *d = (u8_t *)dst;
    while (n > 0U) { *d++ = (u8_t)val; n--; }
}

static void ar_puts(int fd, const char *s)
{
    (void)sys_write(fd, s, u_strlen(s));
}

static void ar_put_uint(int fd, u32_t v)
{
    char tmp[16];
    int len = 0;
    int i;
    if (v == 0U) {
        tmp[len++] = '0';
    } else {
        char rev[16];
        int rlen = 0;
        while (v > 0U) {
            rev[rlen++] = (char)('0' + (v % 10U));
            v /= 10U;
        }
        for (i = 0; i < rlen; i++) {
            tmp[len++] = rev[rlen - 1 - i];
        }
    }
    (void)sys_write(fd, tmp, (u32_t)len);
}

static const char *ar_basename(const char *path)
{
    const char *base = path;
    const char *p = path;
    while (*p != '\0') {
        if (*p == '/') base = p + 1;
        p++;
    }
    return base;
}

static u32_t parse_dec(const u8_t *p, int len)
{
    u32_t v = 0U;
    int i;
    for (i = 0; i < len; i++) {
        if (p[i] >= (u8_t)'0' && p[i] <= (u8_t)'9') {
            v = v * 10U + (u32_t)(p[i] - (u8_t)'0');
        } else if (p[i] == (u8_t)' ') {
            if (v != 0U) break;
        } else {
            break;
        }
    }
    return v;
}

static void write_u32_be(u8_t *p, u32_t v)
{
    p[0] = (u8_t)((v >> 24) & 0xFFU);
    p[1] = (u8_t)((v >> 16) & 0xFFU);
    p[2] = (u8_t)((v >> 8) & 0xFFU);
    p[3] = (u8_t)(v & 0xFFU);
}

static int read_entire_file(const char *path, u8_t *buf, u32_t cap, u32_t *out_sz)
{
    int fd;
    u32_t sz = 0U;
    fd = sys_open(path, O_RDONLY, 0U);
    if (fd < 0) return -1;
    while (sz < cap) {
        s32_t n = sys_read(fd, &buf[sz], cap - sz);
        if (n <= 0) break;
        sz += (u32_t)n;
    }
    (void)sys_close(fd);
    *out_sz = sz;
    return 0;
}

static int write_entire_file(const char *path, const u8_t *buf, u32_t sz)
{
    int fd;
    u32_t written = 0U;
    fd = sys_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644U);
    if (fd < 0) return -1;
    while (written < sz) {
        s32_t n = sys_write(fd, &buf[written], sz - written);
        if (n <= 0) {
            (void)sys_close(fd);
            return -1;
        }
        written += (u32_t)n;
    }
    (void)sys_close(fd);
    return 0;
}

static int load_archive(const char *path)
{
    u32_t sz = 0U;
    u32_t pos = 8U;
    const u8_t *longnames = (const u8_t *)0;
    u32_t longnames_sz = 0U;

    if (read_entire_file(path, out_buf, MAX_OUT, &sz) < 0) {
        return -1;
    }
    if (sz < 8U || out_buf[0] != (u8_t)'!' || out_buf[1] != (u8_t)'<' ||
        out_buf[2] != (u8_t)'a' || out_buf[3] != (u8_t)'r' ||
        out_buf[4] != (u8_t)'c' || out_buf[5] != (u8_t)'h' ||
        out_buf[6] != (u8_t)'>' || out_buf[7] != (u8_t)'\n') {
        ar_puts(2, "ar: invalid archive file: ");
        ar_puts(2, path);
        ar_puts(2, "\n");
        return -2;
    }

    while (pos + 60U <= sz) {
        const u8_t *hdr = &out_buf[pos];
        u32_t msz;
        u32_t doff;

        if (hdr[58] != (u8_t)'`' || hdr[59] != (u8_t)'\n') {
            break;
        }
        msz = parse_dec(&hdr[48], 10);
        doff = pos + 60U;
        if (doff + msz > sz) {
            break;
        }

        if (hdr[0] == (u8_t)'/' && hdr[1] == (u8_t)' ') {
            /* Skip existing SysV symbol index; regenerated on write */
        } else if (hdr[0] == (u8_t)'/' && hdr[1] == (u8_t)'/') {
            longnames = &out_buf[doff];
            longnames_sz = msz;
        } else {
            char mname[MAX_NAME_LEN];
            u32_t nlen = 0U;

            if (hdr[0] == (u8_t)'/' && hdr[1] >= (u8_t)'0' && hdr[1] <= (u8_t)'9' && longnames != (const u8_t *)0) {
                u32_t loff = parse_dec(&hdr[1], 15);
                while (loff + nlen < longnames_sz && nlen + 1U < MAX_NAME_LEN) {
                    u8_t ch = longnames[loff + nlen];
                    if (ch == (u8_t)'/' || ch == (u8_t)'\n' || ch == 0U) break;
                    mname[nlen++] = (char)ch;
                }
            } else {
                u32_t k;
                for (k = 0U; k < 16U && nlen + 1U < MAX_NAME_LEN; k++) {
                    if (hdr[k] == (u8_t)'/') break;
                    mname[nlen++] = (char)hdr[k];
                }
                while (nlen > 0U && mname[nlen - 1U] == ' ') {
                    nlen--;
                }
            }
            mname[nlen] = '\0';

            if (num_members >= MAX_MEMBERS) {
                ar_puts(2, "ar: too many archive members\n");
                return -2;
            }
            if (data_pool_used + msz > MAX_POOL) {
                ar_puts(2, "ar: archive data pool full\n");
                return -2;
            }
            u_memcpy(&data_pool[data_pool_used], &out_buf[doff], msz);
            u_memcpy(members[num_members].name, mname, nlen + 1U);
            members[num_members].off = data_pool_used;
            members[num_members].size = msz;
            members[num_members].out_off = 0U;
            members[num_members].deleted = 0;
            data_pool_used += msz;
            num_members++;
        }

        pos = doff + msz;
        if ((pos & 1U) != 0U) pos++;
    }
    return 0;
}

static int find_member(const char *name)
{
    int i;
    for (i = 0; i < num_members; i++) {
        if (!members[i].deleted && u_strcmp(members[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void collect_elf_syms(int mi)
{
    const u8_t *mdata = &data_pool[members[mi].off];
    u32_t msz = members[mi].size;
    struct elf32_ehdr eh;
    const struct elf32_shdr *shdrs;
    int symtab_sec = -1;
    int strtab_sec = -1;
    u16_t i;
    const struct elf32_sym *syms;
    const char *strs;
    u32_t nsyms, si;

    if (msz < (u32_t)sizeof(struct elf32_ehdr)) return;
    u_memcpy(&eh, mdata, (u32_t)sizeof(eh));
    if (eh.e_ident[0] != 0x7FU || eh.e_ident[1] != (u8_t)'E' ||
        eh.e_ident[2] != (u8_t)'L' || eh.e_ident[3] != (u8_t)'F' ||
        eh.e_ident[4] != 1U || eh.e_type != ET_REL) {
        return;
    }
    if (eh.e_shoff + (u32_t)eh.e_shnum * (u32_t)sizeof(struct elf32_shdr) > msz) {
        return;
    }
    shdrs = (const struct elf32_shdr *)(const void *)&mdata[eh.e_shoff];
    for (i = 0U; i < eh.e_shnum; i++) {
        if (shdrs[i].sh_type == SHT_SYMTAB) {
            symtab_sec = (int)i;
            strtab_sec = (int)shdrs[i].sh_link;
            break;
        }
    }
    if (symtab_sec < 0 || strtab_sec < 0 || (u16_t)strtab_sec >= eh.e_shnum) {
        return;
    }
    if (shdrs[symtab_sec].sh_offset + shdrs[symtab_sec].sh_size > msz ||
        shdrs[strtab_sec].sh_offset + shdrs[strtab_sec].sh_size > msz) {
        return;
    }

    syms  = (const struct elf32_sym *)(const void *)&mdata[shdrs[symtab_sec].sh_offset];
    strs  = (const char *)&mdata[shdrs[strtab_sec].sh_offset];
    nsyms = shdrs[symtab_sec].sh_size / (u32_t)sizeof(struct elf32_sym);

    for (si = 1U; si < nsyms; si++) {
        u8_t bind = (u8_t)(syms[si].st_info >> 4);
        if ((bind == STB_GLOBAL || bind == STB_WEAK) && syms[si].st_shndx != SHN_UNDEF) {
            const char *sname;
            u32_t slen;
            if (syms[si].st_name >= shdrs[strtab_sec].sh_size) continue;
            sname = &strs[syms[si].st_name];
            if (sname[0] == '\0') continue;
            slen = u_strlen(sname);
            if (num_syms >= MAX_SYMS || sym_strs_used + slen + 1U > MAX_SYMSTR) {
                return;
            }
            sym_member[num_syms] = (u32_t)mi;
            sym_name_off[num_syms] = sym_strs_used;
            u_memcpy(&sym_strs[sym_strs_used], sname, slen + 1U);
            sym_strs_used += slen + 1U;
            num_syms++;
        }
    }
}

static void format_ar_hdr(u8_t *hdr, const char *name, int append_slash, u32_t size)
{
    char dec[16];
    int dlen = 0;
    u32_t v = size;
    u32_t nlen = u_strlen(name);
    u32_t i;

    u_memset(hdr, ' ', 60U);
    if (append_slash && nlen > 15U) nlen = 15U;
    if (!append_slash && nlen > 16U) nlen = 16U;
    u_memcpy(&hdr[0], name, nlen);
    if (append_slash) {
        hdr[nlen] = (u8_t)'/';
    }
    hdr[16] = (u8_t)'0';
    hdr[28] = (u8_t)'0';
    hdr[34] = (u8_t)'0';
    u_memcpy(&hdr[40], "100644", 6U);

    if (v == 0U) {
        dec[dlen++] = '0';
    } else {
        char rev[16];
        int rlen = 0;
        while (v > 0U) {
            rev[rlen++] = (char)('0' + (v % 10U));
            v /= 10U;
        }
        for (i = 0U; i < (u32_t)rlen; i++) {
            dec[dlen++] = rev[(u32_t)rlen - 1U - i];
        }
    }
    if (dlen > 10) dlen = 10;
    u_memcpy(&hdr[48], dec, (u32_t)dlen);
    hdr[58] = (u8_t)'`';
    hdr[59] = (u8_t)'\n';
}

static int write_archive(const char *path, int emit_symtab)
{
    int i;
    u32_t symtab_body_sz = 0U;
    u32_t pos = 8U;

    num_syms = 0U;
    sym_strs_used = 0U;
    if (emit_symtab) {
        for (i = 0; i < num_members; i++) {
            if (!members[i].deleted) {
                collect_elf_syms(i);
            }
        }
        if (num_syms > 0U) {
            symtab_body_sz = 4U + num_syms * 4U + sym_strs_used;
            if ((symtab_body_sz & 1U) != 0U) {
                symtab_body_sz++;
            }
            pos += 60U + symtab_body_sz;
        }
    }

    /* Compute final header offsets of every non-deleted member */
    for (i = 0; i < num_members; i++) {
        if (members[i].deleted) continue;
        members[i].out_off = pos;
        pos += 60U + members[i].size;
        if ((pos & 1U) != 0U) pos++;
    }

    if (pos > MAX_OUT) {
        ar_puts(2, "ar: output archive too large\n");
        return -1;
    }

    out_used = 0U;
    u_memcpy(&out_buf[0], "!<arch>\n", 8U);
    out_used = 8U;

    if (emit_symtab && num_syms > 0U) {
        u32_t s;
        format_ar_hdr(&out_buf[out_used], "/", 0, symtab_body_sz);
        out_used += 60U;
        write_u32_be(&out_buf[out_used], num_syms);
        out_used += 4U;
        for (s = 0U; s < num_syms; s++) {
            write_u32_be(&out_buf[out_used], members[sym_member[s]].out_off);
            out_used += 4U;
        }
        u_memcpy(&out_buf[out_used], sym_strs, sym_strs_used);
        out_used += sym_strs_used;
        if ((out_used & 1U) != 0U) {
            out_buf[out_used++] = 0U;
        }
    }

    for (i = 0; i < num_members; i++) {
        if (members[i].deleted) continue;
        format_ar_hdr(&out_buf[out_used], members[i].name, 1, members[i].size);
        out_used += 60U;
        u_memcpy(&out_buf[out_used], &data_pool[members[i].off], members[i].size);
        out_used += members[i].size;
        if ((out_used & 1U) != 0U) {
            out_buf[out_used++] = (u8_t)'\n';
        }
    }

    if (write_entire_file(path, out_buf, out_used) < 0) {
        ar_puts(2, "ar: cannot write archive: ");
        ar_puts(2, path);
        ar_puts(2, "\n");
        return -1;
    }
    return 0;
}

static int name_in_args(const char *name, int nfiles, char **files)
{
    int i;
    if (nfiles <= 0) return 1;
    for (i = 0; i < nfiles; i++) {
        if (u_strcmp(name, ar_basename(files[i])) == 0) {
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *flags;
    const char *ar_path;
    char op = '\0';
    int opt_c = 0;
    int opt_s = 0;
    int opt_v = 0;
    int i;

    if (argc < 3) {
        ar_puts(2, "usage: ar [r|t|x|d|p|s][csv] <archive.a> [files...]\n");
        return 1;
    }

    flags = argv[1];
    if (*flags == '-') flags++;
    while (*flags != '\0') {
        char ch = *flags++;
        if (ch == 'r' || ch == 't' || ch == 'x' || ch == 'd' || ch == 'p') {
            op = ch;
        } else if (ch == 'c') {
            opt_c = 1;
        } else if (ch == 's') {
            opt_s = 1;
        } else if (ch == 'v') {
            opt_v = 1;
        } else {
            ar_puts(2, "ar: unsupported option\n");
            return 1;
        }
    }
    if (op == '\0' && opt_s) {
        op = 's';
    }
    if (op == '\0') {
        ar_puts(2, "ar: missing operation (r, t, x, d, p, s)\n");
        return 1;
    }

    ar_path = argv[2];

    if (op == 't' || op == 'x' || op == 'p' || op == 'd' || op == 's') {
        int rc = load_archive(ar_path);
        if (rc < 0) {
            if (rc == -1) {
                ar_puts(2, "ar: cannot open archive: ");
                ar_puts(2, ar_path);
                ar_puts(2, "\n");
            }
            return 1;
        }
    } else if (op == 'r') {
        int rc = load_archive(ar_path);
        if (rc == -2) {
            return 1;
        }
        if (rc == -1 && !opt_c) {
            ar_puts(2, "ar: creating ");
            ar_puts(2, ar_path);
            ar_puts(2, "\n");
        }
    }

    if (op == 't') {
        for (i = 0; i < num_members; i++) {
            if (!name_in_args(members[i].name, argc - 3, &argv[3])) continue;
            if (opt_v) {
                ar_puts(1, "rw-r--r-- 0/0 ");
                ar_put_uint(1, members[i].size);
                ar_puts(1, " ");
            }
            ar_puts(1, members[i].name);
            ar_puts(1, "\n");
        }
        return 0;
    }

    if (op == 'p') {
        for (i = 0; i < num_members; i++) {
            if (!name_in_args(members[i].name, argc - 3, &argv[3])) continue;
            if (opt_v) {
                ar_puts(1, "\n<");
                ar_puts(1, members[i].name);
                ar_puts(1, ">\n\n");
            }
            (void)sys_write(1, &data_pool[members[i].off], members[i].size);
        }
        return 0;
    }

    if (op == 'x') {
        for (i = 0; i < num_members; i++) {
            if (!name_in_args(members[i].name, argc - 3, &argv[3])) continue;
            if (opt_v) {
                ar_puts(1, "x - ");
                ar_puts(1, members[i].name);
                ar_puts(1, "\n");
            }
            if (write_entire_file(members[i].name, &data_pool[members[i].off], members[i].size) < 0) {
                ar_puts(2, "ar: cannot extract: ");
                ar_puts(2, members[i].name);
                ar_puts(2, "\n");
                return 1;
            }
        }
        return 0;
    }

    if (op == 'd') {
        for (i = 3; i < argc; i++) {
            int idx = find_member(ar_basename(argv[i]));
            if (idx >= 0) {
                members[idx].deleted = 1;
                if (opt_v) {
                    ar_puts(1, "d - ");
                    ar_puts(1, members[idx].name);
                    ar_puts(1, "\n");
                }
            }
        }
        return (write_archive(ar_path, opt_s ? 1 : 1) == 0) ? 0 : 1;
    }

    if (op == 's') {
        return (write_archive(ar_path, 1) == 0) ? 0 : 1;
    }

    /* op == 'r': insert or replace members */
    for (i = 3; i < argc; i++) {
        const char *fpath = argv[i];
        const char *bname = ar_basename(fpath);
        u32_t fsz = 0U;
        int idx;
        u32_t blen = u_strlen(bname);

        if (blen >= MAX_NAME_LEN) blen = MAX_NAME_LEN - 1U;
        if (data_pool_used >= MAX_POOL) {
            ar_puts(2, "ar: archive data pool full\n");
            return 1;
        }
        if (read_entire_file(fpath, &data_pool[data_pool_used], MAX_POOL - data_pool_used, &fsz) < 0) {
            ar_puts(2, "ar: cannot open file: ");
            ar_puts(2, fpath);
            ar_puts(2, "\n");
            return 1;
        }
        idx = find_member(bname);
        if (idx >= 0) {
            members[idx].off = data_pool_used;
            members[idx].size = fsz;
            if (opt_v) {
                ar_puts(1, "r - ");
                ar_puts(1, bname);
                ar_puts(1, "\n");
            }
        } else {
            if (num_members >= MAX_MEMBERS) {
                ar_puts(2, "ar: too many archive members\n");
                return 1;
            }
            idx = num_members++;
            u_memcpy(members[idx].name, bname, blen);
            members[idx].name[blen] = '\0';
            members[idx].off = data_pool_used;
            members[idx].size = fsz;
            members[idx].out_off = 0U;
            members[idx].deleted = 0;
            if (opt_v) {
                ar_puts(1, "a - ");
                ar_puts(1, bname);
                ar_puts(1, "\n");
            }
        }
        data_pool_used += fsz;
    }

    return (write_archive(ar_path, opt_s ? 1 : 1) == 0) ? 0 : 1;
}
