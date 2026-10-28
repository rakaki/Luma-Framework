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

def unpack_bytes(ret):
    if isinstance(ret, (bytes, bytearray, memoryview)):
        return bytes(ret)
    try:
        items = list(ret)
    except Exception:
        return None
    for x in items:
        if isinstance(x, (bytes, bytearray, memoryview)):
            return bytes(x)
    return None

def collect(path):
    cap = rd.OpenCaptureFile()
    if cap.OpenFile(path, "", None) != rd.ResultCode.Succeeded:
        return None, "open failed"
    r, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
    if ctl is None:
        return None, "replay failed %r" % (r,)
    try:
        root = ctl.GetRootActions()
        acts = []
        def walk(a_):
            for a in a_:
                acts.append(a)
                try:
                    walk(a.children)
                except Exception:
                    pass
        walk(root)
        draws = [a for a in acts if (getattr(a, "flags", 0) & rd.ActionFlags.Drawcall)][:80]
        out = []
        seen = set()
        for a in draws:
            e = int(a.eventId)
            ctl.SetFrameEvent(e, True)
            try:
                st = ctl.GetPipelineState()
            except Exception:
                continue
            for stage in (rd.ShaderStage.Vertex,):
                try:
                    blocks = st.GetConstantBlocks(stage)
                except Exception:
                    continue
                for bi, b in enumerate(blocks):
                    try:
                        d = b.descriptor
                        res = d.resource
                        off = int(getattr(b, "byteOffset", 0))
                        size = int(getattr(b, "byteSize", 0))
                    except Exception:
                        continue
                    if size < 64 or size > 8192 or size % 4:
                        continue
                    key = (int(res), off, size)
                    if key in seen:
                        continue
                    seen.add(key)
                    try:
                        data = unpack_bytes(ctl.GetBufferData(res, off, size))
                    except Exception:
                        data = None
                    if not data or len(data) < size:
                        continue
                    fl = list(struct.unpack_from("<%df" % (size // 4), data, 0))
                    out.append(((e, int(res), off, size), fl))
        return out, None
    finally:
        try:
            ctl.Shutdown()
        except Exception:
            pass
        try:
            cap.Shutdown()
        except Exception:
            pass

p("=== jitter probe ===")
A, ea = collect(FILES[0])
p("A: %s  blocks=%s err=%s" % (os.path.basename(FILES[0]), len(A) if A else 0, ea))
B, eb = collect(FILES[1])
p("B: %s  blocks=%s err=%s" % (os.path.basename(FILES[1]), len(B) if B else 0, eb))

if A and B:
    cands = []
    for ka, fa in A:
        for kb, fb in B:
            if len(fa) != len(fb):
                continue
            diffs = [abs(x - y) for x, y in zip(fa, fb)]
            mx = max(diffs)
            if mx == 0:
                continue
            nbig = sum(1 for d in diffs if d > 1e-6)
            nsame = sum(1 for d in diffs if d == 0)
            if mx < 0.02 and nbig <= 8 and nsame >= len(fa) * 0.6:
                cands.append((mx, nbig, ka, kb, fa, fb, diffs))
    cands.sort(key=lambda c: (c[1], c[0]))
    p("")
    p("=== CANDIDATES (identical except tiny deltas) ===")
    p("count=%d" % len(cands))
    for c in cands[:10]:
        mx, nbig, ka, kb, fa, fb, diffs = c
        p("")
        p("A ev=%d res=%d off=%d size=%d" % ka)
        p("B ev=%d res=%d off=%d size=%d" % kb)
        p("  maxdiff=%.6g  differing=%d / %d" % (mx, nbig, len(fa)))
        for i, (x, y) in enumerate(zip(fa, fb)):
            if abs(x - y) > 0:
                p("  [%2d] %.7f vs %.7f   d=%+.7g" % (i, x, y, y - x))
        p("  all A: %s" % ", ".join("%.5f" % v for v in fa[:32]))
        p("  all B: %s" % ", ".join("%.5f" % v for v in fb[:32]))

with open(os.path.join(OUT, "jitter_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE jitter_report.txt lines=%d" % len(L))
