 
#ifndef SIBC_CC_H
#define SIBC_CC_H

#include <stddef.h>
#include <stdint.h>

/* =========================================================================
 * Слой ввода-вывода (реализуется в io_host.c и io_sib.c)
 * ========================================================================= */
void     io_puts(const char *s);
void     io_putc(char c);
void     io_put_int(long v);
void     io_put_hex(uint64_t v, int digits);

/* Арена памяти (сбрасывается целиком после компиляции) */
void     arena_init(void);
void    *arena_alloc(size_t size, size_t align);
void     arena_reset(void);
size_t   arena_used(void);

/* Файлы */
char    *io_read_file(const char *path, size_t *out_len);
int      io_write_file(const char *path, const void *data, size_t len);

/* =========================================================================
 * Встроенный виртуальный заголовок sibc.h
 * ========================================================================= */
extern const char SIBC_BUILTIN_HEADER[];

/* =========================================================================
 * Диагностика и общие константы
 * ========================================================================= */
#define MAX_IDENT_LEN    31
#define MAX_ERRORS       5
#define MAX_BLOCK_DEPTH  32
#define MAX_SWITCH_CASES 256
#define MAX_INCLUDE_DEPTH 8

typedef struct {
    int err_count;
    int dump_symbols; /* -L */
    int dump_asm;     /* -S (только хост) */
} cc_state_t;

extern cc_state_t CC;

void cc_error(int line, int col, const char *fmt, ...);
int  cc_has_errors(void);

/* =========================================================================
 * Препроцессор и лексер (lex.c)
 * ========================================================================= */
typedef enum {
    TOK_EOF = 0,
    TOK_IDENT = 256,
    TOK_NUM,
    TOK_STR,
    TOK_CHAR,

    /* Ключевые слова */
    TOK_VOID, TOK_CHAR_KW, TOK_SHORT, TOK_INT, TOK_LONG,
    TOK_SIGNED, TOK_UNSIGNED, TOK_CONST, TOK_VOLATILE, TOK_STATIC, TOK_EXTERN,
    TOK_STRUCT, TOK_UNION, TOK_ENUM, TOK_TYPEDEF, TOK_SIZEOF,
    TOK_IF, TOK_ELSE, TOK_WHILE, TOK_DO, TOK_FOR,
    TOK_SWITCH, TOK_CASE, TOK_DEFAULT,
    TOK_BREAK, TOK_CONTINUE, TOK_RETURN, TOK_GOTO,

    /* Многосимвольные операторы */
    TOK_ARROW,      /* -> */
    TOK_INC,        /* ++ */
    TOK_DEC,        /* -- */
    TOK_SHL,        /* << */
    TOK_SHR,        /* >> */
    TOK_LE,         /* <= */
    TOK_GE,         /* >= */
    TOK_EQ,         /* == */
    TOK_NE,         /* != */
    TOK_AND_AND,    /* && */
    TOK_OR_OR,      /* || */
    TOK_ADD_ASSIGN, /* += */
    TOK_SUB_ASSIGN, /* -= */
    TOK_MUL_ASSIGN, /* *= */
    TOK_DIV_ASSIGN, /* /= */
    TOK_MOD_ASSIGN, /* %= */
    TOK_AND_ASSIGN, /* &= */
    TOK_OR_ASSIGN,  /* |= */
    TOK_XOR_ASSIGN, /* ^= */
    TOK_SHL_ASSIGN, /* <<= */
    TOK_SHR_ASSIGN, /* >>= */
    TOK_ELLIPSIS,   /* ... */

    /* Односимвольные токены передаются своим ASCII-кодом ('+', ';', '{', и т.д.) */
    TOK_ASCII_MAX = 127
} tok_kind_t;

typedef struct {
    int         kind;
    int         line;
    int         col;
    char        ident[MAX_IDENT_LEN + 1];
    uint64_t    ival;
    int         is_unsigned;
    int         is_long;
    const char *str_val; /* для TOK_STR (с учётом склейки соседних литералов) */
    size_t      str_len; /* длина с учётом '\0' в конце */
} token_t;

void lex_init(const char *src, size_t len, const char *filename);
void lex_next(void);
const token_t *lex_peek(void);
int  lex_accept(int kind);
int  lex_expect(int kind, const char *msg);

/* =========================================================================
 * Система типов LP64 (type.c)
 * ========================================================================= */
