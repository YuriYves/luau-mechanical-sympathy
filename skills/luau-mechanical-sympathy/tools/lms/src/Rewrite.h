//===--- Rewrite.h - Faster ways to write a piece of Luau -------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms).
//===----------------------------------------------------------------------===//
//
// Reads the syntax tree of a source and proposes moves: edits of the text that should keep what the code does. A rule only says that a move is legal and what it assumes; whether it pays is for the cost model to say (Stockfish.cpp).
//
//===----------------------------------------------------------------------===//

#pragma once

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace lms {
	/// How much a move may assume.
	enum class Level {
		/// The same result for every input, by what the source alone says.
		Safe,
		/// The same result while the stated assumptions hold (x is a number, nothing changes the field).
		Balanced,
		/// The last digits of a number or the order of evaluation may change.
		Aggressive,
	};

	const char *levelName(Level L);
	/// Throws std::runtime_error when \p Name is no level.
	Level levelNamed(const std::string &Name);

	struct Edit {
		/// Bytes [begin, end) of the source become text.
		size_t begin = 0;
		size_t end = 0;
		std::string text;
	};

	struct Move {
		std::string rule;
		Level level = Level::Safe;
		std::vector<Edit> edits;
		/// Lines whose cost the move can change. It cannot gain more than they cost.
		std::vector<int> lines;
		/// The code it is about, for a reader.
		std::string before;
		std::string after;
		std::vector<std::string> assumptions;

		int line() const { return lines.empty() ? 0 : lines.front(); }
		/// The same for the same change in two versions of a source.
		std::string key() const { return rule + "\n" + before + "\n" + after; }
	};

	/// A pattern that a solution of the catalog, or a decision of the reader, handles better than an edit.
	struct Hint {
		int line = 0;
		int lastLine = 0;
		/// Id in solutions/, or empty.
		std::string solution;
		std::string advice;
	};

	/// Every legal move of \p Source up to \p Most. New locals take no name that appears in \p Around, the code that will run after the source.
	std::vector<Move> findMoves(const std::string &Source, Level Most, std::string_view Around);

	std::vector<Hint> findHints(const std::string &Source);

	std::string applyMove(const std::string &Source, const Move &M);

	/// What is wrong with the syntax of \p Source ("line 3: ..."), or an empty string.
	std::string syntaxError(const std::string &Source);

	bool isExpression(const std::string &Text);

	bool endsInReturn(const std::string &Source);

	/// \p Source followed by the workload \p Run, in one chunk. A module's locals are out of reach after its return, so such a source becomes a function called in place whose result is the local `module`; it opens on the source's first line, which keeps the line numbers. \p RunOffset receives the line before the workload's first.
	std::string joinWorkload(std::string Source, const std::string &Run, int &RunOffset);
} // namespace lms
