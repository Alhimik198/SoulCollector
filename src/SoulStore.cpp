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

	SoulStore::GemSnapshot SoulStore::TakeSnapshot()
	{
		GemSnapshot snap;
		ForEachPlayerGemList([&](RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list) {
			if (auto* soul = a_list->GetByType<RE::ExtraSoul>(); soul && !NameOf(a_list)) {
				snap.unnamedSouls[{ a_entry->object->GetFormID(), static_cast<int>(*soul->soul) }] += a_list->GetCount();
			}
		});
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			for (const auto& [obj, count] : player->GetInventoryCounts([](RE::TESBoundObject& a_obj) { return a_obj.Is(RE::FormType::SoulGem); })) {
				snap.totals[obj->GetFormID()] = count;
			}
		}
		return snap;
	}

	void SoulStore::OnSoulTrapped(SoulRecipe a_recipe)
	{
		// The event can arrive before the gem is filled: remember the gems now and look for what changed
		// over the next frames on the main thread.
		auto before = TakeSnapshot();
		auto recipe = std::make_shared<SoulRecipe>(std::move(a_recipe));
		SKSE::GetTaskInterface()->AddTask([recipe, before = std::move(before)]() mutable {
			SoulStore::Get().TryBind(recipe, std::move(before), 0);
		});
	}

	void SoulStore::TryBind(std::shared_ptr<SoulRecipe> a_recipe, GemSnapshot a_before, int a_attempt)
	{
		constexpr int kMaxAttempts = 60;  // about a second
		const auto    now = TakeSnapshot();
		std::string   name;

		// 1. A gem that got an ExtraSoul (empty gem filled in place).
		for (const auto& [key, count] : now.unnamedSouls) {
			auto it = a_before.unnamedSouls.find(key);
			if (count > (it != a_before.unnamedSouls.end() ? it->second : 0)) {
				bool done = false;
				ForEachPlayerGemList([&](RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list) {
					auto* soul = a_list->GetByType<RE::ExtraSoul>();
					if (!done && soul && !NameOf(a_list) && a_entry->object->GetFormID() == key.first && static_cast<int>(*soul->soul) == key.second) {
						done = NameGem(a_entry, a_list, *a_recipe, name);
					}
				});
				if (done) {
					return;
				}
			}
		}
		// 2. A pre-filled gem form whose count went up (the game swapped the empty gem for a filled one).
		for (const auto& [formID, count] : now.totals) {
			auto it = a_before.totals.find(formID);
			auto* gem = RE::TESForm::LookupByID<RE::TESSoulGem>(formID);
			if (gem && gem->GetContainedSoul() != RE::SOUL_LEVEL::kNone && count > (it != a_before.totals.end() ? it->second : 0)) {
				auto* changes = RE::PlayerCharacter::GetSingleton()->GetInventoryChanges();
				if (changes && changes->entryList) {
					for (auto* entry : *changes->entryList) {
						if (entry && entry->object == gem && NameGem(entry, nullptr, *a_recipe, name)) {
							return;
						}
					}
				}
			}
		}

		if (a_attempt + 1 < kMaxAttempts) {
			SKSE::GetTaskInterface()->AddTask([a_recipe, before = std::move(a_before), a_attempt]() mutable {
				SoulStore::Get().TryBind(a_recipe, std::move(before), a_attempt + 1);
			});
			return;
		}
		// 3. Nothing changed after the event (the gem was filled before it): take an unnamed gem holding this soul level.
		bool done = false;
		ForEachPlayerGemList([&](RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list) {
			auto* soul = a_list->GetByType<RE::ExtraSoul>();
			if (!done && soul && !NameOf(a_list) && static_cast<std::uint32_t>(*soul->soul) == a_recipe->soulLevel) {
				done = NameGem(a_entry, a_list, *a_recipe, name);
			}
		});
		if (done) {
			logger::info("  (no change was seen after the event, an unnamed gem with this soul level was used)");
			return;
		}
		logger::warn("Soul of '{}': no filled gem appeared in the inventory, recipe not kept", a_recipe->name);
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
	}

	const SoulRecipe* SoulStore::Find(const std::string& a_gemName) const
	{
		std::lock_guard lock(mutex_);
		auto it = recipes_.find(a_gemName);
		return it != recipes_.end() ? &it->second : nullptr;
	}

	std::size_t SoulStore::Count() const
	{
		std::lock_guard lock(mutex_);
		return recipes_.size();
	}
}
