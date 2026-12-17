//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "McpTools.h"

#include "Anchors.h"
#include "Embedded.h"
#include "Model.h"
#include "Provenance.h"
#include "Remote.h"
#include "Report.h"
#include "Runtime.h"
#include "Score.h"
#include "Solutions.h"
#include "Static.h"
#include "Stockfish.h"
#include "Verdict.h"

#include "lobject.h"

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace fs = std::filesystem;

namespace lms {
	namespace {
		using json::Value;

		constexpr double kMaxSeconds = 10.0;
		constexpr size_t kMaxBytes = size_t(1) << 30;
		constexpr size_t kFullListing = 250;

		constexpr const char *kTools = R"json([
	{
		"name": "lms_score",
		"title": "Cost of each line",
		"description": "Predicts what Luau code costs in Roblox, line by line. Runs it in an instrumented VM and gives every line its cost per run in nanoseconds, how many times it ran and its share of the total, plus allocations, mispredicted branches, engine calls, and what the compiler did with each function (inlined or not). Use it on any function that runs per frame or over many items, before and after changing it.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"code": {"type": "string", "description": "Luau source. Give this or `path`."},
				"path": {"type": "string", "description": "Absolute path of a .luau file. It can require its neighbours with require(\"./Name\")."},
				"run": {
					"type": "string",
					"description": "Luau code that exercises the source with realistic data, placed after it in the same scope, so it sees the source's locals. When the source ends in `return` (a ModuleScript), its result is the local `module` here. Without a workload, functions that nobody calls get only a rough static estimate. Read varying values from a table: a literal argument lets the compiler fold it."
				},
				"calls": {"type": "number", "description": "How many calls of the code being judged the workload makes. The answer then has the cost per call. Default 1."}
			}
		},
		"outputSchema": {
			"type": "object",
			"properties": {
				"total_ns": {"type": "number", "description": "Everything that ran, workload included."},
				"vm_cycles": {"type": "number", "description": "The same in VM cycles; one is the cost of LOADNIL."},
				"calls": {"type": "number"},
				"ns_per_call": {"type": "number"},
				"frame_percent": {"type": "number", "description": "Share of a 60 Hz frame that one call takes."},
				"where": {"type": "object", "additionalProperties": {"type": "number"}, "description": "Percent of the total by kind of work."},
				"lines": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {
							"line": {"type": "string", "description": "Line of the source, \"run:N\" for the workload, \"File.luau:N\" for a required module."},
							"runs": {"type": "number"},
							"ns_per_run": {"type": "number"},
							"percent": {"type": "number", "description": "Share of the total."},
							"source": {"type": "string"}
						},
						"required": ["line", "runs", "ns_per_run", "percent", "source"]
					},
					"description": "The lines that ran, in order. Of a source over 250 lines, only those with at least 0.2% of the cost."
				},
				"notes": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {"line": {"type": "string"}, "kind": {"type": "string"}, "detail": {"type": "string"}, "ns": {"type": "number", "description": "In total."}},
						"required": ["line", "kind", "detail", "ns"]
					},
					"description": "What is worth a look, most expensive first."
				},
				"functions": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {
							"name": {"type": "string"},
							"line": {"type": "integer"},
							"state": {"type": "string", "enum": ["ran", "inlined", "never_ran"], "description": "\"never_ran\": the workload did not call it."},
							"compiler_cost": {
								"type": "integer",
								"description": "The compiler's own estimate, about one unit per instruction, 127 at most. A local function is inlined up to about 27. Absent when it captures variables or returns a varying number of values."
							},
							"saved_by_constant_arguments": {
								"type": "array",
								"items": {"type": "object", "properties": {"argument": {"type": "integer"}, "saved": {"type": "integer"}}, "required": ["argument", "saved"]}
							},
							"estimated_ns_per_call": {"type": "number", "description": "Only for never_ran: a static guess with 100 turns per loop."}
						},
						"required": ["name", "line", "state"]
					}
				},
				"warnings": {"type": "array", "items": {"type": "string"}}
			},
			"required": ["total_ns", "vm_cycles", "calls", "ns_per_call", "frame_percent", "where", "lines", "notes", "functions", "warnings"]
		},
		"annotations": {
			"readOnlyHint": true,
			"openWorldHint": false
		}
	},
	{
		"name": "lms_compare",
		"title": "Compare two versions",
		"description": "Predicts whether version A or B of some Luau code is faster in Roblox, with a confidence, and shows where the difference comes from. Both versions must do the same work; pass that work once in `run`. On a TIE, keep the more readable version.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"code_a": {"type": "string", "description": "Source of version A. Give this or `path_a`."},
				"code_b": {"type": "string", "description": "Source of version B. Give this or `path_b`."},
				"path_a": {"type": "string", "description": "Absolute path of version A."},
				"path_b": {"type": "string", "description": "Absolute path of version B."},
				"run": {"type": "string", "description": "The workload, appended to both versions (see `run` of lms_score)."},
				"calls": {"type": "number", "description": "Calls of the code being judged that the workload makes. Default 1."}
			}
		},
		"outputSchema": {
			"type": "object",
			"properties": {
				"verdict": {"type": "string", "enum": ["SIGNIFICANTLY_FASTER", "PROBABLY_FASTER", "TIE"]},
				"faster": {"type": "string", "enum": ["A", "B"], "description": "Absent on a TIE."},
				"difference_percent": {"type": "number"},
				"confidence_percent": {"type": "number"},
				"model_error_percent": {"type": "number"},
				"a": {
					"type": "object",
					"properties": {
						"total_ns": {"type": "number", "description": "Everything that ran, workload included."},
						"vm_cycles": {"type": "number", "description": "The same in VM cycles; one is the cost of LOADNIL."},
						"calls": {"type": "number"},
						"ns_per_call": {"type": "number"},
						"frame_percent": {"type": "number", "description": "Share of a 60 Hz frame that one call takes."},
						"where": {"type": "object", "additionalProperties": {"type": "number"}, "description": "Percent of the total by kind of work."},
						"lines": {
							"type": "array",
							"items": {
								"type": "object",
								"properties": {
									"line": {"type": "string", "description": "Line of the source, \"run:N\" for the workload, \"File.luau:N\" for a required module."},
									"runs": {"type": "number"},
									"ns_per_run": {"type": "number"},
									"percent": {"type": "number", "description": "Share of the total."},
									"source": {"type": "string"}
								},
								"required": ["line", "runs", "ns_per_run", "percent", "source"]
							},
							"description": "The most expensive lines."
						},
						"notes": {
							"type": "array",
							"items": {
								"type": "object",
								"properties": {"line": {"type": "string"}, "kind": {"type": "string"}, "detail": {"type": "string"}, "ns": {"type": "number", "description": "In total."}},
								"required": ["line", "kind", "detail", "ns"]
							}
						}
					},
					"required": ["total_ns", "vm_cycles", "calls", "ns_per_call", "frame_percent", "where", "lines", "notes"]
				},
				"b": {
					"type": "object",
					"properties": {
						"total_ns": {"type": "number", "description": "Everything that ran, workload included."},
						"vm_cycles": {"type": "number", "description": "The same in VM cycles; one is the cost of LOADNIL."},
						"calls": {"type": "number"},
						"ns_per_call": {"type": "number"},
						"frame_percent": {"type": "number", "description": "Share of a 60 Hz frame that one call takes."},
						"where": {"type": "object", "additionalProperties": {"type": "number"}, "description": "Percent of the total by kind of work."},
						"lines": {
							"type": "array",
							"items": {
								"type": "object",
								"properties": {
									"line": {"type": "string", "description": "Line of the source, \"run:N\" for the workload, \"File.luau:N\" for a required module."},
									"runs": {"type": "number"},
									"ns_per_run": {"type": "number"},
									"percent": {"type": "number", "description": "Share of the total."},
									"source": {"type": "string"}
								},
								"required": ["line", "runs", "ns_per_run", "percent", "source"]
							},
							"description": "The most expensive lines."
						},
						"notes": {
							"type": "array",
							"items": {
								"type": "object",
								"properties": {"line": {"type": "string"}, "kind": {"type": "string"}, "detail": {"type": "string"}, "ns": {"type": "number", "description": "In total."}},
								"required": ["line", "kind", "detail", "ns"]
							}
						}
					},
					"required": ["total_ns", "vm_cycles", "calls", "ns_per_call", "frame_percent", "where", "lines", "notes"]
				},
				"warnings": {"type": "array", "items": {"type": "string"}}
			},
			"required": ["verdict", "difference_percent", "confidence_percent", "model_error_percent", "a", "b", "warnings"]
		},
		"annotations": {
			"readOnlyHint": true,
			"openWorldHint": false
		}
	},
)json"
		// In pieces, since a compiler may refuse a literal over 16 KB.
		R"json(	{
		"name": "lms_static",
		"title": "Find slow patterns and leaks",
		"description": "Reads a file or a whole folder without running it and lists what is likely to be slow or to leak: work that grows with the square of the items, engine calls, allocations, remotes and waits in code that runs every frame, connections, threads and tables that only grow, data store mistakes and deprecated API. It follows calls from the signals (Heartbeat, PlayerAdded, remotes...) through functions and files to know how often each place runs, so each finding comes with its location, how it is reached and, when the price was measured, its cost per frame. Start here with code you do not know or cannot run, then use lms_score and lms_stockfish on the functions it lists as hot. It reports what the text shows, so read the code before changing it.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"path": {"type": "string", "description": "Absolute path of a file or a folder. Give the folder when there is one: calls are followed between files. Packages folders are skipped."},
				"code": {"type": "string", "description": "Luau source, when there is no file."},
				"items": {"type": "number", "description": "Items assumed in a loop whose length is not written in the code. Default 100. Give the real size when you know it: the costs and the levels follow it."},
				"level": {"type": "string", "enum": ["error", "warning", "info"], "description": "The least to report. error: wrong or grows without limit; warning (default): costly where it runs; info: small, or only sometimes true."},
				"only": {"type": "array", "items": {"type": "string"}, "description": "Only these rules or categories: complexity, engine, frame, network, memory, api, compiler."},
				"skip": {"type": "array", "items": {"type": "string"}, "description": "Rules or categories to leave out."},
				"top": {"type": "number", "description": "Findings to show in the text. Default 30."}
			}
		},
		"outputSchema": {
			"type": "object",
			"properties": {
				"files": {"type": "integer"},
				"lines": {"type": "integer"},
				"functions": {"type": "integer"},
				"items": {"type": "number"},
				"lower_level": {"type": "integer", "description": "Findings below `level`, not listed."},
				"ignored": {"type": "integer", "description": "Findings silenced by `-- lms-ignore: rule` comments."},
				"unread": {"type": "array", "items": {"type": "string"}, "description": "Files with syntax errors."},
				"findings": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {
							"rule": {"type": "string"},
							"severity": {"type": "string", "enum": ["error", "warning", "info"]},
							"file": {"type": "string"},
							"line": {"type": "integer"},
							"column": {"type": "integer"},
							"message": {"type": "string"},
							"runs": {"type": "string", "description": "How often this place runs."},
							"loops": {"type": "integer", "description": "Loops of unknown length around it, callers included."},
							"ns_each_run": {"type": "number", "description": "Cost of one run of its handler, loops included. Absent when the price was not measured."},
							"frame_percent": {"type": "number", "description": "Share of a 60 Hz frame, for code that runs every frame."},
							"path": {"type": "string", "description": "How it is reached: the signal, then the functions."}
						},
						"required": ["rule", "severity", "file", "line", "column", "message", "runs", "loops"]
					}
				},
				"rules": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {"rule": {"type": "string"}, "category": {"type": "string"}, "why": {"type": "string"}, "fix": {"type": "string"}, "next": {"type": "string", "description": "The tool that helps with it."}},
						"required": ["rule", "category", "why", "fix"]
					}
				},
				"hot": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {"name": {"type": "string"}, "file": {"type": "string"}, "line": {"type": "integer"}, "path": {"type": "string"}},
						"required": ["name", "file", "line", "path"]
					},
					"description": "Functions that run every frame, the most repeated first."
				}
			},
			"required": ["files", "lines", "functions", "items", "lower_level", "ignored", "unread", "findings", "rules", "hot"]
		},
		"annotations": {
			"readOnlyHint": true,
			"openWorldHint": false
		}
	},
)json"
		R"json(	{
		"name": "lms_stockfish",
		"title": "Search for faster rewrites",
		"description": "Searches for a faster version of some Luau code the way a chess engine searches for a move: it tries small rewrites (hoisting, keeping repeated reads, counters in place of #t + 1, presizing, value loops, builtins, vector functions, your own alternatives), runs and prices each one, throws out those that change what the workload computes, and combines what pays until nothing in reach helps. One call is enough: searching its own result again changes nothing. Every change comes with its rule, cost before and after, confidence and assumptions. It never inlines, unrolls or changes the algorithm; it points at those places in `hints` for you to decide. Review the diff: the assumptions are yours to confirm.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"code": {"type": "string", "description": "Luau source. Give this or `path`."},
				"path": {"type": "string", "description": "Absolute path of a .luau file. The file is not written to."},
				"run": {"type": "string", "description": "Luau code that exercises the source with realistic data, as in lms_score. A rewrite is kept only when everything this prints and every top-level local it leaves has the same value, so let it print or keep what the code computes, and cover the odd cases."},
				"calls": {"type": "number", "description": "How many calls of the code being judged the workload makes; costs are then per call. Default 1."},
				"level": {"type": "string", "enum": ["safe", "balanced", "aggressive"], "description": "safe: the same result for every input, proved from the source. balanced (default): the same while the listed assumptions hold. aggressive: may also change the last digits of a number or the order of tests."},
				"alternatives": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {"find": {"type": "string", "description": "Text of the source, exactly as written. Every occurrence is replaced."}, "options": {"type": "array", "items": {"type": "string"}}},
						"required": ["find", "options"]
					},
					"description": "Rewrites of your own to search along with the built-in ones."
				},
				"budget": {"type": "integer", "description": "Programs to run at most. Default 300."},
				"time": {"type": "number", "description": "Seconds to search at most. Default 30."},
				"full": {"type": "boolean", "description": "Also return the whole rewritten source, not only the diff."}
			}
		},
		"outputSchema": {
			"type": "object",
			"properties": {
				"changed": {"type": "boolean"},
				"complete": {"type": "boolean", "description": "Nothing in reach improves the result. False when the budget or the time ended first; calling again with the new code continues from there."},
				"before_ns": {"type": "number", "description": "Per call."},
				"after_ns": {"type": "number"},
				"faster_percent": {"type": "number", "description": "How much longer the original takes."},
				"confidence_percent": {"type": "number", "description": "That the result is faster in Roblox."},
				"changes": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {
							"rule": {"type": "string"},
							"line": {"type": "integer", "description": "In the source as it was when the change was made."},
							"before": {"type": "string"},
							"after": {"type": "string"},
							"level": {"type": "string", "enum": ["safe", "balanced", "aggressive", "unproven"], "description": "unproven: one of your `alternatives`, checked only on this workload."},
							"assumptions": {"type": "array", "items": {"type": "string"}, "description": "What has to be true for the change to be correct. Undo it if one is not."},
							"before_cost_ns": {"type": "number", "description": "Per call, of the whole run before this change."},
							"after_cost_ns": {"type": "number"},
							"confidence_percent": {"type": "number", "description": "That this change alone saves time."}
						},
						"required": ["rule", "line", "before", "after", "level", "assumptions", "before_cost_ns", "after_cost_ns", "confidence_percent"]
					},
					"description": "In the order they were made. Neighbours with the same costs only pay together."
				},
				"diff": {"type": "string", "description": "All changes as a unified diff of the source."},
				"code": {"type": "string", "description": "With `full`."},
				"rejected": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {"rule": {"type": "string"}, "line": {"type": "integer"}, "before": {"type": "string"}, "after": {"type": "string"}, "reason": {"type": "string"}},
						"required": ["rule", "line", "before", "after", "reason"]
					},
					"description": "What was tried on the hottest lines and not kept."
				},
				"hints": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {"line": {"type": "integer"}, "solution": {"type": "string", "description": "An id for lms_solutions."}, "advice": {"type": "string"}},
						"required": ["line", "advice"]
					},
					"description": "Larger changes that are yours to decide."
				},
				"evaluations": {"type": "integer"},
				"seconds": {"type": "number"},
				"compared_values": {"type": "integer", "description": "Values of the workload's final state that every kept change had to reproduce."},
				"warnings": {"type": "array", "items": {"type": "string"}}
			},
			"required": ["changed", "complete", "before_ns", "after_ns", "faster_percent", "confidence_percent", "changes", "diff", "rejected", "hints", "evaluations", "seconds", "compared_values", "warnings"]
		},
		"annotations": {
			"readOnlyHint": true,
			"openWorldHint": false
		}
	},
	{
		"name": "lms_try",
		"title": "Try every alternative at once",
		"description": "Answers \"which of these is faster, and do they give the same result?\" for many alternatives in one call. `questions` compares ways to write one expression on sample inputs, such as math.floor(x), x // 1 and x - x % 1, with the cost of each and the inputs where they differ. `alternatives` runs every combination of your options inside real code under its workload and ranks them. Put all your doubts in a single call.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"questions": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {
							"options": {"type": "array", "items": {"type": "string"}, "description": "Expressions, or statements that end in `return`. The first is the reference for the results."},
							"inputs": {
								"type": "object",
								"additionalProperties": {"type": "string"},
								"description": "The variables the options use and what they hold: number, positive, integer, index (1 to 256), unit (0 to 1), string, vector, boolean, or Luau code for an array of values such as {\"Walk\", \"Run\"}."
							},
							"setup": {"type": "string", "description": "Luau code in front of the loop: helpers, tables."}
						},
						"required": ["options"]
					}
				},
				"code": {"type": "string", "description": "Luau source for `alternatives`. Give this or `path`."},
				"path": {"type": "string", "description": "Absolute path of a .luau file."},
				"run": {"type": "string", "description": "Luau code that exercises the source, as in lms_score. What it prints and the top-level locals it leaves tell whether an option changes the result."},
				"calls": {"type": "number", "description": "How many calls of the code being judged the workload makes. Default 1."},
				"alternatives": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {"find": {"type": "string", "description": "Text of the source, exactly as written. Every occurrence is replaced."}, "options": {"type": "array", "items": {"type": "string"}}},
						"required": ["find", "options"]
					}
				},
				"budget": {"type": "integer", "description": "Combinations to run at most, the most promising first. Default 300."},
				"time": {"type": "number", "description": "Seconds at most. Default 30."}
			}
		},
		"outputSchema": {
			"type": "object",
			"properties": {
				"questions": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {
							"fastest": {"type": "string", "description": "The cheapest option with the same results as the first."},
							"options": {
								"type": "array",
								"items": {
									"type": "object",
									"properties": {
										"option": {"type": "string"},
										"ns": {"type": "number", "description": "Of one evaluation in a loop, over an empty one."},
										"same": {"type": "string", "enum": ["always", "ordinary_values", "no", "fails"], "description": "ordinary_values: only edge cases such as -0, NaN, infinity or huge numbers differ."},
										"differences": {"type": "array", "items": {"type": "string"}}
									},
									"required": ["option", "same"]
								}
							}
						},
						"required": ["options"]
					}
				},
				"source_ns": {"type": "number", "description": "Per call, of the code as it is."},
				"attempts": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {
							"replace": {"type": "array", "items": {"type": "object", "properties": {"find": {"type": "string"}, "with": {"type": "string"}}, "required": ["find", "with"]}},
							"ns": {"type": "number"},
							"cost_percent": {"type": "number", "description": "Against the source: -20 is a fifth cheaper."},
							"confidence_percent": {"type": "number", "description": "That the sign of that difference is right."},
							"same_result": {"type": "boolean"},
							"difference": {"type": "string"}
						},
						"required": ["replace", "same_result"]
					},
					"description": "Cheapest first, at most 20; those that change the result come last."
				},
				"combinations": {"type": "integer"},
				"compared_values": {"type": "integer"},
				"warnings": {"type": "array", "items": {"type": "string"}}
			},
			"required": ["warnings"]
		},
		"annotations": {
			"readOnlyHint": true,
			"openWorldHint": false
		}
	},
)json"
		R"json(	{
		"name": "lms_compiler",
		"title": "What the Luau compiler did",
		"description": "Compiles Luau code as Roblox does (optimization level 2) and shows the compiler's own cost model at work: the cost it gives each function and how much a constant argument takes off, which calls were inlined, which loops were unrolled, which calls became builtins, and why not. With `bytecode`, also the instructions of each line.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"code": {"type": "string", "description": "Luau source. Give this or `path`."},
				"path": {"type": "string", "description": "Absolute path of a .luau file."},
				"bytecode": {"type": "boolean", "description": "Include the bytecode. Default false."},
				"first_line": {"type": "integer", "description": "First line of the bytecode to show."},
				"last_line": {"type": "integer", "description": "Last line of the bytecode to show."}
			}
		},
		"outputSchema": {
			"type": "object",
			"properties": {
				"functions": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {
							"name": {"type": "string"},
							"line": {"type": "integer"},
							"compiler_cost": {
								"type": "integer",
								"description": "The compiler's own estimate, about one unit per instruction, 127 at most. A local function is inlined up to about 27. Absent when it captures variables or returns a varying number of values."
							},
							"saved_by_constant_arguments": {
								"type": "array",
								"items": {"type": "object", "properties": {"argument": {"type": "integer"}, "saved": {"type": "integer"}}, "required": ["argument", "saved"]}
							}
						},
						"required": ["name", "line"]
					}
				},
				"remarks": {
					"type": "array",
					"items": {
						"type": "object",
						"properties": {"line": {"type": "integer"}, "remark": {"type": "string"}, "source": {"type": "string"}},
						"required": ["line", "remark", "source"]
					}
				},
				"bytecode": {"type": "string"}
			},
			"required": ["functions", "remarks"]
		},
		"annotations": {
			"readOnlyHint": true,
			"openWorldHint": false
		}
	},
	{
		"name": "lms_solutions",
		"title": "Tested solutions",
		"description": "Short tested Luau functions for common performance problems, to copy into the script that calls them: spatial queries, activity lists, springs, signed distances, time slicing, priority queues, network snapshots, packed directions, EditableMesh batching, jointed parts, interactive grass. Search with `query`, then read one with `id`: when to use it, when to avoid it, what it costs, an example and the code.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"query": {"type": "string", "description": "Words to look for. Empty lists every solution."},
				"id": {"type": "string", "description": "Return this solution instead of searching."},
				"part": {"type": "string", "enum": ["all", "doc", "code"], "description": "With `id`: the explanation with an example, the code, or both. Default all."}
			}
		},
		"annotations": {
			"readOnlyHint": true,
			"openWorldHint": false
		}
	},
	{
		"name": "lms_reference",
		"title": "Measured facts",
		"description": "The skill's documents, with numbers measured in Roblox Studio: costs (opcodes, engine API, strings, runtime penalties), vm, cpu, data (layout, allocation), roblox (engine API), time (frame budgets), spatial, simulation, numeric, encoding, optimizing, guide (how to work). Without arguments, lists the topics. With `find`, returns only the lines that match, for example find=\"Position\" for the price of reading it.",
		"inputSchema": {
			"type": "object",
			"properties": {
				"topic": {"type": "string", "description": "A topic from the list, such as \"vm\"."},
				"find": {"type": "string", "description": "Text to look for, ignoring case, in `topic` or in every topic."}
			}
		},
		"annotations": {
			"readOnlyHint": true,
			"openWorldHint": false
		}
	}
])json";

		//===----------------------------------------------------------------------===//
		// Arguments
		//===----------------------------------------------------------------------===//

		std::string textOf(const Value &Args, std::string_view Key) {
			const Value *V = Args.find(Key);
			if (!V || V->kind == Value::Kind::Null) return {};
			if (V->kind != Value::Kind::String) throw std::runtime_error("`" + std::string(Key) + "` must be a string");
			return V->string;
		}

		double numberOf(const Value &Args, std::string_view Key, double Fallback) {
			const Value *V = Args.find(Key);
			if (!V || V->kind == Value::Kind::Null) return Fallback;
			if (!V->isNumber()) throw std::runtime_error("`" + std::string(Key) + "` must be a number");
			return V->number;
		}

		std::string readFile(const fs::path &Path) {
			std::ifstream In(Path, std::ios::binary);
			if (!In) throw std::runtime_error("cannot read " + Path.string());
			std::stringstream Buf;
			Buf << In.rdbuf();
			return Buf.str();
		}

		std::vector<std::string> splitLines(const std::string &Text) {
			std::vector<std::string> Lines;
			std::stringstream In(Text);
			for (std::string Line; std::getline(In, Line);) {
				if (!Line.empty() && Line.back() == '\r') Line.pop_back();
				Lines.push_back(Line);
			}
			return Lines;
		}

		struct Program {
			std::string name;
			std::string text;
			std::vector<std::string> lines;
			int sourceLines = 0;
			int runOffset = 0;
			bool hasRun = false;
		};

		Program readProgram(const Value &Args, const std::string &Suffix) {
			std::string Code = textOf(Args, "code" + Suffix), Path = textOf(Args, "path" + Suffix);
			if (Code.empty() == Path.empty()) throw std::runtime_error("give either `code" + Suffix + "` or `path" + Suffix + "`");
			Program P;
			P.name = Path.empty() ? "code" + Suffix : Path;
			if (!Path.empty())
				Code = readFile(fs::u8path(Path));
			if (Code.empty() || Code.back() != '\n')
				Code += '\n';
			P.text = Code;
			P.lines = splitLines(Code);
			P.sourceLines = P.runOffset = int(P.lines.size());
			std::string Run = textOf(Args, "run");
			P.hasRun = !Run.empty();
			P.text = joinWorkload(Code, Run, P.runOffset);
			P.lines.resize(size_t(P.runOffset));
			for (std::string &Line : splitLines(Run))
				P.lines.push_back(std::move(Line));
			return P;
		}

		//===----------------------------------------------------------------------===//
		// Running and pricing
		//===----------------------------------------------------------------------===//

		struct Priced {
			Program program;
			std::unique_ptr<Runtime> runtime;
			TraceMap traced;
			Score score;
			std::map<int, double> runs;
		};

		Priced price(const Model &M, Program P) {
			Priced Out;
			Out.program = std::move(P);
			RuntimeOptions Options;
			Options.maxSeconds = kMaxSeconds;
			Options.maxBytes = kMaxBytes;
			Out.runtime = std::make_unique<Runtime>(Options, embeddedMock());
			Out.runtime->load(Out.program.text, Out.program.name);
			Out.traced = Out.runtime->run();
			Out.score = score(M, Out.runtime->functions(), Out.traced, ScoreOptions());
			for (const Function &F : Out.runtime->functions()) {
				auto It = Out.traced.find(F.proto);
				if (It == Out.traced.end()) continue;
				std::map<int, double> Most;
				for (const Instr &I : F.code)
					Most[I.line] = std::max(Most[I.line], It->second[size_t(I.pc)].count);
				for (auto [Line, Count] : Most)
					if (Count > 0) Out.runs[Line] += Count;
			}
			return Out;
		}

		double runsOf(const Priced &P, int Line) {
			auto It = P.runs.find(Line);
			return It == P.runs.end() ? 0.0 : It->second;
		}

		std::string lineName(const Priced &P, int Line) {
			if (Line >= kModuleLineStride) {
				size_t Index = size_t(Line / kModuleLineStride) - 1;
				if (Index < P.runtime->modules().size()) return P.runtime->modules()[Index].name + ":" + std::to_string(Line % kModuleLineStride);
			}
			if (P.program.hasRun && Line > P.program.runOffset) return "run:" + std::to_string(Line - P.program.runOffset);
			return std::to_string(Line);
		}

		std::string sourceOf(const Priced &P, int Line) {
			const std::vector<std::string> *Lines = &P.program.lines;
			if (Line >= kModuleLineStride) {
				size_t Index = size_t(Line / kModuleLineStride) - 1;
				if (Index >= P.runtime->modules().size()) return {};
				Lines = &P.runtime->modules()[Index].lines;
				Line %= kModuleLineStride;
			}
			return Line > 0 && size_t(Line) <= Lines->size() ? (*Lines)[size_t(Line) - 1] : std::string();
		}

		std::string header(const Priced &P, double Calls) {
			double Each = P.score.ns / Calls;
			std::string Out = "total " + formatTime(P.score.ns);
			if (Calls != 1.0)
				Out += format(", %s per call over %g calls", formatTime(Each).c_str(), Calls);
			return Out + format(" = %.3g%% of a 60 Hz frame%s\n", 100 * Each / (1e9 / 60), Calls != 1.0 ? " per call" : "");
		}

		const char *plainName(Category C) {
			switch (C) {
			case Category::VmIssue: return "instructions";
			case Category::VmStall: return "waiting for earlier results";
			case Category::Alloc: return "allocation and GC";
			case Category::Calls: return "calls";
			case Category::RobloxApi: return "engine API";
			case Category::Branch: return "mispredicted branches";
			case Category::Index: return "slow table lookups";
			case Category::Strings: return "building strings";
			default: return categoryName(C);
			}
		}
		
		double percent(const Score &S, double Ns) { return S.ns > 0 ? 100 * Ns / S.ns : 0.0; }

		std::vector<std::pair<double, Category>> sortedCategories(const Score &S) {
			std::vector<std::pair<double, Category>> Parts;
			for (size_t C = 0; C < kCategoryCount; ++C)
				if (S.categories[C] > 0.005 * S.ns)
					Parts.emplace_back(S.categories[C], Category(C));
			std::sort(Parts.rbegin(), Parts.rend());
			return Parts;
		}

		std::string breakdown(const Score &S) {
			std::string Out;
			for (auto [Ns, C] : sortedCategories(S))
				Out += format("%s%s %.0f%%", Out.empty() ? "where it goes: " : ", ", plainName(C), percent(S, Ns));
			return Out.empty() ? Out : Out + "\n";
		}

		double costOf(const Priced &P, int Line) {
			auto It = P.score.lines.find(Line);
			return It == P.score.lines.end() ? 0.0 : It->second;
		}

		std::string trimmed(const std::string &S) {
			size_t Begin = S.find_first_not_of(" \t");
			return Begin == std::string::npos ? "" : S.substr(Begin, S.find_last_not_of(" \t") + 1 - Begin);
		}

		std::vector<int> moduleLines(const Priced &P) {
			std::vector<std::pair<double, int>> Found;
			for (auto [Line, Ns] : P.score.lines)
				if (Line >= kModuleLineStride && Ns >= 0.005 * P.score.ns) Found.emplace_back(Ns, Line);
			std::sort(Found.rbegin(), Found.rend());
			std::vector<int> Out;
			for (size_t I = 0; I < std::min<size_t>(Found.size(), 20); ++I)
				Out.push_back(Found[I].second);
			return Out;
		}

		std::string listing(const Priced &P) {
			bool Full = P.program.lines.size() <= kFullListing;
			std::string Out = "    ns/run       runs  share  line\n";
			auto Cost = [&](int Line) { return std::max(costOf(P, Line), 0.0); };
			auto Row = [&](int Line) {
				double Count = runsOf(P, Line);
				Out += Count > 0 ? format("%10.1f %10.0f %5.1f%%", Cost(Line) / Count, Count, percent(P.score, Cost(Line))) : std::string(28, ' ');
				Out += "  " + lineName(P, Line) + " | " + sourceOf(P, Line) + "\n";
			};
			int Last = 0;
			for (int Line = 1; size_t(Line) <= P.program.lines.size(); ++Line) {
				if (Line > P.program.sourceLines && Line <= P.program.runOffset)
					continue;
				if (!Full && Cost(Line) < 0.002 * P.score.ns)
					continue;
				if (!Full && Line != Last + 1)
					Out += "  ...\n";
				Row(Last = Line);
			}
			std::vector<int> Outside = moduleLines(P);
			if (!Outside.empty())
				Out += "\nin required modules, most expensive first:\n";
			for (int Line : Outside)
				Row(Line);
			return Out;
		}

		std::vector<Flag> worthALook(const Priced &P, size_t Most) {
			std::vector<Flag> Out;
			for (const Flag &F : P.score.flags) {
				auto Same = std::find_if(Out.begin(), Out.end(), [&](const Flag &O) { return O.line == F.line && O.kind == F.kind && O.op == F.op && O.detail == F.detail; });
				if (Same == Out.end())
					Out.push_back(F);
				else Same->ns += F.ns;
			}
			std::stable_sort(Out.begin(), Out.end(), [](const Flag &A, const Flag &B) { return A.ns > B.ns; });
			Out.erase(std::find_if(Out.begin(), Out.end(), [&](const Flag &F) { return F.ns < 0.005 * P.score.ns; }), Out.end());
			if (Out.size() > Most) Out.resize(Most);
			return Out;
		}

		std::string flagList(const Priced &P, size_t Most) {
			std::string Out;
			for (const Flag &F : worthALook(P, Most))
				Out += "  line " + lineName(P, F.line) + ", " + F.kind + ": " + F.op + " " + F.detail + " (" + formatTime(F.ns) + " in total)\n";
			return Out.empty() ? Out : "worth a look:\n" + Out;
		}

		//===----------------------------------------------------------------------===//
		// The same as JSON
		//===----------------------------------------------------------------------===//

		Value number(double N) { return Value::makeNumber(std::strtod(format("%.4g", N).c_str(), nullptr)); }
		Value text(std::string S) { return Value::makeString(std::move(S)); }
		Value lineJson(const Priced &P, int Line) {
			double Count = runsOf(P, Line), Ns = std::max(costOf(P, Line), 0.0);
			Value Row = Value::makeObject();
			Row.set("line", text(lineName(P, Line)));
			Row.set("runs", Value::makeNumber(Count));
			Row.set("ns_per_run", number(Ns / std::max(Count, 1.0)));
			Row.set("percent", number(percent(P.score, Ns)));
			Row.set("source", text(trimmed(sourceOf(P, Line))));
			return Row;
		}
		Value linesJson(const Priced &P) {
			Value Out = Value::makeArray();
			bool Full = P.program.lines.size() <= kFullListing;
			for (int Line = 1; size_t(Line) <= P.program.lines.size(); ++Line)
				if (runsOf(P, Line) > 0 && (Full || costOf(P, Line) >= 0.002 * P.score.ns)) Out.push(lineJson(P, Line));
			for (int Line : moduleLines(P)) Out.push(lineJson(P, Line));
			return Out;
		}
		Value totalsJson(const Model &M, const Priced &P, double Calls) {
			Value Out = Value::makeObject();
			Out.set("total_ns", number(P.score.ns));
			Out.set("vm_cycles", number(P.score.ns / M.unitNs));
			Out.set("calls", Value::makeNumber(Calls));
			Out.set("ns_per_call", number(P.score.ns / Calls));
			Out.set("frame_percent", number(100 * P.score.ns / Calls / (1e9 / 60)));
			Value Where = Value::makeObject();
			for (auto [Ns, C] : sortedCategories(P.score)) Where.set(plainName(C), number(percent(P.score, Ns)));
			Out.set("where", Where);
			return Out;
		}
		Value notesJson(const Priced &P, size_t Most) {
			Value Out = Value::makeArray();
			for (const Flag &F : worthALook(P, Most)) {
				Value Row = Value::makeObject();
				Row.set("line", text(lineName(P, F.line)));
				Row.set("kind", text(F.kind));
				Row.set("detail", text(F.op + " " + F.detail));
				Row.set("ns", number(F.ns));
				Out.push(Row);
			}
			return Out;
		}
		Value warningsJson(const Model &M) {
			Value Out = Value::makeArray();
			for (const std::string &W : provenanceWarnings(M))
				Out.push(text(W));
			return Out;
		}

		//===----------------------------------------------------------------------===//
		// Compiler Cost Model
		//===----------------------------------------------------------------------===//

		int compilerCost(const Proto *P) { return int(P->cost & 0x7f); }

		std::vector<std::pair<int, int>> constantSavings(const Proto *P) {
			std::vector<std::pair<int, int>> Out;
			for (int Argument = 1; P->cost && Argument <= std::min(int(P->numparams), 7); ++Argument)
				if (int Saved = int((P->cost >> (8 * Argument)) & 0x7f)) Out.emplace_back(Argument, Saved);
			return Out;
		}

		std::string compilerCostText(const Proto *P) {
			if (P->cost == 0) return "";
			std::string Savings;
			for (auto [Argument, Saved] : constantSavings(P))
				Savings += format("%s-%d if argument %d is constant", Savings.empty() ? " (" : ", ", Saved, Argument);
			return (compilerCost(P) == 0x7f ? "127 or more" : std::to_string(compilerCost(P))) + (Savings.empty() ? "" : Savings + ")");
		}
		
		Value functionJson(const Function &F) {
			Value Out = Value::makeObject();
			Out.set("name", text(F.name.empty() ? "anonymous function" : F.name));
			Out.set("line", Value::makeNumber(F.lineDefined));
			if (F.proto->cost == 0) return Out;
			Out.set("compiler_cost", Value::makeNumber(compilerCost(F.proto)));
			std::vector<std::pair<int, int>> Savings = constantSavings(F.proto);
			if (Savings.empty()) return Out;
			Value &List = Out.set("saved_by_constant_arguments", Value::makeArray());
			for (auto [Argument, Saved] : Savings) {
				Value &Row = List.push(Value::makeObject());
				Row.set("argument", Value::makeNumber(Argument));
				Row.set("saved", Value::makeNumber(Saved));
			}
			return Out;
		}

		std::string functionName(const Function &F) {
			return (F.name.empty() ? "anonymous function" : F.name) + " (line " + std::to_string(F.lineDefined) + ")";
		}

		struct FunctionState {
			const Function *function;
			const char *state;
			double estimateNs = 0.0;
		};

		std::vector<FunctionState> functionStates(const Model &M, const Priced &P) {
			std::vector<FunctionState> Out;
			bool IsMain = true;
			for (const Function &F : P.runtime->functions()) {
				if (std::exchange(IsMain, false) || F.lineDefined > P.program.sourceLines)
					continue;
				if (P.program.runOffset > P.program.sourceLines && F.lineDefined == 1 && F.name.empty())
					continue;
				if (P.traced.count(F.proto) > 0) {
					Out.push_back({&F, "ran"});
				} else if (std::any_of(F.code.begin(), F.code.end(), [&](const Instr &I) { return I.line != F.lineDefined && runsOf(P, I.line) > 0; })) {
					Out.push_back({&F, "inlined"});
				} else {
					TraceMap Guess;
					Guess[F.proto] = staticSites(F, ScoreOptions().trip);
					Out.push_back({&F, "never_ran", score(M, {F}, Guess, ScoreOptions()).ns});
				}
			}
			return Out;
		}

		std::string functionList(const std::vector<FunctionState> &Functions) {
			std::string Out, Idle;
			for (const FunctionState &S : Functions) {
				std::string Cost = compilerCostText(S.function->proto), State = S.state;
				if (State == "never_ran")
					Idle += "  " + functionName(*S.function) + ": about " + formatTime(S.estimateNs) + " per call if every loop runs 100 times\n";
				else if (State == "inlined" || !Cost.empty())
					Out += "  " + functionName(*S.function) + ":" + (State == "inlined" ? " inlined in its callers" : "") + (State == "inlined" && !Cost.empty() ? "," : "") + (Cost.empty() ? "" : " compiler cost " + Cost) + "\n";
			}
			if (!Out.empty())
				Out = "functions (the compiler inlines a local function up to a cost of about 27, more when constant arguments make it cheaper):\n" + Out;
			if (!Idle.empty())
				Out += "never ran, so these are static estimates; pass a workload in `run` that calls them:\n" + Idle;
			return Out;
		}

		Value functionsJson(const std::vector<FunctionState> &Functions) {
			Value Out = Value::makeArray();
			for (const FunctionState &S : Functions) {
				Value Row = functionJson(*S.function);
				Row.set("state", text(S.state));
				if (S.estimateNs > 0)
					Row.set("estimated_ns_per_call", number(S.estimateNs));
				Out.push(Row);
			}
			return Out;
		}

		std::string provenance(const Model &M) {
			std::string Out;
			for (const std::string &W : provenanceWarnings(M))
				Out += "warning: " + W + "\n";
			return Out;
		}

		Model loadModel() {
			Model M = Model::load(embeddedModel(), AllocMode::Gc);
			applyLocalProfile(M);
			return M;
		}

		//===----------------------------------------------------------------------===//
		// Tools
		//===----------------------------------------------------------------------===//

		double callsOf(const Value &Args) {
			double Calls = numberOf(Args, "calls", 1.0);
			if (!(Calls > 0))
				throw std::runtime_error("`calls` must be positive");
			return Calls;
		}

		ToolResult scoreTool(const Value &Args) {
			double Calls = callsOf(Args);
			Model M = loadModel();
			Priced P = price(M, readProgram(Args, ""));
			std::vector<FunctionState> Functions = functionStates(M, P);
			std::string Out = header(P, Calls) + breakdown(P.score) + "\n" + listing(P);
			for (const std::string &Part : {flagList(P, 12), functionList(Functions), provenance(M)})
				if (!Part.empty())
					Out += "\n" + Part;
			Value Data = totalsJson(M, P, Calls);
			Data.set("lines", linesJson(P));
			Data.set("notes", notesJson(P, 12));
			Data.set("functions", functionsJson(Functions));
			Data.set("warnings", warningsJson(M));
			return {Out, Data};
		}

		std::vector<int> topLines(const Priced &P) {
			std::vector<std::pair<double, int>> Found;
			for (auto [Line, Ns] : P.score.lines)
				if (Ns >= 0.02 * P.score.ns) Found.emplace_back(Ns, Line);
			std::sort(Found.rbegin(), Found.rend());
			std::vector<int> Out;
			for (size_t I = 0; I < std::min<size_t>(Found.size(), 8); ++I)
				Out.push_back(Found[I].second);
			return Out;
		}

		std::string versionText(const char *Name, const Priced &P, double Calls) {
			std::string Out = std::string(Name) + ": " + header(P, Calls) + breakdown(P.score);
			for (int Line : topLines(P)) {
				double Ns = costOf(P, Line), Count = std::max(runsOf(P, Line), 1.0);
				Out += format("  %5.1f%%  %.1f ns x %.0f  line ", percent(P.score, Ns), Ns / Count, Count) + lineName(P, Line) + ": " + trimmed(sourceOf(P, Line)) + "\n";
			}
			return Out + flagList(P, 5) + "\n";
		}

		Value versionJson(const Model &M, const Priced &P, double Calls) {
			Value Out = totalsJson(M, P, Calls);
			Value &Lines = Out.set("lines", Value::makeArray());
			for (int Line : topLines(P))
				Lines.push(lineJson(P, Line));
			Out.set("notes", notesJson(P, 5));
			return Out;
		}

		ToolResult compareTool(const Value &Args) {
			double Calls = callsOf(Args);
			Model M = loadModel();
			Priced A = price(M, readProgram(Args, "_a")), B = price(M, readProgram(Args, "_b"));
			Verdict V = compare(M, A.score, B.score);
			std::string Out = verdictText(V, "A", "B") + "\n" + versionText("A", A, Calls) + versionText("B", B, Calls);
			Value Warnings = warningsJson(M);
			if (!A.program.hasRun) {
				std::string Note = "No `run` was given, so this compares only what the two sources execute by themselves.";
				Out += Note + "\n";
				Warnings.push(text(Note));
			}
			Value Data = Value::makeObject();
			Data.set("verdict", text(V.label()));
			if (V.faster >= 0)
				Data.set("faster", text(V.faster == 0 ? "A" : "B"));
			Data.set("difference_percent", number(V.differencePct));
			Data.set("confidence_percent", number(100 * V.confidence));
			Data.set("model_error_percent", number(V.errorPct));
			Data.set("a", versionJson(M, A, Calls));
			Data.set("b", versionJson(M, B, Calls));
			Data.set("warnings", Warnings);
			return {Out + provenance(M), Data};
		}

		//===----------------------------------------------------------------------===//
		// Search
		//===----------------------------------------------------------------------===//

		std::vector<std::string> textsOf(const Value *List) {
			std::vector<std::string> Out;
			if (List)
				for (const Value &V : List->array)
					if (V.kind == Value::Kind::String)
						Out.push_back(V.string);
			return Out;
		}

		std::string readSearch(const Value &Args, SearchOptions &Options) {
			std::string Code = textOf(Args, "code"), Path = textOf(Args, "path");
			if (Code.empty() == Path.empty())
				throw std::runtime_error("give either `code` or `path`");
			if (!Path.empty()) {
				Code = readFile(fs::u8path(Path));
				Options.name = Path;
			}
			Code.erase(std::remove(Code.begin(), Code.end(), '\r'), Code.end());
			if (Code.empty() || Code.back() != '\n')
				Code += '\n';
			Options.run = textOf(Args, "run");
			if (std::string Level = textOf(Args, "level"); !Level.empty())
				Options.level = levelNamed(Level);
			Options.budget = int(numberOf(Args, "budget", Options.budget));
			Options.seconds = numberOf(Args, "time", Options.seconds);
			if (const Value *List = Args.find("alternatives"))
				for (const Value &A : List->array)
					Options.alternatives.push_back({textOf(A, "find"), textsOf(A.find("options"))});
			return Code;
		}

		Value list(const std::vector<std::string> &Texts) {
			Value Out = Value::makeArray();
			for (const std::string &T : Texts)
				Out.push(text(T));
			return Out;
		}

		std::string oneLine(std::string Text) {
			std::string Out;
			for (char C : Text)
				if (bool IsSpace = C == '\n' || C == '\t' || C == ' '; !IsSpace || (!Out.empty() && Out.back() != ' '))
					Out += IsSpace ? ' ' : C;
			return Out.size() > 100 ? Out.substr(0, 97) + "..." : Out;
		}

		std::string joined(const std::vector<std::string> &Parts, const char *Between) {
			std::string Out;
			for (const std::string &P : Parts)
				Out += (Out.empty() ? "" : Between) + P;
			return Out;
		}

		ToolResult stockfishTool(const Value &Args) {
			constexpr size_t kMostRejected = 8;
			double Calls = callsOf(Args);
			SearchOptions Options;
			std::string Source = readSearch(Args, Options);
			Model M = loadModel();
			SearchResult R = searchFaster(M, Source, Options);
			std::string Diff = unifiedDiff(Source, R.source);
			double Faster = R.after > 0 ? 100 * (R.before / R.after - 1) : 0;

			Value Data = Value::makeObject();
			Data.set("changed", Value::makeBool(!R.changes.empty()));
			Data.set("complete", Value::makeBool(R.complete));
			Data.set("before_ns", number(R.before / Calls));
			Data.set("after_ns", number(R.after / Calls));
			Data.set("faster_percent", number(Faster));
			Data.set("confidence_percent", number(100 * R.confidence));

			std::string Out;
			if (R.changes.empty())
				Out = format("nothing in reach makes it faster: %s%s\n", formatTime(R.before / Calls).c_str(), Calls != 1 ? " per call" : "");
			else
				Out = format("%s -> %s%s, %.1f%% faster (confidence %.0f%%)\n", formatTime(R.before / Calls).c_str(), formatTime(R.after / Calls).c_str(), Calls != 1 ? " per call" : "", Faster,
					100 * R.confidence);
			Out += format("%d programs run in %.1f s at level %s; %s\n", R.evaluations, R.seconds, levelName(Options.level),
				R.complete ? "nothing else in reach helps, so another search of the result would change nothing" : "the budget ended first: call again with the result to continue");
			if (R.compared)
				Out += format("every change kept the %zu values the workload leaves\n", R.compared);

			Value &Changes = Data.set("changes", Value::makeArray());
			if (!R.changes.empty())
				Out += "\nchanges, in order:\n";
			for (const Change &C : R.changes)
				for (const Move &Next : C.moves) {
					Value &Row = Changes.push(Value::makeObject());
					Row.set("rule", text(Next.rule));
					Row.set("line", Value::makeNumber(Next.line()));
					Row.set("before", text(Next.before));
					Row.set("after", text(Next.after));
					Row.set("level", text(Next.rule == "yours" ? "unproven" : levelName(Next.level)));
					Row.set("assumptions", list(Next.assumptions));
					Row.set("before_cost_ns", number(C.before / Calls));
					Row.set("after_cost_ns", number(C.after / Calls));
					Row.set("confidence_percent", number(100 * C.confidence));
					Out += format("  %s, line %d (%s): ", Next.rule.c_str(), Next.line(), Next.rule == "yours" ? "unproven" : levelName(Next.level)) + oneLine(Next.before) + "  ->  " + oneLine(Next.after) + "\n";
					bool IsLast = &Next == &C.moves.back();
					Out += IsLast ? format("    %s -> %s, confidence %.0f%%", formatTime(C.before / Calls).c_str(), formatTime(C.after / Calls).c_str(), 100 * C.confidence) : "    pays only with the next one";
					Out += (Next.assumptions.empty() ? "" : "; assumes " + joined(Next.assumptions, "; ")) + "\n";
				}
			Data.set("diff", text(Diff));
			if (!Diff.empty())
				Out += "\n" + Diff;
			if (const Value *Full = Args.find("full"); Full && Full->boolean) {
				Data.set("code", text(R.source));
				Out += "\n" + R.source;
			}

			Value &Rejected = Data.set("rejected", Value::makeArray());
			bool IsFirst = true;
			for (size_t I = 0, Own = 0; I < R.rejections.size() && I < kMostRejected + Own; ++I) {
				Own += R.rejections[I].move.rule == "yours";
				const Rejection &J = R.rejections[I];
				std::string Why = J.reason + (J.detail.empty() ? "" : ": " + J.detail);
				Value &Row = Rejected.push(Value::makeObject());
				Row.set("rule", text(J.move.rule));
				Row.set("line", Value::makeNumber(J.move.line()));
				Row.set("before", text(J.move.before));
				Row.set("after", text(J.move.after));
				Row.set("reason", text(Why));
				if (J.reason == "no gain" && J.move.rule != "yours")
					continue;
				Out += (std::exchange(IsFirst, false) ? "\ntried and not kept:\n" : "") + format("  %s, line %d: ", J.move.rule.c_str(), J.move.line()) + oneLine(J.move.before) + "  ->  " + oneLine(J.move.after) + "  (" + Why + ")\n";
			}

			Value &Hints = Data.set("hints", Value::makeArray());
			for (const Hint &H : R.hints) {
				Value &Row = Hints.push(Value::makeObject());
				Row.set("line", Value::makeNumber(H.line));
				if (!H.solution.empty())
					Row.set("solution", text(H.solution));
				Row.set("advice", text(H.advice));
				Out += (&H == &R.hints.front() ? "\nfor you to decide:\n" : "") + format("  line %d: ", H.line) + H.advice + (H.solution.empty() ? "" : " (solution " + H.solution + ")") + "\n";
			}
			Data.set("evaluations", Value::makeNumber(R.evaluations));
			Data.set("seconds", number(R.seconds));
			Data.set("compared_values", Value::makeNumber(double(R.compared)));
			Value Warnings = warningsJson(M);
			for (const std::string &W : R.warnings) {
				Warnings.push(text(W));
				Out += "\nwarning: " + W + "\n";
			}
			Data.set("warnings", Warnings);
			return {Out + provenance(M), Data};
		}

		std::string answerQuestions(const Model &M, const Value &List, Value &Data) {
			std::string Out;
			Value &Rows = Data.set("questions", Value::makeArray());
			for (const Value &Asked : List.array) {
				Question Q;
				Q.options = textsOf(Asked.find("options"));
				Q.setup = textOf(Asked, "setup");
				if (const Value *Inputs = Asked.find("inputs"))
					for (const auto &[Name, What] : Inputs->object)
						Q.inputs.push_back({Name, What.string});
				std::vector<OptionAnswer> Answers = answerQuestion(M, Q);
				Value &Row = Rows.push(Value::makeObject());
				Value Options = Value::makeArray();
				const OptionAnswer *Fastest = nullptr;
				Out += "which is faster?\n";
				for (const OptionAnswer &A : Answers) {
					const char *Same = !A.error.empty() ? "fails" : !A.isSameOnOrdinary ? "no" : !A.isSameOnEdges ? "ordinary_values" : "always";
					Value &Entry = Options.push(Value::makeObject());
					Entry.set("option", text(A.option));
					if (A.error.empty())
						Entry.set("ns", number(A.ns));
					Entry.set("same", text(Same));
					std::vector<std::string> Differences = A.error.empty() ? A.differences : std::vector<std::string>{A.error};
					if (!Differences.empty())
						Entry.set("differences", list(Differences));
					if (A.error.empty() && A.isSameOnOrdinary && A.isSameOnEdges && (!Fastest || A.ns < Fastest->ns))
						Fastest = &A;
					Out += (A.error.empty() ? format("%9.1f ns  ", A.ns) : std::string("       fails  ")) + oneLine(A.option);
					if (!A.isSameOnOrdinary && A.error.empty())
						Out += "   a different result";
					else if (!A.isSameOnEdges && A.error.empty())
						Out += "   differs at the edges";
					Out += (Differences.empty() ? "" : " (" + joined(Differences, "; ") + ")") + "\n";
				}
				if (Fastest)
					Row.set("fastest", text(Fastest->option));
				Row.set("options", Options);
				Out += "\n";
			}
			return Out;
		}

		ToolResult tryTool(const Value &Args) {
			constexpr size_t kMostAttempts = 20;
			double Calls = callsOf(Args);
			Model M = loadModel();
			Value Data = Value::makeObject(), Warnings = warningsJson(M);
			std::string Out;
			const Value *Questions = Args.find("questions"), *Alternatives = Args.find("alternatives");
			bool HasQuestions = Questions && !Questions->array.empty(), HasAlternatives = Alternatives && !Alternatives->array.empty();
			if (!HasQuestions && !HasAlternatives)
				throw std::runtime_error("give `questions`, or `alternatives` with `code` or `path`");
			if (HasQuestions)
				Out += answerQuestions(M, *Questions, Data);
			if (HasAlternatives) {
				SearchOptions Options;
				std::string Source = readSearch(Args, Options);
				Options.level = Level::Balanced;
				AttemptResult R = tryAlternatives(M, Source, Options);
				Data.set("source_ns", number(R.source / Calls));
				Out += format("the source as it is: %s%s\n", formatTime(R.source / Calls).c_str(), Calls != 1 ? " per call" : "");
				Value &Rows = Data.set("attempts", Value::makeArray());
				for (size_t I = 0; I < std::min(R.attempts.size(), kMostAttempts); ++I) {
					const Attempt &A = R.attempts[I];
					Value &Row = Rows.push(Value::makeObject());
					Value &Replace = Row.set("replace", Value::makeArray());
					std::vector<std::string> Parts;
					for (size_t S = 0; S < A.choice.size(); ++S) {
						if (A.choice[S] < 0)
							continue;
						const Alternative &Site = Options.alternatives[S];
						Value &Pair = Replace.push(Value::makeObject());
						Pair.set("find", text(Site.find));
						Pair.set("with", text(Site.options[size_t(A.choice[S])]));
						Parts.push_back(oneLine(Site.find) + "  ->  " + oneLine(Site.options[size_t(A.choice[S])]));
					}
					double Percent = R.source > 0 ? 100 * (A.ns / R.source - 1) : 0;
					if (std::isfinite(A.ns)) {
						Row.set("ns", number(A.ns / Calls));
						Row.set("cost_percent", number(Percent));
						Row.set("confidence_percent", number(100 * A.confidence));
						Out += format("%10s %+6.1f%%  ", formatTime(A.ns / Calls).c_str(), Percent);
					} else {
						Out += std::string(20, ' ');
					}
					Row.set("same_result", Value::makeBool(A.isSame));
					if (!A.difference.empty()) Row.set("difference", text(A.difference));
					Out += joined(Parts, ", and ") + (A.isSame ? "" : "   CHANGES THE RESULT (" + A.difference + ")") + "\n";
				}
				Data.set("combinations", Value::makeNumber(double(R.combinations)));
				Data.set("compared_values", Value::makeNumber(double(R.compared)));
				for (const std::string &W : R.warnings) {
					Warnings.push(text(W));
					Out += "warning: " + W + "\n";
				}
				Out += "\n";
			}
			Data.set("warnings", Warnings);
			return {Out + provenance(M), Data};
		}

		Value remarksJson(const std::string &Annotated, const std::vector<std::string> &Source) {
			constexpr std::string_view kMark = "-- remark: ";
			Value Out = Value::makeArray();
			std::vector<std::string> Waiting;
			size_t Next = 0;
			for (const std::string &Line : splitLines(Annotated)) {
				std::string Trimmed = trimmed(Line);
				if (Trimmed.rfind(kMark, 0) == 0 && (Next >= Source.size() || Source[Next] != Line)) {
					Waiting.push_back(Trimmed.substr(kMark.size()));
					continue;
				}
				++Next;
				for (const std::string &Remark : Waiting) {
					Value &Row = Out.push(Value::makeObject());
					Row.set("line", Value::makeNumber(double(Next)));
					Row.set("remark", text(Remark));
					Row.set("source", text(Trimmed));
				}
				Waiting.clear();
			}
			return Out;
		}

		ToolResult compilerTool(const Value &Args) {
			Program Source = readProgram(Args, "");
			RuntimeOptions Options;
			Runtime R(Options, embeddedMock());
			R.load(Source.text, Source.name);
			std::string Costs;
			Value Data = Value::makeObject();
			Value &Functions = Data.set("functions", Value::makeArray());
			bool IsMain = true;
			for (const Function &F : R.functions()) {
				if (std::exchange(IsMain, false))
					continue;
				std::string Cost = compilerCostText(F.proto);
				Costs += "  " + functionName(F) + ": " +
					(Cost.empty() ? "not stored (it captures variables or returns a varying number of values); see the remarks where it is called" : Cost) + "\n";
				Functions.push(functionJson(F));
			}
			std::string Out, Annotated = compilerRemarks(Source.text, Options);
			if (!Costs.empty())
				Out = "compiler cost of each function, about one unit per instruction (a local function is inlined up to about 27, more when constant arguments make it cheaper):\n" + Costs + "\n";
			Out += "source, with each remark of the compiler above its line:\n" + Annotated;
			Data.set("remarks", remarksJson(Annotated, Source.lines));
			const Value *Bytecode = Args.find("bytecode");
			if (Bytecode && Bytecode->boolean) {
				std::string Text = bytecodeText(R.functions(), TraceMap(), Source.lines, int(numberOf(Args, "first_line", 0)), int(numberOf(Args, "last_line", 1 << 30)));
				Out += "\nbytecode:\n" + Text;
				Data.set("bytecode", text(Text));
			}
			return {Out, Data};
		}

		//===----------------------------------------------------------------------===//
		// lms_static
		//===----------------------------------------------------------------------===//

		ToolResult StaticTool(const Value &Args) {
			std::string Code = textOf(Args, "code"), Path = textOf(Args, "path");
			if (Code.empty() == Path.empty()) throw std::runtime_error("give either `code` or `path`");

			StaticOptions Options;
			Options.Items = std::max(numberOf(Args, "items", Options.Items), 1.0);
			Options.Top = size_t(std::max(numberOf(Args, "top", double(Options.Top)), 1.0));
			if (std::string Level = textOf(Args, "level"); !Level.empty()) Options.Least = SeverityNamed(Level);
			for (auto [Key, Chosen] : {std::make_pair("only", &Options.Only), std::make_pair("skip", &Options.Skip)})
				for (const std::string &Name : textsOf(Args.find(Key))) {
					bool IsKnown = std::any_of(StaticRules().begin(), StaticRules().end(), [&](const StaticRule &R) { return Name == R.Id || Name == R.Category; });
					if (!IsKnown) throw std::runtime_error("no rule or category '" + Name + "'; `lms static rules` lists them");
					Chosen->insert(Name);
				}
			StaticReport Report = CheckStatic(loadModel(), Path.empty() ? std::vector<SourceText>{{"code", Code}} : ReadSources(Path), Options);
			return {StaticText(Report, Options), StaticJson(Report, Options)};
		}

		ToolResult solutionsTool(const Value &Args) {
			std::string Id = textOf(Args, "id"), Part = textOf(Args, "part");
			if (!Id.empty())
				return {solutionText(Id, Part == "all" ? "" : Part), Value()};
			std::stringstream Query(textOf(Args, "query"));
			std::vector<std::string> Words;
			for (std::string Word; Query >> Word;)
				Words.push_back(Word);
			std::vector<SolutionEntry> Found = findSolutions(Words);
			bool Matched = !Found.empty();
			if (!Matched)
				Found = findSolutions({});
			std::string Out = Matched ? "" : "No solution matches. Every solution:\n";
			Value Data = Value::makeObject();
			Data.set("matched", Value::makeBool(Matched));
			Value &List = Data.set("solutions", Value::makeArray());
			for (const SolutionEntry &S : Found) {
				std::string Tags;
				Value &Row = List.push(Value::makeObject());
				Row.set("id", text(S.id));
				Row.set("summary", text(S.summary));
				Value &TagList = Row.set("tags", Value::makeArray());
				for (const std::string &Tag : S.tags) {
					Tags += (Tags.empty() ? "" : ", ") + Tag;
					TagList.push(text(Tag));
				}
				Out += S.id + ": " + S.summary + " [" + Tags + "]\n";
			}
			return {Out, Data};
		}

		std::string lower(std::string S) {
			std::transform(S.begin(), S.end(), S.begin(), [](unsigned char C) { return char(std::tolower(C)); });
			return S;
		}

		ToolResult referenceTool(const Value &Args) {
			std::string Topic = textOf(Args, "topic"), Find = lower(textOf(Args, "find")), Out;
			std::map<std::string, fs::path> Topics = referenceFiles();
			if (!Topic.empty() && !Topics.count(Topic)) {
				for (const auto &[Name, Path] : Topics) Out += " " + Name;
				throw std::runtime_error("no topic '" + Topic + "'; there are:" + Out);
			}
			Value Data = Value::makeObject();
			
			if (Find.empty()) {
				if (!Topic.empty())
					return {referenceText(Topics[Topic]), Value()};
				Value &List = Data.set("topics", Value::makeArray());
				for (const auto &[Name, Path] : Topics) {
					std::string Sections;
					Value &Row = List.push(Value::makeObject());
					Row.set("topic", text(Name));
					Value &SectionList = Row.set("sections", Value::makeArray());
					for (const std::string &Line : splitLines(referenceText(Path))) {
						if (Line.rfind("## ", 0) != 0) continue;
						Sections += (Sections.empty() ? "" : "; ") + Line.substr(3);
						SectionList.push(text(Line.substr(3)));
					}
					Out += Name + ": " + Sections + "\n";
				}
				return {Out, Data};
			}
			
			Value &Matches = Data.set("matches", Value::makeArray());
			
			size_t Left = 60;
			
			for (const auto &[Name, Path] : Topics) {
				if (!Topic.empty() && Name != Topic)
					continue;
				std::string Section, Shown;
				for (const std::string &Line : splitLines(referenceText(Path))) {
					if (Line.rfind("#", 0) == 0)
						Section = Line.substr(std::min(Line.find(' ') + 1, Line.size()));
					if (lower(Line).find(Find) == std::string::npos) continue;
					if (Left-- == 0) {
						Data.set("more", Value::makeBool(true));
						return {Out + "... more lines match; narrow `find` or give a `topic`\n", Data};
					}
					if (Section != Shown)
						Out += "[" + Name + ", " + (Shown = Section) + "]\n";
					Out += Line + "\n";
					Value &Row = Matches.push(Value::makeObject());
					Row.set("topic", text(Name));
					Row.set("section", text(Section));
					Row.set("text", text(Line));
				}
			}
			return {Out.empty() ? "nothing matches \"" + textOf(Args, "find") + "\"\n" : Out, Data};
		}

		const std::map<std::string, ToolResult (*)(const Value &)> &tools() {
			static const std::map<std::string, ToolResult (*)(const Value &)> Tools = {{"lms_score", scoreTool}, {"lms_compare", compareTool},
				{"lms_static", StaticTool}, {"lms_stockfish", stockfishTool}, {"lms_try", tryTool}, {"lms_compiler", compilerTool}, {"lms_solutions", solutionsTool}, {"lms_reference", referenceTool}};
			return Tools;
		}
	} // namespace

	std::map<std::string, fs::path> referenceFiles() {
		fs::path Root = skillRoot();
		std::map<std::string, fs::path> Out = {{"guide", Root / "SKILL.md"}, {"methodology", Root / "METHODOLOGY.md"}};
		for (const fs::directory_entry &E : fs::directory_iterator(Root / "references"))
			if (E.path().extension() == ".md") Out[E.path().stem().string()] = E.path();
		return Out;
	}
	
	std::string referenceText(const fs::path &File) {
		std::string Text = readFile(File);
		Text.erase(std::remove(Text.begin(), Text.end(), '\r'), Text.end());
		size_t End = Text.rfind("---\n", 0) == 0 ? Text.find("\n---\n", 3) : std::string::npos;
		return End == std::string::npos ? Text : Text.substr(std::min(Text.find_first_not_of('\n', End + 5), Text.size()));
	}
	
	Value toolList() { return json::parse(kTools); }
	
	bool hasTool(const std::string &Name) { return tools().count(Name) > 0; }

	ToolResult callTool(const std::string &Name, const Value &Arguments) { return tools().at(Name)(Arguments); }
} // namespace lms