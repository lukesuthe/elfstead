# Builds Elfstead's animals in Blender and exports them as OBJ parts (body + legs) for the game.
#   blender -b --factory-startup --python tools/make_animals.py
# Saves assets/animals.blend too, so the models can be edited by hand and re-exported.
# Conventions (same as the elf): Z up, animals face -Y, feet at z = 0.
import bpy, math, os

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets")

for o in list(bpy.data.objects):
    bpy.data.objects.remove(o, do_unlink=True)

mats = {}
def mat(name, rgb):
    if name not in mats:
        m = bpy.data.materials.new(name)
        m.diffuse_color = (*rgb, 1.0)
        m.use_nodes = True
        m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (*rgb, 1.0)
        mats[name] = m
    return mats[name]

def finish(obj, name, material, parent):
    obj.name = name
    obj.data.materials.append(material)
    bpy.ops.object.shade_smooth()
    obj.parent = parent
    return obj

def sphere(name, loc, scale, material, parent, seg=16, rings=10):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=seg, ring_count=rings, location=loc)
    o = bpy.context.active_object
    o.scale = scale
    return finish(o, name, material, parent)

def cyl(name, loc, r, depth, material, parent, rot=(0, 0, 0), verts=12):
    bpy.ops.mesh.primitive_cylinder_add(vertices=verts, radius=r, depth=depth, location=loc, rotation=rot)
    return finish(bpy.context.active_object, name, material, parent)

def cone(name, loc, r, depth, material, parent, rot=(0, 0, 0), verts=10):
    bpy.ops.mesh.primitive_cone_add(vertices=verts, radius1=r, radius2=0, depth=depth, location=loc, rotation=rot)
    return finish(bpy.context.active_object, name, material, parent)

