# Development status

**Current phase:** 2 — Traditional animation (implemented and tested, see below); Phase 1 complete before it
**Build:** Linux x86-64, GCC 13.3, Qt 6.4.2, CMake 3.28 — builds with no warnings.
**Tests:** 11 CTest suites, 170 test cases, all passing (also clean under AddressSanitizer + UBSan). UI behaviour is verified with simulated mouse/keyboard input in an offscreen Qt session, not by a person on Windows/macOS yet.
**Other platforms:** Windows and macOS are built and tested in CI on every push (see bottom). The Windows portable build was run by hand by the project owner; the macOS build has not been run by a person. No installers.

## Phase 1 acceptance check
> A user can create a project, draw with raster and vector tools, organize layers, save the project,
> close the application, reopen it, and continue editing.

Covered by `tests/test_ui_workflow.cpp` (drives the real `MainWindow` with synthesized mouse and
tablet events): draw → undo → save → new project → reopen → composite is pixel-identical and vector
shapes are still editable. Interactive use on a real display with a real tablet has **not** been tried.

## Completed
- **Document model:** composition (size, rational frame rate, background, grid, guides), layer tree
  (raster / vector / group, nesting), persistent UUIDs for layers and shapes, rational `FrameRate`
  with drift-free frame→time conversion (foundation for the shared composition clock).
- **Undo/redo:** command-based; layer add/delete/duplicate/move/group/ungroup, property edits
  (slider drags merge into one step), raster patches (dirty-rect before/after), vector edits.
- **Project files:** `.studio` ZIP (manifest + composition JSON + PNG per raster layer), versioned
  schema, atomic write, `.bak` of the previous save, validation, size limits, missing-asset warnings,
  clear errors for corrupt / foreign / newer-version files.
- **Autosave & crash recovery:** periodic autosave copy, recovery prompt at startup, removed on clean exit/save.
- **Raster:** brush / pencil / eraser (size, opacity cap per stroke, flow, hardness, spacing,
  stabilizer, pressure→size, pressure→opacity, aliased pencil), flood-fill bucket with tolerance,
  raster gradient fill, eyedropper. Tablet pressure is read from `QTabletEvent` (tested with synthetic events).
- **Vector:** editable Bézier paths; pen, line, rectangle, ellipse, polygon tools; selection,
  marquee, nudge, delete; direct selection (move anchors/handles, smooth/corner toggle, delete point);
  solid + linear-gradient fills, stroke color/width/cap/join; shape grouping; z-order commands.
- **Layers:** visibility, lock, opacity, 8 blend modes (Normal, Multiply, Screen, Overlay, Darken,
  Lighten, Add, Difference), isolated group compositing, rename, drag-and-drop reorder/re-parent.
- **Canvas:** zoom (cursor-anchored), pan (hand / Space / middle mouse), rotate, fit, 100 %,
  pixel-level zoom (nearest-neighbour ≥ 200 %), grid, rulers, guides, snapping, brush cursor, incremental redraw.
- **UI:** dark theme, dockable/floating/tabbable panels (Tool Options, Color & Style, Layers, History),
  tool bar, menus (File, Edit, View, Object, Layer, Window, Help), status bar, New/Open/Save/Save As/
  recent files/Export PNG-JPEG-BMP, Preferences (autosave, grid size).
- **Text:** text layers (point text or wrapped in a fixed-width box), inline editing on canvas with the
  Text tool (T): click empty canvas to create, click existing text to edit, Ctrl+Enter commits, Esc cancels,
  emptying a text layer deletes it. Font family, size, bold, italic, alignment, tracking, wrap width, color;
  options apply to the active text layer and are undoable (slider-style edits merge). Select tool moves text.
  Saved in the `.studio` file as text (not rasterized) and re-rendered on load. Text is not converted to
  outlines and not animatable yet.
- **Smudge brush (S):** drags existing pixels along the stroke on a raster layer (size, hardness, strength, spacing).
- **Free transform (Q):** scale (8 handles, Shift keeps proportions, Alt from center), rotate (drag just outside
  the box, Shift snaps 15°), move (drag inside) for selected vector shapes (baked into the path nodes) or the
  content of a raster layer (resampled once, so repeated transforms lose sharpness; each is one undo step).
- **Path editing on the outline:** with Direct Select, press and drag on the selected shape's outline to bend that segment directly (no point needed; works on straight edges too); double-click the outline to add a point (shape unchanged).
- **Image import:** File > Import Image… (Ctrl+Shift+I) or drag files onto the window; formats are whatever
  Qt's image plugins provide. Becomes a new raster layer above the active one, centered, scaled down if larger
  than the canvas. Dropping a `.studio` file opens it.
- **Workspaces:** Drawing and Illustration presets, user-saved named layouts (persisted).

## Partially implemented
- Tilt: captured from the tablet (`PointerEvent::xTilt/yTilt`) but not mapped to any brush dynamics.
- Brush presets / custom / texture brushes: not implemented; one settings block per tool.
- Settings: only autosave and grid size are exposed in Preferences; window geometry and workspace persist.
- Rulers/guides are hidden/inactive while the canvas is rotated.
- Layer compositing re-renders the dirty region on the CPU via `QPainter` (no GPU, no render cache).

## Not implemented (Phase 1 scope items deliberately left out)
Colour-mixing (wet) brushes · boolean path operations · text-to-outlines · SVG import (needs QtSvg, not
available in the current dev environment) · custom shortcuts · multi-document tabs ·
the other four workspaces (they are added in the phase that introduces their panels) ·
everything in Phases 3–11 (property animation, graph editor, 3D, effects, audio, video export, packaging).

## Known bugs / limitations
- Max canvas 16384 px per side on load; New dialog refuses > 100 megapixels. Each raster layer is a
  full-canvas image, so memory is `layers × w × h × 4` bytes.
- Gradient/paint-bucket on raster has no gap-closing and no anti-aliased edge expansion.
- Group layers are isolated only when opacity < 1 or blend ≠ Normal (pass-through otherwise).
- Bucket fill samples the active layer only (no "sample merged").
- Free transform on raster is destructive resampling; it works on the layer's whole canvas and does not
  extend beyond the canvas (content moved off-canvas is cropped).
- Raster free-transform bounds ignore partially transparent noise only by alpha > 0; a faint stray pixel enlarges the box.
- Text rendering depends on installed fonts; a project opened on a machine without the font falls back to a
  substitute (the family name is kept in the file).

## Phase 2 — Traditional animation
**Acceptance:** *a user can create a frame-by-frame animation, edit its drawings, change exposure timing, use onion
skinning, and play the animation.* Covered by `tests/test_ui_animation.cpp` (real `MainWindow`, synthesized mouse/keys),
`test_animation.cpp` (timing model), `test_playback.cpp` (clock), plus animation cases in the document, compositor and
project-file suites.

What exists:
- **Animation layers** (new layer type, Layer panel button / Animation menu). Each owns *drawings* (persistent id +
  name, raster bitmap each) and *exposures* (start, length, drawing, pose marker). One drawing can be exposed any
  number of times without copying pixels; editing it changes every frame that shows it. Frames with no exposure are
  empty; an *explicit blank exposure* is also supported.
- **Drawing**: all raster tools (brush, pencil, eraser, smudge, bucket, gradient, free transform) edit the drawing at
  the current frame; painting on an empty frame creates a drawing there (its own undo step). Undo/redo targets the
  drawing that was edited, not whatever frame the playhead is on.
- **Exposure sheet** (dock): frames × animation layers; shows drawing names, hold bars, blanks, pose colors. Typing a
  name exposes that drawing on that frame (new names create the drawing); empty clears; `x` = blank. Click = sets
  playhead + active layer; stays in sync with the timeline.
