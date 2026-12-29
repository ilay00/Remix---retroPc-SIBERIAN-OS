#include "sibc_cc.h"
#include <string.h>

typedef type_t   *type_ptr_t;
typedef sym_t    *sym_ptr_t;
typedef member_t *member_ptr_t;

int is_type_start(void);
expr_val_t parse_rvalue_expr(void);
void rv_add_data_rodata_reloc(uint32_t data_off, uint32_t rodata_off);
void rv_patch_prologue(uint32_t pos, uint32_t w0, uint32_t w1, uint32_t w4);
void rv_patch_prologue_big(uint32_t pos, uint32_t end_pos, int aligned_big);

static type_ptr_t cur_func_ret;
static int        cur_ret_ptr_off;
static int        cur_func_epilogue_lbl;
static int        cur_local_bytes;

#define MAX_CTRL_DEPTH 32
typedef struct {
    int break_lbl;
    int cont_lbl;
} ctrl_ctx_t;

static ctrl_ctx_t ctrl_stack[MAX_CTRL_DEPTH];
static int        ctrl_sp;

#define MAX_GOTO_LABELS 128
typedef struct {
    char name[MAX_IDENT_LEN + 1];
    int  label_id;
    int  defined;
    int  line;
    int  col;
} goto_lbl_t;

static goto_lbl_t goto_labels[MAX_GOTO_LABELS];
static int        goto_count;

static int get_or_add_goto(const char *name, int line, int col) {
    for (int i = 0; i < goto_count; i++) {
        if (strcmp(goto_labels[i].name, name) == 0) return i;
    }
    if (goto_count >= MAX_GOTO_LABELS) {
        cc_error(line, col, "TOO MANY GOTO LABELS");
        return -1;
    }
    int idx = goto_count++;
    strncpy(goto_labels[idx].name, name, MAX_IDENT_LEN);
    goto_labels[idx].name[MAX_IDENT_LEN] = '\0';
    goto_labels[idx].label_id = rv_new_label();
    goto_labels[idx].defined  = 0;
    goto_labels[idx].line     = line;
    goto_labels[idx].col      = col;
    return idx;
}

static int find_continue_label(void) {
    for (int i = ctrl_sp - 1; i >= 0; i--) {
        if (ctrl_stack[i].cont_lbl >= 0) return ctrl_stack[i].cont_lbl;
    }
    return -1;
}

static int find_break_label(void) {
    if (ctrl_sp <= 0) return -1;
    return ctrl_stack[ctrl_sp - 1].break_lbl;
}

static void skip_to_sync(void) {
    while (lex_peek()->kind != TOK_EOF) {
        int k = lex_peek()->kind;
        if (k == 0x3B) { lex_next(); return; }
        if (k == 0x7D) { return; }
        lex_next();
    }
}

int alloc_local(int size, int align) {
    if (align < 1) align = 1;
    cur_local_bytes = (cur_local_bytes + align - 1) & ~(align - 1);
    cur_local_bytes += size;
    return -(16 + cur_local_bytes);
}

static type_ptr_t parse_base_type(int *out_is_static, int *out_is_extern, int *out_is_typedef);
static type_ptr_t parse_declarator(type_ptr_t base, char *out_name, member_ptr_t *out_params, int *out_pcount, int *out_var);

static void parse_struct_body(type_ptr_t st) {
    int is_union = (st->kind == TY_UNION);
    member_ptr_t head = NULL;
    member_ptr_t tail = NULL;
    int offset = 0;
    int max_align = 1;
    int max_size = 0;

    while (lex_peek()->kind != 0x7D && lex_peek()->kind != TOK_EOF) {
        type_ptr_t mbase = parse_base_type(NULL, NULL, NULL);
        if (!mbase) { skip_to_sync(); continue; }

        while (1) {
            char mname[MAX_IDENT_LEN + 1];
            type_ptr_t mty = parse_declarator(mbase, mname, NULL, NULL, NULL);
            if (*mname == '\0') {
                cc_error(lex_peek()->line, lex_peek()->col, "EXPECTED MEMBER NAME");
            }

            int al = mty->align > 0 ? mty->align : 1;
            if (al > max_align) max_align = al;

            member_ptr_t mem = (member_ptr_t)arena_alloc(sizeof(member_t), 8);
            strncpy(mem->name, mname, MAX_IDENT_LEN);
            mem->name[MAX_IDENT_LEN] = '\0';
            mem->type = mty;

            if (is_union) {
                mem->offset = 0;
                if (mty->size > max_size) max_size = mty->size;
            } else {
                offset = (offset + al - 1) & ~(al - 1);
                mem->offset = offset;
                offset += mty->size;
            }

            if (!head) head = mem;
            else tail->next = mem;
            tail = mem;

            if (!lex_accept(0x2C)) break;
        }
        lex_expect(0x3B, "EXPECTED ;");
    }
    lex_expect(0x7D, "EXPECTED }");

    st->members = head;
    st->align   = max_align;
    int raw_sz  = is_union ? max_size : offset;
    st->size    = (raw_sz + max_align - 1) & ~(max_align - 1);
    st->is_complete = 1;
}

