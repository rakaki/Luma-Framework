# -*- coding: utf-8 -*-
import renderdoc as rd
import os

OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
L = []
def p(s=""):
    L.append(str(s))

EV = 74777
capfile = pyrenderdoc.GetCaptureFilename()
p("capture: %s" % capfile)

cap = rd.OpenCaptureFile()
r = cap.OpenFile(capfile, "", None)
p("OpenFile: %s" % r)
p("replay support: %s" % cap.LocalReplaySupport())

opts = rd.ReplayOptions()
r2, ctl = cap.OpenCapture(opts, None)
p("OpenCapture: %s ctl=%r" % (r2, ctl))

ctl.SetFrameEvent(EV, True)
st = ctl.GetPipelineState()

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

def show(i):
    t = texmap.get(i)
    if t is None:
        return "%d ?" % i
    try:
        return "%d %-24s %dx%d" % (i, t.format.Name(), t.width, t.height)
    except Exception:
        return "%d ?" % i

p("")
p("=== OUTPUTS @ %d ===" % EV)
try:
    for k, d in enumerate(st.GetOutputTargets()):
        rr = rid(getattr(d, "resource", None))
        if rr:
            p("  slot%d %s" % (k, show(rr)))
    d = st.GetDepthTarget()
    rr = rid(getattr(d, "resource", None))
    if rr:
        p("  depth %s" % show(rr))
except Exception as e:
    p("ERR %r" % (e,))

p("")
p("=== PS INPUTS @ %d ===" % EV)
inputs = []
try:
    for ud in st.GetReadOnlyResources(rd.ShaderStage.Pixel):
        d = getattr(ud, "descriptor", None)
        rr = rid(getattr(d, "resource", None)) if d is not None else 0
        if rr:
            inputs.append(rr)
            p("  %s" % show(rr))
except Exception as e:
    p("ERR %r" % (e,))
p("inputs = %r" % (inputs,))

def stats(tid):
    t = texmap.get(tid)
    if t is None:
        return "no tex"
    try:
        fmt = t.format.Name()
    except Exception:
        fmt = "?"
    try:
        comps = t.format.compCount
        ctype = str(t.format.compType)
    except Exception:
        comps, ctype = 0, "?"
    info = "fmt=%s comps=%d type=%s" % (fmt, comps, ctype)
    try:
        res, data = ctl.GetTextureData(t, rd.Subresource(0, 0, 0))
    except Exception as e:
        return info + " GetTextureData ERR %r" % (e,)
    try:
        b = bytes(data)
    except Exception:
        try:
            b = bytearray(data)
        except Exception:
            return info + " data type %r" % type(data)
    n = len(b)
    info += " bytes=%d" % n

    # parse 16F / 32F only
    import struct
    vals = []
    if ctype in ("Float",) or "FLOAT" in fmt.upper():
        bpp = 0
        if "R16G16B16A16" in fmt:
            bpp = 8
            ncomp = 4
            widths = (16, 16, 16, 16)
        elif "R32G32B32A32" in fmt:
            bpp = 16
            ncomp = 4
            widths = (32, 32, 32, 32)
        elif "R16G16" in fmt:
            bpp = 4
            ncomp = 2
            widths = (16, 16)
        elif "R32G32" in fmt:
            bpp = 8
            ncomp = 2
            widths = (32, 32)
        elif "R16" in fmt:
            bpp = 2
            ncomp = 1
            widths = (16,)
        elif "R32" in fmt:
            bpp = 4
            ncomp = 1
            widths = (32,)
        if bpp:
            stride = max(1, (n // bpp) // 20000)
            cnt = 0
            acc = [0.0] * ncomp
            mn = [1e30] * ncomp
            mx = [-1e30] * ncomp
            absmax = [0.0] * ncomp
            nz = 0
            for pi in range(0, n // bpp, stride):
                off = pi * bpp
                if off + bpp > n:
                    break
                comp = []
                o = off
                for w in widths:
                    if w == 16:
                        comp.append(struct.unpack_from("<e", b, o)[0])
                        o += 2
                    else:
                        comp.append(struct.unpack_from("<f", b, o)[0])
                        o += 4
                cnt += 1
                any_nz = False
                for k in range(ncomp):
                    v = comp[k]
                    acc[k] += v
                    if v < mn[k]:
                        mn[k] = v
                    if v > mx[k]:
                        mx[k] = v
                    if abs(v) > absmax[k]:
                        absmax[k] = abs(v)
                    if abs(v) > 1e-6:
                        any_nz = True
                if any_nz:
                    nz += 1
            if cnt:
                info += "\n     samples=%d nonzero=%.1f%%" % (cnt, 100.0 * nz / cnt)
                for k in range(ncomp):
                    info += "\n     ch%d mean=%+.5f min=%+.5f max=%+.5f absmax=%.5f" % (
                        k, acc[k] / cnt, mn[k], mx[k], absmax[k])
    return info

p("")
p("=== TEXTURE CONTENT STATS ===")
for tid in [EV] and (inputs + [78370, 78375]):
    p("")
    p("-- %s" % show(tid))
    p("   " + stats(tid).replace("\n", "\n   "))

with open(os.path.join(OUT, "analyze_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE analyze_report.txt lines=%d" % len(L))
