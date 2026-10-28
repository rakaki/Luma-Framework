# -*- coding: utf-8 -*-
import renderdoc as rd
import os

ctx = pyrenderdoc
OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
L = []
def p(s=""):
    L.append(str(s))

texinfo = {}
for t in ctx.GetTextures():
    try:
        texinfo[int(t.resourceId)] = (t.format.Name(), t.width, t.height)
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

def show(i):
    f = texinfo.get(i, ("?", 0, 0))
    return "%d  %-26s %dx%d" % (i, f[0], f[1], f[2])

EV = 74777
ctx.SetEventID([], EV, 0)
st = ctx.CurPipelineState()

p("=== event %d bindings ===" % EV)
p("")
p("--- OUTPUTS ---")
try:
    for k, d in enumerate(st.GetOutputTargets()):
        r = rid(getattr(d, "resource", None))
        p("  slot%d: %s" % (k, show(r) if r else "-"))
    d = st.GetDepthTarget()
    r = rid(getattr(d, "resource", None))
    p("  depth: %s" % (show(r) if r else "-"))
except Exception as e:
    p("ERR %r" % (e,))

for stage_name, stage in (("VS", rd.ShaderStage.Vertex), ("PS", rd.ShaderStage.Pixel)):
    p("")
    p("--- %s READ-ONLY RESOURCES ---" % stage_name)
    try:
        sh = st.GetShader(stage)
        p("  shader id: %s" % sh)
    except Exception as e:
        p("  shader ERR %r" % (e,))
    try:
        refl = st.GetShaderReflection(stage)
        names = []
        if refl is not None:
            for b in refl.readOnlyResources:
                names.append(str(getattr(b, "name", "?")))
        p("  reflection names: %s" % ", ".join(names))
    except Exception as e:
        p("  refl ERR %r" % (e,))
    try:
        for k, ud in enumerate(st.GetReadOnlyResources(stage)):
            d = getattr(ud, "descriptor", None)
            r = rid(getattr(d, "resource", None)) if d is not None else 0
            acc = getattr(ud, "access", "")
            p("  [%d] %-45s access=%s" % (k, show(r) if r else "-", acc))
    except Exception as e:
        p("  ERR %r" % (e,))

p("")
p("--- ALL TEXTURES 1440p non-color-ish ---")
for tid, (f, w, h) in sorted(texinfo.items()):
    if (w, h) == (2560, 1440) and ("16" in f or "11" in f or "10" in f or "32" in f):
        p("  %d  %s %dx%d" % (tid, f, w, h))

with open(os.path.join(OUT, "probe_report6.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE probe_report6.txt lines=%d" % len(L))