static void parse_enum_body(void) {
    int64_t val = 0;
    while (lex_peek()->kind != 0x7D && lex_peek()->kind != TOK_EOF) {
        const token_t *nt = lex_peek();
        if (nt->kind != TOK_IDENT) {
            cc_error(nt->line, nt->col, "EXPECTED ENUM IDENTIFIER");
            break;
        }
        char ename[MAX_IDENT_LEN + 1];
        strncpy(ename, nt->ident, MAX_IDENT_LEN);
        ename[MAX_IDENT_LEN] = '\0';
        lex_next();

        if (lex_accept(0x3D)) {
            val = parse_const_expr();
        }
        sym_ptr_t s = sym_add(ename, SYM_ENUM_CONST, ty_int);
        s->enum_val = val;
        s->is_defined = 1;
        val++;

        if (!lex_accept(0x2C)) break;
    }
    lex_expect(0x7D, "EXPECTED }");
}

static type_ptr_t parse_base_type(int *out_is_static, int *out_is_extern, int *out_is_typedef) {
    if (out_is_static)  *out_is_static  = 0;
    if (out_is_extern)  *out_is_extern  = 0;
    if (out_is_typedef) *out_is_typedef = 0;

    int seen_type = 0;
    int is_unsigned = 0;
    int is_long = 0;
    int is_short = 0;
    int is_char = 0;
    int is_void = 0;
    type_ptr_t custom = NULL;

    while (1) {
        int k = lex_peek()->kind;
        if (k == TOK_STATIC)   { if (out_is_static)  *out_is_static  = 1; lex_next(); continue; }
        if (k == TOK_EXTERN)   { if (out_is_extern)  *out_is_extern  = 1; lex_next(); continue; }
        if (k == TOK_TYPEDEF)  { if (out_is_typedef) *out_is_typedef = 1; lex_next(); continue; }
        if (k == TOK_CONST || k == TOK_VOLATILE) { lex_next(); continue; }

        if (k == TOK_UNSIGNED) { is_unsigned = 1; seen_type = 1; lex_next(); continue; }
        if (k == TOK_SIGNED)   { seen_type = 1; lex_next(); continue; }
        if (k == TOK_LONG)     { is_long++;       seen_type = 1; lex_next(); continue; }
        if (k == TOK_SHORT)    { is_short    = 1; seen_type = 1; lex_next(); continue; }
        if (k == TOK_CHAR_KW)  { is_char     = 1; seen_type = 1; lex_next(); continue; }
        if (k == TOK_INT)      { seen_type = 1; lex_next(); continue; }
        if (k == TOK_VOID)     { is_void     = 1; seen_type = 1; lex_next(); continue; }

        if ((k == TOK_STRUCT || k == TOK_UNION) && !seen_type) {
            int is_union = (k == TOK_UNION);
            lex_next();
            char tag[MAX_IDENT_LEN + 1];
            *tag = '\0';
            if (lex_peek()->kind == TOK_IDENT) {
                strncpy(tag, lex_peek()->ident, MAX_IDENT_LEN);
                tag[MAX_IDENT_LEN] = '\0';
                lex_next();
            }
            type_ptr_t st = type_struct(tag, is_union);
            if (lex_accept(0x7B)) {
                parse_struct_body(st);
            }
            return st;
        }

        if (k == TOK_ENUM && !seen_type) {
            lex_next();
            if (lex_peek()->kind == TOK_IDENT) lex_next();
            if (lex_accept(0x7B)) {
                parse_enum_body();
            }
            return ty_int;
        }

        if (k == TOK_IDENT && !seen_type) {
            sym_ptr_t s = sym_find(lex_peek()->ident);
            if (s && s->kind == SYM_TYPEDEF) {
                custom = s->type;
                seen_type = 1;
                lex_next();
                continue;
            }
        }
        break;
    }

    if (!seen_type) return NULL;
    if (custom)     return custom;
    if (is_void)    return ty_void;
    if (is_char)    return is_unsigned ? ty_uchar : ty_char;
    if (is_short)   return is_unsigned ? ty_ushort : ty_short;
    if (is_long)    return is_unsigned ? ty_ulong : ty_long;
    return is_unsigned ? ty_uint : ty_int;
}
static type_ptr_t parse_declarator(type_ptr_t base, char *out_name, member_ptr_t *out_params, int *out_pcount, int *out_var) {
    if (out_name)   *out_name   = '\0';
    if (out_params) *out_params = NULL;
    if (out_pcount) *out_pcount = 0;
    if (out_var)    *out_var    = 0;

    while (lex_accept(0x2A)) {
        while (lex_accept(TOK_CONST) || lex_accept(TOK_VOLATILE)) {}
        base = type_ptr(base);
    }

    int is_fn_ptr = 0;
    if (lex_accept(0x28)) {
        lex_expect(0x2A, "EXPECTED * IN FUNCTION POINTER");
        while (lex_accept(TOK_CONST) || lex_accept(TOK_VOLATILE)) {}
        if (lex_peek()->kind == TOK_IDENT) {
            if (out_name) {
                strncpy(out_name, lex_peek()->ident, MAX_IDENT_LEN);
                out_name[MAX_IDENT_LEN] = '\0';
            }
            lex_next();
        }
        lex_expect(0x29, "EXPECTED )");
        is_fn_ptr = 1;
    } else if (lex_peek()->kind == TOK_IDENT) {
        if (out_name) {
            strncpy(out_name, lex_peek()->ident, MAX_IDENT_LEN);
            out_name[MAX_IDENT_LEN] = '\0';
        }
        lex_next();
    }

    if (lex_accept(0x28)) {
        member_ptr_t phead = NULL;
        member_ptr_t ptail = NULL;
        int pcnt = 0;
        int is_var = 0;

        if (!lex_accept(0x29)) {
            if (lex_peek()->kind == TOK_VOID) {
                lex_next();
                if (lex_accept(0x29)) {
                    type_ptr_t ft = type_func(base, NULL, 0, 0);
                    return is_fn_ptr ? type_ptr(ft) : ft;
                }
                type_ptr_t pt = ty_void;
                char pname[MAX_IDENT_LEN + 1];
                pt = parse_declarator(pt, pname, NULL, NULL, NULL);
                member_ptr_t m = (member_ptr_t)arena_alloc(sizeof(member_t), 8);
                strncpy(m->name, pname, MAX_IDENT_LEN);
                m->name[MAX_IDENT_LEN] = '\0';
                m->type = type_decay(pt);
                phead = ptail = m;
                pcnt = 1;
                if (lex_accept(0x2C)) {
                    while (1) {
                        if (lex_accept(TOK_ELLIPSIS)) { is_var = 1; break; }
                        type_ptr_t pb = parse_base_type(NULL, NULL, NULL);
                        char pn[MAX_IDENT_LEN + 1];
                        type_ptr_t pty = parse_declarator(pb, pn, NULL, NULL, NULL);
                        member_ptr_t pm = (member_ptr_t)arena_alloc(sizeof(member_t), 8);
                        strncpy(pm->name, pn, MAX_IDENT_LEN);
                        pm->name[MAX_IDENT_LEN] = '\0';
                        pm->type = type_decay(pty);
                        ptail->next = pm;
                        ptail = pm;
                        pcnt++;
                        if (!lex_accept(0x2C)) break;
                    }
                }
                lex_expect(0x29, "EXPECTED )");
                if (out_params) *out_params = phead;
                if (out_pcount) *out_pcount = pcnt;
                if (out_var)    *out_var    = is_var;
                type_ptr_t ft = type_func(base, phead, pcnt, is_var);
                return is_fn_ptr ? type_ptr(ft) : ft;
            }

            while (1) {
                if (lex_accept(TOK_ELLIPSIS)) {
                    is_var = 1;
                    break;
                }
                type_ptr_t pb = parse_base_type(NULL, NULL, NULL);
                if (!pb) {
                    cc_error(lex_peek()->line, lex_peek()->col, "EXPECTED PARAMETER TYPE");
                    break;
                }
                char pname[MAX_IDENT_LEN + 1];
                type_ptr_t pty = parse_declarator(pb, pname, NULL, NULL, NULL);
                member_ptr_t m = (member_ptr_t)arena_alloc(sizeof(member_t), 8);
                strncpy(m->name, pname, MAX_IDENT_LEN);
                m->name[MAX_IDENT_LEN] = '\0';
                m->type = type_decay(pty);
                if (!phead) phead = m;
                else ptail->next = m;
                ptail = m;
                pcnt++;
                if (!lex_accept(0x2C)) break;
            }
            lex_expect(0x29, "EXPECTED )");
        }
        if (out_params) *out_params = phead;
        if (out_pcount) *out_pcount = pcnt;
        if (out_var)    *out_var    = is_var;
        type_ptr_t ft = type_func(base, phead, pcnt, is_var);
        return is_fn_ptr ? type_ptr(ft) : ft;
    }

    int *dims = (int *)arena_alloc(8 * sizeof(int), 4);
    int ndims = 0;
    while (lex_accept(0x5B)) {
        int len = -1;
        if (lex_peek()->kind != 0x5D) {
            len = (int)parse_const_expr();
        }
        lex_expect(0x5D, "EXPECTED ]");
        if (ndims < 8) dims[ndims++] = len;
    }
    for (int d = ndims - 1; d >= 0; d--) {
        base = type_array(base, dims[d]);
    }
    return base;
}

