# -*- coding: utf-8 -*-
import renderdoc as rd
import os, struct, glob

OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
T = r"C:\Users\da7\AppData\Local\Temp\RenderDoc"
L = []
def p(s=""):
    L.append(str(s))

files = sorted(glob.glob(os.path.join(T, "*.rdc")), key=os.path.getmtime)
if not files:
    p("no rdc found")
else:
    p("using: %s" % os.path.basename(files[-1]))
    cap = rd.OpenCaptureFile()
    cap.OpenFile(files[-1], "", None)
    r, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
    p("replay %s" % r)

    texmap = {}
    for t in ctl.GetTextures():
        try:
            texmap[int(t.resourceId)] = t
        except Exception:
            pass

    def rid(v):
        if v is None:
            return 0
        try:
            return int(v)
        except Exception:
            pass
        for n in ("id", "resource", "resourceId"):
            try:
                return int(getattr(v, n))
            except Exception:
                continue
        return 0

    acts = []
    def walk(a_):
        for a in a_:
            acts.append(a)
            try:
                walk(a.children)
            except Exception:
                pass
    walk(ctl.GetRootActions())
    draws = [a for a in acts if (getattr(a, "flags", 0) & rd.ActionFlags.Drawcall)]

    target = None
    for a in draws:
        if int(getattr(a, "numIndices", 999)) > 8:
            continue
        e = int(a.eventId)
        ctl.SetFrameEvent(e, True)
        try:
            st = ctl.GetPipelineState()
        except Exception:
            continue
        outs = []
        for d in st.GetOutputTargets():
            rr = rid(getattr(d, "resource", None))
            if rr:
                outs.append(rr)
        if len(outs) == 3:
            fmts = []
            for rr in outs:
                t = texmap.get(rr)
                fmts.append(t.format.Name() if t else "?")
            if any("R11G11B10" in f for f in fmts) and any("16G16B16A16" in f for f in fmts):
                target = (e, outs, fmts)
                break

    if not target:
        p("TAA pass not found")
    else:
        e, outs, fmts = target
        p("TAA pass event=%d outs=%s" % (e, list(zip(outs, fmts))))
        mv_id = outs[1]
        t = texmap[mv_id]
        p("MV texture: %d %s %dx%d" % (mv_id, t.format.Name(), t.width, t.height))
        ret = ctl.GetTextureData(t.resourceId, rd.Subresource(0, 0, 0))
        data = None
        if isinstance(ret, (bytes, bytearray, memoryview)):
            data = bytes(ret)
        else:
            for x in list(ret):
                if isinstance(x, (bytes, bytearray, memoryview)):
                    data = bytes(x)
        if data is None:
            p("read failed")
        else:
            n = len(data)
            bpp = 8  # RGBA16F
            W, H = t.width, t.height
            ux = []; uy = []
            step = max(1, (W * H) // 200000)
            nonzer = 0
            total = 0
            for py in range(0, H, 16):
                for px in range(0, W, 16 * step):
                    off = ((py * W) + px) * bpp
                    if off + 8 > n:
                        continue
                    r0, g0 = struct.unpack_from("<2e", data, off)
                    if r0 == r0 and g0 == g0:
                        ux.append(r0); uy.append(g0)
                        total += 1
                        if abs(r0) > 1e-6 or abs(g0) > 1e-6:
                            nonzer += 1
            if ux:
                ux.sort(); uy.sort()
                def st_(v, name):
                    v = sorted(v)
                    m = len(v)
                    p("  %s: min=%.6f p1=%.6f p50=%.6f p99=%.6f max=%.6f" % (
                        name, v[0], v[m//100], v[m//2], v[m*99//100], v[-1]))
                    p("     in pixels: min=%.2f p50=%.2f p99=%.2f max=%.2f" % (
                        v[0]*W, v[m//2]*W, v[m*99//100]*W, v[-1]*W))
                st_(ux, "mv.x(UV)")
                st_(uy, "mv.y(UV)")
                p("  nonzero ratio: %.1f%% of %d samples" % (100.0*nonzer/total, total))

with open(os.path.join(OUT, "mvinspect_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE mvinspect_report.txt lines=%d" % len(L))
