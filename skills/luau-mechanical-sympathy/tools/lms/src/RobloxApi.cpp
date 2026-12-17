//===----------------------------------------------------------------------===//
// Headers
//===----------------------------------------------------------------------===//

#include "RobloxApi.h"

#include "Embedded.h"
#include "Json.h"

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

namespace lms {
	const RobloxApi &RobloxApi::Get() {
		static const RobloxApi Api = [] {
			RobloxApi Out;
			json::Value Data = json::parse(embeddedApi());
			auto ReadNames = [&](const char *Key, std::unordered_set<std::string> &Names) {
				for (const json::Value &Name : Data.find(Key)->array) Names.insert(Name.string);
			};
			auto ReadPairs = [&](const char *Key, std::unordered_map<std::string, std::string> &Pairs) {
				for (const auto &[Name, Value] : Data.find(Key)->object) Pairs[Name] = Value.string;
			};

			Out.Version = Data.find("version")->string;
			ReadPairs("classes", Out.Classes);
			ReadPairs("deprecated_classes", Out.OldClasses);
			ReadPairs("deprecated_members", Out.OldMembers);
			ReadNames("yields", Out.Yielding);
			ReadNames("lists", Out.Lists);
			ReadNames("methods", Out.Methods);

			std::unordered_set<std::string> Distinct;
			ReadNames("distinct", Distinct);
			for (const auto &[Member, Replacement] : Out.OldMembers) {
				std::string Name = Member.substr(Member.find('.') + 1);
				if (!Distinct.count(Name)) continue;
				std::string &Known = Out.OldAnywhere[Name];
				if (Known.empty()) Known = Replacement;
			}
			return Out;
		}();
		return Api;
	}

	bool RobloxApi::IsA(std::string Class, const std::string &Ancestor) const {
		for (auto It = Classes.find(Class); It != Classes.end(); It = Classes.find(It->second))
			if (It->first == Ancestor) return true;
		return false;
	}

	const std::string *RobloxApi::DeprecatedClass(const std::string &Class) const {
		auto It = OldClasses.find(Class);
		return It == OldClasses.end() ? nullptr : &It->second;
	}

	const std::string *RobloxApi::DeprecatedMember(const std::string &Class, const std::string &Member) const {
		if (Class.empty()) {
			auto It = OldAnywhere.find(Member);
			return It == OldAnywhere.end() ? nullptr : &It->second;
		}
		for (auto It = Classes.find(Class); It != Classes.end(); It = Classes.find(It->second))
			if (auto Old = OldMembers.find(It->first + "." + Member); Old != OldMembers.end()) return &Old->second;
		return nullptr;
	}
} // namespace lms