type_ptr_t parse_type_name(void) {
    type_ptr_t base = parse_base_type(NULL, NULL, NULL);
    if (!base) return ty_int;
    return parse_declarator(base, NULL, NULL, NULL, NULL);
}

static void fill_global_init(type_ptr_t ty, uint32_t data_off) {
    if (ty->kind == TY_ARRAY && ty->base->kind == TY_CHAR && lex_peek()->kind == TOK_STR) {
        const token_t *st = lex_peek();
        uint32_t copy_len = (uint32_t)st->str_len;
        if (ty->array_len >= 0 && copy_len > (uint32_t)ty->size) {
            copy_len = (uint32_t)ty->size;
        }
        rv_write_data(data_off, st->str_val, copy_len);
        lex_next();
        return;
    }

    if (lex_accept(0x7B)) {
        if (ty->kind == TY_ARRAY) {
            int idx = 0;
            while (lex_peek()->kind != 0x7D && lex_peek()->kind != TOK_EOF) {
                if (ty->array_len < 0 || idx < ty->array_len) {
                    fill_global_init(ty->base, data_off + (uint32_t)(idx * ty->base->size));
                } else {
                    parse_const_expr();
                }
                idx++;
                if (!lex_accept(0x2C)) break;
            }
            lex_expect(0x7D, "EXPECTED }");
            return;
        }
        if (ty->kind == TY_STRUCT || ty->kind == TY_UNION) {
            member_ptr_t m = ty->members;
            while (lex_peek()->kind != 0x7D && lex_peek()->kind != TOK_EOF) {
                if (m) {
                    fill_global_init(m->type, data_off + (uint32_t)m->offset);
                    m = m->next;
                } else {
                    parse_const_expr();
                }
                if (!lex_accept(0x2C)) break;
            }
            lex_expect(0x7D, "EXPECTED }");
            return;
        }
    }

        if (ty->kind == TY_PTR && ty->base->kind == TY_CHAR && lex_peek()->kind == TOK_STR) {
        const token_t *st = lex_peek();
        uint32_t ro_off = rv_add_rodata(st->str_val, (uint32_t)st->str_len, 1);
        lex_next();
        rv_add_data_rodata_reloc(data_off, ro_off);
        return;
    }


    int64_t val = parse_const_expr();
    if (ty->size == 1)      { uint8_t  v = (uint8_t)val;  rv_write_data(data_off, &v, 1); }
    else if (ty->size == 2) { uint16_t v = (uint16_t)val; rv_write_data(data_off, &v, 2); }
    else if (ty->size == 4) { uint32_t v = (uint32_t)val; rv_write_data(data_off, &v, 4); }
    else                    { uint64_t v = (uint64_t)val; rv_write_data(data_off, &v, 8); }
}

