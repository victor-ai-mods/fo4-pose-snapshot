"""A pose snapshot from the game (PoseSnapshot.dll: F12) -> a Blender scene, opened in Blender.

Every worn part is rebuilt from its own NIF the way the game draws it: each vertex = sum of weight x (bone world
transform from the snapshot @ the NIF's skin -> bone transform) @ the vertex - so the meshes stand exactly as they did
in the game at that frame. Per actor a collection with a collection per part (its NIF), the head (FaceGen), the cloth
(its collision capsules; the sim particles when a cloth debug item is worn) and the skeleton; any of them shown or
hidden in the outliner. The camera is the game's.

  python snapshot_blend.py [snap.json] [--all] [--no-open] [--preview]
      default: the newest snapshot, the actors wearing a winter coat; --all: everyone in it; --preview: also
      <the snapshot>.png from the game's camera

-> <the snapshot>.blend next to it.
"""
import ctypes
import glob
import json
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, '..', '..')
sys.path.insert(0, os.path.join(TOOLS, 'fo4-ncr-mercs', 'tools'))
sys.path.insert(0, os.path.join(TOOLS, 'fo4-winter-coats', 'tools'))
import hkx_cloth  # noqa: E402
from ba2 import BA2  # noqa: E402
from cloth_debug import capsules, gradient_uv, skeleton_models  # noqa: E402
from nif_read import load_nif  # noqa: E402
from run_blender import BLENDER, run  # noqa: E402

DATA = r'D:\Games\Fallout 4\Data'
HIDDEN = 0x1                        # NiAVObject flags: app culled
DEBUG_BONE = 'CLOTH_DBG_'           # the winter coats' cloth debug items: one bone per sim particle
COATS = 'wintercoats\\'             # the scene shows the actors wearing these (--all: everyone in the snapshot)
# shape name start -> colour (the rest: grey)
COLOURS = [
    ('ClothDebug_free', None), ('ClothDebug_fixed', (0.95, 0.95, 0.95)), ('ClothDebug_links', (0.2, 0.85, 0.3)),
    ('ClothDebug_stretch', (0.9, 0.2, 0.15)), ('ClothDebug_capsules', (0.2, 0.85, 0.9)),
    ('WinterCoatFur', (0.42, 0.33, 0.25)), ('SilverShroud', (0.13, 0.13, 0.15)),
]
SKIN_WORDS = ('body', 'hand', 'head', 'face')     # shape names with these: skin colour
SKIN = (0.85, 0.65, 0.55)


def documents():
    buf = ctypes.create_unicode_buffer(260)
    ctypes.windll.shell32.SHGetFolderPathW(None, 5, None, 0, buf)      # CSIDL_PERSONAL (OneDrive-redirected here)
    return buf.value


SNAPS = os.path.join(documents(), 'My Games', 'Fallout4', 'F4SE', 'PoseSnapshot')


def xf(a):
    """the snapshot's transform (NiMatrix3 as stored, translation, scale) -> 4x4. The stored rows are the columns of
    the rotation that acts on column vectors (checked on a real snapshot: world = parent world @ local holds this way
    for all 240 nodes of a still actor, not the other way)"""
    m = np.eye(4)
    m[:3, :3] = np.array(a[:9]).reshape(3, 3).T * a[12]
    m[:3, 3] = a[9:12]
    return m


def havok_offset(pf, m, P, bones):
    """Havok keeps a cloth's particles relative to an origin of its own (2026-10-28, tour snapshots in the open world:
    world - dumped = Cait's position at the tour's start, constant while she walked 500, no rotation; 0 in the
    interior snapshots of 02:32) -> (what to add to the dumped particles P, the fit's residual max). From the fixed
    particles: the Skin Simulation operator puts them on the bones exactly. bones: lower case name -> 4x4 world (the
    renderer's transforms for the flattened bone tree's *_skin bones, which carry the fixed particles)"""
    sk = pf.skin()
    snames, _models = skeleton_models(pf)
    fixed = sorted(m['fixed'])
    X = []
    for q in fixed:
        lp, _nl, inf = sk['vertices'][sk['move'][q]]
        if any(snames[sk['bones'][k]].lower() not in bones for k, _w in inf):
            return np.zeros(3), np.inf
        M = sum(w * (bones[snames[sk['bones'][k]].lower()] @ np.array(sk['bone_from_skin'][k])) for k, w in inf)
        X.append((M @ np.r_[lp, 1])[:3])
    d = np.array(X) - P[fixed]
    off = d.mean(0)
    return off, float(np.linalg.norm(d - off, axis=1).max())


