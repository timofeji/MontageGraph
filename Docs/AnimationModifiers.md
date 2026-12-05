# Animation modifiers on graph selections

Select one or more montage nodes, then click **Modifiers** in the Montage Graph toolbar (or open **Animation Modifiers** from the Window menu).

The panel collects animation sequences from the selected nodes' authored sequence segments, including nested tracks. Empty segments and non-montage nodes are ignored. A sequence used several times is included once. Graph connections are not traversed, so selecting a node does not include other nodes downstream of it.

1. Click **Add Modifier** and choose a native or Blueprint animation modifier. The class is added only to sequences that do not already contain it. Existing instances and settings are retained.
2. Choose the modifier class in the panel's dropdown. Its label shows sequence coverage and instance count. All sequence-owned instances of that exact class are edited together using Unreal's property editor, including arrays and enums. Differing values use Unreal's normal multiple-values display.
3. Click **Apply to Sequences** to run the chosen modifier with the current settings. Adding a modifier or editing its parameters alone does not bake animation data. The result message reports applied instances; failures are recorded in the Output Log.
4. Click **Save Sequences** to save dirty sequence packages edited through the panel, including sequences from earlier selections. Saving the graph alone does not save these source animations.

Existing modifiers appear without adding them again. If a class is present on only some selected sequences, parameter edits and Apply affect its existing instances. Choose the same class from Add Modifier to fill the missing sequences before editing the whole selection. If a sequence already has multiple instances of that class, the panel edits and applies all of them; it does not create further duplicates.

Modifiers are stored in Unreal's native Animation Modifiers asset user data, so they also appear in Persona's Animation Data Modifiers tab. Skeleton-level modifiers are excluded. The panel follows graph selection and refreshes when tracks or modifier instances change. Modifier creation and parameter edits support undo/redo; application uses Unreal's native modifier transaction behavior. Editing and applying are disabled during PIE.

These operations modify the original sequence assets. Any other node, montage, or animation blueprint referencing those same sequences sees their updated data.

## Validation

Run the editor automation filter `MontageGraph.AnimationModifiers`. `BulkWorkflow` uses transient sequences and a hidden test modifier (`UMontageGraphTestModifier`) to check recursive collection, shared sequences, missing instances, parameter preservation, idempotence, undo/redo, scalar and array multi-editing, and that each matching instance is applied once. It needs no project content and does not save or edit authored animations.

Editor scripts can use `MontageGraphAnimationModifiers.collect_sequences`, `get_modifiers`, `add_modifier`, and `apply_modifiers` for the same sequence-scoped operations.
