/*
 * This is free and unencumbered software released into the public domain.
 * See the UNLICENSE file or http://unlicense.org/ for details.
 */

#include "c90.h"

Config g_config;

static void print_usage(const char *progname) {
    printf("Usage: %s [options] <input-file.c>\n\n", progname);
    printf("Options:\n");
    printf("  -o <file>       Place the output into <file>\n");
#ifdef TARGET_RISCV32
    printf("  -S              Compile only; generate RISC-V 32-bit (RV32I) assembly (.s)\n");
#elif defined(TARGET_I386)
    printf("  -S              Compile only; generate x86 (i386 32-bit) assembly (.s)\n");
#else
    printf("  -S              Compile only; generate x86_64 assembly (.s)\n");
#endif
    printf("  -c              Compile and assemble, but do not link (.o)\n");
    printf("  -E              Preprocess only; do not compile\n");
    printf("  -I <dir>        Add directory to include search path\n");
    printf("  -D <macro>[=v]  Define macro with optional value\n");
    printf("  -v, --version   Display compiler version and public domain notice\n");
    printf("  -h, --help      Display this information\n\n");
#ifdef TARGET_RISCV32
    printf("This is a C90 (ANSI C89) compiler targeting 32-bit RISC-V (RV32I) Linux using clang.\n");
#elif defined(TARGET_I386)
    printf("This is a C90 (ANSI C89) compiler targeting x86 32-bit (i386) Linux.\n");
#else
    printf("This is a C90 (ANSI C89) compiler targeting x86_64 Linux.\n");
#endif
    printf("Released into the Public Domain under the Unlicense.\n");
}

static void print_version(void) {
#ifdef TARGET_RISCV32
    printf("ccia-rv32i version 1.0.0 (riscv32-linux)\n");
    printf("A Public Domain C90 / ANSI C89 Compiler targeting 32-bit RISC-V (RV32I) using clang.\n");
#elif defined(TARGET_I386)
    printf("ccia-i386 version 1.0.0 (i386-linux)\n");
    printf("A Public Domain C90 / ANSI C89 Compiler targeting 32-bit x86 (i386).\n");
#else
    printf("ccia version 1.0.0 (x86_64-linux)\n");
    printf("A Public Domain C90 / ANSI C89 Compiler written in C90.\n");
#endif
    printf("This software is dedicated to the public domain (Unlicense).\n");
}

static char *read_file(const char *path) {
    FILE *fp = fopen(path, "rb");
    long size;
    char *buf;
    size_t read_bytes;

    if (!fp) {
        fprintf(stderr, "ccia: fatal error: cannot open input file '%s'\n", path);
        exit(1);
    }

    fseek(fp, 0, SEEK_END);
    size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    buf = (char *)c90_malloc(size + 1);
    read_bytes = fread(buf, 1, size, fp);
    buf[read_bytes] = '\0';
    fclose(fp);
    return buf;
}

static char *replace_extension(const char *filename, const char *new_ext) {
    char buf[1024];
    char *dot;
    strcpy(buf, filename);
    dot = strrchr(buf, '.');
    if (dot) {
        strcpy(dot, new_ext);
    } else {
        strcat(buf, new_ext);
    }
    return c90_strdup(buf);
}

#ifdef __OKSINIX__
static const char *find_oksinix_tool(const char *progname, const char *mnt_path,
                                     const char *local_name, const char *fallback,
                                     char *buf, size_t bufsz) {
    FILE *fp;
    const char *slash;

    fp = fopen(mnt_path, "rb");
    if (fp) {
        fclose(fp);
        return mnt_path;
    }
    if (progname) {
        slash = strrchr(progname, '/');
        if (slash) {
            size_t dlen = (size_t)(slash - progname);
            if (dlen + 1 + strlen(local_name) + 1 < bufsz) {
                memcpy(buf, progname, dlen);
                buf[dlen] = '/';
                strcpy(buf + dlen + 1, local_name);
                fp = fopen(buf, "rb");
                if (fp) {
                    fclose(fp);
                    return buf;
                }
            }
        }
    }
    if (strlen(local_name) + 3 < bufsz) {
        sprintf(buf, "./%s", local_name);
        fp = fopen(buf, "rb");
        if (fp) {
            fclose(fp);
            return buf;
        }
    }
    return fallback;
}
#endif

