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
p("file %s replay %s" % (os.path.basename(files[-1]), r))

ctl.SetFrameEvent(71451, True)
st = ctl.GetPipelineState()
blocks = st.GetConstantBlocks(rd.ShaderStage.Pixel)
p("blocks=%d" % len(blocks))

NAMES = [
    (0, "DiffuseColor"), (4, "wCameraPosition"), (8, "wCameraRightVector"),
    (12, "wCameraUpVector"), (16, "wCameraFrontVector"), (20, "wCameraProjJitter"),
    (24, "ColorTextureSize"), (28, "TemporalAAParams0"), (32, "TemporalAAParams1"),
    (36, "TemporalAAParams2"), (40, "TemporalAAParams3"), (44, "TemporalAAParams4"),
    (48, "TemporalAAParams5"), (52, "TemporalAAParams6"), (56, "CorrectHistoryViewParams"),
    (60, "PrevViewProj(60-75)"), (76, "DepthViewProj(76-91)"), (92, "ViewProj(92-107)"),
]

for bi, b in enumerate(blocks):
    d = getattr(b, "descriptor", None)
    res = getattr(d, "resource", None) if d is not None else None
    ret = ctl.GetBufferData(res, 0, 512)
    data = None
    if isinstance(ret, (bytes, bytearray, memoryview)):
        data = bytes(ret)
    else:
        for x in list(ret):
            if isinstance(x, (bytes, bytearray, memoryview)):
                data = bytes(x)
    if data is None:
        p("block %d read failed" % bi)
        continue
    n = min(len(data), 512) // 4
    fl = struct.unpack_from("<%df" % n, data, 0)
    p("")
    p("=== block %d res=%s (%d floats) ===" % (bi, res, n))
    for off, nm in NAMES:
        if off * 4 + 16 <= len(data):
            vals = fl[off:off + 4] if off + 4 <= n else fl[off:n]
            p("  %-24s @%3d  %s" % (nm, off * 4, ", ".join("%+12.5g" % v for v in vals)))

with open(os.path.join(OUT, "cbraw_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE cbraw_report.txt")
