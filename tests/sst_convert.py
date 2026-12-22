#!/usr/bin/env python3
"""Convert SingleStepTests (https://github.com/SingleStepTests) to the plain
text that tests/sst_run.c reads.

  sst_convert.py 8088 <8088/v2 folder> <out.txt> [tests per file] [--aliases]
  sst_convert.py 286  <80286/v1_real_mode folder> <out.txt> [tests per file] --moo <moo/python folder>
  sst_convert.py 386  <80386/v1_ex_real_mode folder> <out.txt> [tests per file] --moo <moo/python folder>

8088: the JSON tests with metadata.json (flags masks; with --aliases also the
8088's aliases of the 186/286 opcodes, for CPU model 8086). 286 and 386: the
MOO tests, read with moo2json.py of https://github.com/dbalsom/moo; the
undefined flags come from 80386.csv (also used for the 286), tests in
revocation_list.txt are left out.

Output, per test:
  T <file> <flags mask, hex> <name>
  I <reg>=<value> ...        initial registers
  M <n> <addr> <byte> ...    initial memory
  F <reg>=<value> ...        final registers (those that are given)
  N <n> <addr> <byte> ...    final memory (bytes at addresses in X are not compared)
  X <n> <addr> ...           memory not to compare (flags pushed by an exception)
"""
import gzip, json, os, sys, csv

def out_test(o, key, mask, name, ini, iram, fin, fram, skip=()):
    o.write('T %s %x %s\n' % (key, mask, name.replace(' ', '_')))
    o.write('I ' + ' '.join('%s=%d' % kv for kv in ini.items()) + '\n')
    o.write('M %d %s\n' % (len(iram), ' '.join('%d %d' % (a, v) for a, v in iram)))
    o.write('F ' + ' '.join('%s=%d' % kv for kv in fin.items()) + '\n')
    o.write('N %d %s\n' % (len(fram), ' '.join('%d %d' % (a, v) for a, v in fram)))
    o.write('X %d %s\n' % (len(skip), ' '.join('%d' % a for a in skip)))

def conv_8088(src, out, n, aliases):
    meta = json.load(open(os.path.join(src, 'metadata.json')))['opcodes']
    # tested elsewhere or not at all: the coprocessor, HLT, interrupts (the
    # HLE uses F1), wait
    skip = {'9B', 'F4', 'D8', 'D9', 'DA', 'DB', 'DC', 'DD', 'DE', 'DF', 'CC', 'CD', 'CE', 'CF', 'F1'}
    with open(out, 'w') as o:
        for fn in sorted(os.listdir(src)):
            if not fn.endswith('.json.gz'): continue
            key = fn[:-8]; parts = key.split('.'); op = parts[0]
            md = meta.get(op, {})
            if len(parts) > 1: md = md.get('reg', {}).get(parts[1], {})
            st = md.get('status')
            if op in skip or st in ('prefix', 'fpu', 'undefined'): continue
            if st == 'alias' and not aliases: continue
            if not aliases and ((op >= '60' and op <= '6F') or op in ('C0', 'C1', 'C8', 'C9', '0F')): continue
            mask = md.get('flags-mask', 0xFFFF)
            for t in json.load(gzip.open(os.path.join(src, fn)))[:n]:
                ini = dict(t['initial']['regs']); fin = t['final']['regs']
                skipm = []
                sp0 = ini['sp']; sp1 = fin.get('sp', sp0)
                if ((sp0 - sp1) & 0xFFFF) == 6 and op not in ('9C', 'E8', 'FF', '9A'):
                    # a divide error pushed flags, CS and IP: its flags are partly undefined
                    a = (fin.get('ss', ini['ss']) * 16 + ((sp1 + 4) & 0xFFFF)) & 0xFFFFF
                    skipm = [a, (a + 1) & 0xFFFFF]
                out_test(o, key, mask, t['name'], ini, t['initial']['ram'], fin, t['final']['ram'], skipm)