typedef enum {
    TY_VOID,
    TY_CHAR,
    TY_UCHAR,
    TY_SHORT,
    TY_USHORT,
    TY_INT,
    TY_UINT,
    TY_LONG,
    TY_ULONG,
    TY_PTR,
    TY_ARRAY,
    TY_STRUCT,
    TY_UNION,
    TY_FUNC
} type_kind_t;

typedef struct type_s type_t;
typedef struct member_s member_t;

struct member_s {
    char      name[MAX_IDENT_LEN + 1];
    type_t   *type;
    int       offset;
    member_t *next;
};

struct type_s {
    type_kind_t kind;
    int         size;
    int         align;
    int         is_unsigned;

    /* Для TY_PTR и TY_ARRAY */
    type_t     *base;
    int         array_len; /* -1 для неизвестного размера [] */

    /* Для TY_STRUCT / TY_UNION */
    char        tag[MAX_IDENT_LEN + 1];
    member_t   *members;
    int         is_complete;

    /* Для TY_FUNC */
    type_t     *ret_type;
    member_t   *params;
    int         param_count;
    int         is_variadic;
};

extern type_t *ty_void;
extern type_t *ty_char;
extern type_t *ty_uchar;
extern type_t *ty_short;
extern type_t *ty_ushort;
extern type_t *ty_int;
extern type_t *ty_uint;
extern type_t *ty_long;
extern type_t *ty_ulong;

void    types_init(void);
type_t *type_ptr(type_t *base);
type_t *type_array(type_t *base, int len);
type_t *type_struct(const char *tag, int is_union);
type_t *type_func(type_t *ret, member_t *params, int param_count, int is_variadic);
int     type_is_integer(const type_t *t);
int     type_is_scalar(const type_t *t);
type_t *type_common(type_t *a, type_t *b);
type_t *type_decay(type_t *t);
member_t *type_find_member(type_t *t, const char *name);

/* =========================================================================
 * Таблица символов (type.c)
 * ========================================================================= */
typedef enum {
    SYM_VAR,
    SYM_FUNC,
    SYM_TYPEDEF,
    SYM_ENUM_CONST
} sym_kind_t;

typedef struct sym_s {
    char          name[MAX_IDENT_LEN + 1];
    sym_kind_t    kind;
    type_t       *type;
    int           scope_depth;
    int           is_global;
    int           is_static;
    int           is_defined;
    int           offset;      /* для локальных: смещение от fp (s0), для глобальных: адрес/метка */
    uint32_t      section_off; /* смещение в .text / .data / .bss / .rodata */
    int           sec_id;      /* 0=.text, 1=.rodata, 2=.data, 3=.bss */
    int64_t       enum_val;
    int           patch_head;  /* голова цепочки forward-вызовов/адресов */
    struct sym_s *next;
} sym_t;

void   sym_init(void);
void   scope_enter(void);
void   scope_leave(void);
int    scope_depth(void);
sym_t *sym_add(const char *name, sym_kind_t kind, type_t *type);
sym_t *sym_find(const char *name);
sym_t *sym_find_current(const char *name);
void   sym_dump_all(void);

/* =========================================================================
 * Кодогенератор RV64IM и секции (rv64.c)
 * ========================================================================= */
#define IMG_BASE_ADDR 0x40100000ULL

enum {
    SEC_TEXT   = 0,
    SEC_RODATA = 1,
    SEC_DATA   = 2,
    SEC_BSS    = 3
};

/* Номера регистров RISC-V */
enum {
    RV_ZERO = 0, RV_RA = 1, RV_SP = 2, RV_GP = 3, RV_TP = 4,
    RV_T0 = 5, RV_T1 = 6, RV_T2 = 7,
    RV_S0 = 8, RV_S1 = 9,
    RV_A0 = 10, RV_A1 = 11, RV_A2 = 12, RV_A3 = 13,
    RV_A4 = 14, RV_A5 = 15, RV_A6 = 16, RV_A7 = 17,
    RV_S2 = 18, RV_S3 = 19, RV_S4 = 20, RV_S5 = 21,
    RV_S6 = 22, RV_S7 = 23, RV_S8 = 24, RV_S9 = 25,
    RV_S10 = 26, RV_S11 = 27,
    RV_T3 = 28, RV_T4 = 29, RV_T5 = 30, RV_T6 = 31
};

void     rv_init(void);
uint32_t rv_text_pos(void);
void     rv_emit32(uint32_t inst);

