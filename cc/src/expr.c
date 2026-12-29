#include "sibc_cc.h"
#include <string.h>

typedef type_t   *type_ptr_t;
typedef sym_t    *sym_ptr_t;
typedef member_t *member_ptr_t;

void cast_a0(type_ptr_t from, type_ptr_t to) {
    if (!from || !to || to->kind == TY_VOID) return;
    if (from->kind == to->kind && from->size == to->size) return;

    if (to->kind == TY_CHAR) {
        rv_slli(RV_A0, RV_A0, 56);
        rv_srai(RV_A0, RV_A0, 56);
    } else if (to->kind == TY_UCHAR) {
        rv_andi(RV_A0, RV_A0, 0xFF);
    } else if (to->kind == TY_SHORT) {
        rv_slli(RV_A0, RV_A0, 48);
        rv_srai(RV_A0, RV_A0, 48);
    } else if (to->kind == TY_USHORT) {
        rv_slli(RV_A0, RV_A0, 48);
        rv_srli(RV_A0, RV_A0, 48);
    } else if (to->kind == TY_INT) {
        rv_addiw(RV_A0, RV_A0, 0);
    } else if (to->kind == TY_UINT) {
        rv_slli(RV_A0, RV_A0, 32);
        rv_srli(RV_A0, RV_A0, 32);
    }
}

static void load_lvalue_to_a0(type_ptr_t t) {
    if (t->kind == TY_ARRAY || t->kind == TY_FUNC) return;
    if (t->kind == TY_STRUCT || t->kind == TY_UNION) return;
    rv_load(RV_A0, RV_A0, 0, t->size, t->is_unsigned);
}

static void store_a0_to_addr_reg(int addr_reg, type_ptr_t t) {
    if (t->kind == TY_STRUCT || t->kind == TY_UNION) {
        for (int off = 0; off < t->size; off++) {
            rv_load(RV_T0, RV_A0, off, 1, 1);
            rv_store(RV_T0, addr_reg, off, 1);
        }
        return;
    }
    rv_store(RV_A0, addr_reg, 0, t->size);
    cast_a0(t, t);
}

static int64_t eval_const_cast(int64_t v, type_ptr_t to) {
    if (!to) return v;
    if (to->kind == TY_CHAR)   return (int64_t)(int8_t)v;
    if (to->kind == TY_UCHAR)  return (int64_t)(uint8_t)v;
    if (to->kind == TY_SHORT)  return (int64_t)(int16_t)v;
    if (to->kind == TY_USHORT) return (int64_t)(uint16_t)v;
    if (to->kind == TY_INT)    return (int64_t)(int32_t)v;
    if (to->kind == TY_UINT)   return (int64_t)(uint32_t)v;
    return v;
}

int is_type_start(void) {
    int k = lex_peek()->kind;
    if (k == TOK_VOID || k == TOK_CHAR_KW || k == TOK_SHORT || k == TOK_INT ||
        k == TOK_LONG || k == TOK_SIGNED || k == TOK_UNSIGNED ||
        k == TOK_CONST || k == TOK_VOLATILE || k == TOK_STRUCT ||
        k == TOK_UNION || k == TOK_ENUM) {
        return 1;
    }
    if (k == TOK_IDENT) {
        sym_ptr_t s = sym_find(lex_peek()->ident);
        if (s && s->kind == SYM_TYPEDEF) return 1;
    }
    return 0;
}

type_ptr_t parse_type_name(void);

static expr_val_t parse_unary(void);
static expr_val_t parse_cast_or_primary(void);
static expr_val_t parse_binary(int min_prec);
static expr_val_t parse_cond(void);

static expr_val_t make_const(type_ptr_t t, int64_t v) {
    expr_val_t r;
    r.type = t;
    r.is_lvalue = 0;
    r.is_const = 1;
    r.cval = eval_const_cast(v, t);
    rv_li(RV_A0, r.cval);
    return r;
}