#ifndef __OKSINIX__
static char *get_softfloat_obj(const char *progname) {
    static char path[2048];
    char dir[1024];
    char *slash;
    FILE *fp;

#ifdef TARGET_RISCV32
    const char *sf_name = "src/softfloat.rv32i.o";
    const char *sf_base = "softfloat.rv32i.o";
#elif defined(TARGET_I386)
    const char *sf_name = "src/softfloat.i386.o";
    const char *sf_base = "softfloat.i386.o";
#else
    const char *sf_name = "src/softfloat.o";
    const char *sf_base = "softfloat.o";
#endif

    /* Check local src directory first */
    fp = fopen(sf_name, "rb");
    if (fp) { fclose(fp); return (char *)sf_name; }

    /* Check directory of executable */
    if (strlen(progname) < 1000) {
        strcpy(dir, progname);
        slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
            sprintf(path, "%s/%s", dir, sf_base);
            fp = fopen(path, "rb");
            if (fp) { fclose(fp); return path; }

            sprintf(path, "%s/src/%s", dir, sf_base);
            fp = fopen(path, "rb");
            if (fp) { fclose(fp); return path; }

            sprintf(path, "%s/%s", dir, sf_name);
            fp = fopen(path, "rb");
            if (fp) { fclose(fp); return path; }
        }
    }

    return (char *)sf_name;
}

#if defined(TARGET_RISCV32) || defined(TARGET_I386)
static char *get_runtime_obj(const char *progname) {
    static char path[2048];
    char dir[1024];
    char *slash;
    FILE *fp;
#ifdef TARGET_RISCV32
    const char *rt_name = "src/runtime_rv32.rv32i.o";
    const char *rt_base = "runtime_rv32.rv32i.o";
#else
    const char *rt_name = "src/runtime_i386.i386.o";
    const char *rt_base = "runtime_i386.i386.o";
#endif

    fp = fopen(rt_name, "rb");
    if (fp) { fclose(fp); return (char *)rt_name; }

    if (strlen(progname) < 1000) {
        strcpy(dir, progname);
        slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
            sprintf(path, "%s/%s", dir, rt_base);
            fp = fopen(path, "rb");
            if (fp) { fclose(fp); return path; }

            sprintf(path, "%s/src/%s", dir, rt_base);
            fp = fopen(path, "rb");
            if (fp) { fclose(fp); return path; }

            sprintf(path, "%s/%s", dir, rt_name);
            fp = fopen(path, "rb");
            if (fp) { fclose(fp); return path; }
        }
    }

    return (char *)rt_name;
}
#endif
#endif /* !__OKSINIX__ */

