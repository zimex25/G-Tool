"""Asphalt Legends: bring src/gt_a9_data.inc up to a game update.

    python tools/update_a9_data.py <game folder>

The packs keep the game's path order and an update adds its files at the end,
so a new car's textures are found by their place. This script holds what was
worked out for each update (by place, checked by eye) and writes it into the
tables by hash. Running it twice changes nothing.

A livery's owner is told by its far-model picture: that sheet holds the car's
own wheels and details beside the livery, so it is nearly the same picture as
the car's plain far-model sheet (a difference of 0 - 10 of 255, 45 and more
for any other car).
"""
import os, re, struct, sys

INC = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'gt_a9_data.inc')


def pack(path):
    """the hashes of a pack's files, in the order they are stored"""
    size = os.path.getsize(path)
    with open(path, 'rb') as f:
        f.seek(max(0, size - 65557))
        tail = f.read()
        at = tail.rfind(b'PK\5\6')
        length, start = struct.unpack_from('<II', tail, at + 12)
        f.seek(start)
        cd = f.read(length)
    out, p = [], 0
    while cd[p:p + 4] == b'PK\1\2':
        n, x, c = struct.unpack_from('<HHH', cd, p + 28)
        plain, = struct.unpack_from('<I', cd, p + 24)
        comp, = struct.unpack_from('<I', cd, p + 20)
        off, = struct.unpack_from('<I', cd, p + 42)
        if off == 0xFFFFFFFF:       # in the zip64 field, after the sizes that are there too
            at = p + 46 + n
            while struct.unpack_from('<H', cd, at)[0] != 1:
                at += 4 + struct.unpack_from('<H', cd, at + 2)[0]
            off, = struct.unpack_from('<Q', cd, at + 4 + 8 * ((plain == 0xFFFFFFFF) + (comp == 0xFFFFFFFF)))
        name = cd[p + 46:p + 46 + n].decode('latin1')
        if re.fullmatch('[0-9A-F]{16}', name):
            out.append((off, int(name, 16)))
        p += 46 + n + x + c
    out.sort()
    return [h for _, h in out]


# hash of the car: name, {what: hash of the texture that begins its block}, then by distance from it
# mask, details, details mask, normal, rim mask, lights, glass, far; liveries [(texture, far, uv set)]
NEW_CARS = [
    (0x1CD57A0201AA5C65, 'Aston_Martin_Valiant', 0x28727BA0FDFF80F3,
     dict(mask=3, details=4, details_mask=5, normal=6, rim=7, lights=8, glass=9, far=10),
     [(0, 11, 1), (1, 12, 1), (2, 13, 1)], {14: 'far_mask', 15: 'far_mask_2'}, {}),
    (0xCA6B9852F92AB83C, 'Bertone_Runabout', 0x2073058D7A4F7549,
     dict(mask=1, details=2, details_mask=3, normal=4, rim=5, lights=6, glass=7, far=8),
     [], {0: 'uv_test', 9: 'far_uv_test', 10: 'far_mask', 11: 'far_mask_2'}, {}),
    (0x37ACDBD587FD8D43, 'Ferrari_Amalfi', 0x4B4D1953ED8FB0F0,
     dict(mask=2, details=3, details_mask=4, normal=5, rim=6, lights=7, glass=8, far=9),
     [(0, 10, 1), (1, 11, 1)], {12: 'far_mask', 13: 'far_mask_2'}, {}),
    (0x558E662A8342FD39, 'Koenigsegg_Sadairs_Spear', 0x8FC1DE48F63ECA7D,
     dict(mask=1, details=2, details_mask=3, normal=4, rim=5, lights=6, glass=7, far=8),
     [(0, 9, 1)], {10: 'far_mask', 11: 'far_mask_2'}, {}),
    (0x707561965CF530B6, 'Lamborghini_Manifesto', 0xF97D579CD01C2861,
     dict(mask=1, details=2, details_mask=3, normal=4, rim=5, lights=6, glass=7, far=8),
     [], {0: 'uv_test', 9: 'far_uv_test', 10: 'far_mask', 11: 'far_mask_2', 12: 'part_1', 13: 'part_1_mask',
          14: 'part_1_normal'}, {}),
    (0xB0F8D18B5EAC55E4, 'Peugeot_Inception', 0x2B511304F07CBF3E,
     dict(mask=2, details=3, details_mask=4, normal=5, rim=6, lights=8, glass=9, far=10),
     [(0, 11, 1)], {1: 'livery_1_mask', 7: 'tiled_lights', 12: 'far_livery_1_mask', 13: 'far_mask', 14: 'far_mask_2'}, {}),
    (0x798BA12737DF4CF2, 'Porsche_963', 0x2A2E7008C6F1D66C,
     dict(mask=5, details=6, details_mask=7, normal=8, rim=9, lights=10, glass=11, far=12),
     [(2, 13, 1), (3, 14, 1), (4, 15, 1)], {0: 'decals', 1: 'decals_mask', 16: 'far_mask', 17: 'far_mask_2'},
     {'details_livery_01': 0, 'details_livery_02': 0, 'details_livery_03': 0}),
]