class Files:
    """meshes from loose files first, then the archives"""

    def __init__(self, overlay=True):
        self.index = None
        self.cache = {}
        self.overlay = os.environ.get('SNAP_MESH_OVERLAY') if overlay else None

    def read(self, rel):
        rel = rel.replace('/', '\\').lstrip('\\')
        if not rel.lower().startswith('meshes\\'):
            rel = 'meshes\\' + rel
        # SNAP_MESH_OVERLAY=<a Data folder>: its loose meshes before the game's (a build tried on a snapshot without
        # deploying it, 2026-10-31)
        for root in [self.overlay] if self.overlay else []:
            if os.path.exists(os.path.join(root, rel)):
                return open(os.path.join(root, rel), 'rb').read()
        loose = os.path.join(DATA, rel)
        if os.path.exists(loose):
            return open(loose, 'rb').read()
        if self.index is None:
            self.index = {}
            for path in glob.glob(os.path.join(DATA, '*.ba2')):
                try:
                    a = BA2(path)
                except Exception as e:
                    print('  skip %s: %s' % (os.path.basename(path), e))
                    continue
                for name in a.entries:                         # general archives only (textures: no entries)
                    self.index.setdefault(name, a)
        a = self.index.get(rel.lower().replace('\\', '/'))
        return bytes(a.read(rel)) if a else None

    def shapes(self, rel):
        """-> (shapes of the NIF, the NIF bytes) or (None, None)"""
        if rel not in self.cache:
            d = self.read(rel)
            if d is None:
                print('  not found: %s' % rel)
                self.cache[rel] = (None, None)
            else:
                fd, tmp = tempfile.mkstemp(suffix='.nif')
                with os.fdopen(fd, 'wb') as f:
                    f.write(d)
                try:
                    self.cache[rel] = (load_nif(tmp), d)
                finally:
                    os.remove(tmp)
        return self.cache[rel]


def colour(name):
    for start, c in COLOURS:
        if name.startswith(start):
            return c
    return SKIN if any(w in name.lower() for w in SKIN_WORDS) else (0.55, 0.55, 0.58)


def particle_colours(pos, fixed, idx):
    """the debug items' gradient (cloth_debug.gradient) for particles idx"""
    import colorsys
    uv = gradient_uv(pos, fixed)[idx]
    return np.array([colorsys.hls_to_rgb(u, 0.78 - 0.48 * (v - 0.03) / 0.94, 1.0) for u, v in uv])