static expr_val_t parse_call(expr_val_t fn_expr, int is_direct, sym_ptr_t fn_sym) {
    const token_t *tok = lex_peek();
    int call_line = tok->line;
    int call_col  = tok->col;

    type_ptr_t ftype = fn_expr.type;
    if (ftype->kind == TY_PTR && ftype->base && ftype->base->kind == TY_FUNC) {
        ftype = ftype->base;
    }
    if (ftype->kind != TY_FUNC) {
        cc_error(call_line, call_col, "CALLED OBJECT IS NOT A FUNCTION");
        ftype = type_func(ty_int, NULL, 0, 1);
    }

    if (!is_direct) {
        rv_push_a0();
    }

    type_ptr_t ret_t = ftype->ret_type ? ftype->ret_type : ty_int;
    int is_agg_ret = (ret_t->kind == TY_STRUCT || ret_t->kind == TY_UNION);
    int has_sret = (is_agg_ret && ret_t->size > 16);
    int sret_off = is_agg_ret ? alloc_local(ret_t->size > 0 ? ret_t->size : 8, ret_t->align > 0 ? ret_t->align : 8) : 0;

    member_ptr_t param = ftype->params;
    int arg_idx = 0;
    int reg_slots = has_sret ? 1 : 0;

    if (!lex_accept(0x29)) {
        while (1) {
            if (reg_slots >= 16) {
                cc_error(lex_peek()->line, lex_peek()->col, "TOO MANY ARGUMENTS");
                break;
            }
            expr_val_t av = parse_assign_expr();
            type_ptr_t pt = param ? param->type : type_decay(av.type);
            if ((pt->kind == TY_STRUCT || pt->kind == TY_UNION) && pt->size > 16) {
                int boff = alloc_local(pt->size, pt->align);
                for (int b = 0; b < pt->size; b++) {
                    rv_load(RV_T0, RV_A0, b, 1, 1);
                    rv_store(RV_T0, RV_S0, boff + b, 1);
                }
                rv_li(RV_T0, boff);
                rv_add(RV_A0, RV_S0, RV_T0);
                rv_push_a0();
                reg_slots++;
            } else if ((pt->kind == TY_STRUCT || pt->kind == TY_UNION) && pt->size <= 16) {
                rv_mv(RV_T2, RV_A0);
                if (pt->size > 0) {
                    rv_load(RV_A0, RV_T2, 0, pt->size > 8 ? 8 : pt->size, 1);
                }
                rv_push_a0();
                reg_slots++;
                if (pt->size > 8) {
                    rv_load(RV_A0, RV_T2, 8, pt->size - 8, 1);
                    rv_push_a0();
                    reg_slots++;
                }
            } else {
                if (av.is_lvalue) {
                    load_lvalue_to_a0(av.type);
                }
                if (param) {
                    cast_a0(type_decay(av.type), param->type);
                }
                rv_push_a0();
                reg_slots++;
            }
            if (param) param = param->next;
            arg_idx++;
            if (!lex_accept(0x2C)) break;
        }
        lex_expect(0x29, "EXPECTED )");
    }

    if (!ftype->is_variadic && ftype->param_count >= 0) {
        if (arg_idx < ftype->param_count) {
            cc_error(call_line, call_col, "TOO FEW ARGUMENTS FOR %s", fn_sym ? fn_sym->name : "FUNC");
        } else if (arg_idx > ftype->param_count) {
            cc_error(call_line, call_col, "TOO MANY ARGUMENTS FOR %s", fn_sym ? fn_sym->name : "FUNC");
        }
    }

    int total_regs = reg_slots;
    int user_args = arg_idx;
    if (total_regs > 8) {
        int stack_args = total_regs - 8;
        int extra_bytes = ((stack_args * 8 + 15) & ~15);
        rv_addi(RV_SP, RV_SP, -extra_bytes);
        for (int i = 8; i < total_regs; i++) {
            int u = i - (has_sret ? 1 : 0);
            int temp_off = extra_bytes + (user_args - 1 - u) * 16;
            rv_load(RV_T0, RV_SP, temp_off, 8, 0);
            rv_store(RV_T0, RV_SP, (i - 8) * 8, 8);
        }
        for (int i = (has_sret ? 1 : 0); i < 8; i++) {
            int u = i - (has_sret ? 1 : 0);
            int temp_off = extra_bytes + (user_args - 1 - u) * 16;
            rv_load(RV_A0 + i, RV_SP, temp_off, 8, 0);
        }
        if (has_sret) {
            rv_li(RV_T0, sret_off);
            rv_add(RV_A0, RV_S0, RV_T0);
        }
        if (!is_direct) {
            int fn_off = extra_bytes + user_args * 16;
            rv_load(RV_T1, RV_SP, fn_off, 8, 0);
            rv_jalr(RV_RA, RV_T1, 0);
            rv_addi(RV_SP, RV_SP, extra_bytes + (user_args + 1) * 16);
        } else {
            rv_emit_call_sym(fn_sym);
            rv_addi(RV_SP, RV_SP, extra_bytes + user_args * 16);
        }
    } else {
        for (int i = total_regs - 1; i >= (has_sret ? 1 : 0); i--) {
            rv_pop_reg(RV_A0 + i);
        }
        if (!is_direct) {
            rv_pop_reg(RV_T1);
            if (has_sret) {
                rv_li(RV_T0, sret_off);
                rv_add(RV_A0, RV_S0, RV_T0);
            }
            rv_jalr(RV_RA, RV_T1, 0);
        } else {
            if (has_sret) {
                rv_li(RV_T0, sret_off);
                rv_add(RV_A0, RV_S0, RV_T0);
            }
            rv_emit_call_sym(fn_sym);
        }
    }

    if (is_agg_ret) {
        if (!has_sret) {
            if (ret_t->size > 0) rv_store(RV_A0, RV_S0, sret_off, ret_t->size > 8 ? 8 : ret_t->size);
            if (ret_t->size > 8) rv_store(RV_A1, RV_S0, sret_off + 8, ret_t->size - 8);
        }
        rv_li(RV_T0, sret_off);
        rv_add(RV_A0, RV_S0, RV_T0);
    }
    expr_val_t res;
    res.type = ret_t;
    res.is_lvalue = is_agg_ret ? 1 : 0;
    res.is_const = 0;
    res.cval = 0;
    if (!is_agg_ret) {
        cast_a0(res.type, res.type);
    }
    return res;
}

