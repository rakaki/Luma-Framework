# -*- coding: utf-8 -*-
import renderdoc as rd
import os, glob, struct

OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
T = r"C:\Users\da7\AppData\Local\Temp\RenderDoc"
L = []
def p(s=""):
    L.append(str(s))

files = sorted(glob.glob(os.path.join(T, "*.rdc")), key=os.path.getmtime)
cap = rd.OpenCaptureFile()
cap.OpenFile(files[-1], "", None)
r, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
ctl.SetFrameEvent(71451, True)

def read(res, off, n):
    ret = ctl.GetBufferData(res, off, n)
    if isinstance(ret, (bytes, bytearray, memoryview)):
        return bytes(ret)
    for x in list(ret):
        if isinstance(x, (bytes, bytearray, memoryview)):
            return bytes(x)
    return None

st = ctl.GetPipelineState()
b = st.GetConstantBlocks(rd.ShaderStage.Pixel)[0]
res = getattr(getattr(b, "descriptor", None), "resource", None)

OFF = 3860
N = 552
data = read(res, OFF, N)
if not data:
    p("read failed")
else:
    n = len(data) // 4
    fl = struct.unpack_from("<%df" % n, data, 0)
    p("=== $Params at offset %d, %d floats ===" % (OFF, n))
    names = ["DiffuseColor","wCameraPosition","wCameraRightVector","wCameraUpVector",
             "wCameraFrontVector","wCameraProjJitter","ColorTextureSize",
             "TemporalAAParams0","TemporalAAParams1","TemporalAAParams2","TemporalAAParams3",
             "TemporalAAParams4","TemporalAAParams5","TemporalAAParams6",
             "CorrectHistoryViewParams"]
    for k, nm in enumerate(names):
        base = k * 4
        if base + 4 <= n:
            p("  c%-2d %-24s %s" % (k, nm, ", ".join("%+12.6g" % fl[base + j] for j in range(4))))
    for k, nm in [(15, "PrevViewProj"), (19, "DepthViewProj"), (23, "ViewProj")]:
        p("")
        p("  === %s (c%d) ===" % (nm, k))
        for row in range(4):
            base = k * 4 + row * 4
            if base + 4 <= n:
                p("    [%d] %s" % (row, ", ".join("%+13.6g" % fl[base + j] for j in range(4))))

with open(os.path.join(OUT, "cbexact_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE cbexact_report.txt")
