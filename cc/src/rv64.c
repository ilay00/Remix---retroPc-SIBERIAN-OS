#include "sibc_cc.h"
#include <string.h>

#define MAX_TEXT_SIZE   (512 * 1024)
#define MAX_RODATA_SIZE (256 * 1024)
#define MAX_DATA_SIZE   (256 * 1024)
#define MAX_LABELS      8192
#define MAX_FIXUPS      16384

enum {
    FIX_J_LABEL = 1,
    FIX_B_LABEL = 2,
    FIX_CALL_SYM = 3,
    FIX_ADDR_SYM = 4,
    FIX_ADDR_SEC = 5,
    FIX_DATA_RODATA = 6
};

typedef struct {
    int      kind;
    uint32_t text_off;
    int      target_id;
    uint32_t sec_off;
    sym_t   *sym;
} fixup_t;

static uint8_t  *sec_text;
static uint32_t  text_len;

static uint8_t  *sec_rodata;
static uint32_t  rodata_len;

static uint8_t  *sec_data;
static uint32_t  data_len;

static uint32_t  bss_len;

static int32_t  *label_pos;
static int       label_count;

static fixup_t  *fixups;
static int       fixup_count;

void rv_init(void) {
    sec_text   = (uint8_t *)arena_alloc(MAX_TEXT_SIZE, 16);
    sec_rodata = (uint8_t *)arena_alloc(MAX_RODATA_SIZE, 16);
    sec_data   = (uint8_t *)arena_alloc(MAX_DATA_SIZE, 16);
    label_pos  = (int32_t *)arena_alloc(MAX_LABELS * sizeof(int32_t), 4);
    fixups     = (fixup_t *)arena_alloc(MAX_FIXUPS * sizeof(fixup_t), 8);

    text_len    = 0;
    rodata_len  = 0;
    data_len    = 0;
    bss_len     = 0;
    label_count = 0;
    fixup_count = 0;

    rv_emit32(0x0000006F);
    rv_emit32(0x30424953);
    rv_emit32(0);
    rv_emit32(0);
}

uint32_t rv_text_pos(void) {
    return text_len;
}

void rv_emit32(uint32_t inst) {
    if (text_len + 4 > MAX_TEXT_SIZE) {
        cc_error(0, 0, "TEXT SECTION OVERFLOW");
        return;
    }
    sec_text[text_len + 0] = (uint8_t)(inst & 0xFF);
    sec_text[text_len + 1] = (uint8_t)((inst >> 8) & 0xFF);
    sec_text[text_len + 2] = (uint8_t)((inst >> 16) & 0xFF);
    sec_text[text_len + 3] = (uint8_t)((inst >> 24) & 0xFF);
    text_len += 4;
}

static void rv_patch32(uint32_t off, uint32_t inst) {
    sec_text[off + 0] = (uint8_t)(inst & 0xFF);
    sec_text[off + 1] = (uint8_t)((inst >> 8) & 0xFF);
    sec_text[off + 2] = (uint8_t)((inst >> 16) & 0xFF);
    sec_text[off + 3] = (uint8_t)((inst >> 24) & 0xFF);
}

static uint32_t rv_read32(uint32_t off) {
    return (uint32_t)sec_text[off] |
           ((uint32_t)sec_text[off + 1] << 8) |
           ((uint32_t)sec_text[off + 2] << 16) |
           ((uint32_t)sec_text[off + 3] << 24);
}

static void add_fixup(int kind, uint32_t text_off, int target_id, uint32_t sec_off, sym_t *sym) {
    if (fixup_count >= MAX_FIXUPS) {
        cc_error(0, 0, "TOO MANY FIXUPS");
        return;
    }
    fixups[fixup_count].kind      = kind;
    fixups[fixup_count].text_off  = text_off;
    fixups[fixup_count].target_id = target_id;
    fixups[fixup_count].sec_off   = sec_off;
    fixups[fixup_count].sym       = sym;
    fixup_count++;
}

void rv_add_data_rodata_reloc(uint32_t data_off, uint32_t rodata_off) {
    add_fixup(FIX_DATA_RODATA, data_off, 0, rodata_off, NULL);
}

int rv_new_label(void) {
    if (label_count >= MAX_LABELS) {
        cc_error(0, 0, "TOO MANY LABELS");
        return 0;
    }
    int id = label_count++;
    label_pos[id] = -1;
    return id;
}