static expr_val_t parse_postfix_from(expr_val_t cur, int is_direct_fn, sym_ptr_t fn_sym) {
    while (1) {
        int k = lex_peek()->kind;
        if (k == 0x5B) {
            lex_next();
            if (cur.is_lvalue && cur.type->kind != TY_ARRAY) {
                load_lvalue_to_a0(cur.type);
            }
            type_ptr_t ptr_t = type_decay(cur.type);
            if (ptr_t->kind != TY_PTR) {
                cc_error(lex_peek()->line, lex_peek()->col, "SUBSCRIPTED VALUE IS NOT ARRAY OR POINTER");
                ptr_t = type_ptr(ty_int);
            }
            rv_push_a0();
            expr_val_t idx = parse_expr();
            lex_expect(0x5D, "EXPECTED ]");
            if (idx.is_lvalue) {
                load_lvalue_to_a0(idx.type);
            }
            cast_a0(idx.type, ty_long);

            if (ptr_t->base->size > 1) {
                rv_li(RV_T0, ptr_t->base->size);
                rv_mul(RV_A0, RV_A0, RV_T0);
            }
            rv_pop_a1();
            rv_add(RV_A0, RV_A1, RV_A0);
            cur.type = ptr_t->base;
            cur.is_lvalue = 1;
            cur.is_const = 0;
            is_direct_fn = 0;
        } else if (k == 0x2E || k == TOK_ARROW) {
            int is_arrow = (k == TOK_ARROW);
            lex_next();
            const token_t *mtok = lex_peek();
            if (mtok->kind != TOK_IDENT) {
                cc_error(mtok->line, mtok->col, "EXPECTED MEMBER NAME");
                return cur;
            }
            char mname[MAX_IDENT_LEN + 1];
            strncpy(mname, mtok->ident, MAX_IDENT_LEN);
            mname[MAX_IDENT_LEN] = '\0';
            lex_next();

            if (is_arrow) {
                if (cur.is_lvalue) load_lvalue_to_a0(cur.type);
                if (cur.type->kind != TY_PTR) {
                    cc_error(mtok->line, mtok->col, "INVALID TYPE FOR ->");
                    return cur;
                }
                cur.type = cur.type->base;
            }
            member_ptr_t m = type_find_member(cur.type, mname);
            if (!m) {
                cc_error(mtok->line, mtok->col, "NO MEMBER NAMED %s", mname);
                return cur;
            }
            if (m->offset != 0) {
                rv_li(RV_T0, m->offset);
                rv_add(RV_A0, RV_A0, RV_T0);
            }
            cur.type = m->type;
            cur.is_lvalue = 1;
            cur.is_const = 0;
            is_direct_fn = 0;
        } else if (k == 0x28) {
            lex_next();
            if (cur.is_lvalue && cur.type->kind == TY_PTR) {
                load_lvalue_to_a0(cur.type);
                is_direct_fn = 0;
            }
            cur = parse_call(cur, is_direct_fn, fn_sym);
            is_direct_fn = 0;
        } else if (k == TOK_INC || k == TOK_DEC) {
            int is_inc = (k == TOK_INC);
            lex_next();
            if (!cur.is_lvalue) {
                cc_error(lex_peek()->line, lex_peek()->col, "LVALUE REQUIRED FOR INCREMENT");
                return cur;
            }
            int step = (cur.type->kind == TY_PTR) ? cur.type->base->size : 1;
            if (!is_inc) step = -step;
            rv_mv(RV_T2, RV_A0);
            rv_load(RV_A0, RV_T2, 0, cur.type->size, cur.type->is_unsigned);
            rv_li(RV_T0, step);
            rv_add(RV_T1, RV_A0, RV_T0);
            rv_store(RV_T1, RV_T2, 0, cur.type->size);
            cast_a0(cur.type, cur.type);
            cur.is_lvalue = 0;
            cur.is_const = 0;
        } else {
            break;
        }
    }
    return cur;
}

