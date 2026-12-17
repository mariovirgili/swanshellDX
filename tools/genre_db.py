#!/usr/bin/env python3
"""
GENRES.DB for the file browser's category filter (START + Y1): each game's
category, found by its title. Made from libretro-database's genre metadata
(metadat/genre/*.dat, CC BY-SA 4.0: misc/genres/README.md).

    tools/genre_db.py out.db file.dat [file.dat ...]

The title: the file name without its extension, without a leading number
("02. "), cut at the first " (" or " [", lower case, letters and digits only;
its key the FNV-1a hash of that (the menu works it out the same way:
ui_genre.c). The file:
    0      "SGEN", version 1, the categories' count N, the sectors' count S
    8      N names of 16 bytes (zero-filled)
    8+16N  S keys (4 bytes): each data sector's first
    512    the data sectors: 128 entries of 4 bytes, sorted, the key's
           low 4 bits being the category (1-15), the rest the hash's
"""
import re, struct, sys

CATS = ['Action', 'Platform', 'Shooter', 'Fighting', 'RPG', 'Adventure', 'Puzzle',
        'Strategy', 'Simulation', 'Sports', 'Racing', 'Board & Card', 'Other']
GROUP = {
    'Action': 'Action', "Beat'em Up": 'Action',
    'Platform': 'Platform',
    "Shoot'em Up": 'Shooter', 'Shooter': 'Shooter', 'Lightgun Shooter': 'Shooter',
    'Fighting': 'Fighting',
    'Role-playing (RPG)': 'RPG',
    'Adventure': 'Adventure',
    'Puzzle': 'Puzzle', 'Thinking': 'Puzzle', 'Quiz': 'Puzzle',
    'Strategy': 'Strategy',
    'Simulation': 'Simulation', 'Hunting and Fishing': 'Simulation',
    'Sports': 'Sports', 'Sports with Animals': 'Sports',
    'Racing': 'Racing',
    'Board': 'Board & Card', 'Card': 'Board & Card', 'Gambling': 'Board & Card',
}

def title_key(name):
    name = re.sub(r'^\d+\.\s*', '', name)
    for sep in (' (', ' ['):
        i = name.find(sep)
        if i >= 0: name = name[:i]
    t = ''.join(c for c in name.lower() if c.isascii() and c.isalnum())
    h = 0x811C9DC5
    for c in t.encode():
        h = ((h ^ c) * 0x01000193) & 0xFFFFFFFF
    return h

def main():
    out, dats = sys.argv[1], sys.argv[2:]
    keys = {}
    for d in dats:
        text = open(d, encoding='utf-8', errors='replace').read()
        for m in re.finditer(r'game \(\s*comment "([^"]*)"\s*genre "([^"]*)"', text):
            name, genre = m.group(1), m.group(2)
            cat = CATS.index(GROUP.get(genre, 'Other')) + 1
            k = (title_key(name) & ~15) | cat
            keys.setdefault(k & ~15, k)         # (a title seen twice: its first category)
    ents = sorted(keys.values())
    sectors = [ents[i:i + 128] for i in range(0, len(ents), 128)]
    head = b'SGEN' + bytes([1, len(CATS)]) + struct.pack('<H', len(sectors))
    head += b''.join(c.encode().ljust(16, b'\0') for c in CATS)
    head += b''.join(struct.pack('<I', s[0]) for s in sectors)
    assert len(head) <= 512, 'too many sectors for the header'
    data = b''.join(b''.join(struct.pack('<I', k) for k in s).ljust(512, b'\xff') for s in sectors)
    open(out, 'wb').write(head.ljust(512, b'\0') + data)
    print('%d titles, %d sectors' % (len(ents), len(sectors)))

if __name__ == '__main__':
    main()
