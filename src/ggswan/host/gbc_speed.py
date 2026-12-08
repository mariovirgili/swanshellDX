#!/usr/bin/env python3
# gbc_speed.py ROM: runs a Game Boy Color ROM 2,400 frames in PyBoy (pip install pyboy),
# START and A every two seconds, and prints the first frame at double speed (None: never)
# and the share of frames at double speed. GBCSWAN-DOUBLE-SPEED.md.
import sys,os,warnings
warnings.filterwarnings('ignore')
from pyboy import PyBoy
f=sys.argv[1]
pb=PyBoy(f,window='null',cgb=True,sound_emulated=False,log_level='ERROR')
pb.set_emulation_speed(0)
first=None; frac=0; N=2400
for i in range(N):
    if i%120==60: pb.button('start')
    if i%120==90: pb.button('a')
    pb.tick(1,False)
    if pb.memory[0xFF4D] & 0x80:
        frac+=1
        if first is None: first=i
pb.stop(save=False)
print('%s\t%s\t%d' % (os.path.basename(f), first, frac*100//N))
