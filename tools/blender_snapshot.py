"""Blender side of snapshot_blend.py (runs inside Blender): the scene built from the prepared meshes and saved.

  blender -b --python blender_snapshot.py -- spec.json arrays.npz out.blend
"""
import json
import math
import sys

import bpy
import numpy as np
from mathutils import Matrix

spec_path, npz_path, out = sys.argv[sys.argv.index('--') + 1:][:3]
spec = json.load(open(spec_path, encoding='utf-8'))
arr = np.load(npz_path)
for o in list(bpy.data.objects):
    bpy.data.objects.remove(o, do_unlink=True)
for c in list(bpy.data.collections):
    bpy.data.collections.remove(c)

mats = {}


def material(colour, attribute=False):
    key = (tuple(colour) if colour else None, attribute)
    if key not in mats:
        m = bpy.data.materials.new('Цвет по шарику' if attribute else 'Цвет %.2f %.2f %.2f' % tuple(colour))
        m.use_nodes = True
        bsdf = m.node_tree.nodes['Principled BSDF']
        bsdf.inputs['Roughness'].default_value = 0.75
        if attribute:
            a = m.node_tree.nodes.new('ShaderNodeVertexColor')
            a.layer_name = 'Col'
            m.node_tree.links.new(a.outputs['Color'], bsdf.inputs['Base Color'])
            m.diffuse_color = (1.0, 0.8, 0.2, 1.0)
        else:
            bsdf.inputs['Base Color'].default_value = (*colour, 1.0)
            m.diffuse_color = (*colour, 1.0)
        mats[key] = m
    return mats[key]


def child(parent, name):
    c = bpy.data.collections.new(name)
    parent.children.link(c)
    return c


def mesh(name, coll, verts, faces=None, edges=None, colours=None, colour=(0.6, 0.6, 0.6)):
    colour = colour or (1.0, 0.8, 0.2)                 # (colour by attribute, none given)
    me = bpy.data.meshes.new(name)
    me.from_pydata(np.asarray(verts, float).tolist(), [] if edges is None else np.asarray(edges).tolist(),
                   [] if faces is None else np.asarray(faces).tolist())
    me.update()
    for p in me.polygons:
        p.use_smooth = True
    if colours is not None:
        ca = me.color_attributes.new('Col', 'FLOAT_COLOR', 'POINT')
        rgba = np.c_[np.asarray(colours, float), np.ones(len(colours))]
        ca.data.foreach_set('color', rgba.ravel().tolist())
    me.materials.append(material(colour, colours is not None))
    ob = bpy.data.objects.new(name, me)
    ob.color = (*colour, 1.0)
    coll.objects.link(ob)
    return ob


def icosphere(r):
    t = (1 + 5 ** 0.5) / 2
    v = np.array([(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
                  (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)], float)
    f = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6),
         (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10),
         (8, 6, 7), (9, 8, 1)]
    return v / np.linalg.norm(v[0]) * r, f


def rods(pos, edges, r, sides=4):
    """thin prisms along edges -> (verts, faces)"""
    vs, fs = [], []
    for a, b in edges:
        p, q = pos[a], pos[b]
        d = q - p
        ln = np.linalg.norm(d)
        if ln < 1e-6:
            continue
        d /= ln
        u = np.cross(d, [0, 0, 1] if abs(d[2]) < 0.9 else [1, 0, 0])
        u /= np.linalg.norm(u)
        w = np.cross(d, u)
        base = len(vs)
        ring = [r * (math.cos(2 * math.pi * k / sides) * u + math.sin(2 * math.pi * k / sides) * w)
                for k in range(sides)]
        vs += [p + c for c in ring] + [q + c for c in ring]
        fs += [(base + k, base + (k + 1) % sides, base + sides + (k + 1) % sides, base + sides + k)
               for k in range(sides)]
    return np.array(vs), fs


def capsule(a, b, r, seg=16, rings=6):
    """a closed capsule mesh between a and b; r a radius or [at a, at b] (a tapered capsule: two half spheres and the
    tube between)"""
    ra, rb = (r, r) if np.isscalar(r) else r
    a, b = np.array(a), np.array(b)
    d = b - a
    ln = np.linalg.norm(d)
    d = d / ln if ln > 1e-6 else np.array([0.0, 0.0, 1.0])
    u = np.cross(d, [0, 0, 1] if abs(d[2]) < 0.9 else [1, 0, 0])
    u /= np.linalg.norm(u)
    w = np.cross(d, u)
    vs, rows = [], []
    for end, r, sign in ((a, ra, -1), (b, rb, 1)):
        for k in range(rings + 1):
            phi = (math.pi / 2) * (k / rings) if sign < 0 else (math.pi / 2) * (1 - k / rings)
            rows.append(len(vs))
            for s in range(seg):
                t = 2 * math.pi * s / seg
                radial = math.cos(t) * u + math.sin(t) * w
                vs.append(end + r * (math.cos(phi) * radial + sign * math.sin(phi) * d))
    fs = []
    for i in range(len(rows) - 1):
        for s in range(seg):
            fs.append((rows[i] + s, rows[i] + (s + 1) % seg, rows[i + 1] + (s + 1) % seg, rows[i + 1] + s))
    return np.array(vs), fs


