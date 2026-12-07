# MontageGraph

> [!CAUTION]
> MontageGraph is experimental and under active development. Expect breaking changes.

![The MontageGraph editor: preview viewport, graph, montage timeline and node details](Docs/Images/editor.png)

MontageGraph is a graph-based animation system for Unreal Engine. It links `UAnimMontage`s into
combos and other chained actions, selects the next action from gameplay tags, and bakes the
collision and gameplay data authored on the timeline so the runtime never depends on animation
notifies firing. It was developed for [EonBlade](https://store.steampowered.com/app/1213840/EonBlade/),
an online sword-fighting game.

It suits projects where gameplay state and animation data are tightly coupled: many animations that
can be linked arbitrarily (combos) with their own blend settings and fade timings while keeping
fine-grained control over individual states, or melee combat that needs precise hit detection with
lag compensation.

## Why not anim notifies?

Unreal's `UAnimNotify` system does not guarantee a notify fires at variable frame rates
([LocoTips](https://github.com/Vaei/LocoTips/wiki/Anim-Notifies)). That is a problem for any game
whose gameplay depends on animation playback, such as a melee slasher. MontageGraph instead caches
gameplay data at compile time and interprets it during client-side prediction and server-side lag
compensation.

Feedback, criticism and contributions are welcome.

## Features

### Runtime

- **Frame-rate independent collision.** A collision section on the timeline bakes a collision path
  from samples of the animation. When `UMontageGraphComponent` evaluates a montage it checks the
  baked path retroactively for skipped frames, so sweeps stay consistent at unstable frame rates,
  similar to the [approach used by Digital Confectioners](https://www.youtube.com/watch?v=YpikjrkqNoA&t=4s).
  Super-sampled sections let animators cover motion too fast for smooth trajectories.

  ![In-game swept collision volumes drawn by MontageGraph.ShowCollisionTracers](Docs/Images/collision-sweep.png)

- **Efficient action search.** Designers choose how montages are selected with edge conditions and
  node adjacencies. An edge is normally a single `FGameplayTag` (`UMGEdge_Tag`: one container
  lookup, and the only form the bake can aggregate onto a node exactly). A compound
  `FGameplayTagQuery` (`UMGEdge_TagQuery`) covers conditions one tag cannot express, and
  `UMGEdge_StackCount` tests a gameplay effect's stack count through the
  [Gameplay Ability System](https://dev.epicgames.com/documentation/unreal-engine/gameplay-ability-system-for-unreal-engine).

  An edge with no condition is not a transition. It is the chain's topology, which is how combos are
  authored: the walk never takes it, and the owning state machine steps along it positionally.

- **Gameplay tracks.** Timeline sections apply `UGameplayEffect`s and send gameplay events
  (`UMG_AnimNotify_GameplayEvent`) to the owner's ability system component.
- **Per-link blend settings** for any pair of linked montages.
- **Streaming by branch.** Each entry tag names the per-node packages it can reach, so a character
  keeps only the payloads of the branch it is using resident.

### Editor

- **Collision gizmos and visualization.** Preview and edit collision shapes in the viewport. Scrubbing
  a collision section draws the volume the weapon sweeps and the baked path it follows.

  ![Scrubbing a collision section in the preview viewport](Docs/Images/collision-preview.gif)

- **Custom timeline.** A dope sheet for montage sections, collision, gameplay effects and events,
  roughly inspired by [Cascadeur](https://cascadeur.com/). The notify editor has barely changed in a
  decade because it already does most of what you want; this one targets structured gameplay data.

  ![Montage timeline with sequence, collision and gameplay event tracks](Docs/Images/timeline.png)

- **Blend handles.** Drag handles on a montage's clip to set the fade-in and fade-out in its default
  blend settings, as in the clip fades of most [DAWs](https://en.wikipedia.org/wiki/Digital_audio_workstation).
- **Live debugging.** During Play In Editor, the toolbar lists every actor whose component runs the
  open graph, labeled with the world it runs in (server or client), so each Play In Editor window's
  copy can be told apart. Pick one and the graph follows it.

  ![Debugging a graph during Play In Editor](Docs/Images/debugger.png)

- **Animation modifiers on selection.** Add, edit and apply animation modifiers to every sequence
  behind the selected nodes. See [Animation modifiers](Docs/AnimationModifiers.md).

## Requirements

- Unreal Engine 5.8 or later. Developed on a 5.9 source build (ue5-main); other versions are
  untested. 5.7 and earlier are not expected to compile as is.
- The Gameplay Ability System plugin, which MontageGraph enables as a plugin dependency.
- A C++ project to integrate collision hooks. Playing a graph and receiving hits also works from
  Blueprint (see Getting started).

## Installation

1. Copy this folder to `<YourProject>/Plugins/MontageGraph`.
2. Regenerate project files and build the editor target.
3. Enable **MontageGraph** under Edit > Plugins if it is not already enabled.

## Getting started

1. Set the collision defaults under **Project Settings > Plugins > Montage Graph**: the mount
   socket or bone your strikes sweep from, a trace channel your targets block (see
   [Collision channel](#collision-channel)), and the pivot bones if your skeleton is not the UE
   Mannequin.
2. Create a **MontageGraph** asset (Content Browser > Add > Gameplay > MontageGraph) and set its
   preview skeletal mesh. The collision bake samples that mesh's proportions; set **Bake Reference
   Mesh** on the graph to bake against a different one.
3. Add an entry node with an entry tag, author montage nodes and edges, and add timeline tracks
   (collision, gameplay effects, events) to each node. A new edge is a **Link**, which the walk
   never takes; give each edge the walk should follow a rule in its details (usually **Tag**). The
   graph bakes as you edit and again when you save. Problems show in the **Message Log** under
   **Montage Graph** and on the nodes.
4. Add a `UMontageGraphComponent` (or a subclass) to your character, then at begin play call
   `SetGraph`, `Init` with the mesh's anim instance, and `SetAbilitySystemComponent` if you use
   gameplay effect tracks or stack-count edges.
5. Play and listen for hits:

```cpp
// MG is your UMontageGraphComponent.
// Start a chain: the entry node, then the first node whose edge matches the current tags.
const FMGNodeHandle Entry = MG->FindEntryNode(EntryTag);
const FMGNodeHandle Next  = MG->WalkGraph(Entry, CurrentTags);
MG->PlayNode(Next);            // Montage_Play + ActivateNode in one call

// Continue it: walk from the live node.
MG->PlayNode(MG->WalkGraph(MG->GetActiveNode(), CurrentTags));

// First contact with each actor in a collision window.
MG->OnCollisionIntersection.AddUObject(this, &AMyCharacter::HandleHit);   // or OnCollisionHit in Blueprint
```

In Blueprint the same nodes are **Find Entry Node**, **Walk Graph**, **Play Node**, **Activate
Node**, **Stop Linked Montage** and the **On Collision Hit** event. To play the montage yourself
(your own rate, slot or blend), call `Montage_Play` and then `ActivateNode(Node, Montage)`.

### Collision channel

Collision windows sweep on their trace channel (`DefaultCollisionTraceChannel`, overridable per
window). The engine's `Pawn` and `CharacterMesh` profiles ignore `Visibility`, the default, so a
stock character is never hit on it: create a game trace channel that your hit volumes block, and
set it as the default. The owner and anything passed to `AddTraceActorsToIgnore` are never hit.

### Root motion

Collision is baked relative to the mesh component: the bake assumes the montage's root motion is
extracted (the default for montages with root motion enabled). A montage whose root bone travels
in place sweeps where the root moved at bake time, not where the character is.

### Networking

The component does not replicate. The server and the owning client each run the sweeps for
themselves; simulated proxies do not sweep. `BeginIntersection` and `OnCollisionIntersection` fire
on both, so check authority before applying damage. Gameplay effect tracks apply on the server
only; override `ShouldPredictGameplayEffects` to apply them on the owning client too, and
reconcile the server's copy yourself.

## Project integration

MontageGraph owns graph topology, montage playback, baked collision geometry and the Gameplay
Ability System tracks. Your project owns damage policy, equipment, cosmetic rendering and gameplay
tag conventions.

Subclass `UMontageGraphComponent` to integrate it:

- Override `GetCollisionBodySet` to supply the bodies the wielder holds, keyed by tag, in the
  sampled socket's frame. A collision window's `BodyTag` is a query matched hierarchically
  (`MGCollision::GatherMatchingBodies`): `Weapon.Body` sweeps every body under it, `Weapon.Body.Head`
  only the head. When nothing the wielder holds matches, the wielder's own physics-asset bodies on
  the window's mount bone sweep instead (a fist, a foot).
- Override `ResolveCollisionTag` to supply contact metadata for the body that hit. The base returns
  an empty tag.
- Override `GetEffectDurationTag` if dynamic-duration effects need a `SetByCaller` magnitude. The
  base only sets the effect spec's duration.
- Override `WantsStrikeContacts`, `CanStrikeContact` and `ResolveStrikeContact` for strike-versus-strike
  interactions such as a weapon clash. The solver tests every pair of strikes that want contacts,
  swept over the tick, and calls `ResolveStrikeContact` once per touching pair.
- Use `NotifyNodeActivated`, `DisarmCollision` and the sweep step and contact hooks to update
  project state or visuals. Collision tracing has no separate timer-based start and end events.

### Collision runtime: one solver

Every armed link, meaning a node whose collision or effect windows are playing, is registered with
`UMGCollisionSubsystem`. This world subsystem ticks once, right after `TG_PostPhysics`. Per tick it
evaluates each strike in registration order (`UMontageGraphComponent::PrepareStrike`: effect
windows, then the world sweep), then resolves strike-versus-strike contacts from the volumes those
strikes filed, so contact verdicts never depend on component tick order. There is no
per-component collision tick function.

Fighters whose hurt bodies are placed by the game rather than kept in the physics scene can
implement `IMGStrikeTarget` and register via `UMGCollisionSubsystem::RegisterTarget`. The solver
spatial-hashes registered targets once per pass, gathers bodies only for targets a sweep can reach,
and runs Chaos narrow-phase sweeps (`MGNarrowPhase`) in parallel alongside scene queries. Non-strike
projectiles can query the same registry with `SweepTargets`.

### Bodies: author the weapon once, preview it everywhere

A montage's collision window says when and from where to sweep (socket, sample density, time range).
The bodies say what shape, and they belong to whatever is held, not to the montage. Implement
`IMGCollisionBodyProvider` on the asset that owns them (a weapon definition, for example), then:

- Set it as a graph's **Preview Body Provider** in the graph's details panel. The viewport's
  collision overlay draws the provider's bodies for every window that resolves to them, and flags
  (magenta) a window that names a body the provider lacks. Edits to the provider show up live.
- Run `montagegraph.bodies <ProviderPath> [GraphFilter]` for the same resolution as text, listing
  windows that name a body the provider lacks and bodies no window sweeps.

### Seeing collision: one picture, editor and game

The viewport's **Collision** overlay and the game's `MontageGraph.ShowCollisionTracers` draw through
the same renderer (`UMGCollisionDebugComponent`) in the same vocabulary (`MGCollisionDebug`), so a
body looks identical in both.

| What | Means |
|---|---|
| shaded volume | the body now: in game on the window's leading swept sample (where collision really is, which can trail the blade by one sample), in the viewport at the playhead |
| faint surface edged by two paths | what the body swept: the band its long axis covered, with a rung per sample so the sample density is visible |
| dotted paths, outline at the end | where the window goes next, and where it closes |
| bead, whisker and outline | a hit: impact point, the struck surface's normal, the shape where the sweep touched |

Color is state, never identity: no hue comes from a window index or a fighter. Identity goes in
labels.

| Tone | Means |
|---|---|
| amber | live: an armed body, or a window the viewport's playhead is inside |
| crimson | hit (the window stays crimson once it has struck), or a lost contact |
| cyan | the window being edited (viewport) |
| magenta | the window names a body the preview weapon lacks; in game it sweeps its own shape |
| slate | not swept yet |
| green / violet | a contact won / mutual |
| teal | what the solver tested rather than swept: prefilter regions, contact spheres |

Everything a sweep produces fades in world time, while live volumes are redrawn from state every
tick. `Slomo 0.1` slows the fade with the swing, and `Slomo 0` (or `pause`) freezes the whole picture
on the frame you stopped at. Volumes and lines show through geometry, dimmed.

The shaded fill is `/MontageGraph/Debug/M_MGCollisionVolume` (translucent, unlit, depth test off).
Nothing references it, so a cooked build only has it if you add `/MontageGraph/Debug` to
**Project Settings > Packaging > Additional Asset Directories to Cook**; without it the renderer
still draws every outline. In builds without debug drawing (`UE_ENABLE_DEBUG_DRAWING`, so Shipping
and Test) none of this is compiled.

## Console reference

| Command or variable | Does |
|---|---|
| `ShowDebug MontageGraph` | Shows the active graph's debug information on the HUD. |
| `stat MGCollision` | Solver timings, and counts of strikes, steps, body jobs, sweeps, prefilter rejects, strike volumes and contacts. |
| `MontageGraph.ShowCollisionTracers 1` | Live volumes, swept surfaces, hits and strike contacts. `2` adds labels and the prefilter regions (bright: something to sweep against; dim: skipped). |
| `MontageGraph.Debug.TrailSeconds` | World seconds a swept surface stays on screen (default 0.6). |
| `MontageGraph.IntersectionDebugHitTime` | World seconds a hit stays on screen (default 2). |
| `MontageGraph.SweepPrefilter` | `1` (default): one overlap per body per tick across its whole window; nothing there skips that body's per-frame sweeps. Exact, not approximate. |
| `MontageGraph.ParallelSweeps` | `1`: run every strike's scene and target queries in parallel. `0`: on the game thread. |
| `MontageGraph.BlockingLoadOnMiss` | Load a missing payload synchronously and log loudly (`1`, the default outside Shipping), or return null (`0`). |
| `montagegraph.dump [Graph]` | Dump a graph's compiled node and edge table. |
| `montagegraph.branches` | Dump branch residency and the globals' ref-counts. |
| `montagegraph.validate [Graph] [nogc]` | Prove every branch's payloads survive a request and a full GC. A diagnostic: it collects garbage. |
| `montagegraph.bodies <Provider> [Graph]` | Resolve collision windows against a body provider (see above). |

Editor diagnostics: `MontageGraph.MigrateCheck`, `MontageGraph.Migrate`, `MontageGraph.RebakeTracks`
and `MontageGraph.InvalidateForSequence`.

## Settings

Editor defaults are under **Project Settings > Plugins > Montage Graph** (saved to `DefaultGame.ini`,
section `[/Script/MontageGraphEditor.MontageGraphEditorSettings]`). Set `DefaultCollisionSocket` (the
default collision mount) and `DefaultCollisionTraceChannel` for your skeleton and trace channels, and
the `Strike*` values (`StrikePivotBone`, `StrikeChainRootBone`, `StrikeAimEndBone`, `StrikeBaseStep`, ...)
to tune the collision bake. The bone defaults (`pelvis`, `spine_01`, `head`) are the UE Mannequin's; the
bake warns when a bone is missing. Existing segment overrides take precedence.

Each sample also records the aim chain: the joints from `StrikePivotBone` up to the last joint that
branches (where the arms attach), found on the bake mesh's skeleton the same way an aim solver
ending at `StrikeAimEndBone` finds it. An aim turn bends that chain joint by joint
(`MGStrike::AimChainMotion`), so an anim graph that spreads the same turn up the spine with
`MGStrike::AimChainTurn` and `MGStrike::AimChainStep` draws the weapon where it sweeps. A bank baked
before the chain (version 2) still sweeps with its aim turned rigidly about the pivot;
`MontageGraph.RebakeTracks <Graph> MontageTrack_CollisionCache` re-bakes just the collision tracks
of a graph.

A sample's `WindowChainRoot`, the mean chain root over its window, is derived on load rather than
baked. `FMGStrikePosture::ChainShift` uses it for a pose whose hips follow only part of the clip's
own hip motion (a layered attack riding on locomotion), scaling the sample's offset from
`WindowChainRoot` by `ChainRootFollow`.

## License

MIT. See [LICENSE](LICENSE).

## Links

- [Source code](https://github.com/timofeji/MontageGraph)
- [Sample project](https://github.com/timofeji/MontageGraphSample) (for the pre-1.0 version; not yet updated)
- [Discord](https://discord.gg/ymHY5eP)

## Showcase

- [EonBlade](https://store.steampowered.com/app/1213840/EonBlade/): online sword-fighting game.

If you use MontageGraph in a project, we would love to list it here.

## References

- [Animation Graphs](https://www.youtube.com/watch?v=R-T3Mk5oDHI)
