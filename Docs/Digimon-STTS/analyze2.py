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
p("controller: %s" % r)
ctl.SetFrameEvent(EV, True)

texmap = {}
for t in ctl.GetTextures():
    try:
        texmap[int(t.resourceId)] = t
    except Exception:
        pass

def get(tid):
    t = texmap.get(tid)
    if t is None:
        return None, None, None
    try:
        res, data = ctl.GetTextureData(t.resourceId, rd.Subresource(0, 0, 0))
        return t, res, bytes(data)
    except Exception as e:
        return t, e, None

def fname(t):
    try:
        return t.format.Name()
    except Exception:
        return "?"

TARGETS = [2717, 78375, 78370, 2258, 2739]
p("")
for tid in TARGETS:
    t, res, data = get(tid)
    if t is None:
        p("-- %d MISSING" % tid)
        continue
    p("-- %d  %s %dx%d" % (tid, fname(t), t.width, t.height))
    if data is None:
        p("   READ FAIL: %r" % (res,))
        continue
    n = len(data)
    p("   bytes=%d  (res=%s)" % (n, res))
    f = fname(t)

    if "R8G8_UINT" in f:
        hist = {}
        both128 = 0
        cnt = 0
        stride_px = 4
        for i in range(0, n - 2, 4 * stride_px):
            a, b = data[i], data[i + 1]
            cnt += 1
            if a == 128 and b == 128:
                both128 += 1
            hist[(a // 8, b // 8)] = hist.get((a // 8, b // 8), 0) + 1
        p("   pixels=%d  exactly(128,128)=%.2f%%" % (cnt, 100.0 * both128 / max(1, cnt)))
        top = sorted(hist.items(), key=lambda kv: -kv[1])[:8]
        p("   top quantized (r/8,g/8): %s" % (top,))
        p("   first 120 bytes: %s" % list(data[:120]))

    elif "R32_TYPELESS" in f:
        vals = []
        stride_px = 16
        for i in range(0, n - 4, 4 * stride_px):
            vals.append(struct.unpack_from("<f", data, i)[0])
        vals = [v for v in vals if v == v]
        if vals:
            sv = sorted(vals)
            p("   samples=%d min=%.6f max=%.6f mean=%.6f" % (
                len(vals), sv[0], sv[-1], sum(vals) / len(vals)))
            p("   p10=%.6f p50=%.6f p90=%.6f" % (
                sv[len(sv) // 10], sv[len(sv) // 2], sv[len(sv) * 9 // 10]))
            ints = sum(1 for v in vals if abs(v - round(v)) < 1e-4)
            p("   integer-valued: %.1f%%  distinct(first 500)=%d" % (
                100.0 * ints / len(vals), len(set(sv[:500]))))

    elif "16G16B16A16" in f or "16_FLOAT" in f:
        acc = [0.0] * 4
        mn = [1e30] * 4
        mx = [-1e30] * 4
        cnt = 0
        stride_px = 16
        for i in range(0, n - 8, 8 * stride_px):
            c = struct.unpack_from("<4e", data, i)
            cnt += 1
            for k in range(4):
                acc[k] += c[k]
                if c[k] < mn[k]:
                    mn[k] = c[k]
                if c[k] > mx[k]:
                    mx[k] = c[k]
        if cnt:
            for k in range(4):
                p("   ch%d mean=%.4f min=%.4f max=%.4f" % (k, acc[k] / cnt, mn[k], mx[k]))

    p("")

with open(os.path.join(OUT, "analyze2_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE analyze2_report.txt lines=%d" % len(L))
