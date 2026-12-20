#include "PCH.h"
#include "Lore.h"
#include "Lang.h"

namespace SoulCollector::Lore
{
	namespace
	{
		struct Text
		{
			std::string en;
			std::string ru;
		};

		std::map<std::string, Text> g_byRace;  // "Plugin|XXXXXX"
		std::map<std::string, Text> g_byName;

		std::filesystem::path LoreDir()
		{
			wchar_t buf[MAX_PATH]{};
			HMODULE self = nullptr;
			GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCWSTR>(&LoreDir), &self);
			GetModuleFileNameW(self, buf, MAX_PATH);
			return std::filesystem::path(buf).parent_path() / L"SoulCollector" / L"Lore";
		}

		std::string Upper(std::string a_text)
		{
			for (auto& c : a_text) {
				if (c >= 'a' && c <= 'z') {
					c = static_cast<char>(c - 'a' + 'A');
				}
			}
			return a_text;
		}

		void ReadSection(const nlohmann::json& a_j, const char* a_name, std::map<std::string, Text>& a_out, bool a_upperKeys)
		{
			if (auto it = a_j.find(a_name); it != a_j.end() && it->is_object()) {
				for (const auto& [key, value] : it->items()) {
					if (value.is_object()) {
						a_out[a_upperKeys ? Upper(key) : key] = { value.value("en", ""), value.value("ru", "") };
					}
				}
			}
		}

		const std::string& Pick(const Text& a_t)
		{
			return Lang::IsRussian() && !a_t.ru.empty() ? a_t.ru : a_t.en;
		}
	}

	void Load()
	{
		g_byRace.clear();
		g_byName.clear();
		std::error_code ec;
		const auto      dir = LoreDir();
		if (!std::filesystem::is_directory(dir, ec)) {
			logger::info("Lore: no folder {}", dir.string());
			return;
		}
		std::vector<std::filesystem::path> files;
		for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
			if (e.path().extension() == L".json") {
				files.push_back(e.path());
			}
		}
		std::ranges::sort(files);
		for (const auto& f : files) {
			try {
				std::ifstream in(f, std::ios::binary);
				const auto    j = nlohmann::json::parse(in);
				ReadSection(j, "races", g_byRace, true);
				ReadSection(j, "names", g_byName, false);
			} catch (const std::exception& e) {
				logger::error("Lore: {} is damaged: {}", f.filename().string(), e.what());
			}
		}
		logger::info("Lore: {} race pages, {} named pages from {} files", g_byRace.size(), g_byName.size(), files.size());
	}

	std::string For(const SoulRecipe& a_recipe)
	{
		if (auto it = g_byName.find(a_recipe.name); it != g_byName.end()) {
			return Pick(it->second);
		}
		if (!a_recipe.race.Empty()) {
			const auto key = Upper(std::format("{}|{:06X}", a_recipe.race.plugin, a_recipe.race.localID));
			if (auto it = g_byRace.find(key); it != g_byRace.end()) {
				return Pick(it->second);
			}
		}
		return {};
	}

	std::vector<std::string> FieldNotes(const SoulRecipe& a_recipe)
	{
		using AV = RE::ActorValue;
		std::vector<std::string> notes;
		auto value = [&](AV a_av) {
			auto it = std::ranges::find(a_recipe.values, a_av, &ValueEntry::av);
			return it != a_recipe.values.end() ? it->base : 0.0f;
		};
		notes.push_back(std::format("{} {:.0f}  ·  {} {:.0f}  ·  {} {:.0f}", Lang::T("Health"), value(AV::kHealth), Lang::T("Magicka"),
			value(AV::kMagicka), Lang::T("Stamina"), value(AV::kStamina)));

		struct Res { AV av; const char* name; };
		static constexpr Res kRes[] = {
			{ AV::kResistFire, "fire" }, { AV::kResistFrost, "frost" }, { AV::kResistShock, "shock" },
			{ AV::kResistMagic, "magic" }, { AV::kPoisonResist, "poison" }, { AV::kResistDisease, "disease" },
		};
		std::string strong, weak;
		for (const auto& r : kRes) {
			const float v = value(r.av);
			auto&       list = v > 0.0f ? strong : weak;
			if (v != 0.0f) {
				list += std::format("{}{} {:+.0f}%", list.empty() ? "" : ", ", Lang::T(r.name), v);
			}
		}
		if (!strong.empty()) {
			notes.push_back(std::format("{}: {}", Lang::T("Resists"), strong));
		}
		if (!weak.empty()) {
			notes.push_back(std::format("{}: {}", Lang::T("Weak to"), weak));
		}
		if (const float armor = value(AV::kDamageResist); armor > 0.0f) {
			notes.push_back(std::format("{}: {:.0f}", Lang::T("Natural armour"), armor));
		}

		if (a_recipe.isNPC) {
			struct Sk { AV av; const char* name; };
			static constexpr Sk kSkills[] = {
				{ AV::kOneHanded, "One-handed" }, { AV::kTwoHanded, "Two-handed" }, { AV::kArchery, "Archery" }, { AV::kBlock, "Block" },
				{ AV::kHeavyArmor, "Heavy armor" }, { AV::kLightArmor, "Light armor" }, { AV::kSneak, "Sneak" },
				{ AV::kDestruction, "Destruction" }, { AV::kConjuration, "Conjuration" }, { AV::kRestoration, "Restoration" },
				{ AV::kAlteration, "Alteration" }, { AV::kIllusion, "Illusion" },
			};
			std::vector<std::pair<float, const char*>> best;
			for (const auto& s : kSkills) {
				best.emplace_back(value(s.av), s.name);
			}
			std::ranges::sort(best, std::greater{}, &std::pair<float, const char*>::first);
			if (!best.empty() && best[0].first > 15.0f) {
				std::string line;
				for (std::size_t i = 0; i < 3 && i < best.size() && best[i].first > 15.0f; ++i) {
					line += std::format("{}{} {:.0f}", i ? ", " : "", Lang::T(best[i].second), best[i].first);
				}
				notes.push_back(std::format("{}: {}", Lang::T("Best skills"), line));
			}
		}
		if (!a_recipe.spells.empty()) {
			notes.push_back(std::format("{}: {}", Lang::T("Spells and powers known"), a_recipe.spells.size()));
		}
		return notes;
	}
}