void rv_bind_label(int label_id) {
    if (label_id >= 0 && label_id < label_count) {
        label_pos[label_id] = (int32_t)text_len;
    }
}

static uint32_t enc_r(uint32_t funct7, int rs2, int rs1, uint32_t funct3, int rd, uint32_t opcode) {
    return ((funct7 & 0x7F) << 25) |
           (((uint32_t)rs2 & 0x1F) << 20) |
           (((uint32_t)rs1 & 0x1F) << 15) |
           ((funct3 & 0x7) << 12) |
           (((uint32_t)rd & 0x1F) << 7) |
           (opcode & 0x7F);
}

static uint32_t enc_i(int imm, int rs1, uint32_t funct3, int rd, uint32_t opcode) {
    return (((uint32_t)imm & 0xFFF) << 20) |
           (((uint32_t)rs1 & 0x1F) << 15) |
           ((funct3 & 0x7) << 12) |
           (((uint32_t)rd & 0x1F) << 7) |
           (opcode & 0x7F);
}

static uint32_t enc_s(int imm, int rs2, int rs1, uint32_t funct3, uint32_t opcode) {
    uint32_t u = (uint32_t)imm;
    return (((u >> 5) & 0x7F) << 25) |
           (((uint32_t)rs2 & 0x1F) << 20) |
           (((uint32_t)rs1 & 0x1F) << 15) |
           ((funct3 & 0x7) << 12) |
           ((u & 0x1F) << 7) |
           (opcode & 0x7F);
}

static uint32_t enc_b(int imm, int rs2, int rs1, uint32_t funct3, uint32_t opcode) {
    uint32_t u = (uint32_t)imm;
    return (((u >> 12) & 0x1) << 31) |
           (((u >> 5) & 0x3F) << 25) |
           (((uint32_t)rs2 & 0x1F) << 20) |
           (((uint32_t)rs1 & 0x1F) << 15) |
           ((funct3 & 0x7) << 12) |
           (((u >> 1) & 0xF) << 8) |
           (((u >> 11) & 0x1) << 7) |
           (opcode & 0x7F);
}

static uint32_t enc_u(uint32_t imm20, int rd, uint32_t opcode) {
    return (imm20 << 12) | (((uint32_t)rd & 0x1F) << 7) | (opcode & 0x7F);
}

static uint32_t enc_j(int imm, int rd, uint32_t opcode) {
    uint32_t u = (uint32_t)imm;
    return (((u >> 20) & 0x1) << 31) |
           (((u >> 1) & 0x3FF) << 21) |
           (((u >> 11) & 0x1) << 20) |
           (((u >> 12) & 0xFF) << 12) |
           (((uint32_t)rd & 0x1F) << 7) |
           (opcode & 0x7F);
}

void rv_emit_j(int label_id) {
    add_fixup(FIX_J_LABEL, text_len, label_id, 0, NULL);
    rv_emit32(enc_j(0, RV_ZERO, 0x6F));
}

static void rv_emit_branch(uint32_t funct3, int rs1, int rs2, int label_id) {
    rv_emit32(enc_b(8, rs2, rs1, funct3 ^ 1U, 0x63));
    add_fixup(FIX_J_LABEL, text_len, label_id, 0, NULL);
    rv_emit32(enc_j(0, RV_ZERO, 0x6F));
}

void rv_emit_beq(int rs1, int rs2, int label_id)  { rv_emit_branch(0, rs1, rs2, label_id); }
void rv_emit_bne(int rs1, int rs2, int label_id)  { rv_emit_branch(1, rs1, rs2, label_id); }
void rv_emit_blt(int rs1, int rs2, int label_id)  { rv_emit_branch(4, rs1, rs2, label_id); }
void rv_emit_bge(int rs1, int rs2, int label_id)  { rv_emit_branch(5, rs1, rs2, label_id); }
void rv_emit_bltu(int rs1, int rs2, int label_id) { rv_emit_branch(6, rs1, rs2, label_id); }
void rv_emit_bgeu(int rs1, int rs2, int label_id) { rv_emit_branch(7, rs1, rs2, label_id); }

void rv_emit_call_sym(sym_t *sym) {
    add_fixup(FIX_CALL_SYM, text_len, 0, 0, sym);
    rv_auipc(RV_RA, 0);
    rv_jalr(RV_RA, RV_RA, 0);
}

