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
		// The gem may be filled after the event is sent; bind on the next main-thread task.
		SKSE::GetTaskInterface()->AddTask([r = std::move(a_recipe)]() mutable {
			SoulStore::Get().Bind(std::move(r));
		});
	}

	void SoulStore::Bind(SoulRecipe a_recipe)
	{
		// Look for a filled gem without a custom name; prefer one holding exactly this soul level.
		RE::InventoryEntryData* bestEntry = nullptr;
		RE::ExtraDataList*      bestList = nullptr;
		bool                    bestExact = false;
		ForEachPlayerGemList([&](RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list) {
			auto* soul = a_list->GetByType<RE::ExtraSoul>();
			if (!soul || NameOf(a_list)) {
				return;
			}
			const bool exact = static_cast<std::uint32_t>(*soul->soul) == a_recipe.soulLevel;
			if (!bestList || (exact && !bestExact)) {
				bestEntry = a_entry;
				bestList = a_list;
				bestExact = exact;
			}
		});
		if (!bestList) {
			logger::warn("Soul of '{}': no freshly filled gem found in the inventory, recipe not kept", a_recipe.name);
			return;
		}

		const char* gemBaseName = bestEntry->object->GetName();
		std::string name;
		{
			std::lock_guard lock(mutex_);
			name = UniqueName(FormatGemName(gemBaseName ? gemBaseName : "Soul Gem", a_recipe.name.empty() ? "?" : a_recipe.name));
		}

		const auto count = bestList->GetCount();
		if (count > 1) {
			// The filled gem stacked with others: split one off into its own named list.
			auto* soul = bestList->GetByType<RE::ExtraSoul>();
			bestList->SetCount(static_cast<std::uint16_t>(count - 1));
			auto* single = new RE::ExtraDataList();
			single->Add(new RE::ExtraSoul(*soul->soul));
			single->Add(new RE::ExtraTextDisplayData(name.c_str()));
			bestEntry->extraLists->push_front(single);
		} else {
			bestList->Add(new RE::ExtraTextDisplayData(name.c_str()));
		}

		logger::info("Soul of '{}' bound to gem '{}'{}", a_recipe.name, name, bestExact ? "" : " (soul level did not match, closest gem used)");
		std::lock_guard lock(mutex_);
		recipes_[name] = std::move(a_recipe);
		inPlayer_.insert(name);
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
