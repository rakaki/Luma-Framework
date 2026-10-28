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

def ridof(v):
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

NBYTES = 256

def scan(path, tag, dump_dis=False):
    p("")
    p("######## %s" % tag)
    cap = rd.OpenCaptureFile()
    cap.OpenFile(path, "", None)
    r, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
    res = {}
    try:
        texmap = {}
        for t in ctl.GetTextures():
            try:
                texmap[int(t.resourceId)] = t.format.Name()
            except Exception:
                pass
        acts = []
        def walk(a_):
            for a in a_:
                acts.append(a)
                try:
                    walk(a.children)
                except Exception:
                    pass
        walk(ctl.GetRootActions())
        draws = [a for a in acts if (getattr(a, "flags", 0) & rd.ActionFlags.Drawcall)
                 and int(getattr(a, "numIndices", 999)) <= 8]
        target = None
        for a in draws:
            e = int(a.eventId)
            ctl.SetFrameEvent(e, True)
            st = ctl.GetPipelineState()
            fmts = []
            for d in st.GetOutputTargets():
                rr = ridof(getattr(d, "resource", None))
                if rr:
                    fmts.append(texmap.get(rr, "?"))
            if len(fmts) == 3 and any("R11G11B10" in f for f in fmts) \
               and any("16G16B16A16" in f for f in fmts) and any("R32" in f for f in fmts):
                target = e
                p("TAA pass candidate: event %d outputs=%s" % (e, fmts))
                break
        if target is None:
            p("TAA pass NOT FOUND")
            return {}
        ctl.SetFrameEvent(target, True)
        st = ctl.GetPipelineState()
        refl = st.GetShaderReflection(rd.ShaderStage.Pixel)
        if refl is not None:
            p("PS entry: %s" % getattr(refl, "entryPoint", "?"))
            try:
                for cb in refl.constantBlocks:
                    p("  cb '%s' vars=%d" % (getattr(cb, "name", "?"), len(getattr(cb, "variables", []))))
                    for v in list(getattr(cb, "variables", []))[:30]:
                        p("     '%s' off=%s" % (getattr(v, "name", "?"), getattr(v, "byteOffset", "?")))
            except Exception as ex:
                p("  refl ERR %r" % (ex,))
        for bi, b in enumerate(st.GetConstantBlocks(rd.ShaderStage.Pixel)):
            d = getattr(b, "descriptor", None)
            rr = getattr(d, "resource", None) if d is not None else None
            data = ub(ctl.GetBufferData(rr, 0, NBYTES))
            if not data or len(data) < NBYTES:
                continue
            fl = list(struct.unpack_from("<%df" % (NBYTES // 4), data, 0))
            res[bi] = fl
            p("  cbuf%d: %s" % (bi, ", ".join("%.7g" % v for v in fl[:32])))
        if dump_dis:
            try:
                pipe = st.GetGraphicsPipelineObject()
                dis = ctl.DisassembleShader(pipe, refl, "")
                fn = os.path.join(OUT, "taa_ps_%s.txt" % tag)
                with open(fn, "w", encoding="utf-8", errors="replace") as f:
                    f.write(str(dis))
                p("  disassembly -> %s (%d chars)" % (os.path.basename(fn), len(str(dis))))
            except Exception as ex:
                p("  disasm ERR %r" % (ex,))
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

A = scan(FILES[0], "A", True)
B = scan(FILES[1], "B", True)

p("")
p("=== TAA PS CBUFFER DIFF ===")
for k in sorted(set(A) & set(B)):
    fa, fb = A[k], B[k]
    d = [abs(x - y) for x, y in zip(fa, fb)]
    nb = sum(1 for x in d if x > 1e-9)
    p("cbuf%d maxdiff=%.6g differing=%d/%d" % (k, max(d), nb, len(d)))
    for i in range(len(d)):
        if d[i] > 0:
            p("   [%2d] %.8f -> %.8f  d=%+.4g" % (i, fa[i], fb[i], fb[i] - fa[i]))

with open(os.path.join(OUT, "jitter4_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE jitter4_report.txt lines=%d" % len(L))
