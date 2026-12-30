#!/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3
"""Generate the Loox TX board: XIAO ESP32-S3 (castellated, soldered flat) + TNT-7105-QN (A7105).

Run with KiCad's bundled Python (shebang above). Writes loox_tx.kicad_pcb and the two custom
footprints into loox_tx.pretty/. All coordinates in mm, origin = board top-left, y down.

Pin plan (XIAO rotated 180 deg: USB-C points down, off the bottom edge):
  module pad 6 GIO1 -> D7  (GPIO44)      module pad 8 VDD -> 3V3 (bottom layer + caps)
  module pad 5 SDIO -> D8  (GPIO7)       module pad 1 GND -> GND
  module pad 4 SCK  -> D9  (GPIO8)       module pad 7 GIO2 -> D1 (GPIO2, bottom layer)
  module pad 3 SCS  -> D10 (GPIO9)       module pad 2 CKO  -> D0 (GPIO1, bottom layer)

CKO carries the A7105's TX data clock (DCK) for the firmware's optional `clk` mode, so it IS wired
even though the module datasheet calls the pad N.C.
"""
import os
import pcbnew
from pcbnew import VECTOR2I, FromMM as MM

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "loox_tx.kicad_pcb")
LIB = os.path.join(HERE, "loox_tx.pretty")
STOCK = "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints/Capacitor_SMD.pretty"

BW, BH = 39.5, 26.1          # board size
MOD_X, MOD_Y = 0.5, 4.0      # module outline top-left (datasheet orientation, pads on the right)
XC, YC = 28.96, 15.56        # XIAO centre
W_SIG, W_PWR = 0.25, 0.4
VIA_D, VIA_DRILL = 0.8, 0.4


def P(x, y):
    return VECTOR2I(MM(x), MM(y))


board = pcbnew.BOARD()
ds = board.GetDesignSettings()
ds.SetCopperLayerCount(2)
ds.m_TrackMinWidth = MM(0.2)
ds.m_MinClearance = MM(0.2)
ds.m_ViasMinSize = MM(0.6)
ds.m_MinThroughDrill = MM(0.3)
ds.m_CopperEdgeClearance = MM(0.3)
nc = ds.m_NetSettings.GetDefaultNetclass()
nc.SetClearance(MM(0.2)); nc.SetTrackWidth(MM(W_SIG)); nc.SetViaDiameter(MM(VIA_D)); nc.SetViaDrill(MM(VIA_DRILL))

nets = {}
for name in ["GND", "+3V3", "+5V", "GIO1", "SDIO", "SCK", "SCS", "GIO2", "CKO"]:
    n = pcbnew.NETINFO_ITEM(board, name)
    board.Add(n)
    nets[name] = n


# ---------------------------------------------------------------- footprints
def fp_line(fp, layer, a, b, w=0.12):
    s = pcbnew.PCB_SHAPE(fp, pcbnew.SHAPE_T_SEGMENT)
    s.SetLayer(layer); s.SetStart(P(*a)); s.SetEnd(P(*b)); s.SetWidth(MM(w))
    fp.Add(s)


def fp_poly(fp, layer, pts, w=0.12):
    for a, b in zip(pts, pts[1:] + pts[:1]):
        fp_line(fp, layer, a, b, w)


def smd_pad(fp, num, x, y, sx, sy, shape=pcbnew.PAD_SHAPE_ROUNDRECT):
    p = pcbnew.PAD(fp)
    p.SetNumber(str(num)); p.SetAttribute(pcbnew.PAD_ATTRIB_SMD)
    p.SetShape(shape); p.SetSize(P(sx, sy))
    if shape == pcbnew.PAD_SHAPE_ROUNDRECT:
        p.SetRoundRectRadiusRatio(0.25)
    ls = pcbnew.LSET(); ls.AddLayer(pcbnew.F_Cu); ls.AddLayer(pcbnew.F_Mask); ls.AddLayer(pcbnew.F_Paste)
    p.SetLayerSet(ls)
    p.SetFPRelativePosition(P(x, y))
    fp.Add(p)
    return p


