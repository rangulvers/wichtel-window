# Wichtel house front for a room wall, six printed parts. Run inside FreeCAD (Macro > Execute); writes STL files next to this script.
# All sizes in mm. Both parts print flat side down, no supports.
import os

import FreeCAD as App
import Part

# Measure your own board with calipers and adjust these before printing the box.
PCB_W, PCB_H = 50.3, 85.9  # board outline, portrait (measured)
PCB_TOL = 0.3              # play per side
SCREEN_OFFSET_Y = 4.4      # centre of the lit picture above the board centre, away from the USB side (estimated from a photo, measure!)
POST_H = 8.0               # screen module + board thickness + a little grip
MARGIN = 9.0               # free space around the board for the sensor and power plugs
DEPTH = 22.0               # inside depth: the sensor needs 3.6 base + 1.6 board + 10.2 parts + plugs on its pins, plus the back plate
WALL, FRONT = 2.0, 1.2
USB_ROOM = 55.0            # wall below the board: hides the USB-C plug and cable bend inside, the mailbox is glued on its outside
KNEE = 10.0                # wall height above the board cavity before the roof starts; room for the HC-SR501
PIR_DOME, PIR_BASE = 23.4, 23.6  # hole for the 22.6 dome; square pocket for the 23 x 23 lens base behind it
FIT, RIM_H = 0.2, 6.0      # play per side between box and back; loosen FIT if the box will not go on

V = App.Vector


def box(w, h, d, cx=0, cy=0, z=0):
    return Part.makeBox(w, h, d, V(cx - w / 2, cy - h / 2, z))


# Front frame: glued on the outside wall. Opening 40 x 54, glazing bars set back 1 mm.
frame = box(60, 76, 3).cut(box(40, 54, 3))
for part in (box(3, 54, 2), box(40, 3, 2, 0, 8), box(68, 5, 6, 0, -35.5), box(64, 4, 4.5, 0, 36)):
    frame = frame.fuse(part)
frame = frame.removeSplitter()

# Box: a little house front. It sits on the room wall; frame, roof and ring are glued on its front, the baking
# paper goes between frame and box. The board drops in screen first between four corner posts; MARGIN leaves room
# for plugs. The motion sensor looks out of the gable as a round attic window.
pw, ph = PCB_W + 2 * PCB_TOL, PCB_H + 2 * PCB_TOL
iw, ih = PCB_W + 2 * MARGIN, PCB_H + 2 * MARGIN
ow, oh = iw + 2 * WALL, ih + 2 * WALL
eaves = ih / 2 + KNEE
apex = eaves + ow / 2  # 45 degree roof
bottom = -oh / 2 - USB_ROOM
py = eaves + 2         # sensor centre


def house(inset, h, z=0):
    half, top = ow / 2 - inset, apex - inset * 2 ** 0.5
    pts = [V(-half, bottom + inset, z), V(half, bottom + inset, z), V(half, top - half, z), V(0, top, z), V(-half, top - half, z)]
    return Part.Face(Part.makePolygon(pts + pts[:1])).extrude(V(0, 0, h))


shell = house(0, FRONT + DEPTH).cut(house(WALL, DEPTH, FRONT))
shell = shell.cut(box(44, 58.5, FRONT, 0, SCREEN_OFFSET_Y)).cut(Part.makeCylinder(PIR_DOME / 2, FRONT, V(0, py, 0)))
# the square lens base sits in this pocket so the sensor cannot turn; a drop of hot glue holds it
shell = shell.fuse(box(PIR_BASE + 3, PIR_BASE + 3, 3, 0, py, FRONT).cut(box(PIR_BASE, PIR_BASE, 3, 0, py, FRONT)))
posts = box(pw + 4, ph + 4, POST_H, z=FRONT).cut(box(pw, ph, POST_H, z=FRONT))
posts = posts.cut(box(pw - 20, ph + 10, POST_H, z=FRONT)).cut(box(pw + 10, ph - 20, POST_H, z=FRONT))
shell = shell.fuse(posts).cut(box(6, 2 * WALL, 5, 0, bottom, FRONT + DEPTH - 5)).removeSplitter()  # cable slot, bottom

# Back: stuck on the wall with adhesive strips, rim towards the room. The box pushes over the rim and pulls off
# again to reach the SD card.
back = house(WALL + FIT, 1.6 + RIM_H).cut(house(WALL + FIT + 1.6, RIM_H, 1.6))
back = back.cut(box(12, 10, RIM_H, 0, bottom + WALL, 1.6))

# Roof: a band along both roof edges that overhangs the walls. Ring: trim around the sensor dome, so it reads as a
# frosted attic window. Both are glued on the box front.
r, t = ow / 2 + 5, apex + 3
pts = [V(-r, t - r, 0), V(0, t, 0), V(r, t - r, 0), V(r, t - r - 9, 0), V(0, t - 9, 0), V(-r, t - r - 9, 0)]
roof = Part.Face(Part.makePolygon(pts + pts[:1])).extrude(V(0, 0, 5))
ring = Part.makeCylinder(PIR_DOME / 2 + 3.5, 3).cut(Part.makeCylinder(PIR_DOME / 2 + 0.2, 3))

# Fence: printed in white, glued on the box front flush with the bottom edge, below the mailbox. Pickets in a snow drift.
fence = box(69, 3, 2, 0, 9.5).fuse(box(69, 3, 2, 0, 18.5))
for i in range(8):
    x = -31.5 + 9 * i
    pk = [V(x - 3, 0, 0), V(x + 3, 0, 0), V(x + 3, 23, 0), V(x, 27, 0), V(x - 3, 23, 0)]
    fence = fence.fuse(Part.Face(Part.makePolygon(pk + pk[:1])).extrude(V(0, 0, 2)))
    fence = fence.fuse(Part.makeCylinder((7, 5, 8, 6)[i % 4], 2, V(x, 0, 0)))
fence = fence.common(box(ow, 40, 2, 0, 20)).removeSplitter()

out = os.path.dirname(os.path.abspath(__file__))
doc = App.newDocument("WichtelWindow")
for name, shape, dx in (("Frame", frame, -80), ("Box", shell, 0), ("Back", back, 80), ("Roof", roof, 170), ("Ring", ring, -80), ("Fence", fence, 260)):
    assert shape.isValid() and len(shape.Solids) == 1, name
    shape.exportStl(os.path.join(out, name.lower() + ".stl"))
    obj = doc.addObject("Part::Feature", name)
    obj.Shape = shape
    obj.Placement.Base = V(dx, 0, 0)
# Assembly check: the frame is glued on the box front, centred on the screen opening, and must not cover the sensor.
assert frame.BoundBox.YMax + SCREEN_OFFSET_Y < py - PIR_DOME / 2 - 3.5, "frame touches the sensor ring, raise KNEE"
doc.recompute()
doc.saveAs(os.path.join(out, "window.FCStd"))