- **Timeline** (dock): ruler with frame numbers and seconds ticks, playhead, per-layer rows with exposure spans,
  scrub by dragging the ruler, click a cell, drag the end of an exposure to retime it, zoom (Ctrl+wheel), work area
  shading, transport buttons, frame/time/length/fps/speed controls. Frame numbers in the UI start at 1.
- **Timing commands** (Animation menu + context menus, all undoable): extend/shorten exposure, insert blank exposure,
  delete frame (ripple), make blank, repeat exposure, loop a frame range N times, substitute a drawing for a whole
  exposure or one frame, new drawing, duplicate drawing, "next frame with new drawing" (straight-ahead), previous/
  next drawing, key / breakdown / in-between markers (pose-to-pose). Edits affect the active layer only.
- **Onion skin**: N previous / N next drawings, opacity falloff, previous/next tint colors, count-held-frames option,
  active-layer-only option; persisted in user settings. Editor aid only — hidden during playback, never in exports.
- **Playback**: real-time clock using exact rational frame rates (23.976 / 29.97 / 59.94 supported, no drift), loop,
  work area, speed 25–200 %, frame skipping instead of slowing down; clicking the canvas pauses.
- **Project files**: format version 2 (version-1 files still open); drawings stored as PNGs under
  `assets/drawings/<layer>/<drawing>.png`; duration, frame rate, work area saved.
- **Animation workspace** preset (timeline bottom, exposure sheet right, onion skin + options left).
- Shortcuts: `,` `.` previous/next frame · `Home` `End` · `Alt+,` `Alt+.` previous/next drawing · `Shift+Enter` play/pause ·
  `Alt+Enter` stop · `Alt+O` onion skin · `Ctrl+Shift+N` new drawing · `Ctrl+Shift+D` duplicate drawing ·
  `Ctrl+Alt+N` next frame + new drawing · `Ctrl+=` / `Ctrl+-` extend/shorten · `Ins` blank exposure · `Ctrl+Del` delete frame ·
  `Alt+[` `Alt+]` work area in/out.

Known limitations (Phase 2):
- Drawings are **raster only**; there are no vector drawings inside animation layers yet.
- Playback composites on the CPU every frame. At 1920×1080 with many layers it may not reach the frame rate; frames
  are then skipped (counted in `Playback::skippedFrames`) — it does not slow the clock. No frame cache yet.
- No drag-and-drop of exposures,
  no cross-layer ripple edits, no lip-sync/camera/peg features.
- Onion skin applies to animation layers only.
- Changing the frame rate keeps frame numbers (it retimes the animation; it does not resample).
- The exposure-sheet toolbar overflows into a ">>" menu at narrow widths.
- Timeline/exposure sheet were exercised through automated input and screenshots of the offscreen renderer; they have
  not been tried by a person on Windows or macOS yet.

## Phase 2 completion: export and exposure-sheet selection
- **File > Export Animation… (Ctrl+Shift+E):** animated **GIF** (own encoder: median-cut palette per frame, LZW, loop count,
  optional 1-bit transparency, frame delays rounded with carried error so total length is exact) or a **PNG sequence**
  (`name_0001.png`…). Frame range defaults to the work area. Onion skin/overlays are never exported.
  Verified by decoding the GIF with an independent decoder in the tests, and by opening a generated file with ffmpeg/ImageMagick.
- **Video export needs ffmpeg**, which is not bundled (licence): install it or set its path in Preferences. Formats: MP4 H.264/H.265, WebM VP9 (+alpha), ProRes 422/4444, animated WebP; audio layers are mixed in. Tested on Linux with a real ffmpeg (H.264+AAC, cancel); other presets and Windows/macOS are untested. Audio can also be exported as a WAV mixdown. GIF is 256 colours per frame,
  1-bit transparency, and browsers play delays under 2 cs (above ~50 fps) slower than specified.
- **Exposure sheet** now supports selecting several frames of one layer (drag / Shift+click); the selection is shared with the
  timeline, so Copy / Cut / Paste / Delete work from either.

## Phase 3 — Property animation engine
Implemented:
- **Typed property model** (`Scene/Property.*`): persistent property ids, types (Float, Int, Bool, Vec2, Vec3, Vec4, Color,
  Rotation, Enum), defaults, validation ranges, sparse per-layer track map, keyframes (sorted, one per frame), serialisation.
  Only the 2D transform + opacity properties are *registered* so far: Anchor Point, Position, Scale (X/Y), Rotation, Opacity.
  The engine itself is generic: other types interpolate/validate and are covered by tests, but no UI or layer feature uses them yet.
- **Interpolation:** linear, hold, and temporal Bezier with per-key in/out type and handles (Ease In, Ease Out, Easy Ease presets);
  overshoot supported; Bool/Enum never blend; Int rounds.
- **Evaluation in the compositor:** every layer type, including groups and animation layers, is drawn through its matrix
  (anchor/position/scale/rotation about the anchor) and opacity at the current frame; identity transforms take the unchanged
  fast path. Used for the canvas, playback and exports alike.
- **Editing:** Properties dock (stopwatch, values, add/remove key, previous/next key, keep-proportions scale, Auto-Key);
  **Transform Layer tool (W)** (move, rotate with Shift snap, scale handles, draggable anchor that keeps the picture still);
  **Auto-Key** (Ctrl+Shift+K): off = editing a non-animated property changes its static value; on = it creates a keyframe at
  the playhead; an already animated property always keys.
- **Timeline integration:** expand a layer (arrow) to get a row per property with keyframe markers (diamond = linear, circle =
  eased, square = hold); click / Ctrl-click / marquee to select, drag to retime, Delete, Copy/Cut/Paste keyframes (to any layer),
  right-click presets, `F9` Easy Ease, `Ctrl+,` / `Ctrl+.` previous/next keyframe. Collapsed layers show a keyframe summary.
- **Undo:** every edit is a single undo step (a drag is one step); **save/load:** project format version 3 (v1/v2 open).
Limitations (honest list):
- Not animatable yet: Z / 3D properties, visibility, path geometry, stroke width, fill/stroke colour, text, effects, camera,
  light, material, audio. Their types exist in the engine but nothing is wired to them.
- No graph editor, speed graph, tangent dragging, or motion paths on the canvas (Phase 4). Easing can only be picked from presets.
- Keyframes sit on whole frames (the value can be evaluated between frames; keys cannot be placed there).
- Transform is not parented (no layer-to-layer parenting); a group transforms its children as a unit.
- The Transform Layer tool's box is the layer's opaque-pixel/shape bounds on the current frame; the rotate handle is the area
  just outside the box.
- Transformed layers are rendered through an intermediate buffer; heavy scenes may drop frames on CPU (no cache yet).
- Copy of a mix of properties from several layers merges frames per property; pasting always targets the active layer.

## Phase 4 — Graph Editor (implemented, tested headlessly; visual feel not yet confirmed on Windows)
- **Graph Editor** tab next to the Timeline (same dock): pick an animated property; value graph draws each component
  as a curve; keys can be selected (shared with the timeline), dragged in time (integer frames, between neighbours)
  and value; Bezier handles of selected keys are draggable (shared handle, shown on the component that changes most);
  Linear/Hold/Ease buttons; Fit, wheel zoom (Shift = vertical), middle-drag pan, ruler click scrubs. All edits are undoable.
- **Speed graph** (read-out only): speed in units per frame; editing is done in the value graph.
- **Motion path** on the canvas (Select tool): Position keyframes are drawn as a path with a dot per frame; drag keys
  to move them; selected keys show spatial tangent handles (Alt = break symmetry). Spatial tangents are new Keyframe
  data (`spatialIn/Out`, saved in .studio) and curve the Position path; timing still comes from the temporal ease.
- Limitations: spatial tangents only for Vec2 properties (Position is the one that is evaluated with them); the temporal
  handle is shared across a Vec2's components (no separate dimensions); speed is not parameterised by arc length;
  no box-select or multi-key handle edits in the graph; speed graph cannot be edited.