# a livery under the wrong car: its picture, the car it is of, its far picture, uv set, files that go with it
MOVED = [
    (0xBC35B228A8EDF359, 'Mitsubishi_Lancer_Tekken_Edition', 0x7DAFCCB5BD456C25, 1, [(0x4FB5747DA395F172, 'livery_king_mask')], 'livery_king'),
    (0x50CF4843657BDCA9, 'Peugeot_Onyx', 0x85FA44360470AFA6, 1, [(0x5A2AD97C48CD5983, 'livery_lili_mask')], 'livery_lili'),
    (0x5B924B64CBCCDF22, 'Ford_GT_MK_IV', 0x64FB2684671D6215, 1, [(0x8F1C807531A392C0, 'livery_tmnt_mask'),
        (0x23B9C3EA0956EDCC, 'plate_tmnt'), (0xC836E7B0D5ADA236, 'far_livery_tmnt_mask')], 'livery_tmnt'),
    (0x35B4395668A6D4A3, 'Ferrari_LaFerrari_Aperta', 0x28D9FEAEC94C17AD, None, [], None),
    (0x176F923C3A4FCFA6, 'Porsche_Boxster_25th_Anniversary', 0x967D5815B3571644, None, [], None),
    (0x06ADBE14548B4149, 'Saleen_S7', 0x9B4AF2F6C490F965, None, [], None),
    (0xAF75F48AB183026E, 'Lotus_E-R9', 0x4E23B8B379AA598D, None, [], None),
    (0xA9E1A427F03928D3, 'Kepler_Motion', 0xF3F75A8BFBE8B740, None, [], None),
    (0x46743285B4871A70, 'Lamborghini_Countach_LPI', 0x91EE3F2B374A9FF2, None, [], None),
    (0x7931575FAAC5BFF6, 'SCG_004C', 0x7883BA18DE62234C, None, [], None),
    (0x2FBEFFF9D0F9AC4F, 'TechRules_AT96', 0xDA7314364265515F, None, [], None),
    (0x0B8568C881B83790, 'Brabham_BT_62', 0x694F0B59A2C3E187, None, [], None),
    (0xAFC07262F65EEBED, 'Bugatti_Chiron', 0x8C7DE4102276535B, None, [], None),
    (0x7FD6B66D3EF4B342, 'Chevrolet_Camaro_LT', 0x56C41E38326FEC3E, None, [(0xFE0CFC106566F9BC, 'mask'), (0xB6841902C0E8B515, 'mask_2')], None),
    (0xD80E2961F1E9A6DA, 'Porsche_935', 0xD502ED2F71B91AE4, None, [(0xE2D9A69633CE5794, 'mask')], None),
    (0xC84B55A413EF16EF, 'Arrinera_Hussarya_33', 0xD4F5EFF53B8C3784, None, [], None),
    (0x773F1D7323C2D2DC, 'Nissan_R390_GT1', 0x4D1A11FA67068B91, None, [], None),
    (0xB67C3D2ADBDEDBB4, 'TVR_Griffith', 0xA05BDC49C6D91721, None, [], None),
]


