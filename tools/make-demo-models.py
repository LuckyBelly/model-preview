"""Builds the neutral demo models used for the README screenshots.

    <python with build123d> tools/make-demo-models.py <out-dir>

Writes gear.stl, vase.3mf (two colours) and bracket.step.
"""
import math
import sys
import zipfile
from pathlib import Path

from build123d import (Axis, Box, BuildPart, BuildSketch, Circle, Cylinder, Locations, Mode, Plane,
                       Polygon, RegularPolygon, Rectangle, export_step, export_stl, extrude, fillet, loft)

out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)

# Gear: 24 teeth with a hub and lightening holes.
teeth, r_root, r_tip = 24, 27.0, 31.0
pts = []
for i in range(teeth):
    a = 2 * math.pi * i / teeth
    w = 2 * math.pi / teeth
    for frac, r in ((0.0, r_root), (0.18, r_root), (0.32, r_tip), (0.58, r_tip), (0.72, r_root)):
        pts.append((r * math.cos(a + frac * w), r * math.sin(a + frac * w)))
with BuildPart() as gear:
    with BuildSketch():
        Polygon(*pts)
    extrude(amount=8)
    with Locations((0, 0, 8)):
        Cylinder(10, 6, align=None)
    Cylinder(4, 40, mode=Mode.SUBTRACT)
    for i in range(5):
        a = 2 * math.pi * i / 5
        with Locations((17 * math.cos(a), 17 * math.sin(a), 0)):
            Cylinder(4.5, 40, mode=Mode.SUBTRACT)
export_stl(gear.part, str(out / "gear.stl"))

# Bracket: an L with holes and fillets.
with BuildPart() as bracket:
    Box(60, 30, 6, align=None)
    Box(6, 30, 40, align=None)
    fillet(bracket.edges().filter_by(Axis.Y).group_by(Axis.X)[1].sort_by(Axis.Z)[0:1], radius=8)
    for x in (22, 46):
        with Locations((x, 15, 0)):
            Cylinder(3.2, 20, mode=Mode.SUBTRACT)
    with Locations((0, 15, 26)):
        Cylinder(3.2, 20, rotation=(0, 90, 0), mode=Mode.SUBTRACT)
export_step(bracket.part, str(out / "bracket.step"))

# Vase: twisted hexagon loft on a separate base, written as a two-colour 3MF.
with BuildPart() as vase:
    with BuildSketch(Plane.XY.offset(5)):
        RegularPolygon(21, 6)
    with BuildSketch(Plane.XY.offset(38).rotated((0, 0, 30))):
        RegularPolygon(28, 6)
    with BuildSketch(Plane.XY.offset(75).rotated((0, 0, 60))):
        RegularPolygon(17, 6)
    loft()
with BuildPart() as base:
    with BuildSketch():
        RegularPolygon(24, 6)
    extrude(amount=5)


def read_stl(path):
    import struct
    data = path.read_bytes()
    n = struct.unpack_from("<I", data, 80)[0]
    tris = []
    for i in range(n):
        v = struct.unpack_from("<12f", data, 84 + i * 50)
        tris.append((v[3:6], v[6:9], v[9:12]))
    return tris


def mesh_xml(part, obj_id, material):
    tmp = out / "_part.stl"
    export_stl(part, str(tmp))
    tris = read_stl(tmp)
    tmp.unlink()
    verts, index, faces = [], {}, []
    for t in tris:
        ids = []
        for p in t:
            key = tuple(round(c, 4) for c in p)
            if key not in index:
                index[key] = len(verts)
                verts.append(key)
            ids.append(index[key])
        faces.append(ids)
    x = [f'<object id="{obj_id}" type="model" pid="1" pindex="{material}"><mesh><vertices>']
    x += [f'<vertex x="{a}" y="{b}" z="{c}"/>' for a, b, c in verts]
    x.append("</vertices><triangles>")
    x += [f'<triangle v1="{a}" v2="{b}" v3="{c}"/>' for a, b, c in faces]
    x.append("</triangles></mesh></object>")
    return x


model = ['<?xml version="1.0" encoding="UTF-8"?>',
         '<model unit="millimeter" xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02">',
         '<resources><basematerials id="1"><base name="Teal" displaycolor="#2A9D8FFF"/>'
         '<base name="Sand" displaycolor="#E9C46AFF"/></basematerials>']
model += mesh_xml(vase.part, 2, 0) + mesh_xml(base.part, 3, 1)
model.append('</resources><build><item objectid="2"/><item objectid="3"/></build></model>')
with zipfile.ZipFile(out / "vase.3mf", "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("[Content_Types].xml",
               '<?xml version="1.0" encoding="UTF-8"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
               '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
               '<Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/></Types>')
    z.writestr("_rels/.rels",
               '<?xml version="1.0" encoding="UTF-8"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
               '<Relationship Target="/3D/3dmodel.model" Id="rel0" '
               'Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/></Relationships>')
    z.writestr("3D/3dmodel.model", "\n".join(model))
print("wrote", sorted(p.name for p in out.iterdir()))