def make_tnt7105():
    """TNT-7105-QN (Trinity Electronics), datasheet rev A3 p.4. Origin = outline top-left,
    pads on the right edge (x=13.6), pad 8 top. PCB pads straddle the module edge so they work
    for half-holes and for a short bent lead."""
    fp = pcbnew.FOOTPRINT(board)
    fp.SetFPID(pcbnew.LIB_ID("loox_tx", "TNT-7105-QN"))
    fp.SetReference("U2"); fp.SetValue("TNT-7105-QN")
    fp.SetAttributes(pcbnew.FP_SMD)
    for n in range(1, 9):
        smd_pad(fp, n, 13.6 + 0.3, 2.5 + (8 - n) * 1.5, 2.2, 0.9)
    outline = [(0, 0), (10.9, 0), (10.9, 1.45), (13.6, 1.45), (13.6, 14.05), (10.9, 14.05), (10.9, 15), (0, 15)]
    fp_poly(fp, pcbnew.F_Fab, outline, 0.1)
    for seg in [((-0.15, -0.15), (11.05, -0.15)), ((11.05, -0.15), (11.05, 1.3)), ((11.05, 1.3), (12.6, 1.3))]:
        fp_line(fp, pcbnew.F_SilkS, *seg)
    fp_line(fp, pcbnew.F_SilkS, (12.6, 14.2), (11.05, 14.2)); fp_line(fp, pcbnew.F_SilkS, (11.05, 14.2), (11.05, 15.15))
    fp_line(fp, pcbnew.F_SilkS, (11.05, 15.15), (-0.15, 15.15)); fp_line(fp, pcbnew.F_SilkS, (-0.15, 15.15), (-0.15, -0.15))
    fp_poly(fp, pcbnew.F_CrtYd, [(-0.4, -0.4), (15.3, -0.4), (15.3, 15.4), (-0.4, 15.4)], 0.05)
    # pin-1 marker next to pad 1, antenna feed marker at the top-left corner
    c = pcbnew.PCB_SHAPE(fp, pcbnew.SHAPE_T_CIRCLE); c.SetLayer(pcbnew.F_SilkS)
    c.SetCenter(P(12.3, 13.0)); c.SetEnd(P(12.55, 13.0)); c.SetWidth(MM(0.12)); fp.Add(c)
    ant = pcbnew.PCB_TEXT(fp); ant.SetText("ANT"); ant.SetLayer(pcbnew.F_SilkS)
    ant.SetFPRelativePosition(P(2.2, 1.6)); ant.SetTextSize(P(0.8, 0.8)); ant.SetTextThickness(MM(0.12)); fp.Add(ant)
    return fp


def make_xiao():
    """XIAO ESP32-S3, castellated edge pads only (Seeed OPL 'XIAO-ESP32-S3-SMD', pads 1-14).
    The underside test/BAT/GND pads are left out on purpose: when soldered flat by hand they must
    sit on solder mask, not copper. Origin = module centre, USB-C towards -y (KiCad 0 deg)."""
    fp = pcbnew.FOOTPRINT(board)
    fp.SetFPID(pcbnew.LIB_ID("loox_tx", "XIAO-ESP32S3-Castellated"))
    fp.SetReference("U1"); fp.SetValue("XIAO ESP32-S3")
    fp.SetAttributes(pcbnew.FP_SMD)
    cx, cy = 8.9175, -10.5
    for i in range(7):
        smd_pad(fp, i + 1, 0.835 - cx, -18.12 + 2.54 * i - cy, 2.75, 2.0)    # D0..D6 left
        smd_pad(fp, 8 + i, 17.0 - cx, -2.88 - 2.54 * i - cy, 2.75, 2.0)      # D7..5V right, bottom-up
    w, h = 17.8 / 2, 21.0 / 2
    fp_poly(fp, pcbnew.F_Fab, [(-w, -h), (w, -h), (w, h), (-w, h)], 0.1)
    fp_poly(fp, pcbnew.F_Fab, [(-4.5, -h - 1.5), (4.5, -h - 1.5), (4.5, -h + 5.8), (-4.5, -h + 5.8)], 0.1)  # USB-C
    for x in (-w - 0.15, w + 0.15):
        fp_line(fp, pcbnew.F_SilkS, (x, h - 0.6), (x, h + 0.15))
    fp_line(fp, pcbnew.F_SilkS, (-w - 0.15, h + 0.15), (w + 0.15, h + 0.15))
    fp_poly(fp, pcbnew.F_CrtYd, [(-w - 1.0, -h - 1.8), (w + 1.0, -h - 1.8), (w + 1.0, h + 0.5), (-w - 1.0, h + 0.5)], 0.05)
    t = pcbnew.PCB_TEXT(fp); t.SetText("USB"); t.SetLayer(pcbnew.F_Fab); t.SetFPRelativePosition(P(0, -h + 2.5)); fp.Add(t)
    return fp


