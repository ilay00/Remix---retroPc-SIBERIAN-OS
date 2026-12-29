"""sibemu.py - эмулятор оболочки Siberian OS на ПК (RISC-V RV64, Unicorn) для проверки программ и компилятора без платы.

Установка:   pip install unicorn
Файлы:       каталог ./fs/ (или переменная SIB_FS) играет роль SD-карты: fat_load/fat_save читают и пишут туда.
Запуск программы:     python3 sibemu.py fs/PROG.BIN
Запуск компилятора:   python3 sibemu.py CC.BIN "TEST.C TEST.BIN"    (результат появится в ./fs/TEST.BIN)
После выхода проверяет: вернулась ли программа в вызывающего (ra), цел ли sp, сохранены ли s0..s11, что в a0.
Фиксированные области компилятора 0x41000000/0x41F00000 замаплены (DRAM до 0x44000000).
Версия API таблицы - 8; недостающие функции ядра логируются как [api имя].
"""
import sys, struct, os
from unicorn import *
from unicorn.riscv_const import *

BASE=0x40100000; STACK_TOP=0x40800000
API=0x50000000; STUB=0x50010000; SENT=0x50020000
import os
FS=os.environ.get('SIB_FS','./fs/')
if not FS.endswith('/'): FS+='/'
NAMES="draw_text clear getkey con_open con_clear con_putc con_puts con_color fat_load con_cols con_rows con_print_at ticks_ms fat_dir fat_save fat_delete sd_selftest gfx_open gfx_close gfx_tile_def gfx_set gfx_row gfx_col gfx_fill gfx_scroll gfx_sprite gfx_sprite_move gfx_sync gfx_scroll_px gfx_split gfx_raw gfx_wait_ack link_div link_reset delay_ms".split()