static void parse_stmt(void);

static void parse_local_decl(type_ptr_t base) {
    while (1) {
        char name[MAX_IDENT_LEN + 1];
        type_ptr_t ty = parse_declarator(base, name, NULL, NULL, NULL);
        if (*name == '\0') {
            cc_error(lex_peek()->line, lex_peek()->col, "EXPECTED VARIABLE NAME");
            skip_to_sync();
            return;
        }

        if (lex_accept(0x3D)) {
            if (ty->kind == TY_ARRAY && ty->base->kind == TY_CHAR && lex_peek()->kind == TOK_STR) {
                const token_t *st = lex_peek();
                if (ty->array_len < 0) ty = type_array(ty_char, (int)st->str_len);
                int off = alloc_local(ty->size, ty->align);
                sym_ptr_t s = sym_add(name, SYM_VAR, ty);
                s->offset = off;
                s->is_defined = 1;
                int copy_n = (int)st->str_len < ty->size ? (int)st->str_len : ty->size;
                for (int i = 0; i < copy_n; i++) {
                    rv_li(RV_T0, (uint8_t)st->str_val[i]);
                    rv_store(RV_T0, RV_S0, off + i, 1);
                }
                lex_next();
            } else if (lex_accept(0x7B)) {
                int off = alloc_local(ty->size > 0 ? ty->size : 8, ty->align);
                sym_ptr_t s = sym_add(name, SYM_VAR, ty);
                s->offset = off;
                s->is_defined = 1;
                for (int b = 0; b < ty->size; b++) {
                    rv_store(RV_ZERO, RV_S0, off + b, 1);
                }
                int idx = 0;
                member_ptr_t m = (ty->kind == TY_STRUCT || ty->kind == TY_UNION) ? ty->members : NULL;
                while (lex_peek()->kind != 0x7D && lex_peek()->kind != TOK_EOF) {
                                        expr_val_t iv = parse_assign_expr();
                    if (iv.is_lvalue && iv.type->kind != TY_ARRAY && iv.type->kind != TY_FUNC &&
                        iv.type->kind != TY_STRUCT && iv.type->kind != TY_UNION) {
                        rv_load(RV_A0, RV_A0, 0, iv.type->size, iv.type->is_unsigned);
                    }

                    if (ty->kind == TY_ARRAY) {
                        if (ty->array_len < 0 || idx < ty->array_len) {
                            cast_a0(iv.type, ty->base);
                            rv_store(RV_A0, RV_S0, off + idx * ty->base->size, ty->base->size);
                        }
                        idx++;
                    } else if (m) {
                        cast_a0(iv.type, m->type);
                        rv_store(RV_A0, RV_S0, off + m->offset, m->type->size);
                        m = m->next;
                    }
                    if (!lex_accept(0x2C)) break;
                }
                lex_expect(0x7D, "EXPECTED }");
            } else {
                int off = alloc_local(ty->size, ty->align);
                sym_ptr_t s = sym_add(name, SYM_VAR, ty);
s->offset = off;
s->is_defined = 1;
                expr_val_t iv = parse_assign_expr();
                if (iv.is_lvalue && iv.type->kind != TY_ARRAY && iv.type->kind != TY_FUNC &&
                    iv.type->kind != TY_STRUCT && iv.type->kind != TY_UNION) {
                    rv_load(RV_A0, RV_A0, 0, iv.type->size, iv.type->is_unsigned);
                }
                if (ty->kind == TY_STRUCT || ty->kind == TY_UNION) {
                    for (int b = 0; b < ty->size; b++) {
                        rv_load(RV_T0, RV_A0, b, 1, 1);
                        rv_store(RV_T0, RV_S0, off + b, 1);
                    }
                } else {
                    cast_a0(type_decay(iv.type), ty);
                    rv_store(RV_A0, RV_S0, off, ty->size);
                }

}
} else {
int off = alloc_local(ty->size > 0 ? ty->size : 8, ty->align);
sym_ptr_t s = sym_add(name, SYM_VAR, ty);
s->offset = off;
s->is_defined = 1;
}
if (!lex_accept(0x2C)) break;
}
lex_expect(0x3B, "EXPECTED ;");
}
static void parse_block(void) {
    lex_expect(0x7B, "EXPECTED {");
    scope_enter();
    while (lex_peek()->kind != 0x7D && lex_peek()->kind != TOK_EOF) {
        if (is_type_start() || lex_peek()->kind == TOK_STATIC || lex_peek()->kind == TOK_TYPEDEF) {
            int is_st = 0, is_ex = 0, is_td = 0;
            type_ptr_t base = parse_base_type(&is_st, &is_ex, &is_td);
            if (is_td) {
                char tname[MAX_IDENT_LEN + 1];
                type_ptr_t tty = parse_declarator(base, tname, NULL, NULL, NULL);
                sym_add(tname, SYM_TYPEDEF, tty);
                lex_expect(0x3B, "EXPECTED ;");
            } else {
                parse_local_decl(base);
            }
        } else {
            parse_stmt();
        }
    }
    scope_leave();
    lex_expect(0x7D, "EXPECTED }");
}

