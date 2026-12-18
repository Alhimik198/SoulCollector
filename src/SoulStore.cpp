#include "PCH.h"
#include "SoulStore.h"
#include "Config.h"

namespace SoulCollector
{
	namespace
	{
		const char* NameOf(RE::ExtraDataList* a_list)
		{
			if (!a_list) {
				return nullptr;
			}
			auto* text = a_list->GetByType<RE::ExtraTextDisplayData>();
			return text && text->displayName.c_str() && *text->displayName.c_str() ? text->displayName.c_str() : nullptr;
		}

		std::string FormatGemName(std::string_view a_gem, std::string_view a_soul)
		{
			std::string out = Config::Get().gemNameFormat;
			auto replace = [&](std::string_view a_tag, std::string_view a_value) {
				if (auto pos = out.find(a_tag); pos != std::string::npos) {
					out.replace(pos, a_tag.size(), a_value);
				}
			};
			replace("{gem}", a_gem);
			replace("{soul}", a_soul);
			return out;
		}

		template <class F>
		void ForEachPlayerGemList(F&& a_fn)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* changes = player ? player->GetInventoryChanges() : nullptr;
			if (!changes || !changes->entryList) {
				return;
			}
			for (auto* entry : *changes->entryList) {
				if (!entry || !entry->object || !entry->object->Is(RE::FormType::SoulGem) || !entry->extraLists) {
					continue;
				}
				for (auto* xList : *entry->extraLists) {
					if (xList) {
						a_fn(entry, xList);
					}
				}
			}
		}
	}

	SoulStore& SoulStore::Get()
	{
		static SoulStore store;
		return store;
	}

	void SoulStore::OnSoulTrapped(SoulRecipe a_recipe)
	{
		// Vanilla and soul trap managers (YASTM, GIST) swap the empty gem for a filled gem form and send
		// SoulsTrapped afterwards, so the filled gem is already in the inventory. Bind on the main thread.
		auto recipe = std::make_shared<SoulRecipe>(std::move(a_recipe));
		SKSE::GetTaskInterface()->AddTask([recipe]() { SoulStore::Get().Bind(*recipe); });
	}

	void SoulStore::Bind(const SoulRecipe& a_recipe)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* changes = player ? player->GetInventoryChanges() : nullptr;
		if (!changes || !changes->entryList) {
			return;
		}
		const auto counts = player->GetInventoryCounts([](RE::TESBoundObject& a_obj) { return a_obj.Is(RE::FormType::SoulGem); });
		std::string name;

		// Pass 0: exact soul level and, for a black soul, a gem that can hold NPC souls. Pass 1: any filled gem.
		for (int pass = 0; pass < 2; ++pass) {
			for (auto* entry : *changes->entryList) {
				auto* gem = entry && entry->object ? entry->object->As<RE::TESSoulGem>() : nullptr;
				if (!gem) {
					continue;
				}
				auto fits = [&](RE::SOUL_LEVEL a_level) {
					if (a_level == RE::SOUL_LEVEL::kNone) {
						return false;
					}
					if (pass == 1) {
						return true;
					}
					return static_cast<std::uint32_t>(a_level) == a_recipe.soulLevel && (!a_recipe.blackSoul || gem->CanHoldNPCSoul());
				};

				// Gems whose soul sits in extra data (an empty gem filled in place).
				int named = 0;
				if (entry->extraLists) {
					for (auto* xList : *entry->extraLists) {
						if (!xList) {
							continue;
						}
						if (NameOf(xList)) {
							named += xList->GetCount();
							continue;
						}
						auto* soul = xList->GetByType<RE::ExtraSoul>();
						if (soul && fits(*soul->soul) && NameGem(entry, xList, a_recipe, name)) {
							return;
						}
					}
				}
				// Filled gem forms (the usual case): any item of the stack that has no name yet.
				auto it = counts.find(gem);
				const int total = it != counts.end() ? it->second : 0;
				if (fits(gem->GetContainedSoul()) && total - named > 0) {
					// Prefer an unnamed extra list of this gem (ownership etc.), else a plain item.
					RE::ExtraDataList* plainList = nullptr;
					if (entry->extraLists) {
						for (auto* xList : *entry->extraLists) {
							if (xList && !NameOf(xList) && !xList->HasType<RE::ExtraSoul>()) {
								plainList = xList;
								break;
							}
						}
					}
					if (NameGem(entry, plainList, a_recipe, name)) {
						return;
					}
				}
			}
		}
		logger::warn("Soul of '{}': no filled gem without a name found, recipe not kept", a_recipe.name);
		DumpGems();
	}

	bool SoulStore::NameGem(RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list, const SoulRecipe& a_recipe, std::string& a_outName)
	{
		const char* gemBaseName = a_entry->object->GetName();
		{
			std::lock_guard lock(mutex_);
			a_outName = UniqueName(FormatGemName(gemBaseName ? gemBaseName : "Soul Gem", a_recipe.name.empty() ? "?" : a_recipe.name));
		}

		if (!a_list) {
			// Plain pre-filled gem without extra data: give one of them its own named list.
			auto* single = new RE::ExtraDataList();
			single->Add(new RE::ExtraTextDisplayData(a_outName.c_str()));
			a_entry->AddExtraList(single);
		} else if (const auto count = a_list->GetCount(); count > 1) {
			// The filled gem stacked with others: split one off into its own named list.
			auto* soul = a_list->GetByType<RE::ExtraSoul>();
			a_list->SetCount(static_cast<std::uint16_t>(count - 1));
			auto* single = new RE::ExtraDataList();
			if (soul) {
				single->Add(new RE::ExtraSoul(*soul->soul));
			}
			single->Add(new RE::ExtraTextDisplayData(a_outName.c_str()));
			a_entry->AddExtraList(single);
		} else {
			a_list->Add(new RE::ExtraTextDisplayData(a_outName.c_str()));
		}

		logger::info("Soul of '{}' bound to gem '{}'", a_recipe.name, a_outName);
		std::lock_guard lock(mutex_);
		recipes_[a_outName] = a_recipe;
		order_.push_back(a_outName);
		inPlayer_.insert(a_outName);
		return true;
	}

	void SoulStore::DumpGems()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		for (const auto& [obj, data] : player->GetInventory([](RE::TESBoundObject& a_obj) { return a_obj.Is(RE::FormType::SoulGem); })) {
			auto* gem = obj->As<RE::TESSoulGem>();
			logger::info("  gem {:08X} '{}' x{} contained={} capacity={}", obj->GetFormID(), obj->GetName(), data.first,
				gem ? static_cast<int>(gem->GetContainedSoul()) : -1, gem ? static_cast<int>(gem->GetMaximumCapacity()) : -1);
			if (data.second && data.second->extraLists) {
				for (auto* xList : *data.second->extraLists) {
					auto* soul = xList ? xList->GetByType<RE::ExtraSoul>() : nullptr;
					logger::info("    list x{} soul={} name='{}'", xList ? xList->GetCount() : 0,
						soul ? static_cast<int>(*soul->soul) : -1, NameOf(xList) ? NameOf(xList) : "");
				}
			}
		}
	}

	std::string SoulStore::UniqueName(const std::string& a_wanted) const
	{
		if (!recipes_.contains(a_wanted)) {
			return a_wanted;
		}
		for (int i = 2;; ++i) {
			auto candidate = std::format("{} {}", a_wanted, i);
			if (!recipes_.contains(candidate)) {
				return candidate;
			}
		}
	}

	std::set<std::string> SoulStore::PlayerGemNames() const
	{
		std::set<std::string> names;
		ForEachPlayerGemList([&](RE::InventoryEntryData*, RE::ExtraDataList* a_list) {
			if (const char* n = NameOf(a_list)) {
				names.insert(n);
			}
		});
		return names;
	}

	void SoulStore::OnPlayerGemsChanged(bool a_consumed)
	{
		SKSE::GetTaskInterface()->AddTask([a_consumed]() {
			auto& self = SoulStore::Get();
			auto  now = self.PlayerGemNames();
			std::lock_guard lock(self.mutex_);
			if (a_consumed) {
				// Gone from the inventory without going anywhere: used for enchanting or recharging.
				for (const auto& name : self.inPlayer_) {
					if (!now.contains(name) && self.recipes_.erase(name)) {
						logger::info("Gem '{}' was used up, its soul is released", name);
					}
				}
			}
			std::erase_if(now, [&](const std::string& n) { return !self.recipes_.contains(n); });
			self.inPlayer_ = std::move(now);
		});
	}

	void SoulStore::OnGameLoaded()
	{
		auto now = PlayerGemNames();
		std::lock_guard lock(mutex_);
		std::erase_if(now, [&](const std::string& n) { return !recipes_.contains(n); });
		inPlayer_ = std::move(now);
		logger::info("Loaded {} soul recipes, {} gems in the player's inventory", recipes_.size(), inPlayer_.size());
	}

	void SoulStore::OnSave(SKSE::SerializationInterface* a_intfc)
	{
		nlohmann::json j = nlohmann::json::object();
		{
			std::lock_guard lock(mutex_);
			for (const auto& [name, recipe] : recipes_) {
				j[name] = recipe.ToJson();
			}
		}
		const auto text = j.dump();
		const auto size = static_cast<std::uint32_t>(text.size());
		if (!a_intfc->OpenRecord(kRecordType, kRecordVersion) || !a_intfc->WriteRecordData(size) ||
			!a_intfc->WriteRecordData(text.data(), size)) {
			logger::error("Failed to write soul recipes to the co-save");
		}
	}

	void SoulStore::OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version, std::uint32_t)
	{
		if (a_version != kRecordVersion) {
			logger::warn("Unknown soul recipe record version {}", a_version);
			return;
		}
		std::uint32_t size = 0;
		if (!a_intfc->ReadRecordData(size)) {
			return;
		}
		std::string text(size, '\0');
		if (a_intfc->ReadRecordData(text.data(), size) != size) {
			logger::error("Soul recipe record is truncated");
			return;
		}
		try {
			auto j = nlohmann::json::parse(text);
			std::lock_guard lock(mutex_);
			recipes_.clear();
			for (const auto& [name, recipe] : j.items()) {
				recipes_[name] = SoulRecipe::FromJson(recipe);
			}
		} catch (const std::exception& e) {
			logger::error("Soul recipe record is damaged: {}", e.what());
		}
	}

	void SoulStore::OnRevert()
	{
		std::lock_guard lock(mutex_);
		recipes_.clear();
		inPlayer_.clear();
		order_.clear();
	}

	std::optional<SoulRecipe> SoulStore::Find(const std::string& a_gemName) const
	{
		std::lock_guard lock(mutex_);
		auto it = recipes_.find(a_gemName);
		return it != recipes_.end() ? std::optional(it->second) : std::nullopt;
	}

	std::optional<SoulRecipe> SoulStore::LastInInventory() const
	{
		const auto held = PlayerGemNames();
		std::lock_guard lock(mutex_);
		for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
			if (held.contains(*it) && recipes_.contains(*it)) {
				return recipes_.at(*it);
			}
		}
		for (const auto& name : held) {
			if (auto r = recipes_.find(name); r != recipes_.end()) {
				return r->second;
			}
		}
		return std::nullopt;
	}

	std::size_t SoulStore::Count() const
	{
		std::lock_guard lock(mutex_);
		return recipes_.size();
	}
}