def run(binpath, args, maxins=200_000_000, check=True):
    uc=Uc(UC_ARCH_RISCV, UC_MODE_RISCV64)
    uc.mem_map(BASE, 8*1024*1024)            # 0x40100000..0x40900000 (покрывает образ и стек)
    uc.mem_map(API, 0x1000); uc.mem_map(STUB,0x1000); uc.mem_map(SENT,0x1000); uc.mem_map(0x40900000, 0x44000000-0x40900000)
    data=open(binpath,'rb').read()
    uc.mem_write(BASE,data)
    uc.mem_write(API, struct.pack('<Q',8))
    for i in range(len(NAMES)): uc.mem_write(STUB+4*i, struct.pack('<I',0x00008067))  # ret
    for i,n in enumerate(NAMES):
        uc.mem_write(API+8+8*i, struct.pack('<Q',STUB+4*i))
    ARGS=0x50030000; uc.mem_map(ARGS,0x1000); uc.mem_write(ARGS,args.encode()+b'\0')
    out=[]
    def cstr(a):
        s=b''
        while True:
            c=uc.mem_read(a,1)[0]
            if c==0: return s.decode('latin1')
            s+=bytes([c]); a+=1
    def hook(uc,addr,size,ud):
        if addr==SENT:
            uc.emu_stop(); return
        if STUB<=addr<STUB+0x1000:
            n=NAMES[(addr-STUB)//4]
            a0=uc.reg_read(UC_RISCV_REG_X10); a1=uc.reg_read(UC_RISCV_REG_X11); a2=uc.reg_read(UC_RISCV_REG_X12)
            ret=0
            if n=='con_puts': out.append(cstr(a0))
            elif n=='con_putc': out.append(chr(a0&0xff))
            elif n=='fat_load':
                p=cstr(a0).upper()
                try: d=open(FS+p,'rb').read()
                except: ret=-1
                else:
                    d=d[:a2]; uc.mem_write(a1,d); ret=len(d)
            elif n=='fat_save':
                p=cstr(a0).upper(); d=bytes(uc.mem_read(a1,a2)); open(FS+p,'wb').write(d); ret=0
            elif n=='getkey': ret=-1&0xffffffffffffffff
            elif n=='con_cols': ret=38
            elif n=='con_rows': ret=23
            elif n=='ticks_ms': ret=1000
            else: out.append('[api %s]'%n)
            uc.reg_write(UC_RISCV_REG_X10, ret&0xffffffffffffffff)
    uc.hook_add(UC_HOOK_CODE, hook, begin=STUB, end=SENT+4)
    # регистры как у оболочки
    init={UC_RISCV_REG_X2:STACK_TOP, UC_RISCV_REG_X1:SENT, UC_RISCV_REG_X10:API, UC_RISCV_REG_X11:ARGS,
          UC_RISCV_REG_X8:0x1111111111111111, UC_RISCV_REG_X9:0x2222222222222222,
          UC_RISCV_REG_X18:0x3333333333333333, UC_RISCV_REG_X19:0x4444444444444444,
          UC_RISCV_REG_X20:0x5555555555555555, UC_RISCV_REG_X21:0x6666666666666666,
          UC_RISCV_REG_X22:0x7777777777777777, UC_RISCV_REG_X23:0x8888888888888888,
          UC_RISCV_REG_X24:0x9999999999999999, UC_RISCV_REG_X25:0xaaaaaaaaaaaaaaaa,
          UC_RISCV_REG_X26:0xbbbbbbbbbbbbbbbb, UC_RISCV_REG_X27:0xcccccccccccccccc,
          UC_RISCV_REG_X3:0x5a5a5a5a5a5a5a5a, UC_RISCV_REG_X4:0x6b6b6b6b6b6b6b6b}
    for r,v in init.items(): uc.reg_write(r,v)
    err=None
    try: uc.emu_start(BASE, 0, count=maxins)
    except UcError as e: err=e
    pc=uc.reg_read(UC_RISCV_REG_PC)
    res=dict(out=''.join(out), pc=pc, err=err, a0=uc.reg_read(UC_RISCV_REG_X10), sp=uc.reg_read(UC_RISCV_REG_X2),
        ra=uc.reg_read(UC_RISCV_REG_X1))
    names={'s0':UC_RISCV_REG_X8,'s1':UC_RISCV_REG_X9,'s2':UC_RISCV_REG_X18,'s3':UC_RISCV_REG_X19,'s4':UC_RISCV_REG_X20,'s5':UC_RISCV_REG_X21,'s6':UC_RISCV_REG_X22,'s7':UC_RISCV_REG_X23,'s8':UC_RISCV_REG_X24,'s9':UC_RISCV_REG_X25,'s10':UC_RISCV_REG_X26,'s11':UC_RISCV_REG_X27,'gp':UC_RISCV_REG_X3,'tp':UC_RISCV_REG_X4}
    res['regs']={n:hex(uc.reg_read(r)) for n,r in names.items()}
    return res

if __name__=='__main__':
    if len(sys.argv) < 2:
        print(__doc__); sys.exit(1)
    r=run(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else '')
    print('--- вывод программы ---'); print(r['out'])
    ok = (r['ra'] == SENT)
    print('--- состояние при выходе ---')
    print('вернулась в вызывающего (ra == адрес возврата):', ok)
    print('sp:', hex(r['sp']), '(ожидалось', hex(STACK_TOP)+')', '| a0 (код возврата):', hex(r['a0']))
    ch=[n for n,v in r['regs'].items() if n.startswith('s') and v not in ('0x1111111111111111','0x2222222222222222','0x3333333333333333','0x4444444444444444','0x5555555555555555','0x6666666666666666','0x7777777777777777','0x8888888888888888','0x9999999999999999','0xaaaaaaaaaaaaaaaa','0xbbbbbbbbbbbbbbbb','0xcccccccccccccccc')]
    print('испорченные s-регистры:', ch or 'нет')
    if r['err'] and not ok: print('ошибка эмуляции:', r['err'], 'pc =', hex(r['pc']))
