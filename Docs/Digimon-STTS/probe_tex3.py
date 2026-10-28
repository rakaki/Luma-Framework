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

p("=== PROBE v3: fullscreen pass bindings ===")
p("--- save/export methods ---")
try:
    p(", ".join(sorted(m for m in dir(ctx) if ("ave" in m or "xport" in m or "Dump" in m))))
except Exception as e:
    p("ERR %r" % (e,))

texinfo = {}
try:
    for t in ctx.GetTextures():
        rid = int(t.resourceId)
        try:
            fmt = t.format.Name()
        except Exception:
            fmt = "?"
        texinfo[rid] = "%s %dx%d" % (fmt, t.width, t.height)
except Exception as e:
    p("ERR textures %r" % (e,))

def setev(e):
    for call in (lambda: ctx.SetEventID(e), lambda: ctx.SetEventID(e, 0),
                 lambda: ctx.SetEventID([], 0, e, 0)):
        try:
            call()
            try:
                cur = ctx.CurAction()
                if cur is not None and int(g(cur, "eventId", default=-1)) == e:
                    return True
            except Exception:
                return True
        except Exception:
            continue
    return False

def state():
    st = None
    try:
        st = ctx.CurD3D11PipelineState
        if callable(st):
            st = st()
    except Exception:
        st = None
    return st

def rid_of(o):
    if o is None:
        return 0
    for n in ("resource", "resourceId", "id"):
        try:
            v = getattr(o, n)
            return int(v)
        except Exception:
            continue
    return 0

p("")
p("=== FULLSCREEN / LOW-INDEX PASSES ===")
p("event  idx  RTV(write)                 DSV        SRVs(read)")

roots = ctx.CurRootActions()
acts = []
def walk(as_):
    for a in as_:
        acts.append(a)
        try:
            walk(a.children)
        except Exception:
            pass
walk(roots)

processed = 0
for a in acts:
    try:
        fl = getattr(a, "flags", None)
        if not (fl & rd.ActionFlags.Drawcall):
            continue
        idx = int(g(a, "numIndices", default=0))
        if idx > 8:
            continue
        e = int(g(a, "eventId", default=-1))
        if not setev(e):
            continue
        st = state()
        if st is None:
            continue
        rtvs = []
        try:
            for rt in st.outputMerger.renderTargets:
                r = rid_of(rt)
                if r:
                    rtvs.append("%d(%s)" % (r, texinfo.get(r, "?")))
        except Exception as ex:
            rtvs.append("ERR %r" % (ex,))
        dsv = ""
        try:
            d = rid_of(st.outputMerger.depthTarget)
            if d:
                dsv = "%d(%s)" % (d, texinfo.get(d, "?"))
        except Exception:
            pass
        srvs = []
        try:
            for sst in st.shaderStages:
                for res in sst.resources:
                    r = rid_of(res)
                    if r and r not in [x[0] for x in srvs]:
                        srvs.append((r, texinfo.get(r, "?")))
                try:
                    for c in sst.samplers:
                        pass
                except Exception:
                    pass
        except Exception as ex:
            p("  ERR srvs %r" % (ex,))
        nm = str(g(a, "customName", default="") or "")
        p("%6d %3d  %-26s %-12s %s   | %s" % (
            e, idx,
            (",".join(rtvs))[:26], dsv[:12],
            ", ".join("%d:%s" % (r, f) for r, f in srvs)[:110],
            nm[:40]))
        processed += 1
        if processed > 800:
            p("... truncated at 800")
            break
    except Exception as ex:
        p("ERR %r" % (ex,))

with open(os.path.join(OUT, "probe_report3.txt"), "w", encoding="utf-8") as f:
    f.write("\n".join(L))
print("WROTE probe_report3.txt lines=%d processed=%d total_actions=%d" % (len(L), processed, len(acts)))
