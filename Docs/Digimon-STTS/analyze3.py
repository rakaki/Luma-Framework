# -*- coding: utf-8 -*-
import renderdoc as rd
import os, struct

OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
L = []
def p(s=""):
    L.append(str(s))

EV = 74777
cap = rd.OpenCaptureFile()
cap.OpenFile(pyrenderdoc.GetCaptureFilename(), "", None)
r, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
ctl.SetFrameEvent(EV, True)

texmap = {}
for t in ctl.GetTextures():
    try:
        texmap[int(t.resourceId)] = t
    except Exception:
        pass

def read_tex(tid):
    t = texmap.get(tid)
    if t is None:
        return None, "missing", None
    try:
        ret = ctl.GetTextureData(t.resourceId, rd.Subresource(0, 0, 0))
    except Exception as e:
        return t, repr(e), None
    data = None
    other = None
    if isinstance(ret, (bytes, bytearray, memoryview)):
        data = bytes(ret)
    else:
        try:
            items = list(ret)
        except Exception:
            items = [ret]
        for x in items:
            if isinstance(x, (bytes, bytearray, memoryview)):
                data = bytes(x)
            else:
                other = x
    return t, other, data

def fname(t):
    try:
        return t.format.Name()
    except Exception:
        return "?"

for tid in [2717, 78375, 78370, 2258, 2739]:
    t, status, data = read_tex(tid)
    if t is None:
        p("-- %d MISSING" % tid)
        continue
    p("-- %d  %s %dx%d" % (tid, fname(t), t.width, t.height))
    if data is None:
        p("   FAIL: %s" % status)
        p("")
        continue
    n = len(data)
    f = fname(t)
    p("   bytes=%d status=%s" % (n, status))

    if "R8G8" in f:
        cnt = 0
        both128 = 0
        hist = {}
        for i in range(0, n - 1, 16):
            a, b = data[i], data[i + 1]
            cnt += 1
            if a == 128 and b == 128:
                both128 += 1
            hist[(a // 8, b // 8)] = hist.get((a // 8, b // 8), 0) + 1
        p("   sampled=%d  exactly(128,128)=%.2f%%" % (cnt, 100.0 * both128 / max(1, cnt)))
        p("   top buckets: %s" % (sorted(hist.items(), key=lambda kv: -kv[1])[:8],))
        p("   first64: %s" % list(data[:64]))

    elif "R32" in f and "32G32" not in f:
        vals = []
        for i in range(0, n - 4, 64):
            vals.append(struct.unpack_from("<f", data, i)[0])
        vals = [v for v in vals if v == v]
        if vals:
            sv = sorted(vals)
            p("   samples=%d min=%.6f p50=%.6f max=%.6f mean=%.6f" % (
                len(vals), sv[0], sv[len(sv) // 2], sv[-1], sum(vals) / len(vals)))
            ints = sum(1 for v in vals if abs(v - round(v)) < 1e-4)
            p("   integer-valued=%.1f%%" % (100.0 * ints / len(vals)))

    elif "16G16B16A16" in f or "R16_FLOAT" in f or "R16G16" in f:
        nc = 4 if "16G16B16A16" in f else (2 if "16G16" in f else 1)
        bpp = 2 * nc
        acc = [0.0] * nc
        mn = [1e30] * nc
        mx = [-1e30] * nc
        cnt = 0
        for i in range(0, n - bpp, bpp * 16):
            c = struct.unpack_from("<%de" % nc, data, i)
            cnt += 1
            for k in range(nc):
                acc[k] += c[k]
                if c[k] < mn[k]:
                    mn[k] = c[k]
                if c[k] > mx[k]:
                    mx[k] = c[k]
        if cnt:
            for k in range(nc):
                p("   ch%d mean=%.4f min=%.4f max=%.4f" % (k, acc[k] / cnt, mn[k], mx[k]))
    p("")

with open(os.path.join(OUT, "analyze3_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE analyze3_report.txt lines=%d" % len(L))