/* Метки и фикс-апы в .text */
int      rv_new_label(void);
void     rv_bind_label(int label_id);
void     rv_emit_j(int label_id);
void     rv_emit_beq(int rs1, int rs2, int label_id);
void     rv_emit_bne(int rs1, int rs2, int label_id);
void     rv_emit_blt(int rs1, int rs2, int label_id);
void     rv_emit_bge(int rs1, int rs2, int label_id);
void     rv_emit_bltu(int rs1, int rs2, int label_id);
void     rv_emit_bgeu(int rs1, int rs2, int label_id);

/* Вызовы функций и адреса символов (с поддержкой forward-ссылок) */
void     rv_emit_call_sym(sym_t *sym);
void     rv_emit_addr_sym(int rd, sym_t *sym);
void     rv_resolve_sym(sym_t *sym);

/* Работа с данными (.rodata, .data, .bss) */
uint32_t rv_add_rodata(const void *data, uint32_t len, uint32_t align);
uint32_t rv_alloc_data(uint32_t len, uint32_t align);
void     rv_write_data(uint32_t off, const void *src, uint32_t len);
uint32_t rv_alloc_bss(uint32_t len, uint32_t align);
void     rv_emit_addr_sec(int rd, int sec_id, uint32_t sec_off);

/* Базовые инструкции RV64IM */
void rv_addi(int rd, int rs1, int imm);
void rv_addiw(int rd, int rs1, int imm);
void rv_add(int rd, int rs1, int rs2);
void rv_addw(int rd, int rs1, int rs2);
void rv_sub(int rd, int rs1, int rs2);
void rv_subw(int rd, int rs1, int rs2);
void rv_mul(int rd, int rs1, int rs2);
void rv_mulw(int rd, int rs1, int rs2);
void rv_div(int rd, int rs1, int rs2);
void rv_divu(int rd, int rs1, int rs2);
void rv_divw(int rd, int rs1, int rs2);
void rv_divuw(int rd, int rs1, int rs2);
void rv_rem(int rd, int rs1, int rs2);
void rv_remu(int rd, int rs1, int rs2);
void rv_remw(int rd, int rs1, int rs2);
void rv_remuw(int rd, int rs1, int rs2);

void rv_and(int rd, int rs1, int rs2);
void rv_andi(int rd, int rs1, int imm);
void rv_or(int rd, int rs1, int rs2);
void rv_ori(int rd, int rs1, int imm);
void rv_xor(int rd, int rs1, int rs2);
void rv_xori(int rd, int rs1, int imm);

void rv_sll(int rd, int rs1, int rs2);
void rv_slli(int rd, int rs1, int shamt);
void rv_sllw(int rd, int rs1, int rs2);
void rv_slliw(int rd, int rs1, int shamt);
void rv_srl(int rd, int rs1, int rs2);
void rv_srli(int rd, int rs1, int shamt);
void rv_srlw(int rd, int rs1, int rs2);
void rv_srliw(int rd, int rs1, int shamt);
void rv_sra(int rd, int rs1, int rs2);
void rv_srai(int rd, int rs1, int shamt);
void rv_sraw(int rd, int rs1, int rs2);
void rv_sraiw(int rd, int rs1, int shamt);

void rv_slt(int rd, int rs1, int rs2);
void rv_slti(int rd, int rs1, int imm);
void rv_sltu(int rd, int rs1, int rs2);
void rv_sltiu(int rd, int rs1, int imm);

void rv_lui(int rd, uint32_t imm20);
void rv_auipc(int rd, uint32_t imm20);
void rv_jalr(int rd, int rs1, int imm);
void rv_li(int rd, int64_t val);
void rv_mv(int rd, int rs);
/* Загрузка / сохранение в память (поддерживает любые 32-битные смещения) */
void rv_load(int rd, int base, int offset, int size, int is_unsigned);
void rv_store(int rs, int base, int offset, int size);
/* Стековые помощники для вычисления выражений (a0 <-> стек) */
void rv_push_a0(void);
void rv_pop_a1(void);
void rv_pop_reg(int rd);
/* Финализация и сборка .BIN с заголовком SIB0 */
int  rv_finish_and_write(const char *out_path, const char *lst_path, uint32_t *out_file_size);
/* =========================================================================
• Парсер выражений и операторов (expr.c, stmt.c)
• ========================================================================= */
typedef struct {
type_t  *type;
int      is_lvalue;
int      is_const;
int64_t  cval;
} expr_val_t;
expr_val_t parse_expr(void);
expr_val_t parse_assign_expr(void);
int64_t    parse_const_expr(void);
void       cast_a0(type_t *from, type_t *to);
int alloc_local(int size, int align);
void parse_translation_unit(void);
#endif /* SIBC_CC_H */
