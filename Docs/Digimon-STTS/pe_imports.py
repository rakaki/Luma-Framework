import struct, sys
p = sys.argv[1]
d = open(p, 'rb').read()
pe = struct.unpack_from('<I', d, 0x3c)[0]
nsec = struct.unpack_from('<H', d, pe + 6)[0]
opt = pe + 24
magic = struct.unpack_from('<H', d, opt)[0]
ddoff = opt + (112 if magic == 0x20b else 96)
imp_rva, imp_sz = struct.unpack_from('<II', d, ddoff + 8)
so = opt + struct.unpack_from('<H', d, pe + 20)[0]
secs = []
for i in range(nsec):
    b = so + i * 40
    vs, va, rs, ra = struct.unpack_from('<IIII', d, b + 8)
    secs.append((va, vs, ra, rs))

def r2o(rva):
    for va, vs, ra, rs in secs:
        if va <= rva < va + max(vs, rs):
            return rva - va + ra
    return 0

o = r2o(imp_rva)
out = []
while True:
    ent = d[o:o + 20]
    if len(ent) < 20 or ent == b'\0' * 20:
        break
    nrva = struct.unpack_from('<I', ent, 12)[0]
    if nrva == 0:
        break
    no = r2o(nrva)
    s = b''
    while d[no:no + 1] != b'\0':
        s += d[no:no + 1]
        no += 1
    out.append(s.decode('latin1'))
    o += 20
print('\n'.join(out))
