#pragma once
#include "Mcp/McpServer.h"

namespace mynd {
class MainWindow;

// Registers the MyndFrame tools an AI client can call (project info, layers, shapes, text, keyframes, rendering, export ...).
// The tools work on the document that is open in `win`, through the same code paths as the editor, so every change is an undo step
// and shows up on screen. Files are only ever written inside settings::mcpOutputDir().
void registerMcpTools(mcp::Server& server, MainWindow* win);

// Result of resolving a file name the AI gave to a path inside the output folder ('' + *error when it is not allowed).
QString mcpSafeOutputPath(const QString& outputDir, const QString& name, QString* error);

}  // namespace mynd