def main():
    game = sys.argv[1]
    tex = pack(os.path.join(game, 'tex.pack'))
    place = {h: i for i, h in enumerate(tex)}
    text = open(INC, encoding='utf-8').read()

    def table(name):
        m = re.search(r'(const [^\n]*\b%s\[\] = \{\n)(.*?)(\n\};)' % name, text, re.S)
        return m, m.group(2).split('\n')

    def put(name, rows):
        nonlocal text
        m, _ = table(name)
        text = text[:m.start(2)] + '\n'.join(rows) + text[m.end(2):]

    hx = lambda h: '0x%016Xull' % h if h else '0'
    cars, sheets, liveries = table('kA9Cars')[1], table('kA9Sheets')[1], table('kA9Liveries')[1]
    owners, textures = table('kA9Owners')[1], table('kA9Textures')[1]
    owner_list = [re.search('"(.*)"', o).group(1) for o in owners]

    def owner(name):
        if name not in owner_list:
            owner_list.append(name)
            owners.append('    "%s",' % name)
        return owner_list.index(name)

    def key(row):
        m = re.search(r'0x([0-9A-F]{16})', row)
        return int(m.group(1), 16) if m else 0

    def name_texture(h, car, what):
        row = '    { %s, %d, "%s" },' % (hx(h), owner(car), what)
        for i, r in enumerate(textures):
            if key(r) == h:
                textures[i] = row
                return
        textures.append(row)

    ids = {}
    for car, name, first, by, livs, extra, own in NEW_CARS:
        at = place[first]
        get = lambda k: tex[at + k]
        row = '    { %s, "%s", %s },' % (hx(car), name, ', '.join(hx(get(by[k])) for k in
                                         ('mask', 'details', 'normal', 'lights', 'glass', 'far', 'rim')))
        cars[:] = [r for r in cars if key(r) != car] + [row]
        sheets[:] = [r for r in sheets if key(r) != car] + \
            ['    { %s, "%s", %s, 0, 0 },' % (hx(car), m, hx(get(k))) for m, k in own.items()]
        liveries[:] = [r for r in liveries if key(r) != car] + \
            ['    { %s, %s, %s, %d },' % (hx(car), hx(get(a)), hx(get(b)), uv) for a, b, uv in livs]
        for k, w in dict(mask='paint_mask', details='details', details_mask='details_mask', normal='details_normal',
                         rim='rim_mask', lights='lights', glass='glass', far='far').items():
            name_texture(get(by[k]), name, w)
        for n, (a, b, _) in enumerate(livs, 1):
            name_texture(get(a), name, 'livery_%d' % n)
            name_texture(get(b), name, 'far_livery_%d' % n)
        for k, w in extra.items():
            name_texture(get(k), name, w)

    for r in cars:
        m = re.search('"(.*?)"', r)
        if m and m.group(1) not in ids:
            ids[m.group(1)] = key(r)
    for pic, car, far, uv, more, what in MOVED:
        old = [r for r in liveries if hx(pic) in r]
        if uv is None:      # as it was found for the car it was under
            uv = int(re.search(r'(\d+) \},', old[0]).group(1))
        liveries[:] = [r for r in liveries if hx(pic) not in r]
        mine = [i for i, r in enumerate(liveries) if key(r) == ids[car]]
        row = '    { %s, %s, %s, %d },' % (hx(ids[car]), hx(pic), hx(far), uv)
        liveries.insert(mine[-1] + 1 if mine else len(liveries), row)
        if what is None:
            what = 'livery_s%d' % (len(mine) + 1)
        name_texture(pic, car, what)
        name_texture(far, car, 'far' if car == 'Mitsubishi_Lancer_Tekken_Edition' else 'far_' + what)
        for h, w in more:
            name_texture(h, car, w if w.startswith(('livery', 'plate', 'far')) else what + '_' + w)

    for n, rows in (('kA9Cars', cars), ('kA9Sheets', sheets), ('kA9Liveries', liveries), ('kA9Owners', owners),
                    ('kA9Textures', textures)):
        put(n, rows)
    with open(INC, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print('%d cars, %d liveries, %d textures named' % (len(cars), len(liveries), len(textures)))


main()