## Phase 5 — Symbols (implemented, headless-tested; feel not yet confirmed on Windows)
- **Library + instances:** a symbol is a named layer tree with its own length (Library tab next to Graph Editor, Symbol menu).
  F8 / "Convert Layer to Symbol" moves the active layer (or group) into a new symbol and leaves an instance in its place.
  Instances are normal layers (transform/opacity keyframes, Auto-Key, graph editor all work) sharing one definition.
- **Graphic** symbols follow the timeline they sit in (Loop / Play Once / Single Frame, first frame); **Movie Clip** symbols
  loop on their own from frame 0. Time is evaluated deterministically from the parent frame (no free-running clock), so
  export and scrubbing agree.
- **Nested symbols** work; cycles (a symbol containing itself, directly or through others) are refused at creation and
  rejected/validated on load. Rendering has a depth guard.
- **Symbol editing mode:** double-click an instance with Select, or Edit Symbol (Ctrl+Shift+Down); breadcrumb + Exit button
  (Ctrl+Shift+Up). Inside, the canvas, layers, timeline and length are the symbol's. Entering/leaving is part of undo history
  so undo always runs in the right context (side effect: entering a symbol marks the project modified).
- **Saved** in format version 4 (`symbols` in composition.json), also while a symbol is open (the main scene is written).
- Limitations: no "symbol editing in place" (the rest of the scene is hidden while inside); Movie Clips do not offer
  independent play/stop; no button-style symbols; instance cannot be swapped for another
  symbol yet; deleting a used symbol is refused rather than removing its instances.

## Phase 5 — Tweens and assets (implemented, headless-tested; feel not yet confirmed on Windows)
- **Motion / Classic tweens** (Animation menu → Create Tween): presets that write ordinary transform/opacity keyframes
  between two frames (ease -100..100, rotate none/CW/CCW + turns). They are not a separate tween object: edit the result
  in the timeline, graph editor or motion path; "Remove Tween" deletes the keys in the span. Motion and Classic currently
  produce the same keys.
- **Shape tweens** (`shape.morph` property): vector layer morphs between its start shapes and an end shape (toggle
  "Edit End Shape"). Shapes pair by index; paths with different point counts are padded by splitting the longest
  segments; unpaired extra shapes pop in/out at the halfway point; gradients switch at halfway; no shape hints.
- **Reusable assets:** Symbol → "Export Symbol as Asset…" writes the symbol plus the symbols it uses to a .studio file;
  "Import Symbols from Project…" merges all symbols of any .studio into the library with new ids and unique names
  (undoable). Artwork is re-centred if the source canvas size differs; it is not scaled.
- Independent symbol timelines: Movie Clips loop on their own, Graphics follow the parent (see above).
- No visual tween span in the timeline yet.

## Phase 6 — 3D scene editor (implemented, headless-tested; not yet hand-tested on Windows)
- **3D scene layers** (3D menu → New 3D Scene Layer, or just import a model / add a primitive). A scene has a node hierarchy
  (groups, meshes, lights, cameras), materials, textures and a scene camera. The layer is rendered through the scene camera
  into the composition like any other layer (transform, opacity, blend mode, undo, save/load all work). Project format v5.
- **Renderer:** our own CPU renderer (no GPU, identical everywhere, usable headless): perspective camera, z-buffer, per-pixel
  Blinn-Phong lighting with metallic/roughness-style materials, bilinear base-colour textures, directional/point/spot lights
  (+ ambient), 2x anti-aliasing (automatic below ~1.2 MP, always for export), render cache. **Not** supported: shadows,
  reflections/environment maps, normal/roughness/emissive maps, transparency sorting, skinning. Speed is software speed:
  fine for modest models, slow for very heavy ones.
- **Importers:** glTF 2.0 / GLB (hierarchy, TRS or matrix, PBR base colour/metal/rough factors, base-colour textures,
  cameras, KHR lights; Draco/meshopt compressed files are refused with a message), Wavefront OBJ + MTL (polygons, negative
  indices, per-object nodes, Kd/Ke/Ns/d, map_Kd), binary FBX 7.1-7.7 (geometry with normals/UVs/materials per polygon, hierarchy,
  Lcl/Pre rotation, scale, diffuse colour + texture; Z-up files are rotated). **FBX limits:** ASCII FBX, cameras, lights,
  skeletons/skins and animation are not imported; units are kept as in the file (FBX is usually centimetres, rescale the root
  group). glTF animation/skins are ignored with a warning (Phase 7). Every importer range-checks its input and was fuzzed with
  random corruption (also under ASan/UBSan). The importers have only been tested with files we generate ourselves
  and the formats' documentation - not with a large collection of real-world exports.
- **3D View** (dock, "3D" workspace): orbit (Alt+drag / right drag), pan (Shift+Alt+drag), wheel zoom, F to frame, click to
  select, Move / Rotate / Scale gizmos (W/E/R; Ctrl snaps), a "Camera View" that shows exactly what the composition gets.
  Move/Rotate use world axes, Scale uses the node's own axes (centre handle = uniform).
- **3D Scene** (dock): hierarchy tree (visibility checkbox, drag onto a node to re-parent, context menu), Import Model, Add
  (cube, sphere, plane, cylinder, point/directional/spot light, camera, group), and an inspector: transform, material
  (colour, roughness, metallic, emissive, double-sided, base texture), light, camera, scene (ambient, background, scene camera).
- Importing a model into a scene with no light/camera adds a directional light and a camera framing the model.
- Not done in Phase 6 (by design): modelling tools, animation of 3D properties (Phase 7), instancing/duplicated meshes share
  geometry by copy, no mesh editing, no shadow casting.

## Phase 7 — 3D animation (implemented, headless-tested; not yet hand-tested on Windows)
- **Keyframing 3D properties on the normal timeline/graph editor.** 3D properties are stored as ordinary property tracks of the 3D layer
  (ids `3d:n:<node>:<what>`, `3d:m:<material>:<what>`; see `src/Scene3D/Anim3D.h`), so the timeline rows, graph editor, key selection/move/delete,
  Easy Ease presets and undo work the same as for 2D. Animatable: node position / rotation / scale, camera field of view, light intensity /
  colour / range / spot angle, material base colour / emissive / roughness / metallic.
- **Inspector and viewport.** Every animatable row in the 3D panel has a stopwatch and a key button. The viewport and inspector show the scene
  evaluated at the current frame. Editing an animated property (typing or dragging a gizmo) writes a key at the current frame in one undo
  step; with Auto-Key on, editing any animatable property keys it. Unanimated properties keep changing the stored scene as before.
- **Rendering.** The compositor evaluates the scene at the frame (cached by scene revision + evaluated values). Export uses the same path.
- **Imported animation.** glTF/GLB node translation/rotation/scale animations become clips (times converted to composition frames at import
  time). Clips can be placed on the timeline with start frame, speed, offset and loop/hold, enabled/disabled, from the "Animation Clips" group in
  the 3D panel. The first clip is placed looping on import. Keyframes you set on a property override the clip on that property.
- **Skeletal animation.** glTF skins (up to 4 joints per vertex) are imported and drawn deformed by the animated joint nodes (CPU skinning).
- **Persistence.** Keyframes, clips, placements and skins are saved in the project (3D scene JSON, mesh blobs carry joints/weights). Keyframes of
  deleted nodes are dropped on save; duplicated layers renumber their keyframes, clips and skins.
- **Tests.** `test_anim3d` (15), additions to `test_ui_3d` and the import fuzz test; also clean under ASAN/UBSAN.
- **Limitations (honest list).**
  - Clip time is stored in composition frames at import: changing the project frame rate later changes the clip's real-time speed.
  - Clips are not drawn as blocks on the timeline; manage them in the 3D panel. No blending/crossfade between clips; placements are applied in list order.
  - glTF only: FBX and OBJ import no animation or skins (FBX animation/skeleton is not implemented). Morph targets (blend shapes) are ignored.
  - Cubic-spline channels are imported as linear keys; rotation is converted to Euler keys (extra keys are inserted on long turns) so
    imported rotations are an approximation of the original quaternion interpolation, and graph editor shows Euler angles.
  - Skinning ignores the skinned node's own transform (as glTF specifies); picking uses the deformed pose but the selection gizmo/bounds use the node's own transform.
  - Duplicating a single node does not copy its keyframes (duplicating the whole layer does).
  - The scene camera, ambient/background and light type are not animatable (only the properties listed above).

