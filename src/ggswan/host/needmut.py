#!/usr/bin/env python3
"""Is drctest.py --scan a test? Mistakes put into flags_need (drc/drc.c,
patch 524) on purpose, one at a time - each makes it say of a flag "not
read after this exit" where the code does read it - and drctest.py --scan
run on a library built with each. A mistake is found when an address
fails; one that none fails for is a hole in the test (patch 524: all 21
found). (Not need_at's rule - is the code looked at the code that will
run there later: no run of the code as it is now can show that.)
usage: needmut.py [addresses for each seed, 100000 if not given; two seeds]
Each mistake is a piece of drc.c's text and what takes its place: if the
file has changed and the piece is no longer there once, that one is said
to be out of date and left out."""
import os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..')
N = sys.argv[1] if len(sys.argv) > 1 else '100000'
src = open(os.path.join(SRC, 'drc', 'drc.c')).read()
RD = "    return S->fread;\n}\n\n/*\n * The instructions without a prefix as flags_need wants them"
LEN = "            kind = q >> 2;\n            len = q & 3;"
muts = [
 ("ADC and SBC A,r read nothing",
  "        case NQ_ALLC: need |= FC & (uint8_t) ~wr; wr = FALL; break;", "        case NQ_ALLC: wr = FALL; break;"),
 ("RLA, RRA and CCF read nothing",
  "        case NQ_HNCC: need |= FC & (uint8_t) ~wr; wr |= FH | FN | FC; break;", "        case NQ_HNCC: wr |= FH | FN | FC; break;"),
 ("DAA reads nothing",
  "        case NQ_DAA: need |= (FC | FN | FH) & (uint8_t) ~wr; wr = FALL; break;", "        case NQ_DAA: wr = FALL; break;"),
 ("ADC and SBC A,(IX+d) read nothing",
  RD, "    if ((S->pre == 0xDD || S->pre == 0xFD) && !S->cb && (op == 0x8E || op == 0x9E)) return 0;\n" + RD),
 ("ADC and SBC HL,rr read nothing",
  RD, "    if (S->pre == 0xED && (op & 0xC7) == 0x42) return 0;\n" + RD),
 ("JR cc reads nothing",
  "            if (op != 0x10) need |= cc_flag[(op >> 4) & 1] & (uint8_t) ~wr;   // (DJNZ: none)\n", ""),
 ("JP cc, CALL cc: Z for NZ to C, C for the others (decode() before patch 524)",
  "        case NQ_JPC: case NQ_CALLC:\n            need |= cc_flag[(op >> 4) & 3] & (uint8_t) ~wr;",
  "        case NQ_JPC: case NQ_CALLC:\n            need |= cc_flag[(op >> 5) & 1] & (uint8_t) ~wr;"),
 ("RET cc reads nothing",
  "        case NQ_RETC:\n            need |= cc_flag[(op >> 4) & 3] & (uint8_t) ~wr;", "        case NQ_RETC:"),
 ("INC r writes C too",
  "        case NQ_NOC: wr |= FALL & ~FC; break;", "        case NQ_NOC: wr = FALL; break;"),
 ("ADD HL,rr, RLCA, SCF write every flag",
  "        case NQ_HNC: wr |= FH | FN | FC; break;", "        case NQ_HNC: wr = FALL; break;"),
 ("CPL writes every flag",
  "        case NQ_CPL: wr |= FH | FN; break;", "        case NQ_CPL: wr = FALL; break;"),
 ("BIT b,r writes C too",
  "            len = 2;\n            kind = c >= 0x80 ? NQ_NONE : c >= 0x40 ? NQ_NOC", "            len = 2;\n            kind = c >= 0x80 ? NQ_NONE : c >= 0x40 ? NQ_ALL"),
 ("LD A,n taken as one byte long",
  LEN, LEN + " if (b == 0x3E) len = 1;"),
 ("LD HL,nn taken as two bytes long",
  LEN, LEN + " if (b == 0x21) len = 2;"),
 ("the other way of a conditional jump is not looked at",
  "                w_pc[ways] = nx; w_wr[ways] = wr; w_sd[ways] = sd; w_ret[ways] = ret;\n                ways++;",
  "                w_pc[ways] = nx; w_wr[ways] = wr; w_sd[ways] = sd; w_ret[ways] = ret;"),
 ("PUSH AF, EI, JP (HL), RST: nothing read after them",
  "        case NQ_READ: need |= FALL & (uint8_t) ~wr; continue;", "        case NQ_READ: wr = FALL; continue;"),
 ("no steps left: nothing read after",
  "        if (!steps || (ask && !need_at(pc, from))) { need |= FALL & (uint8_t) ~wr; continue; }",
  "        if (!steps || (ask && !need_at(pc, from))) { wr = FALL; continue; }"),
 ("an instruction the interpreter runs: nothing read after",
  "               ) {\n                need |= FALL & (uint8_t) ~wr;\n                continue;\n            }",
  "               ) {\n                wr = FALL;\n                continue;\n            }"),
 ("a RET goes back to the CALL whatever the stack",
  "            if (sd != 0) { need |= FALL & (uint8_t) ~wr; continue; }",
  "            if (!ret) { need |= FALL & (uint8_t) ~wr; continue; }"),
 ("a POP with nothing pushed, and the RET still comes back",
  "                sd--;   // (a POP with nothing pushed takes the return address: -1)", "                if (sd) sd--;"),
 ("EX (SP),HL, INC SP: the return address still there",
  "        case NQ_SPX: sp = 3; break;", "        case NQ_SPX: break;"),
]
found = total = 0
with tempfile.TemporaryDirectory() as tmp:
    os.makedirs(os.path.join(tmp, 'drc'))
    for h in os.listdir(os.path.join(SRC, 'drc')):
        if h.endswith('.h'):
            os.symlink(os.path.join(SRC, 'drc', h), os.path.join(tmp, 'drc', h))
    os.symlink(os.path.join(SRC, 'core'), os.path.join(tmp, 'core'))
    lib = os.path.join(tmp, 'libdrctest.so')
    for name, old, new in muts:
        if src.count(old) != 1:
            print("%-58s out of date" % name)
            continue
        total += 1
        open(os.path.join(tmp, 'drc', 'drc.c'), 'w').write(src.replace(old, new))
        subprocess.check_call(['cc', '-O2', '-w', '-shared', '-fPIC', '-o', lib, os.path.join(HERE, 'drctest_lib.c'),
                               os.path.join(SRC, 'core', 'z80.c'), os.path.join(tmp, 'drc', 'drc.c')])
        fails = 0
        for seed in ('1', '2'):
            out = subprocess.run([sys.executable, os.path.join(HERE, 'drctest.py'), lib, '0', seed, '--scan', N],
                                 capture_output=True, text=True).stdout
            fails += int(out.split('failing ')[1].split()[0])
        found += fails > 0
        print("%-58s %s (%d addresses)" % (name, "found" if fails else "NOT FOUND", fails), flush=True)
print("%d of %d mistakes found" % (found, total))