def actor_objects(actor, files, origin):
    nodes = actor['nodes']
    world = [xf(n['world']) for n in nodes]
    world_c = [w.copy() for w in world]
    for w in world_c:
        w[:3, 3] -= origin
    # check of the transform convention: world = parent world @ local
    err = max((np.abs(world[n['parent']] @ xf(n['local']) - world[i]).max() for i, n in enumerate(nodes)
               if n['parent'] >= 0 and n['parent'] < len(nodes)), default=0.0)
    print('  %s: %d nodes, %d geometry, %d parts; world = parent @ local within %.4f' % (
        actor['name'], len(nodes), len(actor['geometry']), len(actor['parts']), err))

    roots = {p['node']: p for p in actor['parts'] if p['node'] >= 0 and p['model']}
    base = int(actor['base'], 16) if actor['base'] else 0
    facegen = 'Actors\\Character\\FaceGenData\\FaceGeom\\%s\\%08X.nif' % (actor['base_file'], base & 0xFFFFFF)

    def source(i):
        while i >= 0:
            if i in roots:
                return roots[i]['model'], os.path.basename(roots[i]['model'])
            if nodes[i]['type'].startswith('BSFaceGenNiNode'):
                return facegen, 'Голова'
            i = nodes[i]['parent']
        return None, None

    named = {}
    for i, n in enumerate(nodes):
        named.setdefault(n['name'], i)
    objects, used, missing = [], set(), []
    bones = {n['name'].lower(): world_c[i] for i, n in enumerate(nodes)}  # + the skinned shapes' bone transforms
    cloth = {}
    everywhere = [(p['model'], os.path.basename(p['model'])) for p in actor['parts'] if p['model']]
    everywhere.append((facegen, 'Голова'))
    # an overlay build (SNAP_MESH_OVERLAY) may cut its shapes / order its bones otherwise than the NIF the game drew:
    # the snapshot's bone transforms named by the game's NIF (same shape name, as many bones), then looked up by name
    by_name = {}
    if files.overlay:
        base = Files(overlay=False)
        for g in actor['geometry']:
            rel, _label = source(g['node'])
            worlds = g.get('bone_worlds')
            if not rel or not worlds:
                continue
            bs = next((x for x in base.shapes(rel)[0] or () if x['name'] == nodes[g['node']]['name']), None)
            if bs and len(bs['bone_names']) == len(worlds):
                for name, w in zip(bs['bone_names'], worlds):
                    if name and w is not None:
                        by_name[name.lower()] = w
    for g in actor['geometry']:
        node = nodes[g['node']]
        rel, label = source(g['node'])
        sh = None
        # its part's NIF, else (the game moved it out from under its part's root) any worn NIF with that shape
        own = (rel, label)
        for rel, label in ([own] if own[0] else []) + everywhere:
            shapes, raw = files.shapes(rel)
            sh = next((s for s in shapes or () if s['name'] == node['name'] and (rel, id(s)) not in used), None)
            if sh is not None:
                break
        if sh is None and own[0] and g['skinned']:
            # the game renames some shapes (the hands: node " (00000D6C)[1]/ (00000D64)" for BaseFemaleHands3rd:0) -
            # its part's only shape with as many bones
            rel, label = own
            shapes, raw = files.shapes(rel)
            same = [s for s in shapes or () if len(s['bone_names']) == len(g['bones']) and (rel, id(s)) not in used]
            sh = same[0] if len(same) == 1 else None
        if sh is None:
            missing.append(node['name'])
            continue
        used.add((rel, id(sh)))
        v = np.c_[sh['pos'], np.ones(len(sh['pos']))]
        if g['skinned'] and sh['bonedata']:
            # the world transforms the renderer reads (also for the flattened bone tree's bones, which have no node)
            worlds = g.get('bone_worlds') or [None] * len(g['bones'])
            mats, bad = [], 0
            for k, (r, t) in enumerate(sh['bonedata']):
                d = np.eye(4)
                d[:3, :3], d[:3, 3] = r, t
                if by_name and sh['bone_names'][k] and sh['bone_names'][k].lower() in by_name:
                    w = xf(by_name[sh['bone_names'][k].lower()])
                    w[:3, 3] -= origin
                elif k < len(worlds) and worlds[k] is not None:
                    w = xf(worlds[k])
                    w[:3, 3] -= origin
                elif k < len(g['bones']) and g['bones'][k] >= 0:
                    w = world_c[g['bones'][k]]
                elif sh['bone_names'][k] in named:          # (snapshots without bone_worlds) the node by its name
                    w = world_c[named[sh['bone_names'][k]]]
                else:
                    w, bad = np.zeros((4, 4)), bad + 1
                if w.any():
                    bones[sh['bone_names'][k].lower()] = w
                mats.append(w @ d)
            if bad:
                print('  %s/%s: %d of %d bones without a transform' % (label, node['name'], bad, len(mats)))
            mats = np.array(mats)
            out = np.zeros((len(v), 4))
            wsum = sh['w'].sum(1, keepdims=True)
            wn = np.where(wsum > 0, sh['w'] / np.maximum(wsum, 1e-9), 0)
            for j in range(4):
                out += wn[:, j:j + 1] * np.einsum('nij,nj->ni', mats[sh['bi'][:, j]], v)
            pos = out[:, :3]
        else:
            pos = (world_c[g['node']] @ v.T).T[:, :3]
        obj = dict(name=sh['name'], collection=label, pos=pos, tris=sh['tris'],
                   hidden=bool(node['flags'] & HIDDEN), colour=colour(node['name']))
        if node['name'].startswith('ClothDebug_free') and g['skinned']:
            obj['particle_bones'] = [nodes[g['bones'][k]]['name'] if g['bones'][k] >= 0 else ''
                                     for k in sh['bi'][:, 0]]
        objects.append(obj)
        if raw is not None and rel not in cloth and b'hclClothData' in raw:
            cloth[rel] = raw
    if missing:
        print('  %s: %d shapes not from a worn NIF (weapon, hair...): %s' % (
            actor['name'], len(missing), ', '.join(missing[:6]) + (' ...' if len(missing) > 6 else '')))

    # the cloth: capsules on their bones; the particles where the debug bones are; links between them
    extra = []
    for rel, raw in cloth.items():
        pf = hkx_cloth.find(raw)
        m = pf.sim_mesh()
        snames, models = skeleton_models(pf)
        for bone, frame, (a, b, ra, rb) in capsules(pf, snames, models):
            if bone not in named:
                continue
            w = world_c[named[bone]] @ np.linalg.inv(models[snames.index(bone)]) @ frame    # bone @ offset
            ends = [(w @ np.r_[e, 1.0])[:3] for e in (a, b)]
            extra.append(dict(kind='capsule', name='Капсула %s' % bone, collection='Ткань',
                              ends=[list(map(float, e)) for e in ends], radius=[float(ra), float(rb)],
                              colour=(0.2, 0.85, 0.9)))
        n = len(m['pos'])
        fixed = set(m['fixed'])
        cols = particle_colours(np.array(m['pos']), fixed, np.arange(n))
        cols[sorted(fixed)] = 0.95
        for o in objects:                                  # the debug items' balls: the particle's colour
            if 'particle_bones' in o:
                ids = [int(b[len(DEBUG_BONE):]) if b.startswith(DEBUG_BONE) else 0 for b in o.pop('particle_bones')]
                o['colours'] = cols[ids]
        # the particles straight from Havok (the snapshot's "cloth"; relative to Havok's own origin - moved onto the
        # bones by havok_offset), else from the debug items' bones
        ids, pts, label = np.zeros(0, int), np.zeros((0, 3)), ''
        hv = [c for c in actor.get('cloth', []) if source(c['node'])[0] in (rel, None)]
        sims = [(inst['state'], s) for c in hv for inst in c['instances'] for s in inst['sims'] if len(s['pos']) == 3 * n]
        if sims:
            state, sim = sims[0]
            names = [pf.cstr(pf.local[o + hkx_cloth.STATE_NAME]) for o, cl in pf.objects if cl == 'hclClothState']
            name = names[state] if state < len(names) else str(state)
            ids, pts = np.arange(n), np.array(sim['pos'], float).reshape(n, 3)
            off, res = havok_offset(pf, m, pts, bones)
            pts = pts + off
            label = 'Шарики из Havok (состояние %s)' % name
            stretch = np.array([np.linalg.norm(pts[a] - pts[b]) / rl for a, b, rl, _k in m['links']])
            print('  %s: %d particles from Havok, state %d (%s), Havok origin %s (fixed ones on the bones within %.2f); '
                  'links at %.2f..%.2f of their rest length' % (os.path.basename(rel), n, state, name,
                                                                 np.round(origin + off, 1), res, stretch.min(),
                                                                 stretch.max()))
        elif all((DEBUG_BONE + '%03d' % i) in named for i in range(n)):
            ids = np.arange(n)
            pts = np.array([world_c[named[DEBUG_BONE + '%03d' % i]][:3, 3] for i in range(n)])
            label = 'Шарики'
        else:
            print('  %s: no particles in the snapshot' % os.path.basename(rel))
        if len(ids):
            where = {int(i): k for k, i in enumerate(ids)}
            extra.append(dict(kind='points', name=label, collection='Ткань', pos=pts, colours=cols[ids], ids=ids,
                              radius=1.6))
            for key, name, c in (('links', 'Связи', (0.2, 0.85, 0.3)), ('stretch', 'Поводки', (0.9, 0.2, 0.15))):
                edges = [[where[a], where[b]] for a, b, _r, _k in m[key] if a in where and b in where]
                extra.append(dict(kind='edges', name=name, collection='Ткань', pos=pts, edges=edges, colour=c,
                                  hidden=key == 'stretch'))
    # every node as an empty with its name and axes (the collection hidden)
    extra.append(dict(kind='skeleton', name='Узлы', collection='Узлы скелета', matrices=np.array(world_c),
                      names=[n['name'] for n in nodes]))
    return objects, extra


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    path = args[0] if args else max(glob.glob(os.path.join(SNAPS, 'snap_*.json')), key=os.path.getmtime)
    snap = json.load(open(path, encoding='utf-8'))
    actors = snap['actors']
    if '--all' not in sys.argv:          # only those wearing a coat of the mod
        actors = [a for a in actors if any(p['model'].lower().startswith(COATS) for p in a['parts'])] or actors
    print(os.path.basename(path), ':', ', '.join(a['name'] for a in actors))
    origin = np.array(actors[0]['pos'])
    files = Files()
    spec = {'actors': [], 'camera': None, 'origin': origin.tolist()}
    arrays = {}

    def put(key, a):
        arrays[key] = np.asarray(a)
        return key

    for ai, actor in enumerate(actors):
        objects, extra = actor_objects(actor, files, origin)
        ent = {'name': actor['name'] or actor['form'], 'objects': [], 'extra': []}
        for k, o in enumerate(objects):
            pre = 'a%d_o%d_' % (ai, k)
            e = {key: o[key] for key in ('name', 'collection', 'hidden', 'colour')}
            e['pos'], e['tris'] = put(pre + 'pos', o['pos']), put(pre + 'tris', o['tris'])
            if 'colours' in o:
                e['colours'] = put(pre + 'colours', o['colours'])
            ent['objects'].append(e)
        for k, x in enumerate(extra):
            pre = 'a%d_x%d_' % (ai, k)
            e = {key: x[key] for key in x if key not in ('pos', 'colours', 'edges', 'matrices', 'ids', 'names')}
            for key in ('pos', 'colours', 'edges', 'matrices', 'ids'):
                if key in x:
                    e[key] = put(pre + key, x[key])
            if 'names' in x:
                e['names'] = x['names']
            ent['extra'].append(e)
        spec['actors'].append(ent)
    if snap.get('camera'):
        cw = xf(snap['camera']['world'])
        cw[:3, 3] -= origin
        spec['camera'] = {'world': cw.tolist(), 'frustum': snap['camera']['frustum']}
    out = os.path.splitext(path)[0]
    np.savez_compressed(out + '.npz', **arrays)
    json.dump(spec, open(out + '_spec.json', 'w', encoding='utf-8'), ensure_ascii=False)
    extra_args = [out + '.png'] if '--preview' in sys.argv else []
    code, keep, res = run(os.path.join(HERE, 'blender_snapshot.py'), [out + '_spec.json', out + '.npz', out + '.blend']
                          + extra_args, mem=6)
    print('\n'.join(keep))
    os.remove(out + '.npz')
    os.remove(out + '_spec.json')
    if code or not res:
        sys.exit('blender failed')
    print('->', out + '.blend')
    if '--no-open' not in sys.argv:
        subprocess.Popen([BLENDER, out + '.blend'])


if __name__ == '__main__':
    main()
