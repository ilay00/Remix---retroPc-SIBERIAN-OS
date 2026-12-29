 #include "sibc_cc.h"
#include <string.h>

type_t *ty_void;
type_t *ty_char;
type_t *ty_uchar;
type_t *ty_short;
type_t *ty_ushort;
type_t *ty_int;
type_t *ty_uint;
type_t *ty_long;
type_t *ty_ulong;

#define MAX_STRUCT_TAGS 256
static type_t *tag_table[MAX_STRUCT_TAGS];
static int     tag_count;

static sym_t  *sym_head;
static sym_t  *sym_tail;
static int     cur_scope;

static type_t *make_prim(type_kind_t kind, int size, int align, int is_unsigned) {
    type_t *t = (type_t *)arena_alloc(sizeof(type_t), 8);
    t->kind        = kind;
    t->size        = size;
    t->align       = align;
    t->is_unsigned = is_unsigned;
    t->is_complete = (kind != TY_VOID);
    return t;
}

void types_init(void) {
    ty_void   = make_prim(TY_VOID,   0, 1, 0);
    ty_char   = make_prim(TY_CHAR,   1, 1, 0);
    ty_uchar  = make_prim(TY_UCHAR,  1, 1, 1);
    ty_short  = make_prim(TY_SHORT,  2, 2, 0);
    ty_ushort = make_prim(TY_USHORT, 2, 2, 1);
    ty_int    = make_prim(TY_INT,    4, 4, 0);
    ty_uint   = make_prim(TY_UINT,   4, 4, 1);
    ty_long   = make_prim(TY_LONG,   8, 8, 0);
    ty_ulong  = make_prim(TY_ULONG,  8, 8, 1);
    tag_count = 0;
}

type_t *type_ptr(type_t *base) {
    type_t *t = (type_t *)arena_alloc(sizeof(type_t), 8);
    t->kind        = TY_PTR;
    t->size        = 8;
    t->align       = 8;
    t->is_unsigned = 1;
    t->base        = base;
    t->is_complete = 1;
    return t;
}

type_t *type_array(type_t *base, int len) {
    type_t *t = (type_t *)arena_alloc(sizeof(type_t), 8);
    t->kind        = TY_ARRAY;
    t->base        = base;
    t->array_len   = len;
    t->align       = base->align;
    t->size        = (len >= 0) ? (base->size * len) : 0;
    t->is_complete = (len >= 0);
    return t;
}

type_t *type_struct(const char *tag, int is_union) {
    if (tag && tag[0]) {
        for (int i = tag_count - 1; i >= 0; i--) {
            if (strcmp(tag_table[i]->tag, tag) == 0) {
                return tag_table[i];
            }
        }
    }
    type_t *t = (type_t *)arena_alloc(sizeof(type_t), 8);
    t->kind  = is_union ? TY_UNION : TY_STRUCT;
    t->align = 1;
    if (tag && tag[0]) {
        strncpy(t->tag, tag, MAX_IDENT_LEN);
        t->tag[MAX_IDENT_LEN] = '\0';
        if (tag_count < MAX_STRUCT_TAGS) {
            tag_table[tag_count++] = t;
        }
    }
    return t;
}

type_t *type_func(type_t *ret, member_t *params, int param_count, int is_variadic) {
    type_t *t = (type_t *)arena_alloc(sizeof(type_t), 8);
    t->kind        = TY_FUNC;
    t->size        = 8;
    t->align       = 8;
    t->ret_type    = ret;
    t->params      = params;
    t->param_count = param_count;
    t->is_variadic = is_variadic;
    t->is_complete = 1;
    return t;
}

int type_is_integer(const type_t *t) {
    return t->kind >= TY_CHAR && t->kind <= TY_ULONG;
}

int type_is_scalar(const type_t *t) {
    return type_is_integer(t) || t->kind == TY_PTR || t->kind == TY_FUNC;
}

type_t *type_decay(type_t *t) {
    if (t->kind == TY_ARRAY) return type_ptr(t->base);
    if (t->kind == TY_FUNC)  return type_ptr(t);
    return t;
}

/* Обычные арифметические преобразования C99 (целочисленное повышение + ранг) */
type_t *type_common(type_t *a, type_t *b) {
    if (a->kind == TY_PTR) return a;
    if (b->kind == TY_PTR) return b;

    /* Целочисленное повышение до int */
    if (a->size < 4) a = ty_int;
    if (b->size < 4) b = ty_int;

    if (a->kind == b->kind) return a;

    /* Если один из типов 64-битный (long / ulong) */
    if (a->size == 8 || b->size == 8) {
        if (a->kind == TY_ULONG || b->kind == TY_ULONG) return ty_ulong;
        return ty_long;
    }

    /* Оба 32-битные: int и uint -> uint */
    if (a->is_unsigned || b->is_unsigned) return ty_uint;
    return ty_int;
}

member_t *type_find_member(type_t *t, const char *name) {
    if (t->kind != TY_STRUCT && t->kind != TY_UNION) return NULL;
    for (member_t *m = t->members; m; m = m->next) {
        if (strcmp(m->name, name) == 0) return m;
    }
    return NULL;
}

/* =========================================================================
 * Таблица символов
 * ========================================================================= */
void sym_init(void) {
    sym_head  = NULL;
    sym_tail  = NULL;
    cur_scope = 0;
}

void scope_enter(void) {
    cur_scope++;
}

void scope_leave(void) {
    if (cur_scope > 0) cur_scope--;
}

int scope_depth(void) {
    return cur_scope;
}

sym_t *sym_add(const char *name, sym_kind_t kind, type_t *type) {
    sym_t *s = (sym_t *)arena_alloc(sizeof(sym_t), 8);
    strncpy(s->name, name, MAX_IDENT_LEN);
    s->name[MAX_IDENT_LEN] = '\0';
    s->kind        = kind;
    s->type        = type;
    s->scope_depth = cur_scope;
    s->is_global   = (cur_scope == 0);
    s->patch_head  = -1;

    /* Добавляем в голову для быстрого поиска с учётом затенения областей видимости */
    s->next = sym_head;
    sym_head = s;
    if (!sym_tail) sym_tail = s;
    return s;
}

sym_t *sym_find(const char *name) {
    for (sym_t *s = sym_head; s; s = s->next) {
        if (s->scope_depth <= cur_scope && strcmp(s->name, name) == 0) {
            return s;
        }
    }
    return NULL;
}

sym_t *sym_find_current(const char *name) {
    for (sym_t *s = sym_head; s; s = s->next) {
        if (s->scope_depth < cur_scope) break;
        if (s->scope_depth == cur_scope && strcmp(s->name, name) == 0) {
            return s;
        }
    }
    return NULL;
}

void sym_dump_all(void) {
    for (sym_t *s = sym_head; s; s = s->next) {
        if (s->scope_depth != 0) continue;
        if (s->kind != SYM_FUNC && s->kind != SYM_VAR) continue;
        io_puts(s->kind == SYM_FUNC ? "FUNC " : "VAR  ");
        io_put_hex(IMG_BASE_ADDR + s->section_off, 8);
        io_putc(' ');
        io_puts(s->name);
        io_putc('\n');
    }
}
