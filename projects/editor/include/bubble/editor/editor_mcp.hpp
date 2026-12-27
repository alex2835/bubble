#pragma once
#include "bubble/editor/mcp_server.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/types/math.hpp"

namespace bubble
{
class EditorProject;
class Gpu;
class World;
class Viewport;

struct Rgba8Picture
{
    vector<u8> mPixels;
    ivec2 mSize{ 0 };
};

// What the editor's MCP server offers an agent, on the project open: its
// state - documents, selection, the game -, the shown scene's tree and an
// entity as a file holds it, a field set as a file writes it, the operators
// listed and run, the editor's Luau, the project's files and the log. Every
// change goes through the operators, one step of the history as a menu's.
vector<McpTool> EditorMcpTools( EditorProject& project );
// A picture of the viewport as it was last drawn, as a PNG at most
// `max_size` pixels across.
McpTool ViewportScreenshotTool( Gpu& gpu, const Viewport& viewport );
// The game played as a player would, by agent_play.hpp's TryPlay. `pictures`
// makes what takes them, `longest` across: PlayPictures in the editor.
McpTool PlayTool(
    EditorProject& project,
    function<function<expected<Rgba8Picture, string>( World&, opt<RenderCamera> )>( i32 longest )> pictures );
// What the agent is told of the tools as a whole.
string EditorMcpInstructions();

// The bytes as base64, as JSON carries an image.
string EncodeBase64( string_view bytes );
// RGBA8 pixels `size` across made smaller, by averaging, until neither side
// is longer than `longest`; as they are when they fit.
Rgba8Picture ShrinkRgba8( span<const u8> pixels, ivec2 size, i32 longest );
}
