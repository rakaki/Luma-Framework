# -*- coding: utf-8 -*-
import renderdoc as rd
import os, struct

OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
T = r"C:\Users\da7\AppData\Local\Temp\RenderDoc"
FILES = [
    os.path.join(T, "Digimon Story Time Stranger_2026.10.26_13.37.37_frame2305.rdc"),
    os.path.join(T, "Digimon Story Time Stranger_2026.10.26_13.37.37_frame4641.rdc"),
]
L = []
def p(s=""):
    L.append(str(s))

def ub(ret):
    if isinstance(ret, (bytes, bytearray, memoryview)):
        return bytes(ret)
    try:
        for x in list(ret):
            if isinstance(x, (bytes, bytearray, memoryview)):
                return bytes(x)
    except Exception:
        pass
    return None

NBYTES = 256

def grab(path, tag):
    p("")
    p("######## %s" % tag)
    cap = rd.OpenCaptureFile()
    cap.OpenFile(path, "", None)
    r, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
    if ctl is None:
        p("replay failed %r" % (r,))
        return {}
    out = {}
    try:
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
        for a in draws[1:5]:
            e = int(a.eventId)
            ctl.SetFrameEvent(e, True)
            st = ctl.GetPipelineState()
            for sname, stage in (("VS", rd.ShaderStage.Vertex), ("PS", rd.ShaderStage.Pixel)):
                try:
                    blocks = st.GetConstantBlocks(stage)
                except Exception:
                    continue
                for bi, b in enumerate(blocks):
                    d = getattr(b, "descriptor", None)
                    resid = getattr(d, "resource", None) if d is not None else None
                    try:
                        data = ub(ctl.GetBufferData(resid, 0, NBYTES))
                    except Exception as ex:
                        data = None
                    if not data or len(data) < NBYTES:
                        continue
                    fl = list(struct.unpack_from("<%df" % (NBYTES // 4), data, 0))
                    key = (sname, bi)
                    out[key] = (e, fl)
            p("-- event %d done" % e)
        return out
    finally:
        try:
            ctl.Shutdown()
        except Exception:
            pass
        try:
            cap.Shutdown()
        except Exception:
            pass

A = grab(FILES[0], "A frame2305")
B = grab(FILES[1], "B frame4641")

p("")
p("=== DIFF ===")
for k in sorted(set(A) & set(B)):
    (ea, fa), (eb, fb) = A[k], B[k]
    p("")
    p("block %s  A_ev=%d B_ev=%d" % (k, ea, eb))
    p("  A: %s" % ", ".join("%.7g" % v for v in fa[:40]))
    p("  B: %s" % ", ".join("%.7g" % v for v in fb[:40]))
    d = [abs(x - y) for x, y in zip(fa, fb)]
    nb = sum(1 for x in d if x > 1e-9)
    p("  maxdiff=%.4g  differing=%d/%d" % (max(d), nb, len(d)))
    if nb:
        hits = [(i, fa[i], fb[i]) for i in range(len(d)) if d[i] > 0]
        for i, x, y in hits[:20]:
            p("    [%2d] %.7f -> %.7f  d=%+.7g" % (i, x, y, y - x))

with open(os.path.join(OUT, "jitter3_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE jitter3_report.txt lines=%d" % len(L))
