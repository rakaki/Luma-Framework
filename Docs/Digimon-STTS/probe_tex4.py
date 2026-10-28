# -*- coding: utf-8 -*-
import renderdoc as rd
import os

ctx = pyrenderdoc
OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
L = []
def p(s=""):
    L.append(str(s))

def g(o, *names, default=None):
    for n in names:
        try:
            return getattr(o, n)
        except Exception:
            continue
    return default

def rid(v):
    try:
        return int(v)
    except Exception:
        pass
    for n in ("resource", "resourceId", "id"):
        try:
            return int(getattr(v, n))
        except Exception:
            continue
    return 0

p("=== PROBE v4 ===")

texinfo = {}
for t in ctx.GetTextures():
    try:
        texinfo[int(t.resourceId)] = "%s %dx%d" % (t.format.Name(), t.width, t.height)
    except Exception:
        pass

roots = ctx.CurRootActions()
acts = []
def walk(a_):
    for a in a_:
        acts.append(a)
        try:
            walk(a.children)
        except Exception:
            pass
walk(roots)

draws = [a for a in acts if (getattr(a, "flags", 0) & rd.ActionFlags.Drawcall)]
p("total actions=%d draws=%d" % (len(acts), len(draws)))

p("")
p("--- first 12 draws ---")
for a in draws[:12]:
    p("ev=%s idx=%s verts=%s name=%r" % (
        g(a, "eventId", default=-1), g(a, "numIndices", default=-1),
        g(a, "numVertices", default=-1), str(g(a, "customName", default=""))[:40]))

p("")
p("--- setev probe ---")
target = int(g(draws[10], "eventId", default=0))
p("target event=%d" % target)
ok = None
for tag, call in (
    ("SetEventID(e)", lambda: ctx.SetEventID(target)),
    ("SetEventID(e,0)", lambda: ctx.SetEventID(target, 0)),
    ("SetEventID([],0,e,0)", lambda: ctx.SetEventID([], 0, target, 0)),
):
    try:
        call()
        cur = int(g(ctx.CurAction(), "eventId", default=-999))
        p("%-22s OK  CurEvent=%s CurAction.eventId=%s" % (tag, g(ctx, "CurEvent", default="?"), cur))
        ok = cur == target
        if ok:
            break
    except Exception as e:
        p("%-22s FAIL %r" % (tag, e))

p("")
p("--- generic pipeline state probe ---")
st = None
for tag, call in (("CurPipelineState()", lambda: ctx.CurPipelineState()),
                  ("CurD3D11PipelineState", lambda: ctx.CurD3D11PipelineState if not callable(ctx.CurD3D11PipelineState) else ctx.CurD3D11PipelineState())):
    try:
        st = call()
        p("%s -> %r" % (tag, type(st)))
        if st is not None:
            break
    except Exception as e:
        p("%s FAIL %r" % (tag, e))

if st is not None:
    for tag, call in (("GetOutputTargets", lambda: st.GetOutputTargets()),
                      ("GetDepthTarget", lambda: st.GetDepthTarget()),
                      ("GetReadOnlyResources(Pixel)", lambda: st.GetReadOnlyResources(rd.ShaderStage.Pixel)),
                      ("GetShader(Pixel)", lambda: st.GetShader(rd.ShaderStage.Pixel))):
        try:
            v = call()
            p("%-28s -> %r" % (tag, v))
        except Exception as e:
            p("%-28s FAIL %r" % (tag, e))
    p("--- state fields ---")
    try:
        p(", ".join(sorted(m for m in dir(st) if not m.startswith("_")))[:1500])
    except Exception:
        pass

with open(os.path.join(OUT, "probe_report4.txt"), "w", encoding="utf-8") as f:
    f.write("\n".join(L))
print("WROTE probe_report4.txt lines=%d" % len(L))
