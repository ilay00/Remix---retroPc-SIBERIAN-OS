 #include "sibc_cc.h"
#include <stdarg.h>
#include <string.h>

cc_state_t CC;

// Простой форматтер ошибок без зависимости от stdio (работает и на плате, и на Linux)
void cc_error(int line, int col, const char *fmt, ...) {
    if (CC.err_count >= MAX_ERRORS) return;
    CC.err_count++;

    io_puts("ERR ");
    io_put_int(line);
    io_putc(':');
    io_put_int(col);
    io_putc(' ');

    va_list ap;
    va_start(ap, fmt);
    for (const char *p = fmt; *p; p++) {
        if (*p == '%' && *(p + 1) == 's') {
            const char *s = va_arg(ap, const char *);
            io_puts(s ? s : "");
            p++;
        } else if (*p == '%' && *(p + 1) == 'd') {
            int d = va_arg(ap, int);
            io_put_int(d);
            p++;
        } else {
            io_putc(*p);
        }
    }
    va_end(ap);
    io_putc('\n');
}

int cc_has_errors(void) {
    return CC.err_count > 0;
}

// Формирование имени выходного файла NAME.C -> NAME.BIN (верхний регистр 8.3 для платы)
static void make_out_name(const char *in_path, char *out_buf, size_t max_len, const char *ext) {
    // Находим имя файла без каталога
    const char *base = in_path;
    for (const char *p = in_path; *p; p++) {
        if (*p == '/' || *p == 0x5C) base = p + 1;
    }
    size_t i = 0;
    while (base[i] && base[i] != '.' && i + 6 < max_len) {
        char c = base[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        out_buf[i] = c;
        i++;
    }
    size_t j = 0;
    while (ext[j] && i + 1 < max_len) {
        out_buf[i++] = ext[j++];
    }
    out_buf[i] = '\0';
}

static int compile_file(const char *in_path, const char *out_path, const char *lst_path) {
    memset(&CC, 0, sizeof(CC));
    arena_init();

    size_t src_len = 0;
    char *src = io_read_file(in_path, &src_len);
    if (!src) {
        cc_error(0, 0, "CANNOT OPEN INPUT: %s", in_path);
        return 3;
    }

    types_init();
    sym_init();
    rv_init();
    lex_init(src, src_len, in_path);

    parse_translation_unit();

    if (cc_has_errors()) {
        return 3;
    }

    uint32_t out_size = 0;
    if (rv_finish_and_write(out_path, lst_path, &out_size) != 0) {
        return 3;
    }

    if (CC.dump_symbols) {
        sym_dump_all();
    }

    io_puts("OK ");
    io_puts(out_path);
    io_putc(' ');
    io_put_int((long)out_size);
    io_puts(" BYTES\n");
    return 0;
}
#ifdef __riscv
#include "siberian_api.h"
extern const siberian_api_t *g_sib_api;

int app_main(const siberian_api_t *api, const char *args) {
    g_sib_api = api;

    char *in_file  = (char *)0x41F00000ULL;
    char *out_file = (char *)0x41F00100ULL;
    char *tok      = (char *)0x41F00200ULL;
    *in_file  = '\0';
    *out_file = '\0';
    int dump_sym = 0;

    const char *p = args ? args : "";
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        int k = 0;
        while (*p && *p != ' ' && *p != '\t') {
            if (k < 250) tok[k++] = *p;
            p++;
        }
        tok[k] = '\0';
        if (strcmp(tok, "-L") == 0 || strcmp(tok, "-l") == 0) {
            dump_sym = 1;
        } else if (*in_file == '\0') {
            strncpy(in_file, tok, 250);
            in_file[250] = '\0';
        } else if (*out_file == '\0') {
            strncpy(out_file, tok, 250);
            out_file[250] = '\0';
        }
    }

    if (*in_file == '\0') {
        io_puts("USAGE: CC [-L] FILE.C [OUT.BIN]\n");
        return 3;
    }

    if (*out_file == '\0') {
        make_out_name(in_file, out_file, 250, ".BIN");
    }

    int rc = compile_file(in_file, out_file, NULL);
    if (dump_sym && rc == 0) {
        sym_dump_all();
    }
    return rc;
}
#else
int main(int argc, char **argv) {
    const char *in_file  = NULL;
    const char *out_file = NULL;
    int dump_sym = 0;
    int dump_asm = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-L") == 0) dump_sym = 1;
        else if (strcmp(argv[i], "-S") == 0) dump_asm = 1;
        else if (!in_file)  in_file  = argv[i];
        else if (!out_file) out_file = argv[i];
    }

    if (!in_file) {
        io_puts("USAGE: cc [-L] [-S] file.c [out.bin]\n");
        return 3;
    }

    char *auto_out = (char *)0x0;
    char auto_out_buf[256];
    char auto_lst_buf[256];
    (void)auto_out;
    if (!out_file) {
        make_out_name(in_file, auto_out_buf, sizeof(auto_out_buf), ".bin");
        out_file = auto_out_buf;
    }

    const char *lst_path = NULL;
    if (dump_asm) {
        make_out_name(in_file, auto_lst_buf, sizeof(auto_lst_buf), ".lst");
        lst_path = auto_lst_buf;
    }

    int rc = compile_file(in_file, out_file, lst_path);
    if (dump_sym && rc == 0) sym_dump_all();
    return rc;
}
#endif
