/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix - Standalone Ring-3 Unix Static Archiver (/mnt/AR.ELF)
 * Built with Oksinix cc.elf and linked against user/libc.a.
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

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
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
};

struct elf32_shdr {
    uint32_t sh_name;
    uint32_t sh_type;
    uint32_t sh_flags;
    uint32_t sh_addr;
    uint32_t sh_offset;
    uint32_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint32_t sh_addralign;
    uint32_t sh_entsize;
};

struct elf32_sym {
    uint32_t st_name;
    uint32_t st_value;
    uint32_t st_size;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
};

struct member {
    char     name[MAX_NAME_LEN];
    uint32_t off;     /* offset into data_pool */
    uint32_t size;
    uint32_t out_off; /* archive header offset in output file */
    int      deleted;
};

static uint8_t       data_pool[MAX_POOL];
static uint32_t      data_pool_used = 0U;
static struct member members[MAX_MEMBERS];
static int           num_members = 0;

static uint32_t      sym_member[MAX_SYMS];
static uint32_t      sym_name_off[MAX_SYMS];
static uint32_t      num_syms = 0U;
static char          sym_strs[MAX_SYMSTR];
static uint32_t      sym_strs_used = 0U;

static uint8_t       out_buf[MAX_OUT];
static uint32_t      out_used = 0U;

static const char *ar_basename(const char *path)
{
    const char *slash = strrchr(path, '/');
    return (slash != NULL) ? (slash + 1) : path;
}

static uint32_t parse_dec(const uint8_t *p, int len)
{
    uint32_t v = 0U;
    int i;
    for (i = 0; i < len; i++) {
        if (p[i] >= (uint8_t)'0' && p[i] <= (uint8_t)'9') {
            v = v * 10U + (uint32_t)(p[i] - (uint8_t)'0');
        } else if (p[i] == (uint8_t)' ') {
            if (v != 0U) break;
        } else {
            break;
        }
    }
    return v;
}

static void write_u32_be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFU);
    p[1] = (uint8_t)((v >> 16) & 0xFFU);
    p[2] = (uint8_t)((v >> 8) & 0xFFU);
    p[3] = (uint8_t)(v & 0xFFU);
}

static int read_entire_file(const char *path, uint8_t *buf, uint32_t cap, uint32_t *out_sz)
{
    FILE *fp = fopen(path, "rb");
    size_t n;
    if (fp == NULL) {
        return -1;
    }
    n = fread(buf, 1U, (size_t)cap, fp);
    fclose(fp);
    *out_sz = (uint32_t)n;
    return 0;
}

static int write_entire_file(const char *path, const uint8_t *buf, uint32_t sz)
{
    FILE *fp = fopen(path, "wb");
    size_t n;
    if (fp == NULL) {
        return -1;
    }
    n = fwrite(buf, 1U, (size_t)sz, fp);
    if (fclose(fp) != 0 || n != (size_t)sz) {
        return -1;
    }
    return 0;
}

