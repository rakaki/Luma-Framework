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

def probe(path, tag):
    p("")
    p("######## %s : %s" % (tag, os.path.basename(path)))
    cap = rd.OpenCaptureFile()
    cap.OpenFile(path, "", None)
    r, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
    if ctl is None:
        p("replay failed %r" % (r,))
        return None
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
        res = {}
        for a in draws[:3]:
            e = int(a.eventId)
            ctl.SetFrameEvent(e, True)
            st = ctl.GetPipelineState()
            stage = rd.ShaderStage.Vertex
            sh = st.GetShader(stage)
            p("-- event %d  vs=%s  indices=%s" % (e, sh, getattr(a, "numIndices", "?")))
            refl = st.GetShaderReflection(stage)
            if refl is not None:
                try:
                    cbs = refl.constantBlocks
                    p("   reflection cbuffers: %d" % len(cbs))
                    for cb in cbs:
                        nm = getattr(cb, "name", "?")
                        bp = getattr(cb, "bindPoint", "?")
                        vs = getattr(cb, "variables", [])
                        p("   cb '%s' bind=%s vars=%d" % (nm, bp, len(vs)))
                        for v in vs[:40]:
                            p("      var '%s' off=%s" % (getattr(v, "name", "?"), getattr(v, "byteOffset", "?")))
                except Exception as ex:
                    p("   refl ERR %r" % (ex,))
            try:
                blocks = st.GetConstantBlocks(stage)
                p("   GetConstantBlocks -> %d" % len(blocks))
                for bi, b in enumerate(blocks):
                    d = getattr(b, "descriptor", None)
                    resid = getattr(d, "resource", None) if d is not None else None
                    off = int(getattr(b, "byteOffset", 0))
                    size = int(getattr(b, "byteSize", 0))
                    if size < 64:
                        continue
                    data = ub(ctl.GetBufferData(resid, off, size))
                    if not data:
                        continue
                    fl = list(struct.unpack_from("<%df" % (min(size, 512) // 4), data, 0))
                    key = (bi, size)
                    if key not in res:
                        res[key] = fl
                        p("   blk%d size=%d floats: %s" % (bi, size, ", ".join("%.6f" % v for v in fl[:24])))
            except Exception as ex:
                p("   blocks ERR %r" % (ex,))
        return res
    finally:
        try:
            ctl.Shutdown()
        except Exception:
            pass
        try:
            cap.Shutdown()
        except Exception:
            pass

A = probe(FILES[0], "A")
B = probe(FILES[1], "B")

p("")
p("=== DIFF (same block index+size) ===")
if A and B:
    for k in sorted(set(A) & set(B)):
        fa, fb = A[k], B[k]
        d = [abs(x - y) for x, y in zip(fa, fb)]
        mx = max(d)
        nb = sum(1 for x in d if x > 1e-7)
        p("blk%d size=%d maxdiff=%.3g differing=%d/%d" % (k[0], k[1], mx, nb, len(fa)))
        if 0 < mx < 0.05:
            for i, (x, y) in enumerate(zip(fa, fb)):
                if abs(x - y) > 0:
                    p("    [%2d] %.7f -> %.7f  d=%+.7g" % (i, x, y, y - x))

with open(os.path.join(OUT, "jitter2_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE jitter2_report.txt lines=%d" % len(L))