## 2D layers in 3D space ("3D Layer" cards) (implemented, headless-tested; not yet hand-tested on Windows)
- **How to use.** Select any 2D layer (raster, vector, text, animation, symbol instance or group) and choose *Layer ▸ 3D Layer* (or *3D ▸ 3D Layer*).
  The layer becomes a **card**: a flat plane inside a 3D scene layer that is placed directly above it (an existing scene layer in the same
  group is reused). The card gets a normal 3D transform (position, rotation, scale, all keyframeable like any 3D node), is depth-correct against
  the scene's 3D objects and other cards, and is seen through the scene camera. A new scene gets a camera at the distance where a card at the
  origin looks exactly like the flat layer. Unchecking the action (or "Make Layer 2D Again" in the panel) restores the plain layer.
- **What the card shows.** The layer's current content at the current frame (vector shapes, text, drawings, animation layer frames, symbols),
  rendered at canvas resolution; the layer's opacity (and its animated opacity) becomes the card's transparency. By default the card is flat
  (unlit, so it looks exactly like the 2D layer); "Lit by the scene's lights" switches it to normal shading.
- **Rendering order.** The source layer is no longer drawn by itself; only the card shows it. See-through meshes (cards and translucent materials) are drawn
  after opaque ones and sorted far-to-near per object.
- **Tests.** `test_layer3d` (8 core tests) and an end-to-end UI test; clean under ASAN/UBSAN.
- **Limitations.** The layer's blend mode and masks are not applied to the card (opacity is; the layer's own 2D transform is, since Phase 8 work, see below). The card texture is the canvas size, so a card scaled up in 3D softens (it is not re-rendered at
  higher resolution) and edges are bilinear-filtered. Translucent surfaces are sorted per object, not per triangle, so crossing/intersecting
  translucent cards can blend in the wrong order. Cards are re-rendered whenever the scene is redrawn (a scene with many large cards will be slow
  on this CPU renderer). If the canvas size changes after a card was made, the card keeps its old shape. Cards of layers inside symbols are untested.
  Text/vector layers with effects that depend on the 2D transform will not show them. Not hand-tested on Windows.

## Layer panel: context menu, clipboard, 3D column, scrubbable values (implemented, headless-tested; not yet hand-tested on Windows)
- Right-click a layer in the Layers panel: copy / cut / paste, duplicate, rename (F2), delete, group, order, 3D Layer and its settings. Works for every layer type; paste goes above the active layer, with new ids (groups keep children). Undoable.
- "3D" checkbox column right of Lock: turns a 2D layer into a 3D card and back (not shown for 3D scene layers). Stays in sync when toggled from the inspector.
- Fix: unchecking a 3D layer crashed (use-after-free on a reference into a deleted card node). Ids are now passed by value; regression test run under ASAN.
- Transform/inspector number fields can be dragged horizontally (Shift fine, Ctrl coarse; click to type). Covers 3D inspector fields and 2D property fields. Reworked after a report that dragging did nothing: it now also works on a field that already has focus and when the press lands on the spin box border; tests use real QTest mouse press/move/release. The scrub cursor (horizontal arrows) shows on hover and while dragging; Ctrl+Z / Ctrl+Y act on the document (undo the scrub) even while the field is focused, unless there is typed text not yet applied.
- Not done: context menu on timeline layer rows.
- Import size: the 3D model importer refused files over 1 GB; now there is only a 64 GB sanity limit. Files (and glTF external .bin files) are memory-mapped instead of copied, and GLB chunks are read in place. A single-file .glb cannot exceed 4 GB by the glTF format itself (32-bit chunk sizes); bigger models need .gltf + external .bin. The decoded model (meshes, decoded textures in RAM, CPU renderer) still has to fit in memory, so a 6 GB model may still fail or be very slow; nothing has been tried above a sparse dummy file. The UI is busy while importing (no progress bar / background thread yet). Images: Qt's 256 MB decode limit raised to 2 GB. Draco/meshopt-compressed glTF still unsupported. Only tested with a sparse dummy file, not a real >1 GB model.
- Freezes: the 2-minute autosave encoded every layer as PNG on the UI thread (about 650 ms for 10 full-HD layers here; scales with layers/frames/3D textures), which stalls the app without much CPU use. Autosave now snapshots on the UI thread (~0 ms) and encodes/writes on a worker thread; saving/closing waits for a running write. Manual Save is still synchronous (so a big project still pauses while you save). This is my best identified cause; other possible stalls (very large imports on the UI thread, first playback pass) are not fixed. Not measured on your machine.
- Docking: all panels, the canvas included, now use the Qt Advanced Docking System (LGPL-2.1, fetched at build time, shared library; v5.1.1). Drag any panel's tab/title onto another panel's edge or centre to dock it beside, above, below or as a tab, or drag it out to float it; the canvas can sit in a side column, tabbed with other panels, or floating. The Qt main-window dock layout could not do this (a panel that has to fill space next to others got squeezed to 100-300 px). Workspace presets were rebuilt on the new system. KNOWN LIMITS: (1) workspace layouts saved by the old system cannot be read: saved presets and custom workspaces start from the factory arrangement once (custom workspace names are kept and open as the Drawing layout); (2) floating panels are NOT stored in workspaces - the docking library crashes when a floating window restored from saved state is removed, so floating panels are docked back (as tabs) when you leave a workspace or save a layout; (3) new build dependencies: Qt private GUI headers on Linux (qt6-base-private-dev, added to CI), and the ADS DLL must ship next to the exe (CI copies it into the Windows zip and passes its folder to macdeployqt - the macOS bundling is unverified); (4) the memory checker (UBSAN) reports a harmless-looking invalid downcast inside the library while a window is destroyed; (5) resetting a workspace while a panel floats crashed in the offscreen test platform (not reproduced on a real display, untested) - covered by neither a fix nor a test; (6) the look is custom-styled to the dark theme and was only checked in an offscreen screenshot. "New Canvas Window" (workspace bar / View menu) opens extra independent canvas views as plain windows. Headless-tested only; the actual mouse drag-and-drop of panels is the library's and was not exercised by tests (tests call its docking API).
- Check boxes in the Layers panel and the 3D hierarchy are drawn light (light box, dark tick).
- Playback: frames shown while playing are kept in a RAM cache (up to ~768 MB), so the second and later loops show them without re-rendering; any edit drops the cache. The FIRST pass still renders every frame live, so a heavy comp can still drop frames then (measured here: ~14 ms/frame compositing for 8 full-HD layers; your machine may differ). No background pre-render yet. Not measured on Windows.
- 3D Scene panel node checkbox: the list is no longer rebuilt while its own check event is being handled. I could not reproduce a crash from the node checkboxes in tests (with or without this change), so if it still crashes on the new build please tell me exactly what was clicked.
- Fix: workspaces came back different depending on the previous one (Qt leaves panels a saved layout doesn't mention where they were, and hidden panels weren't remembered). Every restore now starts from all panels undocked, and hidden panels are stored with the layout (old saved layouts still load). Test cycles all workspaces and compares panel visibility/placement. Not hand-tested on Windows.

