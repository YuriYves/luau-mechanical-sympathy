//===--- McpTools.h - The tools of the MCP server ---------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//

#pragma once

#include "Json.h"

#include <filesystem>
#include <map>
#include <string>

namespace lms {
	struct ToolResult {
		std::string text;
		/// The same as JSON, or Null for a document.
		json::Value data;
	};

	/// The definitions, as `tools/list` sends them.
	json::Value toolList();

	bool hasTool(const std::string &Name);

	/// Throws std::runtime_error with a message for the agent when the arguments or the code are wrong.
	ToolResult callTool(const std::string &Name, const json::Value &Arguments);

	/// The skill's documents by topic: the files in references/, plus "guide" (SKILL.md) and "methodology".
	std::map<std::string, std::filesystem::path> referenceFiles();

	/// A document without its front matter.
	std::string referenceText(const std::filesystem::path &File);
} // namespace lms
