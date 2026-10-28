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

p("=== PROBE v5 ===")

texinfo = {}
for t in ctx.GetTextures():
    try:
        texinfo[int(t.resourceId)] = "%s %dx%d" % (t.format.Name(), t.width, t.height)
    except Exception:
        pass

def setev(e):
    try:
        ctx.SetEventID([], e, 0)
        return True
    except Exception as ex:
        p("SETEV FAIL %r" % (ex,))
        return False

def info(i):
    return "%d %s" % (i, texinfo.get(i, "?"))

def bindings(st):
    rtvs = []
    for d in st.GetOutputTargets():
        r = rid(getattr(d, "resource", None))
        if r:
            rtvs.append(r)
    dsv = rid(getattr(st.GetDepthTarget(), "resource", None))
    srvs = []
    for stage in (rd.ShaderStage.Vertex, rd.ShaderStage.Pixel):
        try:
            for ud in st.GetReadOnlyResources(stage):
                d = getattr(ud, "descriptor", None)
                r = rid(getattr(d, "resource", None)) if d is not None else 0
                if r and r not in srvs:
                    srvs.append(r)
        except Exception:
            pass
    return rtvs, dsv, srvs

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
small = [a for a in draws if int(g(a, "numIndices", default=999)) <= 8]
p("draws=%d  fullscreen_candidates=%d" % (len(draws), len(small)))

p("")
p("=== FULLSCREEN PASSES ===")
p("ev   idx | WRITE(rtv)                          | DSV                | READ(srv)")

n = 0
for a in small:
    e = int(g(a, "eventId", default=-1))
    if not setev(e):
        break
    try:
        st = ctx.CurPipelineState()
        rtvs, dsv, srvs = bindings(st)
    except Exception as ex:
        p("%6d ERR %r" % (e, ex))
        continue
    p("%6d %3d | %-35s | %-18s | %s" % (
        e, int(g(a, "numIndices", default=0)),
        ", ".join(info(r) for r in rtvs)[:35],
        (info(dsv) if dsv else "-")[:18],
        ", ".join(info(r) for r in srvs)[:120]))
    n += 1
    if n > 1500:
        p("... truncated")
        break

with open(os.path.join(OUT, "probe_report5.txt"), "w", encoding="utf-8") as f:
    f.write("\n".join(L))
print("WROTE probe_report5.txt lines=%d fullscreen=%d" % (len(L), n))