void rv_emit_addr_sym(int rd, sym_t *sym) {
    add_fixup(FIX_ADDR_SYM, text_len, 0, 0, sym);
    rv_auipc(rd, 0);
    rv_addi(rd, rd, 0);
}

void rv_emit_addr_sec(int rd, int sec_id, uint32_t sec_off) {
    add_fixup(FIX_ADDR_SEC, text_len, sec_id, sec_off, NULL);
    rv_auipc(rd, 0);
    rv_addi(rd, rd, 0);
}

void rv_resolve_sym(sym_t *sym) {
    (void)sym;
}

uint32_t rv_add_rodata(const void *data, uint32_t len, uint32_t align) {
    if (align == 0) align = 1;
    uint32_t mask = align - 1;
    rodata_len = (rodata_len + mask) & ~mask;
    if (rodata_len + len > MAX_RODATA_SIZE) {
        cc_error(0, 0, "RODATA OVERFLOW");
        return 0;
    }
    uint32_t off = rodata_len;
    if (data && len > 0) memcpy(sec_rodata + off, data, len);
    rodata_len += len;
    return off;
}

uint32_t rv_alloc_data(uint32_t len, uint32_t align) {
    if (align == 0) align = 1;
    uint32_t mask = align - 1;
    data_len = (data_len + mask) & ~mask;
    if (data_len + len > MAX_DATA_SIZE) {
        cc_error(0, 0, "DATA OVERFLOW");
        return 0;
    }
    uint32_t off = data_len;
    memset(sec_data + off, 0, len);
    data_len += len;
    return off;
}

void rv_write_data(uint32_t off, const void *src, uint32_t len) {
    if (off + len <= MAX_DATA_SIZE && src && len > 0) {
        memcpy(sec_data + off, src, len);
    }
}

uint32_t rv_alloc_bss(uint32_t len, uint32_t align) {
    if (align == 0) align = 1;
    uint32_t mask = align - 1;
    bss_len = (bss_len + mask) & ~mask;
    uint32_t off = bss_len;
    bss_len += len;
    return off;
}

void rv_addi(int rd, int rs1, int imm)   { rv_emit32(enc_i(imm, rs1, 0, rd, 0x13)); }
void rv_addiw(int rd, int rs1, int imm)  { rv_emit32(enc_i(imm, rs1, 0, rd, 0x1B)); }
void rv_add(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x00, rs2, rs1, 0, rd, 0x33)); }
void rv_addw(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x00, rs2, rs1, 0, rd, 0x3B)); }
void rv_sub(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x20, rs2, rs1, 0, rd, 0x33)); }
void rv_subw(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x20, rs2, rs1, 0, rd, 0x3B)); }
void rv_mul(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x01, rs2, rs1, 0, rd, 0x33)); }
void rv_mulw(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x01, rs2, rs1, 0, rd, 0x3B)); }
void rv_div(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x01, rs2, rs1, 4, rd, 0x33)); }
void rv_divu(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x01, rs2, rs1, 5, rd, 0x33)); }
void rv_divw(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x01, rs2, rs1, 4, rd, 0x3B)); }
void rv_divuw(int rd, int rs1, int rs2)  { rv_emit32(enc_r(0x01, rs2, rs1, 5, rd, 0x3B)); }
void rv_rem(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x01, rs2, rs1, 6, rd, 0x33)); }
void rv_remu(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x01, rs2, rs1, 7, rd, 0x33)); }
void rv_remw(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x01, rs2, rs1, 6, rd, 0x3B)); }
void rv_remuw(int rd, int rs1, int rs2)  { rv_emit32(enc_r(0x01, rs2, rs1, 7, rd, 0x3B)); }

void rv_and(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x00, rs2, rs1, 7, rd, 0x33)); }
void rv_andi(int rd, int rs1, int imm)   { rv_emit32(enc_i(imm, rs1, 7, rd, 0x13)); }
void rv_or(int rd, int rs1, int rs2)     { rv_emit32(enc_r(0x00, rs2, rs1, 6, rd, 0x33)); }
void rv_ori(int rd, int rs1, int imm)    { rv_emit32(enc_i(imm, rs1, 6, rd, 0x13)); }
void rv_xor(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x00, rs2, rs1, 4, rd, 0x33)); }
void rv_xori(int rd, int rs1, int imm)   { rv_emit32(enc_i(imm, rs1, 4, rd, 0x13)); }