int main(int argc, char **argv) {
    int i;
    char *source;
    Preprocessor *cpp;
    Token *toks;
    Parser *parser;
    AstNode *ast;
    FILE *asm_out;
    char *asm_file = NULL;
    int need_cleanup_asm = 0;

    g_config.input_file = NULL;
    g_config.output_file = NULL;
    g_config.dump_tokens = 0;
    g_config.dump_ast = 0;
    g_config.preprocess_only = 0;
    g_config.compile_only = 0;
    g_config.assemble_only = 0;
    g_config.verbose = 0;
    g_config.include_paths = vec_new();
    g_config.defines = vec_new();
    g_config.link_objs = vec_new();

    type_init();

    /* Parse command line arguments */
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            print_version();
            return 0;
        } else if (strcmp(argv[i], "-S") == 0) {
            g_config.compile_only = 1;
        } else if (strcmp(argv[i], "-c") == 0) {
            g_config.assemble_only = 1;
        } else if (strcmp(argv[i], "-E") == 0) {
            g_config.preprocess_only = 1;
        } else if (strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ccia: error: missing argument to '-o'\n");
                return 1;
            }
            g_config.output_file = argv[++i];
        } else if (strcmp(argv[i], "-I") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ccia: error: missing argument to '-I'\n");
                return 1;
            }
            vec_push(g_config.include_paths, argv[++i]);
        } else if (strncmp(argv[i], "-I", 2) == 0) {
            vec_push(g_config.include_paths, argv[i] + 2);
        } else if (strcmp(argv[i], "-D") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "ccia: error: missing argument to '-D'\n");
                return 1;
            }
            vec_push(g_config.defines, argv[++i]);
        } else if (strncmp(argv[i], "-D", 2) == 0) {
            vec_push(g_config.defines, argv[i] + 2);
        } else if (strncmp(argv[i], "-l", 2) == 0 || strncmp(argv[i], "-L", 2) == 0 ||
                   strncmp(argv[i], "-Wl,", 4) == 0 || strcmp(argv[i], "-static") == 0 ||
                   strcmp(argv[i], "-rdynamic") == 0) {
            vec_push(g_config.link_objs, argv[i]);
        } else if (argv[i][0] == '-') {
            /* unrecognized compiler flag - ignore */
        } else {
            int len = (int)strlen(argv[i]);
            if ((len > 2 && strcmp(argv[i] + len - 2, ".o") == 0) ||
                (len > 2 && strcmp(argv[i] + len - 2, ".a") == 0) ||
                (len > 3 && strcmp(argv[i] + len - 3, ".so") == 0)) {
                vec_push(g_config.link_objs, argv[i]);
            } else if (!g_config.input_file) {
                g_config.input_file = argv[i];
            } else {
                fprintf(stderr, "ccia: error: multiple input files are not supported\n");
                return 1;
            }
        }
    }

    if (!g_config.input_file) {
        fprintf(stderr, "ccia: fatal error: no input files\n");
        return 1;
    }

    /* Set up preprocessor */
    cpp = cpp_new();
    for (i = 0; i < g_config.include_paths->size; i++) {
        cpp_add_include_path(cpp, (char *)vec_get(g_config.include_paths, i));
    }
    for (i = 0; i < g_config.defines->size; i++) {
        char *def = (char *)vec_get(g_config.defines, i);
        char *eq = strchr(def, '=');
        if (eq) {
            char name[256];
            int nlen = (int)(eq - def);
            strncpy(name, def, nlen);
            name[nlen] = '\0';
            cpp_define_macro(cpp, name, eq + 1);
        } else {
            cpp_define_macro(cpp, def, "1");
        }
    }

    source = read_file(g_config.input_file);
    toks = cpp_process(cpp, source, g_config.input_file);

    /* Handle -E (preprocess only) */
    if (g_config.preprocess_only) {
        FILE *out = stdout;
        Token *t = toks;
        int last_line = 1;
        if (g_config.output_file) {
            out = fopen(g_config.output_file, "w");
            if (!out) {
                fprintf(stderr, "ccia: cannot open output file '%s'\n", g_config.output_file);
                return 1;
            }
        }
        while (t && t->kind != TOK_EOF) {
            while (last_line < t->line) {
                fprintf(out, "\n");
                last_line++;
            }
            if (t->str) fprintf(out, "%s ", t->str);
            else fprintf(out, "%s ", token_kind_str(t->kind));
            t = t->next;
        }
        fprintf(out, "\n");
        if (out != stdout) fclose(out);
        return 0;
    }

    /* Parse AST */
    parser = parser_new(toks);
    ast = parser_parse(parser);

    /* Determine assembly output filename */
    if (g_config.compile_only) {
        if (g_config.output_file) {
            asm_file = c90_strdup(g_config.output_file);
        } else {
            asm_file = replace_extension(g_config.input_file, ".s");
        }
    } else {
#ifdef __OKSINIX__
        asm_file = replace_extension(g_config.input_file, ".ts");
#else
        asm_file = replace_extension(g_config.input_file, ".tmp.s");
#endif
        need_cleanup_asm = 1;
    }

    asm_out = fopen(asm_file, "w");
    if (!asm_out) {
        fprintf(stderr, "ccia: cannot open output assembly file '%s'\n", asm_file);
        return 1;
    }

    /* Emit code */
    {
        CodeGen *gen = codegen_new(asm_out, ast);
        codegen_generate(gen);
    }
    fclose(asm_out);

    if (g_config.compile_only) {
        return 0;
    }

    /* Handle assembling / linking */
    if (g_config.assemble_only) {
        char cmd[2048];
        char *obj_file;
        if (g_config.output_file) {
            obj_file = g_config.output_file;
        } else {
            const char *base_name = g_config.input_file;
            const char *slash = strrchr(base_name, '/');
            if (slash) base_name = slash + 1;
            obj_file = replace_extension(base_name, ".o");
        }
#ifdef __OKSINIX__
        {
            char as_path[512];
            const char *as_bin = find_oksinix_tool(argv[0], "/mnt/AS.ELF", "as.elf", "as", as_path, sizeof(as_path));
            sprintf(cmd, "%s -o %s %s", as_bin, obj_file, asm_file);
        }
#elif defined(TARGET_RISCV32)
        sprintf(cmd, "clang --target=riscv32-unknown-linux-gnu -march=rv32i -mabi=ilp32 -c -o %s %s", obj_file, asm_file);
#elif defined(TARGET_I386)
        sprintf(cmd, "clang -m32 -c -o %s %s", obj_file, asm_file);
#else
        sprintf(cmd, "clang -c -o %s %s", obj_file, asm_file);
#endif
        if (system(cmd) != 0) {
            fprintf(stderr, "ccia: assembler failed\n");
            if (need_cleanup_asm) remove(asm_file);
            return 1;
        }
        if (need_cleanup_asm) remove(asm_file);
        return 0;
    }

    /* Full executable compilation and linking */
    {
        char cmd[8192];
        char extra_objs[4096];
        char *exe_file = g_config.output_file ? g_config.output_file : "a.out";
#ifndef __OKSINIX__
        char *sf_obj = get_softfloat_obj(argv[0]);
#endif

        extra_objs[0] = '\0';
        for (i = 0; i < g_config.link_objs->size; i++) {
            char *arg = (char *)vec_get(g_config.link_objs, i);
#ifdef TARGET_I386
            if (strcmp(arg, "-lm") == 0 || strcmp(arg, "-lc") == 0 || strcmp(arg, "-static") == 0) {
                continue;
            }
#endif
            strcat(extra_objs, " ");
            strcat(extra_objs, arg);
        }

#ifdef __OKSINIX__
        {
            char as_path[512];
            char ld_path[512];
            const char *as_bin = find_oksinix_tool(argv[0], "/mnt/AS.ELF", "as.elf", "as", as_path, sizeof(as_path));
            const char *ld_bin = find_oksinix_tool(argv[0], "/mnt/LD.ELF", "ld.elf", "ld", ld_path, sizeof(ld_path));
            char *tmp_obj = replace_extension(g_config.input_file, ".to");
            sprintf(cmd, "%s -o %s %s", as_bin, tmp_obj, asm_file);
            if (system(cmd) != 0) {
                fprintf(stderr, "ccia: assembler failed\n");
                if (need_cleanup_asm) remove(asm_file);
                return 1;
            }
            {
                char libc_path[512];
                const char *libc_flag = "";
                if (find_oksinix_tool(argv[0], "/mnt/LIBC.A", "libc.a", NULL, libc_path, sizeof(libc_path)) != NULL) {
                    libc_flag = " -lc";
                }
                sprintf(cmd, "%s -o %s %s%s%s", ld_bin, exe_file, tmp_obj, extra_objs, libc_flag);
            }
            if (system(cmd) != 0) {
                fprintf(stderr, "ccia: linking failed\n");
                remove(tmp_obj);
                if (need_cleanup_asm) remove(asm_file);
                return 1;
            }
            remove(tmp_obj);
        }
#elif defined(TARGET_RISCV32)
        {
            char *rt_obj = get_runtime_obj(argv[0]);
            sprintf(cmd, "clang --target=riscv32-unknown-linux-gnu -march=rv32i -mabi=ilp32 -fuse-ld=lld -nostdlib -static -o %s %s %s %s %s",
                    exe_file, asm_file, sf_obj, rt_obj, extra_objs);
            if (system(cmd) != 0) {
                fprintf(stderr, "ccia: linking failed\n");
                if (need_cleanup_asm) remove(asm_file);
                return 1;
            }
        }
#elif defined(TARGET_I386)
        {
            char *rt_obj = get_runtime_obj(argv[0]);
            sprintf(cmd, "clang -m32 -nostdlib -Wl,-static,-pie,--no-dynamic-linker -o %s %s %s %s %s",
                    exe_file, asm_file, extra_objs, sf_obj, rt_obj);
            if (system(cmd) != 0) {
                fprintf(stderr, "ccia: linking failed\n");
                if (need_cleanup_asm) remove(asm_file);
                return 1;
            }
        }
#else
        sprintf(cmd, "clang -no-pie -o %s %s %s %s -lm", exe_file, asm_file, sf_obj, extra_objs);
        if (system(cmd) != 0) {
            /* Try without -no-pie */
            sprintf(cmd, "clang -o %s %s %s %s -lm", exe_file, asm_file, sf_obj, extra_objs);
            if (system(cmd) != 0) {
                fprintf(stderr, "ccia: linking failed\n");
                if (need_cleanup_asm) remove(asm_file);
                return 1;
            }
        }
#endif
        if (need_cleanup_asm) remove(asm_file);
    }

    return 0;
}