def torus(name, loc, major, minor, material, parent, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_torus_add(major_radius=major, minor_radius=minor, major_segments=16, minor_segments=8,
                                     location=loc, rotation=rot)
    return finish(bpy.context.active_object, name, material, parent)

def root(name, x):
    bpy.ops.object.empty_add(location=(0, 0, 0))
    e = bpy.context.active_object
    e.name = name
    return e

parts = {}  # export file -> list of objects

# ---- Mossboar: a stocky boar with a mossy back and a tiny violet mushroom ----
R = root("Mossboar_Root", 0)
brown, dark, moss = mat("Boar_Brown", (0.33, 0.19, 0.11)), mat("Boar_Dark", (0.16, 0.09, 0.06)), mat("Boar_Moss", (0.22, 0.42, 0.13))
snout, ivory, black = mat("Boar_Snout", (0.55, 0.33, 0.28)), mat("Boar_Ivory", (0.92, 0.88, 0.76)), mat("Black", (0.02, 0.02, 0.02))
violet, stem = mat("Shroom_Violet", (0.45, 0.22, 0.72)), mat("Shroom_Stem", (0.9, 0.86, 0.78))
body = [
    sphere("Boar_Body", (0, 0.02, 0.5), (0.33, 0.5, 0.29), brown, R),
    sphere("Boar_MossBack", (0, 0.05, 0.69), (0.27, 0.42, 0.13), moss, R),
    sphere("Boar_Head", (0, -0.5, 0.52), (0.21, 0.22, 0.2), brown, R),
    cyl("Boar_Snout", (0, -0.71, 0.47), 0.095, 0.12, snout, R, rot=(math.pi / 2, 0, 0)),
    cone("Boar_Tusk_L", (0.085, -0.68, 0.43), 0.025, 0.11, ivory, R, rot=(-0.3, 0, 0)),
    cone("Boar_Tusk_R", (-0.085, -0.68, 0.43), 0.025, 0.11, ivory, R, rot=(-0.3, 0, 0)),
    cone("Boar_Ear_L", (0.14, -0.43, 0.7), 0.06, 0.14, dark, R, rot=(0.2, 0.3, 0)),
    cone("Boar_Ear_R", (-0.14, -0.43, 0.7), 0.06, 0.14, dark, R, rot=(0.2, -0.3, 0)),
    sphere("Boar_Eye_L", (0.1, -0.66, 0.58), (0.03, 0.03, 0.03), black, R, 8, 6),
    sphere("Boar_Eye_R", (-0.1, -0.66, 0.58), (0.03, 0.03, 0.03), black, R, 8, 6),
    cyl("Boar_ShroomStem", (0.07, 0.15, 0.82), 0.025, 0.1, stem, R),
    sphere("Boar_ShroomCap", (0.07, 0.15, 0.88), (0.08, 0.08, 0.045), violet, R),
    cone("Boar_Tail", (0, 0.52, 0.55), 0.03, 0.14, dark, R, rot=(-1.2, 0, 0)),
]
parts["mossboar_body"] = body
for name, x, y in [("fl", 0.17, -0.27), ("fr", -0.17, -0.27), ("bl", 0.17, 0.3), ("br", -0.17, 0.3)]:
    parts["mossboar_leg_" + name] = [cyl("Boar_Leg_" + name, (x, y, 0.15), 0.075, 0.3, dark, R)]

# ---- Puffhen: a round, fluffy bird with a teal crest and tail ----
R = root("Puffhen_Root", 0)
cream, teal, orange = mat("Hen_Cream", (0.95, 0.9, 0.74)), mat("Hen_Teal", (0.12, 0.6, 0.62)), mat("Hen_Orange", (0.95, 0.5, 0.1))
body = [
    sphere("Hen_Body", (0, 0.02, 0.33), (0.22, 0.25, 0.2), cream, R),
    sphere("Hen_Head", (0, -0.17, 0.52), (0.13, 0.13, 0.13), cream, R),
    cone("Hen_Beak", (0, -0.32, 0.51), 0.04, 0.09, orange, R, rot=(math.pi / 2, 0, 0)),
    sphere("Hen_Crest_1", (0, -0.2, 0.67), (0.035, 0.035, 0.05), teal, R, 8, 6),
    sphere("Hen_Crest_2", (0, -0.15, 0.68), (0.035, 0.035, 0.055), teal, R, 8, 6),
    sphere("Hen_Crest_3", (0, -0.1, 0.66), (0.035, 0.035, 0.045), teal, R, 8, 6),
    sphere("Hen_Wing_L", (0.2, 0.04, 0.35), (0.05, 0.16, 0.1), teal, R),
    sphere("Hen_Wing_R", (-0.2, 0.04, 0.35), (0.05, 0.16, 0.1), teal, R),
    cone("Hen_Tail", (0, 0.27, 0.45), 0.1, 0.2, teal, R, rot=(-0.6, 0, 0)),
    sphere("Hen_Eye_L", (0.07, -0.28, 0.56), (0.022, 0.022, 0.022), black, R, 8, 6),
    sphere("Hen_Eye_R", (-0.07, -0.28, 0.56), (0.022, 0.022, 0.022), black, R, 8, 6),
]
parts["puffhen_body"] = body
for name, x in [("l", 0.07), ("r", -0.07)]:
    leg = cyl("Hen_Leg_" + name, (x, 0, 0.08), 0.022, 0.16, orange, R)
    foot = sphere("Hen_Foot_" + name, (x, -0.03, 0.01), (0.04, 0.06, 0.015), orange, R, 8, 6)
    parts["puffhen_leg_" + name] = [leg, foot]

# ---- Woolhorn: a woolly mountain goat with curled horns ----
R = root("Woolhorn_Root", 0)
wool, face, horn, amber = mat("Wool_White", (0.92, 0.9, 0.84)), mat("Wool_Face", (0.24, 0.2, 0.2)), mat("Wool_Horn", (0.72, 0.58, 0.36)), mat("Wool_Eye", (0.95, 0.65, 0.1))
body = [sphere("Wool_Body", (0, 0.03, 0.68), (0.36, 0.5, 0.3), wool, R)]
for i, (x, y, z, s) in enumerate([(0.2, -0.25, 0.8, 0.17), (-0.2, -0.22, 0.82, 0.17), (0.22, 0.25, 0.8, 0.18),
                                  (-0.2, 0.28, 0.78, 0.17), (0, 0.0, 0.95, 0.2), (0, 0.42, 0.72, 0.16)]):
    body.append(sphere("Wool_Puff_%d" % i, (x, y, z), (s, s, s), wool, R, 12, 8))
body += [
    sphere("Wool_Head", (0, -0.56, 0.86), (0.14, 0.2, 0.15), face, R),
    sphere("Wool_Fringe", (0, -0.5, 0.98), (0.13, 0.12, 0.08), wool, R, 12, 8),
    torus("Wool_Horn_L", (0.15, -0.5, 0.97), 0.07, 0.025, horn, R, rot=(0, math.pi / 2, 0)),
    torus("Wool_Horn_R", (-0.15, -0.5, 0.97), 0.07, 0.025, horn, R, rot=(0, math.pi / 2, 0)),
    sphere("Wool_Eye_L", (0.08, -0.72, 0.9), (0.025, 0.025, 0.025), amber, R, 8, 6),
    sphere("Wool_Eye_R", (-0.08, -0.72, 0.9), (0.025, 0.025, 0.025), amber, R, 8, 6),
    sphere("Wool_Beard", (0, -0.7, 0.72), (0.04, 0.04, 0.08), wool, R, 8, 6),
]
parts["woolhorn_body"] = body
for name, x, y in [("fl", 0.18, -0.3), ("fr", -0.18, -0.3), ("bl", 0.18, 0.32), ("br", -0.18, 0.32)]:
    parts["woolhorn_leg_" + name] = [cyl("Wool_Leg_" + name, (x, y, 0.21), 0.065, 0.42, face, R)]

# Spread the three roots apart in the .blend so they're easy to see; exports use their own origin.
bpy.data.objects["Puffhen_Root"].location.x = 1.5
bpy.data.objects["Woolhorn_Root"].location.x = 3.0
bpy.context.view_layer.update()

for fname, objs in parts.items():
    rootObj = objs[0].parent
    saved = rootObj.location.copy()
    rootObj.location = (0, 0, 0)
    bpy.context.view_layer.update()
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.wm.obj_export(filepath=os.path.join(OUT, fname + ".obj"), export_selected_objects=True,
                          export_materials=True, export_uv=False, export_normals=True,
                          forward_axis='NEGATIVE_Z', up_axis='Y')
    rootObj.location = saved
    bpy.context.view_layer.update()
    print("EXPORTED", fname, len(objs))

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, "animals.blend"))
print("SAVED animals.blend")
