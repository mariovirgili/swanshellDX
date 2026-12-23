#!/usr/bin/env python3
"""Is sgstattest.c a test? Mistakes put into core/sg_stat.inc on purpose,
one at a time - each a rule left out or made weaker, so that the walk
says "not looked at" of code that does look - and sgstattest run on each:
its cases, then its random programs. A mistake is found when either says
wrong; one that neither finds is a hole in the test (patch 518: all 19
found, 18 by the cases, 19 by the random programs).
usage: sgstatmut.py [random programs for each, 3000000 if not given]
Each mistake is a piece of sg_stat.inc's text and what takes its place: if
the file has changed and the piece is no longer there, that one is said
to be out of date and left out."""
import os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CORE = os.path.join(HERE, '..', 'core')
N = sys.argv[1] if len(sys.argv) > 1 else '3000000'
inc = open(os.path.join(CORE, 'sg_stat.inc')).read()
tst = open(os.path.join(HERE, 'sgstattest.c')).read()
muts = [
 ("BIT b,A for b < 7 leaves no mark",
  """                        if (d)
                            t |= STW_Z | STW_S | STW_P;""","""                        if (d && y2 == 7)
                            t |= STW_Z | STW_S | STW_P;"""),
 ("OR A / AND A: Z not marked",
  """            return aa ? aa | STW_Z | STW_P | (a7 ? STW_S : 0) : 0;""","""            return aa ? aa | STW_P | (a7 ? STW_S : 0) : 0;"""),
 ("RRCA / RRA: the carry not marked",
  """                            if ((y & 1) ? a : a7) t |= STW_C;""","""                            if ((y & 1) ? 0 : a7) t |= STW_C;"""),
 ("a return to something pushed is followed",
  """                if (w.b[w.rsp])
                    STW_NO(pc, "a return to something pushed");""",""""""),
 ("AND n always takes bit 7's mark off",
  """if (!(n & 0x80)) a7 = 0;""","""a7 = 0;"""),
 ("INC A / DEC A leave bit 7 the status' own",
  """                        if (y == 7 && (t & STW_AA)) t |= STW_AA | STW_Z | STW_S | STW_P;   // (the carry runs up to bit 7)""","""                        if (y == 7 && (t & STW_AA)) t |= STW_Z | STW_S | STW_P;"""),
 ("AND r / OR r / XOR r: Z not marked",
  """        return aa | STW_Z | STW_P | (a7 ? STW_S : 0);
    case 7:""","""        return aa | STW_P | (a7 ? STW_S : 0);
    case 7:"""),
 ("CPIR / CPDR with A marked go on",
  """                        if ((t & STW_AA) && y2 >= 6) STW_NO(pc, "A searched for");   // (how far the two that repeat go is A's)""",""""""),
 ("INC SP / DEC SP in a routine called",
  """                            if (w.rsp) STW_NO(pc, "SP written in a routine called");
                            w.up = 0xFF;
                        }
                        break;
                    case 4: case 5:""","""                            w.up = 0xFF;
                        }
                        break;
                    case 4: case 5:"""),
 ("a routine called may take its return address",
  """                            else if (w.rsp) STW_NO(pc, "a routine called takes its return address");
                            else if (w.up != 0xFF) w.up++;""","""                            else if (w.rsp) { }
                            else if (w.up != 0xFF) w.up++;"""),
 ("CP 80h: Z not marked",
  """            return aa | STW_Z | STW_P | (a7 ? STW_C | STW_S : 0);""","""            return aa | STW_P | (a7 ? STW_C | STW_S : 0);"""),
 ("a return to the caller with a flag marked hands on",
  """                    if (t != STW_A)
                        STW_NO(pc, "a return to the caller with a flag made from it");""",""""""),
 ("the ways may return after different numbers of words",
  """                    if (w.up >= STW_UP || (*pass != STW_NOPASS && *pass != w.up))""","""                    if (w.up >= STW_UP)"""),
 ("the words taken off are not counted in what is handed on",
  """                    *pass = w.up;
                    goto next_way;""","""                    *pass = 0;
                    goto next_way;"""),
 ("a POP of the caller's word is not counted",
  """                            else if (w.up != 0xFF) w.up++;      // (a word of the caller's)""",""""""),
 ("INC SP / DEC SP before a return to the caller",
  """                        if (y >= 6) {                           // (of SP)
                            if (w.rsp) STW_NO(pc, "SP written in a routine called");
                            w.up = 0xFF;
                        }""","""                        if (y >= 6) {                           // (of SP)
                            if (w.rsp) STW_NO(pc, "SP written in a routine called");
                        }"""),
 ("EX (SP),HL before a return to the caller",
  """                            if (w.rsp) STW_NO(pc, "a routine called takes its return address");
                            w.up = 0xFF;
                        }
                        break;                                  // (EX DE,HL, DI, EI)""","""                            if (w.rsp) STW_NO(pc, "a routine called takes its return address");
                        }
                        break;                                  // (EX DE,HL, DI, EI)"""),
 ("a place the way came to by a jump is known again by its address alone",
  """                if (seen[k].pc == w.pc && !memcmp(&seen[k], &w, sizeof w))""","""                if (seen[k].pc == w.pc)"""),
 ("LD (HL),A is no copy",
  """                        if (z == 7 && y != 7) {                 // LD r,A, LD (HL),A
                            if (t & STW_AA) STW_NO(pc, "A copied");""","""                        if (z == 7 && y != 7 && y != 6) {       // LD r,A
                            if (t & STW_AA) STW_NO(pc, "A copied");"""),
]
found = holes = 0
with tempfile.TemporaryDirectory() as d:
    for i, (what, a, b) in enumerate(muts):
        if inc.count(a) != 1:
            print('%2d: out of date (%s)' % (i, what)); continue
        open(os.path.join(d, 'm.inc'), 'w').write(inc.replace(a, b))
        open(os.path.join(d, 'm.c'), 'w').write(tst.replace('#include "../core/sg_stat.inc"', '#include "m.inc"').replace('#include "../core/', '#include "%s/' % CORE))
        subprocess.run(['cc', '-O2', '-o', os.path.join(d, 'm'), os.path.join(d, 'm.c'), os.path.join(CORE, 'z80.c')], check=True)
        cases = subprocess.run([os.path.join(d, 'm'), '0'], capture_output=True, text=True).stdout.count('WRONG')
        fuzz = subprocess.run([os.path.join(d, 'm'), N], capture_output=True, text=True).stdout.count('WRONG (program')
        ok = cases or fuzz
        found += bool(ok); holes += not ok
        print('%2d: %s - the cases %s, the random programs %s (%s)' % (i, 'found' if ok else 'NOT FOUND', 'say wrong %d times' % cases if cases else 'say nothing', 'find it' if fuzz else 'do not', what))
print('%d mistakes found, %d not' % (found, holes))
sys.exit(1 if holes else 0)
