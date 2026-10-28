# -*- coding: utf-8 -*-
import renderdoc as rd
import os

ctx = pyrenderdoc
OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
os.makedirs(OUT, exist_ok=True)

L = []
def p(s=""):
    L.append(str(s))

def g(o, *names, default=None):
    for n in names:
        try:
            v = getattr(o, n)
            if callable(v) and n.lower() in ("name",):
                v = v()
            return v
        except Exception:
            continue
    return default

p("=== PROBE v2 ===")

# --- introspection ---
p("--- ctx methods ---")
try:
    p(", ".join(sorted(m for m in dir(ctx) if not m.startswith("_"))))
except Exception as e:
    p("ERR %r" % (e,))

texs = []
try:
    texs = ctx.GetTextures()
except Exception as e:
    p("ERR GetTextures %r" % (e,))
p("texture_count: %d" % len(texs))

if texs:
    p("--- TextureDescription fields ---")
    try:
        p(", ".join(sorted(m for m in dir(texs[0]) if not m.startswith("_"))))
    except Exception as e:
        p("ERR %r" % (e,))

p("")
p("=== TEXTURES ===")
p("%-7s %-12s %-6s %-6s %-24s %s" % ("id", "size", "samp", "mips", "format", "name"))
rows = []
for t in texs:
    try:
        rid = int(getattr(t, "resourceId"))
        w = g(t, "width", default=0)
        h = g(t, "height", default=0)
        d = g(t, "depth", default=1)
        mips = g(t, "mips", "levels", default=0)
        arr = g(t, "arraySize", "arraysize", "arrayCount", "layers", default=1)
        samp = g(t, "sampleCount", "samples", default=1)
        fmt = "?"
        try:
            fmt = t.format.Name()
        except Exception:
            fmt = str(g(t, "format", default="?"))
        cc = g(t, "format", default=None)
        comps = -1
        try:
            comps = t.format.compCount
        except Exception:
            pass
        nm = ""
        try:
            nm = ctx.GetResourceDescription(t.resourceId).name
        except Exception:
            nm = str(g(t, "name", default=""))
        rows.append((rid, w, h, d, mips, arr, samp, fmt, comps, nm))
    except Exception as e:
        p("ERR tex %r" % (e,))

for r in sorted(rows, key=lambda x: -(x[1] * x[2])):
    p("%-7d %-12s %-6s %-6s %-24s %s" % (r[0], "%dx%d" % (r[1], r[2]), r[6], r[4], r[7], r[9]))

# --- actions ---
p("")
p("=== ACTIONS ===")
roots = []
for fn in ("GetRootActions", "CurRootActions"):
    try:
        roots = getattr(ctx, fn)()
        p("# roots via %s: %d" % (fn, len(roots)))
        break
    except Exception as e:
        p("# %s failed: %r" % (fn, e))

if roots:
    try:
        p("--- ActionDescription fields ---")
        p(", ".join(sorted(m for m in dir(roots[0]) if not m.startswith("_"))))
    except Exception as e:
        p("ERR %r" % (e,))

def walk(acts, depth=0):
    for a in acts:
        try:
            fl = getattr(a, "flags", None)
            kind = ""
            try:
                if fl & rd.ActionFlags.Drawcall:
                    kind = "DRAW"
                elif fl & rd.ActionFlags.Dispatch:
                    kind = "DISPATCH"
                elif fl & rd.ActionFlags.Clear:
                    kind = "CLEAR"
                elif fl & rd.ActionFlags.Present:
                    kind = "PRESENT"
            except Exception:
                kind = "?"
            ev = g(a, "eventId", default=-1)
            nm = g(a, "customName", default="") or g(a, "name", default="")
            p("%6s  %-9s %-45s idx=%s" % (ev, kind if kind else "group",
                                          str(nm)[:45], g(a, "numIndices", default="")))
        except Exception as e:
            p("ERR act %r" % (e,))
        try:
            walk(a.children, depth + 1)
        except Exception:
            pass

try:
    walk(roots)
except Exception as e:
    p("ERR walk %r" % (e,))

txt = "\n".join(L)
with open(os.path.join(OUT, "probe_report2.txt"), "w", encoding="utf-8") as f:
    f.write(txt)
print("WROTE probe_report2.txt lines=%d textures=%d" % (len(L), len(texs)))