mod = make_tnt7105()
xiao = make_xiao()
try:
    io = pcbnew.PCB_IO_KICAD_SEXPR()
    if not os.path.isdir(LIB):
        io.CreateLibrary(LIB)
    io.FootprintSave(LIB, mod)
    io.FootprintSave(LIB, xiao)
except Exception as e:  # library export is a convenience; the board is the deliverable
    print("footprint library not written:", e)

board.Add(mod)
mod.SetPosition(P(MOD_X, MOD_Y))
board.Add(xiao)
xiao.SetPosition(P(XC, YC))
xiao.SetOrientationDegrees(180)          # USB-C down

mod.Reference().SetPosition(P(6.0, 21.0)); mod.Value().SetPosition(P(6.0, 22.3))
xiao.Reference().SetPosition(P(XC, 4.0)); xiao.Value().SetVisible(False); mod.Value().SetVisible(False)

MODNET = {1: "GND", 2: "CKO", 3: "SCS", 4: "SCK", 5: "SDIO", 6: "GIO1", 7: "GIO2", 8: "+3V3"}
XIAONET = {1: "CKO", 2: "GIO2", 8: "GIO1", 9: "SDIO", 10: "SCK", 11: "SCS", 12: "+3V3", 13: "GND", 14: "+5V"}
for pad in mod.Pads():
    n = int(pad.GetNumber())
    if n in MODNET:
        pad.SetNet(nets[MODNET[n]])
for pad in xiao.Pads():
    n = int(pad.GetNumber())
    if n in XIAONET:
        pad.SetNet(nets[XIAONET[n]])


def cap(lib, name, ref, val, x, y):
    fp = pcbnew.FootprintLoad(STOCK, name)
    fp.SetReference(ref); fp.SetValue(val)
    board.Add(fp); fp.SetPosition(P(x, y))
    for pad in fp.Pads():
        pad.SetNet(nets["+3V3"] if pad.GetNumber() == "1" else nets["GND"])
    fp.Reference().SetPosition(P(14.6, y)); fp.Value().SetVisible(False)
    return fp


c1 = cap(STOCK, "C_0603_1608Metric", "C1", "100nF", 18.0, 3.6)
c2 = cap(STOCK, "C_0805_2012Metric", "C2", "10uF", 18.0, 1.6)


# ---------------------------------------------------------------- copper
def track(net, pts, layer=pcbnew.F_Cu, w=W_SIG):
    for a, b in zip(pts, pts[1:]):
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(P(*a)); t.SetEnd(P(*b)); t.SetWidth(MM(w)); t.SetLayer(layer); t.SetNet(nets[net])
        board.Add(t)


def via(net, x, y):
    v = pcbnew.PCB_VIA(board)
    v.SetPosition(P(x, y)); v.SetWidth(MM(VIA_D)); v.SetDrill(MM(VIA_DRILL)); v.SetNet(nets[net])
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
    board.Add(v)


