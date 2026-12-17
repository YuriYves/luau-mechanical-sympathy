#pragma once

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <filesystem>
#include <string>
#include <vector>

//===----------------------------------------------------------------------===//
// Namespace
//===----------------------------------------------------------------------===//

namespace lms {
	inline constexpr const char *kDefaultRepo = "https://github.com/YuriYves/luau-mechanical-sympathy.git";
	inline constexpr const char *kRepoSkill = "skills/luau-mechanical-sympathy";

	std::filesystem::path executablePath();
	std::filesystem::path skillRoot();

	int shell(const std::string &Command);

	std::string commandLine(const std::vector<std::string> &Parts);
	std::string quoted(const std::filesystem::path &P);
	
	std::filesystem::path syncRepoFolder(const std::string &Repo, const std::string &Folder, const std::string &CacheName);
} // namespace lms