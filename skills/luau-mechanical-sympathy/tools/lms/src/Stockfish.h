//===--- Stockfish.h - Search for a faster program --------------*- C++ -*-===//
// Part of luau-mechanical-sympathy (lms)
//===----------------------------------------------------------------------===//

#pragma once

#include "Model.h"
#include "Rewrite.h"

#include <string>
#include <utility>
#include <vector>

namespace lms {
	struct Alternative {
		std::string find;
		std::vector<std::string> options;
	};

	struct SearchOptions {
		Level level = Level::Balanced;
		int budget = 300;
		double seconds = 30.0;
		std::string run;
		std::string name = "code";
		std::vector<Alternative> alternatives;
	};

	struct Change {
		std::vector<Move> moves;
		double before = 0;
		double after = 0;
		double confidence = 0;
	};

	struct Rejection {
		Move move;
		std::string reason;
		std::string detail;
	};

	struct SearchResult {
		std::string source;
		std::vector<Change> changes;
		std::vector<Rejection> rejections;
		std::vector<Hint> hints;
		double before = 0;
		double after = 0;
		double confidence = 0.5;
		bool complete = false;
		int evaluations = 0;
		double seconds = 0;
		size_t compared = 0;
		std::vector<std::string> warnings;
	};
	SearchResult searchFaster(const Model &M, const std::string &Source, const SearchOptions &Options);

	struct Attempt {
		std::vector<int> choice;
		double ns = 0;
		double confidence = 0.5;
		bool isSame = false;
		std::string difference;
	};

	struct AttemptResult {
		double source = 0;
		std::vector<Attempt> attempts;
		size_t combinations = 0;
		size_t compared = 0;
		std::vector<std::string> warnings;
	};

	AttemptResult tryAlternatives(const Model &M, const std::string &Source, const SearchOptions &Options);

	struct Question {
		std::vector<std::string> options;
		std::vector<std::pair<std::string, std::string>> inputs;
		std::string setup;
	};

	struct OptionAnswer {
		std::string option;
		double ns = 0;
		bool isSameOnOrdinary = true;
		bool isSameOnEdges = true;
		std::vector<std::string> differences;
		std::string error;
	};

	std::vector<OptionAnswer> answerQuestion(const Model &M, const Question &Q);
	std::string unifiedDiff(const std::string &Before, const std::string &After);
} // namespace lms