static void parse_stmt(void) {
    const token_t *t = lex_peek();

    if (t->kind == 0x7B) {
        parse_block();
        return;
    }

    if (lex_accept(0x3B)) {
        return;
    }

    if (lex_accept(TOK_IF)) {
        lex_expect(0x28, "EXPECTED (");
        parse_rvalue_expr();
        lex_expect(0x29, "EXPECTED )");
        int l_else = rv_new_label();
        int l_end  = rv_new_label();
        rv_emit_beq(RV_A0, RV_ZERO, l_else);
        parse_stmt();
        if (lex_accept(TOK_ELSE)) {
            rv_emit_j(l_end);
            rv_bind_label(l_else);
            parse_stmt();
            rv_bind_label(l_end);
        } else {
            rv_bind_label(l_else);
        }
        return;
    }

    if (lex_accept(TOK_WHILE)) {
        int l_cond = rv_new_label();
        int l_end  = rv_new_label();
        rv_bind_label(l_cond);
        lex_expect(0x28, "EXPECTED (");
        parse_rvalue_expr();
        lex_expect(0x29, "EXPECTED )");
        rv_emit_beq(RV_A0, RV_ZERO, l_end);

        if (ctrl_sp < MAX_CTRL_DEPTH) {
            ctrl_stack[ctrl_sp].break_lbl = l_end;
            ctrl_stack[ctrl_sp].cont_lbl  = l_cond;
            ctrl_sp++;
        }
        parse_stmt();
        if (ctrl_sp > 0) ctrl_sp--;
        rv_emit_j(l_cond);
        rv_bind_label(l_end);
        return;
    }

    if (lex_accept(TOK_DO)) {
        int l_body = rv_new_label();
        int l_cond = rv_new_label();
        int l_end  = rv_new_label();
        rv_bind_label(l_body);

        if (ctrl_sp < MAX_CTRL_DEPTH) {
            ctrl_stack[ctrl_sp].break_lbl = l_end;
            ctrl_stack[ctrl_sp].cont_lbl  = l_cond;
            ctrl_sp++;
        }
        parse_stmt();
        if (ctrl_sp > 0) ctrl_sp--;

        rv_bind_label(l_cond);
        lex_expect(TOK_WHILE, "EXPECTED WHILE");
        lex_expect(0x28, "EXPECTED (");
        parse_rvalue_expr();
        lex_expect(0x29, "EXPECTED )");
        lex_expect(0x3B, "EXPECTED ;");
        rv_emit_bne(RV_A0, RV_ZERO, l_body);
        rv_bind_label(l_end);
        return;
    }

    if (lex_accept(TOK_FOR)) {
        lex_expect(0x28, "EXPECTED (");
        scope_enter();
        if (!lex_accept(0x3B)) {
            if (is_type_start()) {
                type_ptr_t base = parse_base_type(NULL, NULL, NULL);
                parse_local_decl(base);
            } else {
                parse_expr();
                lex_expect(0x3B, "EXPECTED ;");
            }
        }

        int l_cond = rv_new_label();
        int l_step = rv_new_label();
        int l_body = rv_new_label();
        int l_end  = rv_new_label();

        rv_bind_label(l_cond);
        if (!lex_accept(0x3B)) {
            parse_rvalue_expr();
            lex_expect(0x3B, "EXPECTED ;");
            rv_emit_beq(RV_A0, RV_ZERO, l_end);
        }
        rv_emit_j(l_body);

        rv_bind_label(l_step);
        if (!lex_accept(0x29)) {
            parse_expr();
            lex_expect(0x29, "EXPECTED )");
        }
        rv_emit_j(l_cond);

        rv_bind_label(l_body);
        if (ctrl_sp < MAX_CTRL_DEPTH) {
            ctrl_stack[ctrl_sp].break_lbl = l_end;
            ctrl_stack[ctrl_sp].cont_lbl  = l_step;
            ctrl_sp++;
        }
        parse_stmt();
        if (ctrl_sp > 0) ctrl_sp--;
        rv_emit_j(l_step);
        rv_bind_label(l_end);
        scope_leave();
        return;
    }

    if (lex_accept(TOK_SWITCH)) {
        lex_expect(0x28, "EXPECTED (");
        parse_rvalue_expr();
        lex_expect(0x29, "EXPECTED )");

        int sw_off = alloc_local(8, 8);
        rv_store(RV_A0, RV_S0, sw_off, 8);

        int l_dispatch = rv_new_label();
        int l_end      = rv_new_label();
        rv_emit_j(l_dispatch);

        int64_t *case_vals = (int64_t *)arena_alloc(MAX_SWITCH_CASES * sizeof(int64_t), 8);
        int     *case_lbls = (int *)arena_alloc(MAX_SWITCH_CASES * sizeof(int), 4);
        int      case_cnt = 0;
        int      default_lbl = -1;

        if (ctrl_sp < MAX_CTRL_DEPTH) {
            ctrl_stack[ctrl_sp].break_lbl = l_end;
            ctrl_stack[ctrl_sp].cont_lbl  = -1;
            ctrl_sp++;
        }

        lex_expect(0x7B, "EXPECTED {");
        while (lex_peek()->kind != 0x7D && lex_peek()->kind != TOK_EOF) {
            if (lex_accept(TOK_CASE)) {
                int64_t cv = parse_const_expr();
                lex_expect(0x3A, "EXPECTED :");
                int cl = rv_new_label();
                rv_bind_label(cl);
                if (case_cnt < MAX_SWITCH_CASES) {
                    case_vals[case_cnt] = cv;
                    case_lbls[case_cnt] = cl;
                    case_cnt++;
                }
            } else if (lex_accept(TOK_DEFAULT)) {
                lex_expect(0x3A, "EXPECTED :");
                default_lbl = rv_new_label();
                rv_bind_label(default_lbl);
            } else {
                parse_stmt();
            }
        }
        lex_expect(0x7D, "EXPECTED }");
        if (ctrl_sp > 0) ctrl_sp--;
        rv_emit_j(l_end);

        rv_bind_label(l_dispatch);
        rv_load(RV_A0, RV_S0, sw_off, 8, 0);
        for (int i = 0; i < case_cnt; i++) {
            rv_li(RV_T0, case_vals[i]);
            rv_emit_beq(RV_A0, RV_T0, case_lbls[i]);
        }
        if (default_lbl >= 0) rv_emit_j(default_lbl);
        rv_bind_label(l_end);
        return;
    }

    if (lex_accept(TOK_BREAK)) {
        int bl = find_break_label();
        if (bl < 0) cc_error(t->line, t->col, "BREAK OUTSIDE LOOP OR SWITCH");
        else rv_emit_j(bl);
        lex_expect(0x3B, "EXPECTED ;");
        return;
    }

    if (lex_accept(TOK_CONTINUE)) {
        int cl = find_continue_label();
        if (cl < 0) cc_error(t->line, t->col, "CONTINUE OUTSIDE LOOP");
        else rv_emit_j(cl);
        lex_expect(0x3B, "EXPECTED ;");
        return;
    }

    if (lex_accept(TOK_RETURN)) {
        if (!lex_accept(0x3B)) {
            if (cur_func_ret && (cur_func_ret->kind == TY_STRUCT || cur_func_ret->kind == TY_UNION) && cur_func_ret->size > 16) {
                expr_val_t rv = parse_expr();
                rv_load(RV_T2, RV_S0, cur_ret_ptr_off, 8, 0);
                for (int b = 0; b < cur_func_ret->size; b++) {
                    rv_load(RV_T0, RV_A0, b, 1, 1);
                    rv_store(RV_T0, RV_T2, b, 1);
                }
                rv_mv(RV_A0, RV_T2);
                (void)rv;
            } else if (cur_func_ret && (cur_func_ret->kind == TY_STRUCT || cur_func_ret->kind == TY_UNION)) {
                expr_val_t rv = parse_expr();
                rv_mv(RV_T2, RV_A0);
                if (cur_func_ret->size > 8) {
                    rv_load(RV_A1, RV_T2, 8, cur_func_ret->size - 8, 1);
                }
                if (cur_func_ret->size > 0) {
                    rv_load(RV_A0, RV_T2, 0, cur_func_ret->size > 8 ? 8 : cur_func_ret->size, 1);
                }
                (void)rv;
            } else {
                expr_val_t rv = parse_rvalue_expr();
                cast_a0(type_decay(rv.type), cur_func_ret);
            }
            lex_expect(0x3B, "EXPECTED ;");
        }
        rv_emit_j(cur_func_epilogue_lbl);
        return;
    }

    if (lex_accept(TOK_GOTO)) {
        const token_t *lt = lex_peek();
        if (lt->kind != TOK_IDENT) {
            cc_error(lt->line, lt->col, "EXPECTED LABEL NAME");
            skip_to_sync();
            return;
        }
        int idx = get_or_add_goto(lt->ident, lt->line, lt->col);
        lex_next();
        lex_expect(0x3B, "EXPECTED ;");
        if (idx >= 0) rv_emit_j(goto_labels[idx].label_id);
        return;
    }

    if (t->kind == TOK_IDENT) {
        char lbl_name[MAX_IDENT_LEN + 1];
        int lline = t->line, lcol = t->col;
        strncpy(lbl_name, t->ident, MAX_IDENT_LEN);
        lbl_name[MAX_IDENT_LEN] = '\0';

        sym_ptr_t ex = sym_find(lbl_name);
        if (!ex) {
            lex_next();
            if (lex_accept(0x3A)) {
                int idx = get_or_add_goto(lbl_name, lline, lcol);
                if (idx >= 0) {
                    goto_labels[idx].defined = 1;
                    rv_bind_label(goto_labels[idx].label_id);
                }
                parse_stmt();
                return;
            }
            cc_error(lline, lcol, "UNDECLARED: %s", lbl_name);
            skip_to_sync();
            return;
        }
    }

    parse_expr();
    if (!lex_accept(0x3B)) {
        cc_error(lex_peek()->line, lex_peek()->col, "EXPECTED ;");
        skip_to_sync();
    }
}