root = bpy.context.scene.collection
hide = []
for actor in spec['actors']:
    top = child(root, actor['name'])
    colls = {}

    def coll(name):
        if name not in colls:
            colls[name] = child(top, name)
        return colls[name]

    for o in actor['objects']:
        ob = mesh(o['name'], coll(o['collection']), arr[o['pos']], faces=arr[o['tris']],
                  colours=arr[o['colours']] if 'colours' in o else None, colour=o['colour'])
        if o['hidden']:
            hide.append(ob)
    for x in actor['extra']:
        c = coll(x['collection'])
        if x['kind'] == 'capsule':
            v, f = capsule(*x['ends'], x['radius'])
            ob = mesh(x['name'], c, v, faces=f, colour=x['colour'])
            ob.display_type = 'WIRE'
        elif x['kind'] == 'points':
            pos = arr[x['pos']]
            ob = mesh(x['name'], c, pos, colour=(1.0, 0.8, 0.2))
            if 'ids' in x:                                   # the particle's number (Spreadsheet: "particle")
                at = ob.data.attributes.new('particle', 'INT', 'POINT')
                at.data.foreach_set('value', [int(i) for i in arr[x['ids']]])
            sv, sf = icosphere(x['radius'])
            v = (pos[:, None, :] + sv[None]).reshape(-1, 3)
            f = [[i * len(sv) + k for k in tri] for i in range(len(pos)) for tri in sf]
            cols = np.repeat(arr[x['colours']], len(sv), axis=0)
            hide.append(mesh('Шарики: радиус столкновения %.1f' % x['radius'], c, v, faces=f, colours=cols))
        elif x['kind'] == 'edges':
            v, f = rods(arr[x['pos']], arr[x['edges']], 0.12)
            ob = mesh(x['name'], c, v, faces=f, colour=x['colour'])
            if x.get('hidden'):
                hide.append(ob)
        elif x['kind'] == 'skeleton':
            for name, m in zip(x['names'], arr[x['matrices']]):
                e = bpy.data.objects.new(name, None)
                e.empty_display_type = 'ARROWS'
                e.empty_display_size = 2.0
                e.matrix_world = Matrix(m.tolist())
                c.objects.link(e)
            bpy.context.view_layer.layer_collection.children[top.name].children[c.name].hide_viewport = True

for ob in hide:
    ob.hide_set(True)
    ob.hide_render = True                             # (the check picture as the viewport)

cam = spec.get('camera')
if cam:
    w = Matrix(cam['world'])
    left, right, top_, bottom, near, far = cam['frustum']
    # NiCamera: looks along its local x, up = y, right = z; Blender's camera looks along -z, up = y, right = x
    axes = Matrix(((0, 0, -1, 0), (0, 1, 0, 0), (1, 0, 0, 0), (0, 0, 0, 1)))
    data = bpy.data.cameras.new('Камера игры')
    data.sensor_fit = 'HORIZONTAL'
    data.angle = 2 * math.atan((right - left) / 2)
    data.clip_start, data.clip_end = 1.0, 20000.0
    ob = bpy.data.objects.new('Камера игры', data)
    ob.matrix_world = w @ axes
    root.objects.link(ob)
    bpy.context.scene.camera = ob
    aspect = (right - left) / (top_ - bottom) if top_ != bottom else 16 / 9
    bpy.context.scene.render.resolution_x = 1920
    bpy.context.scene.render.resolution_y = round(1920 / aspect)

for screen in bpy.data.screens:
    for area in screen.areas:
        if area.type != 'VIEW_3D':
            continue
        for space in area.spaces:
            if space.type == 'VIEW_3D':
                space.clip_start, space.clip_end = 0.5, 20000.0
                space.shading.type = 'MATERIAL'
                if cam:
                    space.region_3d.view_perspective = 'CAMERA'
bpy.ops.wm.save_as_mainfile(filepath=out)
preview = sys.argv[sys.argv.index('--') + 4:]
if preview and cam:                                  # a check picture from the game's camera (workbench)
    sc = bpy.context.scene
    sc.render.engine = 'BLENDER_WORKBENCH'
    sc.display.shading.color_type = 'MATERIAL'
    sc.render.resolution_percentage = 50
    sc.render.filepath = preview[0]
    bpy.ops.render.render(write_still=True)
print('RESULT ' + json.dumps({'objects': len(bpy.data.objects), 'saved': out}))