B = pcbnew.B_Cu
# signals, top layer: module pad (x=14.6) -> XIAO left pad (x=20.0)
track("GIO1", [(14.6, 9.5), (16.0, 9.5), (17.56, 7.94), (20.0, 7.94)])
track("SDIO", [(14.6, 11.0), (16.5, 11.0), (17.02, 10.48), (20.0, 10.48)])
track("SCK", [(14.6, 12.5), (16.5, 12.5), (17.02, 13.02), (20.0, 13.02)])
track("SCS", [(14.6, 14.0), (16.0, 14.0), (17.56, 15.56), (20.0, 15.56)])
track("GND", [(14.6, 17.0), (16.5, 17.0), (16.5, 20.64), (20.0, 20.64)], w=W_PWR)
# 3V3: module pad 8 -> V1 -> caps (top); V1 -> under the module (bottom) -> V2 -> XIAO 3V3
track("+3V3", [(14.6, 6.5), (16.2, 6.5)], w=W_PWR)
via("+3V3", 16.2, 6.5)
track("+3V3", [(16.2, 6.5), (16.2, 1.6), (17.05, 1.6)], w=W_PWR)
track("+3V3", [(16.2, 3.6), (17.225, 3.6)], w=W_PWR)
track("+3V3", [(16.2, 6.5), (12.0, 6.5), (12.0, 18.1), (18.6, 18.1)], layer=B, w=W_PWR)
via("+3V3", 18.6, 18.1)
track("+3V3", [(18.6, 18.1), (20.0, 18.1)], w=W_PWR)
# cap grounds -> via to the bottom pour
track("GND", [(18.95, 1.6), (18.95, 3.6), (18.775, 3.6)], w=W_PWR)
track("GND", [(18.95, 2.6), (19.8, 2.6)], w=W_PWR)
via("GND", 19.8, 2.6)
# GIO2: module pad 7 -> V3 -> bottom layer under the XIAO -> V4 -> XIAO D1 (inner end of pad)
track("GIO2", [(14.6, 8.0), (16.2, 8.0)])
via("GIO2", 16.2, 8.0)
track("GIO2", [(16.2, 8.0), (34.9, 8.0), (34.9, 20.64)], layer=B)
via("GIO2", 34.9, 20.64)
track("GIO2", [(34.9, 20.64), (36.0, 20.64)])
# CKO: module pad 2 -> V5 -> bottom layer -> V6 -> XIAO D0 (inner end of pad)
track("CKO", [(14.6, 15.5), (16.2, 15.5)])
via("CKO", 16.2, 15.5)
track("CKO", [(16.2, 15.5), (20.5, 15.5), (20.5, 23.18), (34.9, 23.18)], layer=B)
via("CKO", 34.9, 23.18)
track("CKO", [(34.9, 23.18), (36.0, 23.18)])
# GND stitching vias (both pours)
for x, y in [(2.0, 21.0), (8.0, 24.5), (14.0, 24.5), (17.5, 23.5), (38.6, 2.0), (24.0, 2.0), (30.0, 2.0),
             (10.0, 2.0), (13.0, 20.0)]:
    via("GND", x, y)


# ---------------------------------------------------------------- outline, zones, keepout
def edge(a, b):
    s = pcbnew.PCB_SHAPE(board, pcbnew.SHAPE_T_SEGMENT)
    s.SetLayer(pcbnew.Edge_Cuts); s.SetStart(P(*a)); s.SetEnd(P(*b)); s.SetWidth(MM(0.1))
    board.Add(s)


corners = [(0, 0), (BW, 0), (BW, BH), (0, BH)]
for a, b in zip(corners, corners[1:] + corners[:1]):
    edge(a, b)


def zone(layer, pts, net=None, keepout=False):
    z = pcbnew.ZONE(board)
    z.SetLayer(layer)
    ol = z.Outline(); ol.NewOutline()
    for x, y in pts:
        ol.Append(MM(x), MM(y))
    if keepout:
        z.SetIsRuleArea(True); z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True)
        z.SetDoNotAllowZoneFills(True); z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
        ls = pcbnew.LSET(); ls.AddLayer(pcbnew.F_Cu); ls.AddLayer(pcbnew.B_Cu); z.SetLayerSet(ls)
    else:
        z.SetNet(net); z.SetLocalClearance(MM(0.3)); z.SetMinThickness(MM(0.25))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
        z.SetThermalReliefGap(MM(0.3)); z.SetThermalReliefSpokeWidth(MM(0.4))
    board.Add(z)
    return z


for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
    zone(layer, [(0.6, 0.6), (BW - 0.6, 0.6), (BW - 0.6, BH - 0.6), (0.6, BH - 0.6)], nets["GND"])
zone(pcbnew.F_Cu, [(0, 0), (6.5, 0), (6.5, 8.0), (0, 8.0)], keepout=True)      # antenna feed corner

# board silkscreen
def silk(text, x, y, size=1.0, layer=pcbnew.F_SilkS):
    t = pcbnew.PCB_TEXT(board); t.SetText(text); t.SetLayer(layer)
    t.SetPosition(P(x, y)); t.SetTextSize(P(size, size)); t.SetTextThickness(MM(size * 0.15))
    if layer == pcbnew.B_SilkS:
        t.SetMirrored(True)
    board.Add(t)


silk("Loox TX v1", 6.0, 11.5, 1.0, pcbnew.B_SilkS)
silk("2026-12", 6.0, 13.2, 0.8, pcbnew.B_SilkS)
silk("USB-C", XC, 24.8, 0.8)

filler = pcbnew.ZONE_FILLER(board)
filler.Fill(board.Zones())
board.Save(OUT)
print("wrote", OUT)