static int load_archive(const char *path)
{
    uint32_t sz = 0U;
    uint32_t pos = 8U;
    const uint8_t *longnames = NULL;
    uint32_t longnames_sz = 0U;

    if (read_entire_file(path, out_buf, MAX_OUT, &sz) < 0) {
        return -1;
    }
    if (sz < 8U || memcmp(out_buf, "!<arch>\n", 8U) != 0) {
        fprintf(stderr, "ar: invalid archive file: %s\n", path);
        return -2;
    }

    while (pos + 60U <= sz) {
        const uint8_t *hdr = &out_buf[pos];
        uint32_t msz;
        uint32_t doff;

        if (hdr[58] != (uint8_t)'`' || hdr[59] != (uint8_t)'\n') {
            break;
        }
        msz = parse_dec(&hdr[48], 10);
        doff = pos + 60U;
        if (doff + msz > sz) {
            break;
        }

        if (hdr[0] == (uint8_t)'/' && hdr[1] == (uint8_t)' ') {
            /* Skip existing SysV symbol index; regenerated on write */
        } else if (hdr[0] == (uint8_t)'/' && hdr[1] == (uint8_t)'/') {
            longnames = &out_buf[doff];
            longnames_sz = msz;
        } else {
            char mname[MAX_NAME_LEN];
            uint32_t nlen = 0U;

            if (hdr[0] == (uint8_t)'/' && hdr[1] >= (uint8_t)'0' &&
                hdr[1] <= (uint8_t)'9' && longnames != NULL) {
                uint32_t loff = parse_dec(&hdr[1], 15);
                while (loff + nlen < longnames_sz && nlen + 1U < MAX_NAME_LEN) {
                    uint8_t ch = longnames[loff + nlen];
                    if (ch == (uint8_t)'/' || ch == (uint8_t)'\n' || ch == 0U) break;
                    mname[nlen++] = (char)ch;
                }
            } else {
                uint32_t k;
                for (k = 0U; k < 16U && nlen + 1U < MAX_NAME_LEN; k++) {
                    if (hdr[k] == (uint8_t)'/') break;
                    mname[nlen++] = (char)hdr[k];
                }
                while (nlen > 0U && mname[nlen - 1U] == ' ') {
                    nlen--;
                }
            }
            mname[nlen] = '\0';

            if (num_members >= MAX_MEMBERS) {
                fprintf(stderr, "ar: too many archive members\n");
                return -2;
            }
            if (data_pool_used + msz > MAX_POOL) {
                fprintf(stderr, "ar: archive data pool full\n");
                return -2;
            }
            memcpy(&data_pool[data_pool_used], &out_buf[doff], (size_t)msz);
            memcpy(members[num_members].name, mname, (size_t)(nlen + 1U));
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
        if (!members[i].deleted && strcmp(members[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void collect_elf_syms(int mi)
{
    const uint8_t *mdata = &data_pool[members[mi].off];
    uint32_t msz = members[mi].size;
    struct elf32_ehdr eh;
    const struct elf32_shdr *shdrs;
    int symtab_sec = -1;
    int strtab_sec = -1;
    uint16_t i;
    const struct elf32_sym *syms;
    const char *strs;
    uint32_t nsyms, si;

    if (msz < (uint32_t)sizeof(struct elf32_ehdr)) return;
    memcpy(&eh, mdata, sizeof(eh));
    if (eh.e_ident[0] != 0x7FU || eh.e_ident[1] != (uint8_t)'E' ||
        eh.e_ident[2] != (uint8_t)'L' || eh.e_ident[3] != (uint8_t)'F' ||
        eh.e_ident[4] != 1U || eh.e_type != ET_REL) {
        return;
    }
    if (eh.e_shoff + (uint32_t)eh.e_shnum * (uint32_t)sizeof(struct elf32_shdr) > msz) {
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
    if (symtab_sec < 0 || strtab_sec < 0 || (uint16_t)strtab_sec >= eh.e_shnum) {
        return;
    }
    if (shdrs[symtab_sec].sh_offset + shdrs[symtab_sec].sh_size > msz ||
        shdrs[strtab_sec].sh_offset + shdrs[strtab_sec].sh_size > msz) {
        return;
    }

    syms  = (const struct elf32_sym *)(const void *)&mdata[shdrs[symtab_sec].sh_offset];
    strs  = (const char *)&mdata[shdrs[strtab_sec].sh_offset];
    nsyms = shdrs[symtab_sec].sh_size / (uint32_t)sizeof(struct elf32_sym);

    for (si = 1U; si < nsyms; si++) {
        uint8_t bind = (uint8_t)(syms[si].st_info >> 4);
        if ((bind == STB_GLOBAL || bind == STB_WEAK) && syms[si].st_shndx != SHN_UNDEF) {
            const char *sname;
            uint32_t slen;
            if (syms[si].st_name >= shdrs[strtab_sec].sh_size) continue;
            sname = &strs[syms[si].st_name];
            if (sname[0] == '\0') continue;
            slen = (uint32_t)strlen(sname);
            if (num_syms >= MAX_SYMS || sym_strs_used + slen + 1U > MAX_SYMSTR) {
                return;
            }
            sym_member[num_syms] = (uint32_t)mi;
            sym_name_off[num_syms] = sym_strs_used;
            memcpy(&sym_strs[sym_strs_used], sname, (size_t)(slen + 1U));
            sym_strs_used += slen + 1U;
            num_syms++;
        }
    }
}

static void format_ar_hdr(uint8_t *hdr, const char *name, int append_slash, uint32_t size)
{
    char dec[16];
    uint32_t dlen;
    uint32_t nlen = (uint32_t)strlen(name);

    memset(hdr, ' ', 60U);
    if (append_slash && nlen > 15U) nlen = 15U;
    if (!append_slash && nlen > 16U) nlen = 16U;
    memcpy(&hdr[0], name, (size_t)nlen);
    if (append_slash) {
        hdr[nlen] = (uint8_t)'/';
    }
    hdr[16] = (uint8_t)'0';
    hdr[28] = (uint8_t)'0';
    hdr[34] = (uint8_t)'0';
    memcpy(&hdr[40], "100644", 6U);

    sprintf(dec, "%u", (unsigned int)size);
    dlen = (uint32_t)strlen(dec);
    if (dlen > 10U) dlen = 10U;
    memcpy(&hdr[48], dec, (size_t)dlen);
    hdr[58] = (uint8_t)'`';
    hdr[59] = (uint8_t)'\n';
}

static int write_archive(const char *path, int emit_symtab)
{
    int i;
    uint32_t symtab_body_sz = 0U;
    uint32_t pos = 8U;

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
        fprintf(stderr, "ar: output archive too large\n");
        return -1;
    }

    out_used = 0U;
    memcpy(&out_buf[0], "!<arch>\n", 8U);
    out_used = 8U;

    if (emit_symtab && num_syms > 0U) {
        uint32_t s;
        format_ar_hdr(&out_buf[out_used], "/", 0, symtab_body_sz);
        out_used += 60U;
        write_u32_be(&out_buf[out_used], num_syms);
        out_used += 4U;
        for (s = 0U; s < num_syms; s++) {
            write_u32_be(&out_buf[out_used], members[sym_member[s]].out_off);
            out_used += 4U;
        }
        memcpy(&out_buf[out_used], sym_strs, (size_t)sym_strs_used);
        out_used += sym_strs_used;
        if ((out_used & 1U) != 0U) {
            out_buf[out_used++] = 0U;
        }
    }

    for (i = 0; i < num_members; i++) {
        if (members[i].deleted) continue;
        format_ar_hdr(&out_buf[out_used], members[i].name, 1, members[i].size);
        out_used += 60U;
        memcpy(&out_buf[out_used], &data_pool[members[i].off], (size_t)members[i].size);
        out_used += members[i].size;
        if ((out_used & 1U) != 0U) {
            out_buf[out_used++] = (uint8_t)'\n';
        }
    }

    if (write_entire_file(path, out_buf, out_used) < 0) {
        fprintf(stderr, "ar: cannot write archive: %s\n", path);
        return -1;
    }
    return 0;
}

static int name_in_args(const char *name, int nfiles, char **files)
{
    int i;
    if (nfiles <= 0) return 1;
    for (i = 0; i < nfiles; i++) {
        if (strcmp(name, ar_basename(files[i])) == 0) {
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
        fprintf(stderr, "usage: ar [r|t|x|d|p|s][csv] <archive.a> [files...]\n");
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
            fprintf(stderr, "ar: unsupported option\n");
            return 1;
        }
    }
    if (op == '\0' && opt_s) {
        op = 's';
    }
    if (op == '\0') {
        fprintf(stderr, "ar: missing operation (r, t, x, d, p, s)\n");
        return 1;
    }

    ar_path = argv[2];

    if (op == 't' || op == 'x' || op == 'p' || op == 'd' || op == 's') {
        int rc = load_archive(ar_path);
        if (rc < 0) {
            if (rc == -1) {
                fprintf(stderr, "ar: cannot open archive: %s\n", ar_path);
            }
            return 1;
        }
    } else if (op == 'r') {
        int rc = load_archive(ar_path);
        if (rc == -2) {
            return 1;
        }
        if (rc == -1 && !opt_c) {
            fprintf(stderr, "ar: creating %s\n", ar_path);
        }
    }

    if (op == 't') {
        for (i = 0; i < num_members; i++) {
            if (!name_in_args(members[i].name, argc - 3, &argv[3])) continue;
            if (opt_v) {
                printf("rw-r--r-- 0/0 %u %s\n", (unsigned int)members[i].size, members[i].name);
            } else {
                printf("%s\n", members[i].name);
            }
        }
        return 0;
    }

    if (op == 'p') {
        for (i = 0; i < num_members; i++) {
            if (!name_in_args(members[i].name, argc - 3, &argv[3])) continue;
            if (opt_v) {
                printf("\n<%s>\n\n", members[i].name);
            }
            (void)fwrite(&data_pool[members[i].off], 1U, (size_t)members[i].size, stdout);
        }
        return 0;
    }

    if (op == 'x') {
        for (i = 0; i < num_members; i++) {
            if (!name_in_args(members[i].name, argc - 3, &argv[3])) continue;
            if (opt_v) {
                printf("x - %s\n", members[i].name);
            }
            if (write_entire_file(members[i].name, &data_pool[members[i].off], members[i].size) < 0) {
                fprintf(stderr, "ar: cannot extract: %s\n", members[i].name);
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
                    printf("d - %s\n", members[idx].name);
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
        uint32_t fsz = 0U;
        int idx;
        uint32_t blen = (uint32_t)strlen(bname);

        if (blen >= MAX_NAME_LEN) blen = MAX_NAME_LEN - 1U;
        if (data_pool_used >= MAX_POOL) {
            fprintf(stderr, "ar: archive data pool full\n");
            return 1;
        }
        if (read_entire_file(fpath, &data_pool[data_pool_used], MAX_POOL - data_pool_used, &fsz) < 0) {
            fprintf(stderr, "ar: cannot open file: %s\n", fpath);
            return 1;
        }
        idx = find_member(bname);
        if (idx >= 0) {
            members[idx].off = data_pool_used;
            members[idx].size = fsz;
            if (opt_v) {
                printf("r - %s\n", bname);
            }
        } else {
            if (num_members >= MAX_MEMBERS) {
                fprintf(stderr, "ar: too many archive members\n");
                return 1;
            }
            idx = num_members++;
            memcpy(members[idx].name, bname, (size_t)blen);
            members[idx].name[blen] = '\0';
            members[idx].off = data_pool_used;
            members[idx].size = fsz;
            members[idx].out_off = 0U;
            members[idx].deleted = 0;
            if (opt_v) {
                printf("a - %s\n", bname);
            }
        }
        data_pool_used += fsz;
    }

    return (write_archive(ar_path, opt_s ? 1 : 1) == 0) ? 0 : 1;
}
