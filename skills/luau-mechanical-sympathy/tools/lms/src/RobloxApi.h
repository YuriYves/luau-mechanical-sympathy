#pragma once

//===----------------------------------------------------------------------===//
// Libraries
//===----------------------------------------------------------------------===//

#include <string>
#include <unordered_map>
#include <unordered_set>

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	class RobloxApi {
	public:
		static const RobloxApi &Get();

		std::string Version;

		bool IsClass(const std::string &Name) const { return Classes.count(Name) > 0; }
		bool IsA(std::string Class, const std::string &Ancestor) const;
		bool Yields(const std::string &Method) const { return Yielding.count(Method) > 0; }
		bool ReturnsList(const std::string &Method) const { return Lists.count(Method) > 0; }
		bool IsMethod(const std::string &Name) const { return Methods.count(Name) > 0; }

		const std::string *DeprecatedClass(const std::string &Class) const;
		const std::string *DeprecatedMember(const std::string &Class, const std::string &Member) const;

	private:
		std::unordered_map<std::string, std::string> Classes, OldClasses, OldMembers, OldAnywhere;
		std::unordered_set<std::string> Yielding, Lists, Methods;
	};
} // namespace lms
