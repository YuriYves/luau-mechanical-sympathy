//===--- Mcp.h - lms as an MCP server ---------------------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#pragma once

namespace lms {
	/// Serves the tools over the Model Context Protocol on stdin and stdout, one JSON-RPC message per line, until stdin closes.
	int runMcp();
} // namespace lms
