# Blender tools for animation packs

Scripts that build an animation pack's clips in Blender by retargeting a bought animation library onto a Luclin
player model's skeleton ([docs/research/animation-packs.md](../../../docs/research/animation-packs.md)). They run
inside Blender (5.3), not as part of the build, and ship nothing: the model comes from the player's own game folder
(`chrdump --luclin --gltf`), the animations from the library the author bought.

| File | What it does |
|---|---|
| `retarget_rpg.py` | `retarget(src_action, out_name, ...)`: one clip from the library's rig onto a target rig through a T-pose, grounded on the target's own body, held items following the library's weapon bones. |
| `build_clips.py` | `build(names)` bakes recipes from `clips.json` on DAM and again on each rig of its skeleton family; `build_family(code, names, prefix)` bakes on one other rig. |
| `eq_pose.py` | post-steps on a baked clip: the game's own arm pose, a held item turned, an arm mirrored, a turn taken out of the hips, an arm swing added in step with the legs (`step_swing`). |
| `show_clip.py` | `show(name)`, `show_chain(clips, blend=True)`: plays clips on the rigs beside their sources, labelled, with the game's cross-fades. |
| `export_pack.py` | run headless on a copy of the `.blend`: writes one model's clips as `<MODEL>.glb` (the rig and its actions only, no mesh or game clip): `blender --background copy.blend --python export_pack.py -- CODE OUT_DIR clips.json`. |
| `manifest_defaults.py` | gives every animation a manifest names a `[clip <name>]` section at its defaults (`speed = 1.0`, loop left to the slot), keeping existing ones: run it after adding clips to a manifest. |
| `bone_map_rpg_pack.json` | the library rig's bones to the Luclin skeleton's. |

## Folders

- The scripts find each other and the bone map beside themselves: exec them with their path,
  `exec(open(p).read(), {"__file__": p})`. Without `__file__` they use `HAILSTONE_ANIM_TOOLS`.
- The work folder (`HAILSTONE_ANIM_WORK`, default `~/blender/dam`) holds the `.blend`, `clips.json` (the recipes:
  source file, options, poses; its `library` key is the library's folder) and the pack's manifest. Those hold the
  game's model and the library's names and stay out of the repository.

## Rules learned building the Dark Elf male's set

- The rig's own game clips (NLA tracks) stay muted while baking; grounding measures the posed body.
- Hidden objects are not evaluated: the retarget shows its reference items while it measures them.
- Grounding uses only vertices of bones the map drives (a robe held in the game's stand would lift a seated body).
- The library has no robe, so every built clip ends with `robe_follow` (eq_pose.py): the six ROBEPOINT chains turn
  toward the knees. Held in the game's stand, a skirt or robe let the legs swing through it.
- Clips grounded frame by frame (sits, deaths, jumps, ducks, turns) are baked per rig, never copied between rigs.