static expr_val_t parse_primary(void) {
    const token_t *t = lex_peek();
    expr_val_t res;
    memset(&res, 0, sizeof(res));

    if (t->kind == TOK_NUM) {
        uint64_t v = t->ival;
        int is_u = t->is_unsigned;
        int is_l = t->is_long;
        lex_next();
        type_ptr_t ty = ty_int;
        if (is_l && is_u) ty = ty_ulong;
        else if (is_l)    ty = ty_long;
        else if (is_u)    ty = (v > 0xFFFFFFFFULL) ? ty_ulong : ty_uint;
        else if (v > 0x7FFFFFFFULL) ty = ty_long;
        return make_const(ty, (int64_t)v);
    }

if (t->kind == TOK_CHAR) {
int64_t v = (int64_t)t->ival;
lex_next();
return make_const(ty_int, v);
}
if (t->kind == TOK_STR) {
uint32_t off = rv_add_rodata(t->str_val, (uint32_t)t->str_len, 1);
int len = (int)t->str_len;
lex_next();
rv_emit_addr_sec(RV_A0, SEC_RODATA, off);
res.type = type_array(ty_char, len);
res.is_lvalue = 1;
res.is_const = 0;
return res;
}
if (t->kind == TOK_IDENT) {
char name[MAX_IDENT_LEN + 1];
int line = t->line, col = t->col;
strncpy(name, t->ident, MAX_IDENT_LEN);
name[MAX_IDENT_LEN] = '\0';
lex_next();
sym_ptr_t s = sym_find(name);
if (!s) {
cc_error(line, col, "UNDECLARED: %s", name);
s = sym_add(name, SYM_VAR, ty_int);
s->is_defined = 1;
return make_const(ty_int, 0);
}
if (s->kind == SYM_ENUM_CONST) {
return make_const(ty_int, s->enum_val);
}
if (s->kind == SYM_FUNC) {
res.type = s->type;
res.is_lvalue = 0;
res.is_const = 0;
if (lex_peek()->kind == 0x28) {
return parse_postfix_from(res, 1, s);
}
rv_emit_addr_sym(RV_A0, s);
res.type = type_ptr(s->type);
return parse_postfix_from(res, 0, NULL);
}
if (s->is_global) {
rv_emit_addr_sym(RV_A0, s);
} else {
rv_li(RV_T0, s->offset);
rv_add(RV_A0, RV_S0, RV_T0);
}
res.type = s->type;
res.is_lvalue = 1;
res.is_const = 0;
return parse_postfix_from(res, 0, NULL);
}
if (t->kind == 0x28) {
lex_next();
res = parse_expr();
lex_expect(0x29, "EXPECTED )");
return parse_postfix_from(res, 0, NULL);
}
cc_error(t->line, t->col, "UNEXPECTED TOKEN IN EXPRESSION");
lex_next();
return make_const(ty_int, 0);
}
static expr_val_t parse_unary(void) {
const token_t *t = lex_peek();
if (t->kind == TOK_SIZEOF) {
lex_next();
if (lex_peek()->kind == 0x28) {
lex_next();
if (is_type_start()) {
type_ptr_t ty = parse_type_name();
lex_expect(0x29, "EXPECTED )");
return make_const(ty_ulong, ty->size);
}
expr_val_t sub = parse_expr();
lex_expect(0x29, "EXPECTED )");
return make_const(ty_ulong, sub.type->size);
}
expr_val_t sub = parse_unary();
return make_const(ty_ulong, sub.type->size);
}
if (t->kind == TOK_INC || t->kind == TOK_DEC) {
int is_inc = (t->kind == TOK_INC);
lex_next();
expr_val_t sub = parse_unary();
if (!sub.is_lvalue) {
cc_error(t->line, t->col, "LVALUE REQUIRED FOR PRE-INCREMENT");
return sub;
}
int step = (sub.type->kind == TY_PTR) ? sub.type->base->size : 1;
if (!is_inc) step = -step;
rv_mv(RV_T2, RV_A0);
rv_load(RV_A0, RV_T2, 0, sub.type->size, sub.type->is_unsigned);
rv_li(RV_T0, step);
rv_add(RV_A0, RV_A0, RV_T0);
cast_a0(sub.type, sub.type);
rv_store(RV_A0, RV_T2, 0, sub.type->size);
sub.is_lvalue = 0;
sub.is_const = 0;
return sub;
}
if (t->kind == 0x26) {
lex_next();
expr_val_t sub = parse_cast_or_primary();
if (!sub.is_lvalue && sub.type->kind != TY_PTR) {
cc_error(t->line, t->col, "LVALUE REQUIRED FOR &");
}
sub.type = type_ptr(sub.type);
sub.is_lvalue = 0;
sub.is_const = 0;
return sub;
}
if (t->kind == 0x2A) {
lex_next();
expr_val_t sub = parse_cast_or_primary();
if (sub.is_lvalue) load_lvalue_to_a0(sub.type);
type_ptr_t pt = type_decay(sub.type);
if (pt->kind != TY_PTR) {
cc_error(t->line, t->col, "INVALID TYPE ARGUMENT OF UNARY *");
pt = type_ptr(ty_int);
}
sub.type = pt->base;
sub.is_lvalue = 1;
sub.is_const = 0;
return sub;
}
if (t->kind == 0x2B) {
lex_next();
expr_val_t sub = parse_cast_or_primary();
if (sub.is_lvalue) load_lvalue_to_a0(sub.type);
sub.is_lvalue = 0;
if (sub.type->size < 4) { cast_a0(sub.type, ty_int); sub.type = ty_int; }
return sub;
}
if (t->kind == 0x2D) {
lex_next();
expr_val_t sub = parse_cast_or_primary();
if (sub.is_const) {
type_ptr_t rt = (sub.type->size < 4) ? ty_int : sub.type;
return make_const(rt, -sub.cval);
}
if (sub.is_lvalue) load_lvalue_to_a0(sub.type);
sub.is_lvalue = 0;
if (sub.type->size < 4) sub.type = ty_int;
rv_sub(RV_A0, RV_ZERO, RV_A0);
cast_a0(sub.type, sub.type);
return sub;
}
if (t->kind == 0x7E) {
lex_next();
expr_val_t sub = parse_cast_or_primary();
if (sub.is_const) {
type_ptr_t rt = (sub.type->size < 4) ? ty_int : sub.type;
return make_const(rt, ~sub.cval);
}
if (sub.is_lvalue) load_lvalue_to_a0(sub.type);
sub.is_lvalue = 0;
if (sub.type->size < 4) sub.type = ty_int;
rv_xori(RV_A0, RV_A0, -1);
cast_a0(sub.type, sub.type);
return sub;
}
if (t->kind == 0x21) {
lex_next();
expr_val_t sub = parse_cast_or_primary();
if (sub.is_const) {
return make_const(ty_int, sub.cval == 0 ? 1 : 0);
}
if (sub.is_lvalue) load_lvalue_to_a0(sub.type);
rv_sltiu(RV_A0, RV_A0, 1);
sub.type = ty_int;
sub.is_lvalue = 0;
sub.is_const = 0;
return sub;
}
return parse_primary();
}
static expr_val_t parse_cast_or_primary(void) {
if (lex_peek()->kind == 0x28) {
lex_next();
if (is_type_start()) {
type_ptr_t to = parse_type_name();
lex_expect(0x29, "EXPECTED )");
expr_val_t sub = parse_cast_or_primary();
if (sub.is_const && type_is_integer(to)) {
return make_const(to, sub.cval);
}
if (sub.is_lvalue) load_lvalue_to_a0(sub.type);
cast_a0(sub.type, to);
sub.type = to;
sub.is_lvalue = 0;
sub.is_const = 0;
return sub;
}
expr_val_t res = parse_expr();
lex_expect(0x29, "EXPECTED )");
return parse_postfix_from(res, 0, NULL);
}
return parse_unary();
}
static int bin_prec(int op) {
switch (op) {
case TOK_OR_OR:   return 1;
case TOK_AND_AND: return 2;
case 0x7C:        return 3;
case 0x5E:        return 4;
case 0x26:        return 5;
case TOK_EQ:
case TOK_NE:      return 6;
case 0x3C:
case 0x3E:
case TOK_LE:
case TOK_GE:      return 7;
case TOK_SHL:
case TOK_SHR:     return 8;
case 0x2B:
case 0x2D:        return 9;
case 0x2A:
case 0x2F:
case 0x25:        return 10;
default:          return 0;
}
}
static void emit_binop_rv(int op, type_ptr_t ct) {
int is_32 = (ct->size == 4);
int is_u  = ct->is_unsigned;
if (op == 0x2B) {
if (is_32) rv_addw(RV_A0, RV_A1, RV_A0);
else       rv_add(RV_A0, RV_A1, RV_A0);
} else if (op == 0x2D) {
if (is_32) rv_subw(RV_A0, RV_A1, RV_A0);
else       rv_sub(RV_A0, RV_A1, RV_A0);
} else if (op == 0x2A) {
if (is_32) rv_mulw(RV_A0, RV_A1, RV_A0);
else       rv_mul(RV_A0, RV_A1, RV_A0);
} else if (op == 0x2F) {
if (is_32) {
if (is_u) rv_divuw(RV_A0, RV_A1, RV_A0);
else      rv_divw(RV_A0, RV_A1, RV_A0);
} else {
if (is_u) rv_divu(RV_A0, RV_A1, RV_A0);
else      rv_div(RV_A0, RV_A1, RV_A0);
}
} else if (op == 0x25) {
if (is_32) {
if (is_u) rv_remuw(RV_A0, RV_A1, RV_A0);
else      rv_remw(RV_A0, RV_A1, RV_A0);
} else {
if (is_u) rv_remu(RV_A0, RV_A1, RV_A0);
else      rv_rem(RV_A0, RV_A1, RV_A0);
}
} else if (op == 0x26) {
rv_and(RV_A0, RV_A1, RV_A0);
} else if (op == 0x7C) {
rv_or(RV_A0, RV_A1, RV_A0);
} else if (op == 0x5E) {
rv_xor(RV_A0, RV_A1, RV_A0);
} else if (op == TOK_SHL) {
if (is_32) rv_sllw(RV_A0, RV_A1, RV_A0);
else       rv_sll(RV_A0, RV_A1, RV_A0);
} else if (op == TOK_SHR) {
if (is_32) {
if (is_u) rv_srlw(RV_A0, RV_A1, RV_A0);
else      rv_sraw(RV_A0, RV_A1, RV_A0);
} else {
if (is_u) rv_srl(RV_A0, RV_A1, RV_A0);
else      rv_sra(RV_A0, RV_A1, RV_A0);
}
} else if (op == TOK_EQ) {
rv_sub(RV_A0, RV_A1, RV_A0);
rv_sltiu(RV_A0, RV_A0, 1);
} else if (op == TOK_NE) {
rv_sub(RV_A0, RV_A1, RV_A0);
rv_sltu(RV_A0, RV_ZERO, RV_A0);
} else if (op == 0x3C) {
if (is_u) rv_sltu(RV_A0, RV_A1, RV_A0);
else      rv_slt(RV_A0, RV_A1, RV_A0);
} else if (op == 0x3E) {
if (is_u) rv_sltu(RV_A0, RV_A0, RV_A1);
else      rv_slt(RV_A0, RV_A0, RV_A1);
} else if (op == TOK_LE) {
if (is_u) rv_sltu(RV_A0, RV_A0, RV_A1);
else      rv_slt(RV_A0, RV_A0, RV_A1);
rv_xori(RV_A0, RV_A0, 1);
} else if (op == TOK_GE) {
if (is_u) rv_sltu(RV_A0, RV_A1, RV_A0);
else      rv_slt(RV_A0, RV_A1, RV_A0);
rv_xori(RV_A0, RV_A0, 1);
}
cast_a0(ct, ct);
}
static expr_val_t parse_binary(int min_prec) {
expr_val_t lhs = parse_cast_or_primary();
while (1) {
int op = lex_peek()->kind;
int prec = bin_prec(op);
if (prec < min_prec) break;
lex_next();
if (lhs.is_lvalue) {
load_lvalue_to_a0(lhs.type);
lhs.is_lvalue = 0;
}
if (op == TOK_AND_AND) {
int l_false = rv_new_label();
int l_end   = rv_new_label();
rv_emit_beq(RV_A0, RV_ZERO, l_false);
expr_val_t rhs = parse_binary(prec + 1);
if (rhs.is_lvalue) load_lvalue_to_a0(rhs.type);
rv_emit_beq(RV_A0, RV_ZERO, l_false);
rv_addi(RV_A0, RV_ZERO, 1);
rv_emit_j(l_end);
rv_bind_label(l_false);
rv_addi(RV_A0, RV_ZERO, 0);
rv_bind_label(l_end);
lhs.type = ty_int;
lhs.is_const = 0;
continue;
}
if (op == TOK_OR_OR) {
int l_true = rv_new_label();
int l_end  = rv_new_label();
rv_emit_bne(RV_A0, RV_ZERO, l_true);
expr_val_t rhs = parse_binary(prec + 1);
if (rhs.is_lvalue) load_lvalue_to_a0(rhs.type);
rv_emit_bne(RV_A0, RV_ZERO, l_true);
rv_addi(RV_A0, RV_ZERO, 0);
rv_emit_j(l_end);
rv_bind_label(l_true);
rv_addi(RV_A0, RV_ZERO, 1);
rv_bind_label(l_end);
lhs.type = ty_int;
lhs.is_const = 0;
continue;
}
type_ptr_t lt = type_decay(lhs.type);
rv_push_a0();
expr_val_t rhs = parse_binary(prec + 1);
if (rhs.is_lvalue) {
load_lvalue_to_a0(rhs.type);
rhs.is_lvalue = 0;
}
type_ptr_t rt = type_decay(rhs.type);
if (lhs.is_const && rhs.is_const && type_is_integer(lt) && type_is_integer(rt)) {
type_ptr_t ct = type_common(lt, rt);
int64_t a = eval_const_cast(lhs.cval, ct);
int64_t b = eval_const_cast(rhs.cval, ct);
int64_t v = 0;
int is_cmp = 0;
if (op == 0x2B) v = a + b;
else if (op == 0x2D) v = a - b;
else if (op == 0x2A) v = a * b;
else if (op == 0x2F && b != 0) v = ct->is_unsigned ? (int64_t)((uint64_t)a / (uint64_t)b) : (a / b);
else if (op == 0x25 && b != 0) v = ct->is_unsigned ? (int64_t)((uint64_t)a % (uint64_t)b) : (a % b);
else if (op == 0x26) v = a & b;
else if (op == 0x7C) v = a | b;
else if (op == 0x5E) v = a ^ b;
else if (op == TOK_SHL) v = a << (b & 63);
else if (op == TOK_SHR) v = ct->is_unsigned ? (int64_t)((uint64_t)a >> (b & 63)) : (a >> (b & 63));
else if (op == TOK_EQ)  { v = (a == b); is_cmp = 1; }
else if (op == TOK_NE)  { v = (a != b); is_cmp = 1; }
else if (op == 0x3C)    { v = ct->is_unsigned ? ((uint64_t)a < (uint64_t)b) : (a < b); is_cmp = 1; }
else if (op == 0x3E)    { v = ct->is_unsigned ? ((uint64_t)a > (uint64_t)b) : (a > b); is_cmp = 1; }
else if (op == TOK_LE)  { v = ct->is_unsigned ? ((uint64_t)a <= (uint64_t)b) : (a <= b); is_cmp = 1; }
else if (op == TOK_GE)  { v = ct->is_unsigned ? ((uint64_t)a >= (uint64_t)b) : (a >= b); is_cmp = 1; }
rv_addi(RV_SP, RV_SP, 16);
type_ptr_t res_t = is_cmp ? ty_int : ct;
lhs = make_const(res_t, v);
continue;
}
if (lt->kind == TY_PTR && rt->kind == TY_PTR && op == 0x2D) {
rv_pop_a1();
rv_sub(RV_A0, RV_A1, RV_A0);
if (lt->base->size > 1) {
rv_li(RV_T0, lt->base->size);
rv_div(RV_A0, RV_A0, RV_T0);
}
lhs.type = ty_long;
lhs.is_const = 0;
continue;
}
if (lt->kind == TY_PTR && type_is_integer(rt) && (op == 0x2B || op == 0x2D)) {
cast_a0(rt, ty_long);
if (lt->base->size > 1) {
rv_li(RV_T0, lt->base->size);
rv_mul(RV_A0, RV_A0, RV_T0);
}
rv_pop_a1();
if (op == 0x2B) rv_add(RV_A0, RV_A1, RV_A0);
else            rv_sub(RV_A0, RV_A1, RV_A0);
lhs.type = lt;
lhs.is_const = 0;
continue;
}
if (type_is_integer(lt) && rt->kind == TY_PTR && op == 0x2B) {
rv_pop_a1();
rv_mv(RV_T1, RV_A0);
rv_mv(RV_A0, RV_A1);
cast_a0(lt, ty_long);
if (rt->base->size > 1) {
rv_li(RV_T0, rt->base->size);
rv_mul(RV_A0, RV_A0, RV_T0);
}
rv_add(RV_A0, RV_T1, RV_A0);
lhs.type = rt;
lhs.is_const = 0;
continue;
}
type_ptr_t ct = type_common(lt, rt);
cast_a0(rt, ct);
rv_pop_a1();
if (lt->kind != ct->kind || lt->size != ct->size) {
rv_mv(RV_T2, RV_A0);
rv_mv(RV_A0, RV_A1);
cast_a0(lt, ct);
rv_mv(RV_A1, RV_A0);
rv_mv(RV_A0, RV_T2);
}
emit_binop_rv(op, ct);
int is_cmp = (op == TOK_EQ || op == TOK_NE || op == 0x3C || op == 0x3E || op == TOK_LE || op == TOK_GE);
lhs.type = is_cmp ? ty_int : ct;
lhs.is_const = 0;
}
return lhs;
}
static expr_val_t parse_cond(void) {
expr_val_t cond = parse_binary(1);
if (!lex_accept(0x3F)) return cond;
if (cond.is_lvalue) load_lvalue_to_a0(cond.type);
int l_else = rv_new_label();
int l_end  = rv_new_label();
rv_emit_beq(RV_A0, RV_ZERO, l_else);
expr_val_t t_expr = parse_expr();
if (t_expr.is_lvalue) load_lvalue_to_a0(t_expr.type);
lex_expect(0x3A, "EXPECTED :");
type_ptr_t res_t = type_decay(t_expr.type);
rv_emit_j(l_end);
rv_bind_label(l_else);
expr_val_t f_expr = parse_cond();
if (f_expr.is_lvalue) load_lvalue_to_a0(f_expr.type);
cast_a0(type_decay(f_expr.type), res_t);
rv_bind_label(l_end);
expr_val_t r;
r.type = res_t;
r.is_lvalue = 0;
r.is_const = 0;
r.cval = 0;
return r;
}
static int map_compound_op(int tok) {
switch (tok) {
case TOK_ADD_ASSIGN: return 0x2B;
case TOK_SUB_ASSIGN: return 0x2D;
case TOK_MUL_ASSIGN: return 0x2A;
case TOK_DIV_ASSIGN: return 0x2F;
case TOK_MOD_ASSIGN: return 0x25;
case TOK_AND_ASSIGN: return 0x26;
case TOK_OR_ASSIGN:  return 0x7C;
case TOK_XOR_ASSIGN: return 0x5E;
case TOK_SHL_ASSIGN: return TOK_SHL;
case TOK_SHR_ASSIGN: return TOK_SHR;
default: return 0;
}
}
expr_val_t parse_assign_expr(void) {
const token_t *start_tok = lex_peek();
int line = start_tok->line, col = start_tok->col;
expr_val_t lhs = parse_cond();
int k = lex_peek()->kind;
if (k == 0x3D || map_compound_op(k) != 0) {
lex_next();
if (!lhs.is_lvalue || lhs.type->kind == TY_ARRAY || lhs.type->kind == TY_FUNC) {
cc_error(line, col, "LVALUE REQUIRED AS LEFT OPERAND OF ASSIGNMENT");
expr_val_t dummy = parse_assign_expr();
return dummy;
}
rv_push_a0();
if (k == 0x3D) {
expr_val_t rhs = parse_assign_expr();
if (rhs.is_lvalue && lhs.type->kind != TY_STRUCT && lhs.type->kind != TY_UNION) {
load_lvalue_to_a0(rhs.type);
}
cast_a0(type_decay(rhs.type), lhs.type);
rv_pop_a1();
store_a0_to_addr_reg(RV_A1, lhs.type);
} else {
int bop = map_compound_op(k);
rv_load(RV_A0, RV_A0, 0, lhs.type->size, lhs.type->is_unsigned);
rv_push_a0();
expr_val_t rhs = parse_assign_expr();
if (rhs.is_lvalue) load_lvalue_to_a0(rhs.type);
type_ptr_t rt = type_decay(rhs.type);
if (lhs.type->kind == TY_PTR && (bop == 0x2B || bop == 0x2D)) {
cast_a0(rt, ty_long);
if (lhs.type->base->size > 1) {
rv_li(RV_T0, lhs.type->base->size);
rv_mul(RV_A0, RV_A0, RV_T0);
}
rv_pop_a1();
if (bop == 0x2B) rv_add(RV_A0, RV_A1, RV_A0);
else            rv_sub(RV_A0, RV_A1, RV_A0);
} else {
type_ptr_t ct = type_common(lhs.type, rt);
cast_a0(rt, ct);
rv_pop_a1();
if (lhs.type->kind != ct->kind || lhs.type->size != ct->size) {
rv_mv(RV_T2, RV_A0);
rv_mv(RV_A0, RV_A1);
cast_a0(lhs.type, ct);
rv_mv(RV_A1, RV_A0);
rv_mv(RV_A0, RV_T2);
}
emit_binop_rv(bop, ct);
cast_a0(ct, lhs.type);
}
rv_pop_a1();
store_a0_to_addr_reg(RV_A1, lhs.type);
}
lhs.is_lvalue = 0;
lhs.is_const = 0;
}
return lhs;
}
expr_val_t parse_expr(void) {
expr_val_t v = parse_assign_expr();
while (lex_accept(0x2C)) {
if (v.is_lvalue) load_lvalue_to_a0(v.type);
v = parse_assign_expr();
}
return v;
}
expr_val_t parse_rvalue_expr(void) {
expr_val_t v = parse_expr();
if (v.is_lvalue) {
load_lvalue_to_a0(v.type);
v.is_lvalue = 0;
}
return v;
}
int64_t parse_const_expr(void) {
expr_val_t v = parse_cond();
if (!v.is_const) {
cc_error(lex_peek()->line, lex_peek()->col, "CONSTANT EXPRESSION REQUIRED");
return 0;
}
return v.cval;
}
