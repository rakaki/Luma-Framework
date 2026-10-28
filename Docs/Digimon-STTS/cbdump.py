# -*- coding: utf-8 -*-
import renderdoc as rd
import os, glob

OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
T = r"C:\Users\da7\AppData\Local\Temp\RenderDoc"
L = []
def p(s=""):
    L.append(str(s))

files = sorted(glob.glob(os.path.join(T, "*.rdc")), key=os.path.getmtime)
p("using %s" % os.path.basename(files[-1]))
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
            target = e
            break

p("TAA event=%s" % target)
if target is None:
    p("not found")
else:
    ctl.SetFrameEvent(target, True)
    st = ctl.GetPipelineState()
    stage = rd.ShaderStage.Pixel
    sh = st.GetShader(stage)
    refl = st.GetShaderReflection(stage)
    pipe = st.GetGraphicsPipelineObject()
    entry = refl.entryPoint
    blocks = st.GetConstantBlocks(stage)
    p("cbuffer blocks=%d entry=%s" % (len(blocks), entry))
    for bi, b in enumerate(blocks):
        d = getattr(b, "descriptor", None)
        res = getattr(d, "resource", None) if d is not None else None
        p("")
        p("=== block %d res=%s offset=%s size=%s ===" % (bi, res, getattr(b, "byteOffset", "?"), getattr(b, "byteSize", "?")))
        try:
            vars_ = ctl.GetCBufferVariableContents(pipe, sh, entry, stage, bi, res, 0, 512)
            for v in vars_:
                nm = getattr(v, "name", "?")
                val = getattr(v, "value", None)
                try:
                    f = list(val.f32v)
                except Exception:
                    f = None
                if f is not None and any(x != 0 for x in f):
                    p("  %-28s %s" % (nm, ", ".join("%.5g" % x for x in f)))
                else:
                    p("  %-28s (empty)" % nm)
        except Exception as ex:
            p("  ERR %r" % (ex,))

with open(os.path.join(OUT, "cbdump_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE cbdump_report.txt lines=%d" % len(L))
