#pragma once

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <set>
#include <string>
#include <string_view>
#include <vector>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	enum class Level {
		Safe,
		Balanced,
		Aggressive,
	};

	const char *levelName(Level L);
	Level levelNamed(const std::string &Name);

	struct Edit {
		size_t begin = 0;
		size_t end = 0;
		std::string text;
	};

	struct Move {
		std::string rule;
		Level level = Level::Safe;
		std::vector<Edit> edits;
		std::vector<int> lines;
		std::string before;
		std::string after;
		std::vector<std::string> assumptions;
		int line() const { return lines.empty() ? 0 : lines.front(); }
		std::string key() const { return rule + "\n" + before + "\n" + after; }
	};

	struct Hint {
		int line = 0;
		int lastLine = 0;
		std::string solution;
		std::string advice;
	};

	std::vector<Move> findMoves(const std::string &Source, Level Most, std::string_view Around);
	std::vector<Hint> findHints(const std::string &Source);
	
	std::string applyMove(const std::string &Source, const Move &M);
	std::string syntaxError(const std::string &Source);

	bool isExpression(const std::string &Text);
	bool endsInReturn(const std::string &Source);

	std::string joinWorkload(std::string Source, const std::string &Run, int &RunOffset);
}