## Round of fixes after the docking change (implemented, headless-tested; not yet hand-tested on Windows)
- **Workspace on restart:** on a fresh start the saved layout was restored onto panels the docking library had not been told about yet, so it was rejected and the app fell back to the factory Drawing layout. The panels are now registered first. Settings are flushed to disk right after each change. Test closes the window and starts a new one.
- **Double-click in the timeline** adds a keyframe: on a property row for that property, on a layer's own row for all of its properties (one undo step; the layer expands to show them). Double-click on an existing key or on an animation layer's own row does nothing.
- **Canvas background:** View > Canvas Background (White / Black / Transparent / Custom). Undoable, saved with the project, shows the checkerboard; New Document and Export Animation already had a transparent option.
- **Color & style** moved into a strip at the bottom of the tool bar (the "Color & Style" window no longer exists, so older saved layouts simply lose that panel).
- **Vector anchor points:** with the Select tool, the points of the selected shape(s) are always drawn and can be grabbed and moved directly (before: only while holding Ctrl or after double-clicking). This is also what makes the shape morph usable: Animation > Create Shape Tween… leaves you editing the END shape; click the shape, drag its points, then turn off Edit End Shape. Test does this with real mouse drags.
- **Not done: GPU.** Everything (2D compositing and the 3D viewport) still renders on the CPU, and the 3D renderer uses one thread. A GPU backend (QRhi) is a large separate piece of work and could not be verified without a GPU here, so nothing was half-added.
- **Not done: keyframing many shapes freely** (more than a start and an end shape, edited by just moving points at a later frame, as in After Effects). The current shape tween has exactly two shapes.

## Phase 8 — Unified 2D/3D composition (started; headless-tested; not yet hand-tested on Windows)
- Already in place from earlier phases: one layer tree holds hand-drawn animation, vector, text, raster, symbols and 3D scene layers; one document clock drives all of them (timeline, playback, graph editor); 3D scenes with a transparent background show the 2D layers below and 2D layers above draw over them; 2D layers can be placed inside a scene as depth-correct cards; save/reopen and PNG/GIF export go through the same compositor.
- New: **a layer keeps its own 2D transform (anchor, position, scale, rotation, animated or not) when it is shown as a card**; the card's 3D transform is applied on top. Before, turning an animated layer into a 3D layer silently dropped its 2D animation.
- New acceptance test (`test_layer3d`): one composition with a hand-drawn animation layer, a 3D cube scene, a vector layer shown as a card with 2D position animation, and text. It checks several frames, that everything animates together, that reopening a saved project renders identical frames, that exported PNG frames equal the editor's render, and that a transparent-background export keeps alpha only where there is content.
- New: **a card uses its layer's blend mode** (Multiply, Screen, Overlay, Darken, Lighten, Add, Difference) against whatever the 3D scene has drawn behind the card (objects, other cards), with the W3C formulas that Qt uses for the flat version; test checks exact colours for each mode over a grey wall. Limit: it blends inside the scene only, so a card does not blend with the 2D layers below the scene layer (use the scene layer's own blend mode for that), and the card is drawn after the opaque objects, not in layer order.
- New: **cards stay sharp when scaled up or approached**: the card's picture is rendered up to 4x the canvas size (about 16 megapixels at most) when the card appears larger than the canvas through the scene camera. The editor's orbit view uses the same pictures, so a card seen from very close in the editor view can still look soft.
- Still open for Phase 8: masks and track mattes (no masks exist in the layer model yet; that is Phase 9), per-triangle sorting of overlapping translucent surfaces, 3D render passes (depth/alpha/shadow), blending cards with the 2D layers below, and GPU rendering.

## Multithreaded 3D renderer (implemented, headless-tested; not yet timed on Windows)
- The CPU 3D renderer splits the image into horizontal bands (4 per core) and rasterises them in parallel with Qt Concurrent. Every pixel still sees the triangles in the same order, so the image is bit-identical to the single-threaded render (a test compares the two, with and without supersampling, on a scene with translucent surfaces).
- Measured in the 2-core sandbox: 1200x720 scene with 15 spheres and a card, 143 ms single-threaded vs 88 ms banded. Expect more on a machine with more cores; not measured on Windows.
- (Superseded: 2D compositing, playback frames and model import now run in the background, see "Canvas rendering in the background". Drawing-tool strokes and the final merge of edits still run on the UI thread.) `RenderOptions::threads` forces a thread count (1 = old behaviour).

## 3D fixes: folded groups, selection box, texture repeat (implemented, headless-tested; not yet hand-tested on Windows)
- **Folded groups** in the 3D Scene list stay folded when other objects are selected (the list used to re-expand everything on every rebuild); scroll position is kept too.
- **Selection box** is measured in the selected object's own frame and drawn through its world matrix, so it turns and moves with the object instead of becoming a bigger axis-aligned box. Skinned (animated) meshes are measured from their deformed vertices (meshes over 400k vertices fall back to the rest-pose box, to keep the viewport responsive).
- **Texture repeat:** Material panel has Repeat (U, V) and Offset (U, V) for the base texture (drag or type; negative mirrors). Stored in the project, applied by the renderer (the image already wrapped), undoable. glTF `KHR_texture_transform` scale/offset on the base colour texture is imported (its rotation is not).
- Only the base colour texture exists as a texture slot, so repeat applies to it only.

## 3D view stays on when other layers are clicked (implemented, headless-tested; not yet hand-tested on Windows)
- The 3D panels and the 3D view work on "the active 3D scene": the active layer if it is a scene, else the scene that shows the active layer as a card, else the scene that was last active. Clicking a raster/vector/any other layer no longer empties the 3D view, and the selected 3D object stays selected. Clicking a layer that is a card selects its card in the 3D view. Creating a 3D object while a plain layer is active adds it to that scene. A different scene layer or a new document resets it.

## Next tasks
1. Phase 8: unified 2D/3D composition (awaiting go-ahead).
2. Visual tween spans in the timeline, swapping an instance's symbol, per-instance Movie Clip play/stop; FBX animation; clip blocks on the timeline.
3. The 3D renderer is a CPU software renderer (now multithreaded, see below); a GPU backend is future work.

## Build / CI status
`.github/workflows/build.yml` builds and runs the tests on Linux, Windows (MSVC, Qt 6.8.3, vcpkg libzip) and
macOS. The Windows job also uploads a portable zip (windeployqt) after a headless `--screenshot` smoke test.
No installers (MSI/DMG/AppImage/DEB/RPM) exist.

## Timeline frame selection, copy/paste and panel layout
- Drag across timeline cells (or Shift+click) to select a range of frames on a layer; right-click offers Copy / Cut / Paste Frames.
- Paste overwrites starting at the current frame (playhead), preserves gaps, grows the composition if needed, and is one undo step.
  Paste makes independent drawing copies; Paste (Reuse Same Drawings), Ctrl+Shift+V, shares drawings when pasting on the same layer.
- Frame selection is only on the timeline (the exposure sheet has no multi-cell selection).
- Panels can be nested/stacked anywhere; each workspace (built-in or custom) remembers its arrangement when you switch away and on exit.
  "Reset Current Workspace" restores the factory layout. Verified headless only; not hand-tested on Windows.


## Selection tools merged
The Select tool (V) now covers Direct Selection and Transform Layer: on drawing/raster layers it transforms the whole layer (keyframeable); on vector/text layers it moves shapes, Alt+drag transforms the layer, Ctrl+drag edits points. The separate toolbar buttons and the A/W shortcuts were removed (internal tool classes remain). Verified by automated tests only; point editing via Ctrl is not yet exercised by a dedicated test.

