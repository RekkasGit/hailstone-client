# SPDX-License-Identifier: GPL-2.0-only
# Export a pack's clips for one model as <out>/<CODE>.glb, run headless on a COPY of the work .blend (it deletes
# every other action and the rigs' NLA tracks, so the game's own clips never reach the file):
#
#   blender --background copy.blend --python export_pack.py -- CODE OUT_DIR CLIPS_JSON
#
# The DAM rig's clips are the actions named as in clips.json; another rig's are "<CODE>_<name>", exported under the
# plain name, which is what the model's manifest (<CODE>.ini) names. Settings are the proposal's
# (docs/research/animation-packs.md, "Exporting from Blender").

import bpy, json, os, sys

code, out_dir, clips_json = sys.argv[sys.argv.index("--") + 1:][:3]
names = [r["name"] for r in json.load(open(clips_json))["clips"]]
A = bpy.data.actions
want = {(n if code == "DAM" else f"{code}_{n}"): n for n in names}
missing = [a for a in want if a not in A]
if missing:
    raise SystemExit(f"missing actions: {missing[:10]}")
for o in bpy.data.objects:
    if o.animation_data:
        for t in list(o.animation_data.nla_tracks):
            o.animation_data.nla_tracks.remove(t)
        o.animation_data.action = None
for a in list(A):
    if a.name not in want:
        A.remove(a)
for a in list(A):
    a.name = want[a.name] + "__tmp"
for a in list(A):
    a.name = a.name[:-5]
rig = bpy.data.objects[code]
# Only the model's rig goes in: the library's rig, the other rigs, the body and the held items (the game's models)
# stay out of the file.
for o in list(bpy.data.objects):
    if o is not rig:
        bpy.data.objects.remove(o)
scene = bpy.context.scene  # headless: the scene the file was saved in (DAM's holds DAM and ELM)
if rig.name not in scene.objects:
    raise SystemExit(f"{code} is not in scene {scene.name}")
# The exporter writes every scene, and a rig in two scenes (ELM is in DAM's and its own) would go in twice.
for s in list(bpy.data.scenes):
    if s is not scene:
        bpy.data.scenes.remove(s)
for o in scene.objects:
    o.select_set(False)
rig.hide_set(False)
rig.select_set(True)
bpy.context.view_layer.objects.active = rig
os.makedirs(out_dir, exist_ok=True)
bpy.ops.export_scene.gltf(filepath=os.path.join(out_dir, f"{code}.glb"), export_format="GLB", use_selection=True,
                          export_yup=True, export_def_bones=False, export_animation_mode="ACTIONS",
                          export_force_sampling=True, export_frame_step=1, export_anim_single_armature=True)
print(f"EXPORTED {code}: {len(A)} clips")