# flags Intel documents as undefined (CF 1, PF 4, AF 10h, ZF 40h, SF 80h, OF 800h)
def undefined_flags(op, reg):
    if op in ('C0', 'C1', 'D0', 'D1', 'D2', 'D3'):
        return 0x810 if reg in ('4', '5', '6', '7') else 0x800   # AF, and OF when the count is not 1
    if op in ('0FA4', '0FA5', '0FAC', '0FAD'): return 0x810      # SHLD / SHRD
    if op in ('F6', 'F7') and reg in ('4', '5'): return 0xD4     # MUL, IMUL: SF ZF AF PF
    if op in ('69', '6B', '0FAF'): return 0xD4
    if op in ('F6', 'F7') and reg in ('6', '7'): return 0x8D5    # DIV, IDIV: all
    if op in ('D4', 'D5'): return 0x811                          # AAM, AAD: OF AF CF
    if op in ('27', '2F'): return 0x800                          # DAA, DAS: OF
    if op in ('37', '3F'): return 0x8C4                          # AAA, AAS: OF SF ZF PF
    if op in ('0FBC', '0FBD'): return 0x8D5 & ~0x40              # BSF, BSR: all but ZF
    if op in ('0FA3', '0FAB', '0FB3', '0FBB', '0FBA'): return 0x8D4  # BT*: all but CF
    return 0

def conv_moo(kind, src, out, n, moo):
    sys.path.insert(0, moo)
    import moo2json
    here = os.path.dirname(os.path.abspath(src.rstrip('/')))
    revoked = set()
    rl = os.path.join(here, 'revocation_list.txt')
    if os.path.exists(rl): revoked = {l.strip().lower() for l in open(rl) if l.strip()}
    # undefined flags per opcode (and reg field), from the 386 table
    umask = {}
    cf = os.path.join(here, '80386.csv')
    if not os.path.exists(cf): cf = os.path.join(os.path.dirname(here), '80386', '80386.csv')
    if os.path.exists(cf):
        for r in csv.DictReader(open(cf)):
            if r['f_umask']: umask[(r['op'], r['reg'])] = int(r['f_umask'], 16)
    with open(out, 'w') as o:
        for fn in sorted(os.listdir(src)):
            if not fn.endswith('.MOO.gz'): continue
            key = fn[:-7]; parts = key.split('.')
            op = parts[0]
            while len(op) > 2 and op[:2] in ('66', '67'): op = op[2:]
            reg = parts[1] if len(parts) > 1 else ''
            if op in ('F4', 'F1', '9B', 'CC', 'CD', 'CE', 'CF') or (len(op) == 2 and 'D8' <= op <= 'DF'): continue
            mask = umask.get((op, reg), umask.get((op, ''), 0xFFFF)) & ~undefined_flags(op, reg) & 0xFFFF
            if kind == '286': mask &= 0x0FFF   # bits 12-15 of the 286's flags in real mode: not compared
            _, tests = moo2json.parse_moo_bytes(gzip.open(os.path.join(src, fn)).read())
            for t in tests[:n]:
                if t.get('hash', '').lower() in revoked: continue
                ini = t['initial']['regs']; fin = t['final']['regs']
                skipm = []
                ex = t.get('exception')
                # a word over the end of a segment (#SS 12, #GP 13): the core,
                # like an 8086, wraps there; no game depends on the fault
                if ex and ex['number'] in (12, 13): continue
                # 386: an invalid form or a LOCK where it is not allowed (#UD,
                # 6); the 386 interpreter does not check these
                if kind == '386' and ((ex and ex['number'] == 6) or t['name'].startswith('lock ')): continue
                if ex: skipm = [ex['flag_address'], ex['flag_address'] + 1]
                out_test(o, key, mask, t['name'], ini, t['initial']['ram'], fin, t['final']['ram'], skipm)

if __name__ == '__main__':
    a = [x for x in sys.argv[1:] if not x.startswith('--')]
    kind, src, out = a[0], a[1], a[2]
    n = int(a[3]) if len(a) > 3 else 100000
    if kind == '8088': conv_8088(src, out, n, '--aliases' in sys.argv)
    else:
        moo = sys.argv[sys.argv.index('--moo') + 1]
        if moo in a: a.remove(moo)
        conv_moo(kind, src, out, n, moo)