## Phase 8 finished: sorted translucency and render passes
- **Translucent surfaces are sorted per triangle.** Cards and materials with alpha < 255 are no longer ordered per object: their triangles are collected and drawn far to near by depth along the view, so crossing or interleaved see-through surfaces blend correctly and independent of listing order (test with two crossing planes). Above 2,000,000 translucent triangles it falls back to per-object order to bound memory. Still bit-identical between 1 and N threads.
- **Export passes** (PNG sequence only, Export Animation dialog): an alpha matte (`name_alpha_0001.png`, 8-bit grey) and a depth pass (`name_depth_0001.png`, 16-bit grey, white = nearest) plus `name_depth_range.txt` with each frame's real near/far distance in scene units.
- **Depth pass limits (honest):** it covers 3D scene layers only (2D layers have no depth); the nearest opaque surface wins across scene layers; translucent surfaces and cards do not write depth; it is normalised per frame (so the range file is needed to recover distances), uses one sample per pixel (no anti-aliasing), and ignores group transforms/opacity. Not tested against any compositing app, only by the automated tests here.
- **Not done:** blending cards with the 2D layers *below* the scene layer. A card blends against the 3D scene behind it only; the scene is rendered and cached independently of what lies beneath it.

## Object list drag & drop
- Dropping in the 3D object list now follows the drop line: **on a group** puts the object inside it; **above/below any row** (or on a non-group object) places it next to that row, same parent, in that order; empty space makes it the last root object. Only groups act as folders. World transform is kept when the parent changes. Tested by calling the panel's drop handler (the real mouse drag itself is not simulated).

## Responsiveness
- **Model import runs on a worker thread** with a progress box and Cancel (Import 3D Model). OBJ, FBX and glTF importers report progress and stop soon after Cancel (polled per 16k OBJ lines, per FBX top-level record / object batch, per glTF mesh); a cancelled import changes nothing. Only the final merge into the scene runs on the UI thread. Tested at the importer level (cancel flag + progress), not by clicking the dialog.
- **The 3D viewport's software render runs on a worker**; the newest request wins and the previous picture stays up meanwhile, so orbiting/typing never blocks on a heavy scene.
- (The 2D canvas compositor and playback frames are now rendered in the background too, see "Canvas rendering in the background".)

