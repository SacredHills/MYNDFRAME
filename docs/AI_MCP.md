# Connecting an AI app to MyndFrame (MCP)

MyndFrame can act as an [MCP](https://modelcontextprotocol.io) server, so an AI app (Claude Desktop, Claude Code, or any MCP client) can
create and animate things in the project you have open. You see every change live and can undo it.

## Switch it on
1. MyndFrame > Edit > Preferences > **Let AI apps on this computer control MyndFrame**. Press OK.
2. Press **Copy connection settings** and paste them into your AI app's MCP configuration.
   - Apps that start MCP servers as programs (Claude Desktop): use the `command` entry. It points at `myndframe-mcp` next to the app.
     MyndFrame must be running; the helper only forwards to it.
   - Apps that connect to a URL: `http://127.0.0.1:39281/mcp` with the header `Authorization: Bearer <token>`.
3. Ask the AI for something: "Make a 2-second animation of a red ball bouncing, and render a frame to check it."

## What the AI can do
`get_project`, `new_project`, `set_project`, `add_layer`, `set_layer`, `delete_layer`, `add_shape` (rectangle, ellipse, line, polygon, path;
solid or gradient fill, stroke), `add_text`, `paint` (pixel painting on raster/animation layers: brush strokes, soft ellipses, polygons, gradients, erase, smudge, plus `scatter` for thousands of tapered fur/hair/grass strokes and `grain` for texture), `import_image` (a picture from the output folder onto a new raster layer), `list_properties`, `set_property` (with keyframes), `set_keyframes` (many keys at once, plus oscillate / ramp / overshoot generators and hold or ease), `get_keyframes`, `list_shapes` / `update_shape` / `delete_shape` (edit one shape without redrawing the layer), `duplicate_layer`, `mirror_layer` (a mirrored copy of a vector layer, keyframes included), `group_layers` (parenting: a group's transform carries its layers; real per-layer parent links do not exist in MyndFrame), `set_pivot_at_point`, `batch` (many calls as one undo step, all-or-nothing), `add_audio` (WAV, and MP3/OGG/FLAC where the build can decode them, from the output folder), `render_frame` (it gets the picture back), `render_frames` (a labeled contact sheet of several frames),
`export` (png, svg, gif, png sequence, mp4/webm/mov via ffmpeg), `save_project`, `undo`, `redo`.

## Safety
- Off by default. Listens on 127.0.0.1 only; requests need the access token; requests from web pages (wrong Host/Origin) are refused.
- A connected app can change the open project (undoable) and write files **only** into the AI output folder
  (Preferences; default Documents/MyndFrame/AI). It cannot read your files or write elsewhere.
- `new_project` refuses to replace a project that has unsaved changes unless the AI sets `replace_current` (ask it to check with you first).
- The token is a secret: "New access token" in Preferences invalidates the old one.
- Long exports (video) block the MyndFrame window until they finish.