void parse_translation_unit(void) {
    while (lex_peek()->kind != TOK_EOF) {
        if (lex_accept(0x3B)) continue;

        int is_static = 0, is_extern = 0, is_typedef = 0;
        type_ptr_t base = parse_base_type(&is_static, &is_extern, &is_typedef);
        if (!base) {
            cc_error(lex_peek()->line, lex_peek()->col, "EXPECTED DECLARATION");
            lex_next();
            continue;
        }

        if (lex_accept(0x3B)) continue;

        while (1) {
            char name[MAX_IDENT_LEN + 1];
            member_ptr_t params = NULL;
            int param_count = 0;
            int is_variadic = 0;
            type_ptr_t ty = parse_declarator(base, name, &params, &param_count, &is_variadic);

            if (*name == '\0') {
                cc_error(lex_peek()->line, lex_peek()->col, "EXPECTED IDENTIFIER");
                skip_to_sync();
                break;
            }

            if (is_typedef) {
                sym_add(name, SYM_TYPEDEF, ty);
                if (!lex_accept(0x2C)) {
                    lex_expect(0x3B, "EXPECTED ;");
                    break;
                }
                continue;
            }

            if (ty->kind == TY_FUNC) {
                sym_ptr_t fn = sym_find_current(name);
                if (!fn) {
                    fn = sym_add(name, SYM_FUNC, ty);
                }
                fn->is_static = is_static;

                if (lex_peek()->kind == 0x7B) {
                    fn->sec_id      = SEC_TEXT;
                    fn->section_off = rv_text_pos();
                    fn->is_defined  = 1;
cur_func_ret          = ty->ret_type;
cur_func_epilogue_lbl = rv_new_label();
cur_local_bytes       = 0;
ctrl_sp               = 0;
goto_count            = 0;
                    uint32_t prologue_pos = rv_text_pos();
                    rv_addi(RV_SP, RV_SP, -16);
                    rv_addi(RV_SP, RV_SP, 0);
rv_addi(RV_SP, RV_SP, 0);
                    rv_addi(RV_T1, RV_SP, 16);
                    rv_store(RV_RA, RV_T1, -8, 8);
                    rv_store(RV_S0, RV_T1, -16, 8);
                    rv_mv(RV_S0, RV_T1);

                    scope_enter();
                    cur_ret_ptr_off = 0;
                    int reg_idx = 0;
                    if (cur_func_ret && (cur_func_ret->kind == TY_STRUCT || cur_func_ret->kind == TY_UNION) && cur_func_ret->size > 16) {
                        cur_ret_ptr_off = alloc_local(8, 8);
                        rv_store(RV_A0, RV_S0, cur_ret_ptr_off, 8);
                        reg_idx = 1;
                    }
                    int stack_slot = 0;
                    for (member_ptr_t p = params; p; p = p->next) {
                        int sz = p->type->size > 0 ? p->type->size : 8;
                        int al = p->type->align > 0 ? p->type->align : 8;
                        int off = alloc_local(sz, al);
                        sym_ptr_t ps = sym_add(p->name, SYM_VAR, p->type);
                        ps->offset = off;
                        ps->is_defined = 1;
                        int is_big_agg = ((p->type->kind == TY_STRUCT || p->type->kind == TY_UNION) && sz > 16);
                        if (reg_idx < 8) {
                            if (is_big_agg) {
                                rv_mv(RV_T2, RV_A0 + reg_idx);
                                for (int b = 0; b < sz; b++) {
                                    rv_load(RV_T0, RV_T2, b, 1, 1);
                                    rv_store(RV_T0, RV_S0, off + b, 1);
                                }
                            } else if ((p->type->kind == TY_STRUCT || p->type->kind == TY_UNION) && sz > 8) {
                                rv_store(RV_A0 + reg_idx, RV_S0, off, 8);
                                if (reg_idx + 1 < 8) {
                                    rv_store(RV_A0 + reg_idx + 1, RV_S0, off + 8, sz - 8);
                                }
                                reg_idx++;
                            } else {
                                rv_store(RV_A0 + reg_idx, RV_S0, off, sz);
                            }
                            reg_idx++;
                        } else {
                            if (is_big_agg) {
                                rv_load(RV_T2, RV_S0, stack_slot * 8, 8, 0);
                                for (int b = 0; b < sz; b++) {
                                    rv_load(RV_T0, RV_T2, b, 1, 1);
                                    rv_store(RV_T0, RV_S0, off + b, 1);
                                }
                            } else {
                                rv_load(RV_T0, RV_S0, stack_slot * 8, sz, p->type->is_unsigned);
                                rv_store(RV_T0, RV_S0, off, sz);
                            }
                            stack_slot++;
                        }
                    }

                    parse_block();
                    scope_leave();

                    for (int g = 0; g < goto_count; g++) {
                        if (!goto_labels[g].defined) {
                            cc_error(goto_labels[g].line, goto_labels[g].col, "UNDEFINED LABEL: %s", goto_labels[g].name);
                        }
                    }

                    // Если функция дошла до закрывающей '}' без явного return — возвращаем 0
                    rv_li(RV_A0, 0);

                    rv_bind_label(cur_func_epilogue_lbl);
                    int frame_size = ((16 + cur_local_bytes + 15) & ~15);
                    rv_mv(RV_SP, RV_S0);
                    rv_load(RV_RA, RV_SP, -8, 8, 0);
                    rv_load(RV_S0, RV_SP, -16, 8, 0);
                    rv_jalr(RV_ZERO, RV_RA, 0);

                    if (frame_size <= 2048) {
                        uint32_t i0 = (((uint32_t)(-frame_size) & 0xFFFU) << 20) | (RV_T0 << 7) | 0x13U;
                        uint32_t i1 = ((uint32_t)RV_T0 << 20) | ((uint32_t)RV_SP << 15) | ((uint32_t)RV_SP << 7) | 0x33U;
                        uint32_t i2 = (((uint32_t)frame_size & 0xFFFU) << 20) | ((uint32_t)RV_SP << 15) | ((uint32_t)RV_T1 << 7) | 0x13U;
                        rv_patch_prologue(prologue_pos, i0, i1, i2);
                    } else {
                        int aligned_big = (frame_size + 4095) & ~4095;
                        rv_patch_prologue_big(prologue_pos, rv_text_pos(), aligned_big);
                    }

break;
} else {
if (!lex_accept(0x2C)) {
lex_expect(0x3B, "EXPECTED ;");
break;
}
continue;
}
}
if (is_extern) {
    sym_ptr_t ex = sym_find_current(name);
    if (!ex) {
        ex = sym_add(name, SYM_VAR, ty);
        ex->is_defined = 0;
    }
    if (!lex_accept(0x2C)) {
        lex_expect(0x3B, "EXPECTED ;");
        break;
    }
    continue;
}
sym_ptr_t gv = sym_find_current(name);
if (!gv || gv->is_defined) {
    gv = sym_add(name, SYM_VAR, ty);
}
gv->type = ty;
gv->is_static  = is_static;
gv->is_defined = 1;
if (lex_accept(0x3D)) {
if (ty->kind == TY_ARRAY && ty->array_len < 0) {
if (lex_peek()->kind == TOK_STR) {
ty = type_array(ty_char, (int)lex_peek()->str_len);
gv->type = ty;
} else {
ty = type_array(ty->base, 64);
gv->type = ty;
}
}
uint32_t off = rv_alloc_data((uint32_t)ty->size, (uint32_t)ty->align);
gv->sec_id      = SEC_DATA;
gv->section_off = off;
fill_global_init(ty, off);
} else {
uint32_t sz = (uint32_t)(ty->size > 0 ? ty->size : 8);
uint32_t off = rv_alloc_bss(sz, (uint32_t)ty->align);
gv->sec_id      = SEC_BSS;
gv->section_off = off;
}
if (!lex_accept(0x2C)) {
lex_expect(0x3B, "EXPECTED ;");
break;
}
}
}
}