## Phase 9: masks, track mattes, effects
- **Per-layer, all layer types** (raster, vector, text, 3D scene, group...). Order when drawn: effects → masks (in the layer's own space, so they move with the layer) → layer transform → track matte → opacity/blend. Saved in the project (`fx` on each layer), undoable, kept when a layer is duplicated, included in exports.
- **Masks:** Add / Subtract / Intersect, invert, feather (gaussian px), opacity. Create from the Effects panel: Rectangle, Ellipse, or From selected shape (a drawn vector shape becomes a mask).
- **Track mattes:** pick any other layer as the matte: Alpha, Inverted alpha, Luma, Inverted luma. The matte layer is hidden by itself (like AE's "hide" toggle); self/loop references are safe.
- **Effects** (stackable, reorderable, toggle on/off): Gaussian Blur, Drop Shadow (offset/blur/opacity/colour), Glow (radius/intensity/threshold), Brightness & Contrast, Hue/Saturation/Lightness, Invert Colors. CPU, work on the layer's own pixels; blur/shadow/glow use extra margin so edges are not cut. Partial redraws give the same pixels as a full render (tested).
- **UI (After Effects style):** effects are added from the new **Effect** menu (next to Layer: Blur & Glow, Perspective, Color Correction, Remove All Effects) and masks / track mattes from **Layer > Mask** and **Layer > Track Matte**. Their controls then appear in the **Properties** panel under the layer's other properties (enable box, reorder, remove, values); there is no separate effects panel. Slider/spin drags merge into one undo step.
- **Honest limits:** (mask outlines and point editing: see "Mask editing on the canvas") no mask-path animation, no mask expansion/difference modes; effects are CPU only and a large blur on a big canvas is not fast. Verified by automated tests here only.

## Animation polish
- **Shape morph with more than two shapes.** Animation > Add Shape Key at Current Frame adds a new shape (a copy of the last one) that the morph reaches at that frame, and opens it for editing; Animation > Edit Shape lists every shape to open it (Shape 1 closes editing). `shape.morph` is 100 % per shape (0 = first, 100 = second, 200 = third...); values in between blend the two neighbouring shapes, so you can key any order/timing/easing (including back to an earlier shape by keying a lower value). Up to 19 shapes. Saved (`morphExtra`), undoable, files from before load unchanged. Points are still paired by position between shapes.
- **Timeline right-click on a layer's row** (its name or, for non-animation layers, its key area): Add Keyframes Here, Add Keyframe For > a property, Paste Keyframes, previous/next key, Delete selected keys. (Key and property-row menus were already there.)
- **Smooth rotation (quaternion) option per 3D node** (3D Scene > transform > "Smooth rotation between keys"). Keyframed rotation then takes the shortest turn between key orientations at even speed, using each segment's ease; off by default so existing animations are unchanged. The stored/edited rotation is still Euler angles (no quaternion editing UI), and the option applies to keyed rotation, including imported clips for that node.
- Not done: removing a single shape from a multi-shape tween (remove the whole tween instead); shape tweens are still per layer, not per shape.

## Effect and mask values: draggable and keyframable
- Every effect number and every mask feather/opacity is now a **drag field** (like the transform properties: drag, Shift = fine, Ctrl = coarse, click to type) with a **stopwatch** and a **key** button. The stopwatch turns animation on (keyed with the current value); changing the value on another frame adds a keyframe there; turning it off freezes the value shown at that frame. Auto-Key works too.
- The animated numbers are normal layer properties (ids `fx:<effect>:<id>:<n>`, `fx:mask:<id>:feather|opacity`): they show as rows in the **timeline** when the layer is expanded, in the **graph editor** once animated, take the usual interpolation/ease commands, copy/paste, and are saved with the project. Effects and masks have stable ids, so reordering keeps their keyframes; removing one deletes its keyframes in the same undo step.
- Still fixed (not animated): drop shadow colour, mask shape/mode/invert, effect on/off, matte layer and mode. Layers duplicated keep their effects and keyframes.

## Mask editing on the canvas
- The outlines of the active layer's masks are drawn on the canvas (yellow = add, red = subtract, blue = intersect) with every tool. The new **Mask Editor tool (W, also Layer > Mask > Edit Masks)** selects a mask by clicking its outline or inside it, then: drag points and Bézier handles (Alt = move one handle only), drag a segment to bend it, double-click an outline to add a point, double-click a point to toggle smooth/corner, Delete removes the selected point (a mask keeps at least 3), Delete with no point selected removes the whole mask and its keyframes. Each gesture is one undo step. Mask points are in the layer's own space, so they follow the layer's transform.
- Limits: mask shape is not animated (only feather/opacity are); no multi-point selection or box select; no pen-tool drawing of a new mask outline yet (new masks start as rectangle/ellipse or from a selected shape, then are edited).

## Effects, masks and mattes on 3D cards
- A 2D layer shown as a card in a 3D scene now keeps its effects, masks and track matte (and their keyframes): the card's picture is the layer drawn through the same effects -> masks -> transform -> matte path as in 2D; the layer's opacity and blend mode still come from the card's material. Verified by test (mask, invert effect, alpha matte on a card).
- Limit: effects run at canvas resolution and the result is scaled up when a card is rendered larger than the canvas (e.g. a camera close to the card), so blurs/shadows are not extra-sharp there.

## Canvas rendering in the background
- The canvas picture (2D compositing, effects/masks, 3D scene layers and cards inside the composition, playback frames) is now produced on a worker thread from a frozen snapshot of the document (`Compositor::snapshot`: layer tree and symbols, images shared copy-on-write, so it is cheap and edits made while rendering do not affect or race with it). One render runs at a time; the newest request wins (a queued full redraw replaces everything older, queued partial redraws merge). While a render runs the previous picture stays on screen, so scrubbing, editing values and playing with heavy effects/3D no longer freeze the interface; during playback a frame that is not ready yet is simply skipped to the newest one. Small brush-sized patches (<= 96x96 px) are still drawn immediately when nothing is rendering so strokes follow the pen.
- The 3D viewport and the canvas render in a dedicated 2-thread pool (`Compositor::backgroundPool`); using the global pool for both deadlocked in the test run because the 3D renderer itself splits work over the global pool.
- Tested (sandbox): render returns immediately and the newest edit wins, results equal a synchronous render, playback cache, all existing UI tests (they wait via `CanvasView::flushRender()` / `compositeImage()`).
- Honest limits: the work is moved off the UI thread, not made faster (a heavy frame still takes as long, it just does not block); the snapshot copies the layer tree on the UI thread on every edit (cheap for images, proportional to the number of layers/shapes); drawing tool strokes, undo commands and project save still run on the UI thread; not run with a thread sanitizer, and not tried on Windows/macOS by me beyond CI.

## Drawing masks by clicking
- With the Mask tool (W, or Layer > Mask > Draw Mask / Edit Masks) click on an empty part of the canvas (not on an existing mask) to start a new mask on the active layer: each click adds a corner point, click-and-drag pulls out smooth handles, click the first point (or press Enter / double-click) to close it, Esc cancels, Backspace removes the last point. The mask is one undo step and is then edited with the same tool. Points are stored in the layer's own space. Tested by simulated pointer events; not tried by hand on Windows. No rectangle/ellipse drag-to-draw with the tool yet (use Layer > Mask > New Rectangle/Ellipse Mask, then edit).

## Hide mask outlines; playback glitch fix
- View > Show Mask Outlines (Ctrl+Shift+H) hides the yellow/red/blue mask lines (and points) on the canvas; masks still apply. Not saved with the project (a view setting that starts on).
- Playback glitch after the first loop: a background render of an older frame could finish after a cached frame had already been shown and overwrite it, so the picture jumped back. Results for a frame other than the playhead's are no longer shown (they are still kept in the frame cache), and showing a cached frame drops any queued render. Covered by a test that waits for the final state; I could not reproduce the exact visual glitch by eye here, so tell me if it still happens on the Windows build.

## GPU (OpenGL) effects - first GPU step
- **What exists:** the layer effects (Gaussian-like blur, drop shadow, glow, brightness/contrast, hue/saturation, invert, in any chain) can run through OpenGL 3.3 shaders (`src/Graphics/GpuEffects.*`). One dedicated thread owns the GL context; the canvas/export renders call it from any thread and wait. Edit > Preferences > "Use the GPU for layer effects (experimental)" turns it on (default OFF; the dialog shows the OpenGL renderer name or says it is unavailable). If OpenGL 3.3 is missing, a shader or framebuffer error happens, or an image exceeds the GPU's texture size, that call silently uses the CPU path.
- **Verified here:** against the CPU path on Mesa llvmpipe (a *software* OpenGL 4.5 driver, via Xvfb): every effect and a chain agree within a few 8-bit levels (max diff <= 3-5, mean < 0.5), oversized images fall back, six threads calling at once is safe, and the compositor really goes through the GPU path when enabled. The Linux CI job runs this test under Xvfb/llvmpipe; on the other CI jobs (offscreen platform, no GL) the GPU tests skip.
- **NOT verified:** behaviour and speed on a real graphics card, and on Windows/macOS drivers (macOS only offers OpenGL 4.1 core and deprecates it). I have no GPU here, so I have **no speed numbers**; the box blur samples every texel of the window (2r+1 reads per pass), which should be fast on a GPU but is untested. For small effects the upload/readback may make the GPU path slower than the CPU one.
- **Not GPU yet (honest):** the 3D renderer (software z-buffer rasteriser + shading), 2D vector painting, compositing/blending of layers, mask rasterisation, and display (the canvas is a normal QWidget painting a CPU image). Moving those is a much bigger job (a real GPU renderer for 3D would be a rewrite of Render3D with its own shaders and a way to keep the CPU renderer for export parity).

## GPU 3D renderer (OpenGL 3.3) - preview path
- **What exists:** `src/Scene3D/RenderGpu.*` draws a Scene3D with OpenGL into an offscreen framebuffer: perspective camera, z-buffer, backface culling / double-sided, per-pixel Blinn-Phong with metallic/roughness, emissive, unlit, up to 16 directional/point/spot lights, base-colour textures (bilinear, repeat, offset), mirrored (negative-scale) objects, flat shading for meshes without normals, skinned meshes (skinned on the CPU as before, uploaded each frame), and the same far-to-near per-triangle sorted blending of see-through surfaces (cards, translucent materials) as the CPU renderer, then the same supersample + downscale. Mesh vertex buffers and textures stay cached on the GPU between frames (so scrubbing/orbiting a big model does not re-upload it). One thread owns the GL context; callers (viewport, canvas background render) wait for it.
- **Where it is used:** the 3D viewport and 3D scene layers in the canvas/preview, when Edit > Preferences > "Use the GPU to draw 3D scenes in previews (experimental)" is on (default OFF; needs OpenGL 3.3). **Exports always use the CPU renderer** (`Compositor::Options::allowGpu = false`) so final frames do not depend on a graphics card.
- **Automatic CPU fallback** (the call returns "not drawn" and `renderScene` draws it on the CPU): no OpenGL / any GL error, image bigger than the GPU's limit, more than 16 lights, depth output (`distanceOut`, the depth pass), a layer blend mode other than Normal on a surface (cards with Multiply/Screen/..., needs reading the pixel behind), a texture with transparency on an otherwise opaque material, more than 400k see-through triangles.
- **Verified here:** against the CPU renderer on Mesa llvmpipe (a software OpenGL 4.5 driver via Xvfb): 15 tests - lit metal/rough primitives, supersampling, emissive/unlit/spot, tiled+offset textures, normal-less meshes, mirrored objects, intersecting see-through surfaces, a card with a transparent texture, background off, the compositor path, fallbacks, six threads at once. Differences were tiny (<= 0.005% of pixels differing by more than 24 levels, mean difference <= 0.13 of 255). The Linux CI job runs these tests under Xvfb; on the other jobs (no GL) they skip.
- **Known differences from the CPU image:** edge pixels can differ by a level or a pixel (different rasterisation rules); fragments of see-through surfaces that are almost opaque (alpha >= 0.996) do not write depth on the GPU path.
- **NOT verified:** anything on a real graphics card or on Windows/macOS drivers (the one thing llvmpipe cannot show: driver quirks, GLSL compiler differences), and **speed** - llvmpipe is software, so I have no honest timing. Not GPU yet: shadows/reflections (the renderer has none anyway), 2D drawing and compositing, the depth/alpha export passes, and displaying the canvas.

## Phase 10: audio (implemented, headless-tested; NOT yet heard on a real sound card)
What exists:
- **Audio layers** (`LayerType::Audio`): File > Import Audio (Ctrl+Alt+I) or drag a file onto the window. The clip is decoded to 48 kHz stereo float
  and the **original file is stored untouched inside the project** (`assets/audio/`, project format v6), decoded again on load.
- **Decoding**: WAV (8/16/24/32-bit, float, any rate/channels, resampled) natively; MP3/OGG/FLAC/AAC/... through Qt Multimedia, then an `ffmpeg`
  on PATH as a fallback. A file nothing can decode is refused with a message; a project whose audio file is missing/undecodable opens with a warning and a silent layer.
- **Timeline**: the clip is drawn as a bar with its waveform (peaks), name and trim handles; drag the body to move it, drag an edge to trim
  (one undo step per drag). Looping clips repeat until the composition ends. Layer eye = mute.
- **Properties** (audio layer selected): start frame, trim in/out (seconds), loop, and **keyframable Volume (0-400 %) and Pan (-100..100)**
  with stopwatch/keys like every other property (also in the timeline rows and the Graph Editor).
- **Mixer** (`mixAudio`, pure code): multiple layers sum, trim/loop/start applied, volume/pan evaluated per 32-sample block from the keyframes
  at the composition frame. Pan is a balance control (the far channel is attenuated), not equal-power.
- **Playback** (`AudioEngine`, Qt `QAudioSink`): starts/stops with Playback; the picture stays the master clock, and the sound restarts at the
  picture's position when they drift apart by more than ~120 ms or the playhead jumps (loop, seek). Edits while playing take effect (the mixer scene is swapped).
  **Scrubbing**: a short snippet plays when you move/step the playhead (Preferences switch).
- **Export Audio Mixdown** (File menu): the whole composition as a 16-bit stereo 48 kHz WAV.
- Tests: `test_audio` (decoders, WAV round trip, peaks, trim/loop/volume/pan keyframes, mute, undo/merge, project save/load, MP3 when ffmpeg exists),
  `test_ui_audio` (import, panel, timeline drag/trim, mixdown file, mixing device incl. 16-bit and scrub limit, save/reopen).
Honest limits:
- The sandbox has no sound card, so **actual output, latency and the drift correction have not been heard/measured**; only the mixing device behind them is tested.
- Audio plays only at 100 % playback speed (other speeds are silent). Sound is not tied to the work range or to symbol timelines.
- Nothing is resampled for non-100 % speed, no time-stretch, no per-clip fades/envelopes besides keyframed volume, no effects, no audio inside symbols.
- Qt Multimedia is now a build dependency (CMake falls back to WAV + ffmpeg-CLI decoding and silent playback if it is missing; CI installs it).
- Video export (Phase 11) is in: see Export. Still to do: render queue, installer/packaging, user docs. Only H.264+AAC is covered by an automated test.

## Renamed: MyndCraft -> MyndFrame
- Executable `myndframe`, window title/About/dialogs, crash-log name, CI artifact names (`MyndFrame-windows-x64-portable`, `MyndFrame-macos`), README.
- **Project files are unchanged**: still `.studio`, and the internal format id stays `myndcraft-studio`, so every existing project opens. (Changing the id would break them.)
- **Preferences carry over**: on first start the settings stored under the old name (layouts, GPU switches, onion skin, scrub...) are copied into the new store, but only if the new one is still empty (tested with temp files, `test_projectio`). Leftover crash-recovery autosaves are copied from the old data folder too. The copy of the autosave folder and the use of the real native settings store were not run against a real old install; only the pure copy function is tested.
- The old `~/.myndcraft` fallback folder name (used only when the OS gives no app-data path) is now `~/.myndframe`.
- Not done: app icon / branding, installer metadata, trademark clearance (only quick web searches were made; see chat).


## SVG export (vector artwork)
File > Export Image > "SVG vector". Writes the current frame's vector layers as SVG 1.1: layer transforms and opacity, groups, solid and
linear-gradient fills, strokes (width, caps, joins, alpha), and a background rect. NOT included (the app says so after saving): raster, text,
symbol and 3D layers; effects, masks, mattes and blend modes are ignored. Checked by an automated structure test and by rendering the SVG with
rsvg-convert against the app's own render (0.09% RMSE, anti-aliasing only). Not opened in Illustrator/Inkscape/browsers. One frame only: no animated SVG.

## Shape tools on animation layers
Line/Rectangle/Ellipse/Polygon now paint into the current frame's drawing when an animation layer is active (creating the drawing if the frame has none; one undo step; stays on the animation layer). The result is pixels, not editable shapes. The Pen tool still creates a separate vector layer instead.

## Select tool gestures (vector/text layers)
- Plain drag: moves the whole layer (keyframes Position when Auto-Key is on or Position is already animated; otherwise just sets it). Clicking also selects the shape under the cursor.
- Ctrl+drag: select and edit individual points / handles (a selected shape always shows its points; Ctrl is needed to grab them).
- Alt+drag: move the selected shape(s) inside the layer; Alt+drag on empty space = marquee select.
Replaces the old scheme (plain = shape, Alt = layer). Free Transform (Q) on a vector/text layer hands over to the layer transform while animating, otherwise rewrites shape geometry. Tested headlessly only, not hand-tested in the real window.

## Keyframing points (Auto-Key + Ctrl+drag)
With Auto-Key on, Ctrl+dragging a point/handle of a vector shape at frame N edits the shape pose the morph reaches at N, so the points animate: the first edit away from frame 0 creates a shape tween (frame 0 keeps the old shape), later edits add poses (inserted in time order, starting from the shape as it looks at that frame so nothing jumps). One undo step per drag; a Ctrl+click with no change leaves nothing behind. Built on the existing shape-tween poses (max 19 poses; poses blend pairwise by shape order). Limits: only moving points/handles is keyed; adding or deleting points on an already-tweened shape is not (the point counts of the poses must match); layers whose shape.morph keys were given custom percentages are refused with a message. Tested headlessly (keys, in-between insert, undo); not hand-tested in the real window.

Shapes added to or deleted from a vector layer that has a shape tween (keyed points) are now added to / removed from every pose (one undo step), so the layer keeps drawing and morphing correctly; before, a new shape only went into the first pose. A keyed point edit can no longer be left open by switching tools mid-drag. Tested headlessly with Rectangle/Line/Pen after keying points.

## MCP server (AI connects to MyndFrame)
Preferences > "Let AI apps on this computer control MyndFrame" starts an MCP server (JSON-RPC over the Streamable-HTTP transport, POST /mcp, JSON responses only; no SSE/sessions) on 127.0.0.1 with a bearer token, Host/Origin checks, off by default. `myndframe-mcp` (console helper next to the app) bridges stdin/stdout to it for apps that launch servers as programs. 30 tools: project info/new/set, layers (add/set/delete/duplicate/mirror/group), shapes (add incl. smooth curved paths, list/update/delete), set_keyframes (explicit keys or oscillate/ramp/overshoot, hold/ease) + get_keyframes, set_pivot_at_point, batch (one undo step, rolls back on error), add_audio, render_frames (contact sheet), text, `paint` (brush strokes with the real brush engine, feathered ellipses, polygons, gradients, erase/smudge, `scatter` = thousands of tapered hairs/flecks inside a region with direction fields and soft edge falloff, `grain` = noise texture, on raster/animation layers; one undo step per call), `import_image` (PNG/JPG/WebP from the AI output folder onto a new raster layer), properties+keyframes, render_frame (returns the image), export (png/svg/gif/png sequence/mp4/webm/mov), save_project, undo/redo. Files are written only inside the AI output folder; there is no tool that reads files. See docs/AI_MCP.md. Tested: protocol, HTTP checks (token, host, origin, methods), every tool against a real project window, and a real end-to-end run (app + helper over stdio, picture checked). NOT tested: with real AI clients (Claude Desktop etc.), on Windows/macOS; the helper is shipped in the Windows zip but not in the macOS app bundle (use the URL form there). Not done: real layer-to-layer parenting (groups are the parent mechanism), 3D, effects, text editing and symbol tools via MCP; tool calls run on the UI thread (long exports freeze the window).

Timeline fixes: Stop now pauses where the playhead is (pressing Stop again rewinds to the start; before, it always jumped to the start). In the graph editor, dragging one keyframe of a multi-selection now moves every selected key of that curve together (before: only the dragged one). Both covered by unit tests for Stop; the graph-editor drag was changed but is NOT covered by an automated mouse-drag test, so please try it on Windows.

Canvas move with selected keys: with the Transform Layer tool, if position keyframes of the active layer are selected in the timeline, dragging the layer on the canvas shifts ALL selected position keys (on every layer that has some) by the same amount, as one undo step, instead of editing only the key at the current frame. Covered by a simulated-mouse test; not tried by a person on Windows.

Multi-layer selection: Ctrl+click toggles a layer into the selection and Shift+click selects the range from the active layer, in the Layers panel and in the timeline's name column (selected layers are tinted). With the Transform Layer tool, dragging the active layer on the canvas moves every selected layer by the same amount (one undo step). Only moving is multi-layer so far; rotate/scale, the Properties panel and delete/duplicate still act on the active layer only. Tested with the session API and a simulated canvas drag; the Ctrl/Shift clicks in the two panels are NOT covered by automated tests.