void rv_sll(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x00, rs2, rs1, 1, rd, 0x33)); }
void rv_slli(int rd, int rs1, int shamt) { rv_emit32(enc_i(shamt & 0x3F, rs1, 1, rd, 0x13)); }
void rv_sllw(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x00, rs2, rs1, 1, rd, 0x3B)); }
void rv_slliw(int rd, int rs1, int shamt){ rv_emit32(enc_i(shamt & 0x1F, rs1, 1, rd, 0x1B)); }
void rv_srl(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x00, rs2, rs1, 5, rd, 0x33)); }
void rv_srli(int rd, int rs1, int shamt) { rv_emit32(enc_i(shamt & 0x3F, rs1, 5, rd, 0x13)); }
void rv_srlw(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x00, rs2, rs1, 5, rd, 0x3B)); }
void rv_srliw(int rd, int rs1, int shamt){ rv_emit32(enc_i(shamt & 0x1F, rs1, 5, rd, 0x1B)); }
void rv_sra(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x20, rs2, rs1, 5, rd, 0x33)); }
void rv_srai(int rd, int rs1, int shamt) { rv_emit32(enc_i(0x400 | (shamt & 0x3F), rs1, 5, rd, 0x13)); }
void rv_sraw(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x20, rs2, rs1, 5, rd, 0x3B)); }
void rv_sraiw(int rd, int rs1, int shamt){ rv_emit32(enc_i(0x400 | (shamt & 0x1F), rs1, 5, rd, 0x1B)); }
void rv_slt(int rd, int rs1, int rs2)    { rv_emit32(enc_r(0x00, rs2, rs1, 2, rd, 0x33)); }
void rv_slti(int rd, int rs1, int imm)   { rv_emit32(enc_i(imm, rs1, 2, rd, 0x13)); }
void rv_sltu(int rd, int rs1, int rs2)   { rv_emit32(enc_r(0x00, rs2, rs1, 3, rd, 0x33)); }
void rv_sltiu(int rd, int rs1, int imm)  { rv_emit32(enc_i(imm, rs1, 3, rd, 0x13)); }
void rv_lui(int rd, uint32_t imm20)      { rv_emit32(enc_u(imm20 & 0xFFFFF, rd, 0x37)); }
void rv_auipc(int rd, uint32_t imm20)    { rv_emit32(enc_u(imm20 & 0xFFFFF, rd, 0x17)); }
void rv_jalr(int rd, int rs1, int imm)   { rv_emit32(enc_i(imm, rs1, 0, rd, 0x67)); }
void rv_mv(int rd, int rs)               { if (rd != rs) rv_addi(rd, rs, 0); }
void rv_li(int rd, int64_t val) {
if (val >= -2048 && val <= 2047) {
rv_addi(rd, RV_ZERO, (int)val);
return;
}
if (val >= -2147483648LL && val <= 2147483647LL) {
int32_t v32 = (int32_t)val;
uint32_t hi = ((uint32_t)v32 + 0x800U) >> 12;
int32_t lo = v32 - (int32_t)(hi << 12);
rv_lui(rd, hi);
if (lo != 0) rv_addiw(rd, rd, lo);
return;
}
uint64_t u = (uint64_t)val;
int32_t lo32 = (int32_t)(u & 0xFFFFFFFFULL);
int64_t hi_part = (int64_t)(u - (uint64_t)(int64_t)lo32);
int32_t hi32 = (int32_t)(hi_part >> 32);
rv_li(rd, (int64_t)hi32);
rv_slli(rd, rd, 32);
if (lo32 != 0) {
uint32_t hi = ((uint32_t)lo32 + 0x800U) >> 12;
int32_t lo = lo32 - (int32_t)(hi << 12);
if (hi != 0) {
rv_lui(RV_T6, hi);
rv_add(rd, rd, RV_T6);
}
if (lo != 0) {
rv_addi(rd, rd, lo);
}
}
}
void rv_load(int rd, int base, int offset, int size, int is_unsigned) {
int eff_base = base;
int eff_off  = offset;
if (offset < -2048 || offset > 2047) {
rv_li(RV_T5, offset);
rv_add(RV_T5, base, RV_T5);
eff_base = RV_T5;
eff_off  = 0;
}
uint32_t funct3 = 0;
if (size == 1)      funct3 = is_unsigned ? 4 : 0;
else if (size == 2) funct3 = is_unsigned ? 5 : 1;
else if (size == 4) funct3 = is_unsigned ? 6 : 2;
else                funct3 = 3;
rv_emit32(enc_i(eff_off, eff_base, funct3, rd, 0x03));
}
void rv_store(int rs, int base, int offset, int size) {
int eff_base = base;
int eff_off  = offset;
if (offset < -2048 || offset > 2047) {
rv_li(RV_T5, offset);
rv_add(RV_T5, base, RV_T5);
eff_base = RV_T5;
eff_off  = 0;
}
uint32_t funct3 = 0;
if (size == 1)      funct3 = 0;
else if (size == 2) funct3 = 1;
else if (size == 4) funct3 = 2;
else                funct3 = 3;
rv_emit32(enc_s(eff_off, rs, eff_base, funct3, 0x23));
}
void rv_push_a0(void) {
rv_addi(RV_SP, RV_SP, -16);
rv_store(RV_A0, RV_SP, 0, 8);
}
void rv_pop_a1(void) {
rv_load(RV_A1, RV_SP, 0, 8, 0);
rv_addi(RV_SP, RV_SP, 16);
}
void rv_pop_reg(int rd) {
rv_load(rd, RV_SP, 0, 8, 0);
rv_addi(RV_SP, RV_SP, 16);
}
static void patch_auipc_pair(uint32_t off, int32_t delta) {
uint32_t inst0 = rv_read32(off);
uint32_t inst1 = rv_read32(off + 4);
uint32_t hi = ((uint32_t)delta + 0x800U) >> 12;
int32_t  lo = delta - (int32_t)(hi << 12);
inst0 = (inst0 & 0xFFFU) | (hi << 12);
inst1 = (inst1 & 0xFFFFFU) | (((uint32_t)lo & 0xFFFU) << 20);
rv_patch32(off, inst0);
rv_patch32(off + 4, inst1);
}
int rv_finish_and_write(const char *out_path, const char *lst_path, uint32_t *out_file_size) {
sym_t *entry = sym_find("app_main");
if (!entry || entry->kind != SYM_FUNC || !entry->is_defined) {
cc_error(0, 0, "UNDEFINED ENTRY: app_main");
return -1;
}
uint32_t real_start_off = text_len;
rv_addi(RV_SP, RV_SP, -16);
rv_store(RV_RA, RV_SP, 0, 8);
rv_emit_call_sym(entry);
rv_load(RV_RA, RV_SP, 0, 8, 0);
rv_addi(RV_SP, RV_SP, 16);
rv_jalr(RV_ZERO, RV_RA, 0);
rv_patch32(0, enc_j((int32_t)real_start_off, RV_ZERO, 0x6F));
uint32_t rodata_base = (text_len + 7U) & ~7U;
uint32_t data_base   = (rodata_base + rodata_len + 7U) & ~7U;
uint32_t file_size   = (data_base + data_len + 7U) & ~7U;
uint32_t image_size  = (file_size + bss_len + 7U) & ~7U;
if (image_size > 6U * 1024U * 1024U) {
cc_error(0, 0, "IMAGE EXCEEDS 6 MB");
return -1;
}
rv_patch32(8, image_size);
for (int i = 0; i < fixup_count; i++) {
fixup_t *fx = &fixups[i];
if (fx->kind == FIX_J_LABEL) {
int32_t target = label_pos[fx->target_id];
if (target < 0) {
cc_error(0, 0, "UNRESOLVED LABEL");
return -1;
}
int32_t delta = target - (int32_t)fx->text_off;
rv_patch32(fx->text_off, enc_j(delta, RV_ZERO, 0x6F));
} else if (fx->kind == FIX_B_LABEL) {
int32_t target = label_pos[fx->target_id];
if (target < 0) {
cc_error(0, 0, "UNRESOLVED BRANCH LABEL");
return -1;
}
int32_t delta = target - (int32_t)fx->text_off;
if (delta < -4096 || delta > 4094) {
cc_error(0, 0, "BRANCH OUT OF RANGE");
return -1;
}
uint32_t old = rv_read32(fx->text_off);
int rs1 = (int)((old >> 15) & 0x1F);
int rs2 = (int)((old >> 20) & 0x1F);
uint32_t funct3 = (old >> 12) & 0x7;
rv_patch32(fx->text_off, enc_b(delta, rs2, rs1, funct3, 0x63));
} else if (fx->kind == FIX_CALL_SYM || fx->kind == FIX_ADDR_SYM) {
sym_t *s = fx->sym;
if (!s || !s->is_defined) {
cc_error(0, 0, "UNRESOLVED SYMBOL: %s", s ? s->name : "?");
return -1;
}
uint32_t target_off = 0;
if (s->sec_id == SEC_TEXT)        target_off = s->section_off;
else if (s->sec_id == SEC_RODATA) target_off = rodata_base + s->section_off;
else if (s->sec_id == SEC_DATA)   target_off = data_base + s->section_off;
else if (s->sec_id == SEC_BSS)    target_off = file_size + s->section_off;
int32_t delta = (int32_t)target_off - (int32_t)fx->text_off;
patch_auipc_pair(fx->text_off, delta);
} else if (fx->kind == FIX_ADDR_SEC) {
uint32_t target_off = 0;
if (fx->target_id == SEC_TEXT)        target_off = fx->sec_off;
else if (fx->target_id == SEC_RODATA) target_off = rodata_base + fx->sec_off;
else if (fx->target_id == SEC_DATA)   target_off = data_base + fx->sec_off;
else if (fx->target_id == SEC_BSS)    target_off = file_size + fx->sec_off;
int32_t delta = (int32_t)target_off - (int32_t)fx->text_off;
patch_auipc_pair(fx->text_off, delta);
} else if (fx->kind == FIX_DATA_RODATA) {
uint64_t addr = IMG_BASE_ADDR + (uint64_t)rodata_base + (uint64_t)fx->sec_off;
for (int b = 0; b < 8; b++) {
sec_data[fx->text_off + (uint32_t)b] = (uint8_t)((addr >> (b * 8)) & 0xFFU);
}
}
}
if (cc_has_errors()) return -1;
uint8_t *img = (uint8_t *)arena_alloc(file_size, 16);
if (!img) return -1;
memcpy(img, sec_text, text_len);
if (rodata_len > 0) memcpy(img + rodata_base, sec_rodata, rodata_len);
if (data_len > 0)   memcpy(img + data_base, sec_data, data_len);
if (out_file_size) *out_file_size = file_size;
if (lst_path) {
char *lst = (char *)arena_alloc(text_len * 8 + 256, 4);
if (lst) {
size_t p = 0;
static const char hx[] = "0123456789abcdef";
for (uint32_t off = 0; off < text_len; off += 4) {
uint64_t addr = IMG_BASE_ADDR + off;
uint32_t w = rv_read32(off);
for (int d = 7; d >= 0; d--) lst[p++] = hx[(addr >> (d * 4)) & 0xF];
lst[p++] = ':'; lst[p++] = ' ';
for (int d = 7; d >= 0; d--) lst[p++] = hx[(w >> (d * 4)) & 0xF];
lst[p++] = '\n';
}
io_write_file(lst_path, lst, p);
}
}
return io_write_file(out_path, img, file_size);
}
void rv_patch_prologue(uint32_t pos, uint32_t w0, uint32_t w1, uint32_t w2) {
    rv_patch32(pos + 0, w0);
    rv_patch32(pos + 4, w1);
    rv_patch32(pos + 8, w2);
    rv_patch32(pos + 12, 0x00000013U);
}
void rv_patch_prologue_big(uint32_t pos, uint32_t end_pos, int aligned_big) {
    (void)end_pos;
    uint32_t bhi = ((uint32_t)(-aligned_big)) >> 12;
    uint32_t phi = ((uint32_t)aligned_big) >> 12;
    uint32_t i0 = (bhi << 12) | (RV_T0 << 7) | 0x37U;
    uint32_t i1 = ((uint32_t)RV_T0 << 20) | ((uint32_t)RV_SP << 15) | ((uint32_t)RV_SP << 7) | 0x33U;
    uint32_t i2 = (phi << 12) | (RV_T1 << 7) | 0x37U;
    uint32_t i3 = ((uint32_t)RV_T1 << 20) | ((uint32_t)RV_SP << 15) | ((uint32_t)RV_T1 << 7) | 0x33U;
    rv_patch32(pos + 0, i0);
    rv_patch32(pos + 4, i1);
    rv_patch32(pos + 8, i2);
    rv_patch32(pos + 12, i3);
}
