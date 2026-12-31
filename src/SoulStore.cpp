#include "PCH.h"
#include "SoulStore.h"
#include "Config.h"
#include "Record.h"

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

		// Is it this name, or this name with the number UniqueName gave it? "Gem (Bandit) 2" yes; another soul's name no.
		bool IsNumbered(std::string_view a_name, std::string_view a_wanted)
		{
			if (!a_name.starts_with(a_wanted)) {
				return false;
			}
			auto rest = a_name.substr(a_wanted.size());
			if (rest.empty()) {
				return true;
			}
			rest.remove_prefix(rest.starts_with(" #") ? 2 : rest.starts_with(' ') ? 1 : 0);
			return !rest.empty() && rest.size() < a_name.size() - a_wanted.size() &&
			       std::ranges::all_of(rest, [](char c) { return c >= '0' && c <= '9'; });
		}

		// CommonLib's cross-runtime build gets sizeof(ExtraDataList) wrong (12 bytes), so `new ExtraDataList`
		// under-allocates and the game's constructor writes past the block. Allocate the real size instead:
		// 0x18 on SE, 0x20 on AE 1.6.629+ (virtual BaseExtraList).
		RE::ExtraDataList* NewExtraList()
		{
			const bool ae = REL::Module::get().version() >= REL::Version(1, 6, 629, 0);
			const std::size_t size = ae ? 0x20 : 0x18;
			void* mem = RE::malloc(size);
			if (!mem) {
				return nullptr;
			}
			std::memset(mem, 0, size);
			using func_t = void(void*);
			REL::Relocation<func_t> ctor{ RELOCATION_ID(11437, 11583) };
			ctor(mem);
			return static_cast<RE::ExtraDataList*>(mem);
		}

		bool IsEmptied(RE::TESBoundObject* a_obj, RE::ExtraDataList* a_list)
		{
			auto* gem = a_obj ? a_obj->As<RE::TESSoulGem>() : nullptr;
			if (!gem || gem->GetContainedSoul() != RE::SOUL_LEVEL::kNone) {
				return false;
			}
			auto* soul = a_list->GetByType<RE::ExtraSoul>();
			return !soul || *soul->soul == RE::SOUL_LEVEL::kNone;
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

	namespace
	{
		// The game never compares custom names: ExtraTextDisplayData::IsNotEqual always answers "equal". So when a named
		// gem is picked up or moved, it joins the stack of another named gem and its own name (its soul) is lost.
		struct NameCompareHook
		{
			static bool thunk(const RE::ExtraTextDisplayData* a_this, const RE::BSExtraData* a_rhs)
			{
				const auto* rhs = static_cast<const RE::ExtraTextDisplayData*>(a_rhs);  // the game checks the type first
				// Only our gems: every other renamed item stacks as the game sees fit.
				if (rhs && a_this->displayName != rhs->displayName &&
					(SoulStore::Get().IsBound(a_this->displayName.c_str()) || SoulStore::Get().IsBound(rhs->displayName.c_str()))) {
					return true;
				}
				return func(a_this, a_rhs);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void SoulStore::InstallHooks()
	{
		REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_ExtraTextDisplayData[0] };
		NameCompareHook::func = vtbl.write_vfunc(0x2, NameCompareHook::thunk);
		logger::info("Soul gems: gems of different souls no longer stack");
	}

	void SoulStore::SplitMergedGems()
	{
		struct Stack
		{
			RE::InventoryEntryData* entry;
			RE::ExtraDataList*      list;
		};
		std::vector<Stack> stacks;
		ForEachPlayerGemList([&](RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list) {
			if (const char* n = NameOf(a_list); n && a_list->GetCount() > 1 && Find(n)) {
				stacks.push_back({ a_entry, a_list });
			}
		});
		for (const auto& [entry, list] : stacks) {
			// Every surplus gem was a named one. Give back the newest names of this gem kind that the player no longer holds.
			const int         surplus = list->GetCount() - 1;
			const auto        held = PlayerGemNames();
			const std::string kept = NameOf(list);
			std::vector<std::string> lost;
			{
				std::lock_guard lock(mutex_);
				for (auto it = order_.rbegin(); it != order_.rend() && static_cast<int>(lost.size()) < surplus; ++it) {
					auto r = recipes_.find(*it);
					if (r != recipes_.end() && !held.contains(*it) && std::ranges::find(lost, *it) == lost.end() &&
						IsNumbered(*it, FormatGemName(entry->object->GetName(), r->second.name.empty() ? "?" : r->second.name))) {
						lost.push_back(*it);
					}
				}
			}
			// Without a name to give back the rest stay plain filled gems, which need no list of their own.
			auto* soul = list->GetByType<RE::ExtraSoul>();
			auto* own = list->GetByType<RE::ExtraOwnership>();
			for (int i = 0; i < surplus; ++i) {
				const bool named = i < static_cast<int>(lost.size());
				if (!named && !soul && !own) {
					break;
				}
				auto* single = NewExtraList();
				if (!single) {
					break;
				}
				if (soul) {
					single->Add(new RE::ExtraSoul(*soul->soul));
				}
				if (own && own->owner) {
					single->Add(new RE::ExtraOwnership(own->owner));
				}
				if (named) {
					single->Add(new RE::ExtraTextDisplayData(lost[static_cast<std::size_t>(i)].c_str()));
				}
				entry->AddExtraList(single);
			}
			list->SetCount(1);
			logger::info("Stack of {} gems named '{}' taken apart, {} names given back", surplus + 1, kept, lost.size());
			for (const auto& n : lost) {
				logger::info("  '{}'", n);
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
		SweepEmptied();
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
			auto* single = NewExtraList();
			if (!single) {
				return false;
			}
			single->Add(new RE::ExtraTextDisplayData(a_outName.c_str()));
			a_entry->AddExtraList(single);
		} else if (const auto count = a_list->GetCount(); count > 1) {
			// The filled gem stacked with others: split one off into its own named list.
			auto* single = NewExtraList();
			if (!single) {
				return false;
			}
			auto* soul = a_list->GetByType<RE::ExtraSoul>();
			a_list->SetCount(static_cast<std::uint16_t>(count - 1));
			if (soul) {
				single->Add(new RE::ExtraSoul(*soul->soul));
			}
			if (auto* own = a_list->GetByType<RE::ExtraOwnership>(); own && own->owner) {
				single->Add(new RE::ExtraOwnership(own->owner));  // stolen stays stolen
			}
			single->Add(new RE::ExtraTextDisplayData(a_outName.c_str()));
			a_entry->AddExtraList(single);
		} else {
			a_list->Add(new RE::ExtraTextDisplayData(a_outName.c_str()));
		}

		logger::info("Soul of '{}' bound to gem '{}'", a_recipe.name, a_outName);
		std::lock_guard lock(mutex_);
		auto& kept = recipes_[a_outName] = a_recipe;
		kept.gem = a_outName;
		std::erase(order_, a_outName);  // the name of a gem that shattered may come again
		order_.push_back(a_outName);
		inPlayer_.insert(a_outName);
		Trim();
		return true;
	}

	void SoulStore::Trim()
	{
		// A gem that left the inventory may lie in a chest for the whole game, and nothing tells when it is truly lost. So
		// only a flood of them is cut, the oldest first; such a gem stays a filled gem with a name.
		constexpr std::size_t kMost = 1000;
		std::erase_if(order_, [&](const std::string& n) { return !recipes_.contains(n); });
		for (auto it = order_.begin(); it != order_.end() && recipes_.size() > kMost;) {
			if (inPlayer_.contains(*it)) {
				++it;
				continue;
			}
			logger::info("More than {} souls kept: the oldest one outside the inventory, '{}', is let go", kMost, *it);
			recipes_.erase(*it);
			it = order_.erase(it);
		}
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
		for (int i = 2; i < 10000; ++i) {
			auto candidate = std::format("{} {}", a_wanted, i);
			if (!recipes_.contains(candidate)) {
				return candidate;
			}
		}
		return std::format("{} #{}", a_wanted, order_.size());
	}

	bool SoulStore::DestroyGemOf(const SoulRecipe& a_recipe, RE::ObjectRefHandle a_thrown)
	{
		const std::string& key = a_recipe.gem;  // this gem and no other, even if another holds the same soul
		if (auto gem = a_thrown.get()) {
			gem->Disable();
			gem->SetDelete(true);
			std::lock_guard lock(mutex_);
			recipes_.erase(key);
			inPlayer_.erase(key);
			logger::info("Gem '{}' shattered where it fell: its soul was called", key);
			return true;
		}
		RE::TESBoundObject* obj = nullptr;
		RE::ExtraDataList*  list = nullptr;
		ForEachPlayerGemList([&](RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list) {
			if (const char* n = NameOf(a_list); !obj && n && key == n) {
				obj = a_entry->object;
				list = a_list;
			}
		});
		auto* player = RE::PlayerCharacter::GetSingleton();
		const bool found = obj && list && player;
		if (found) {
			// Strip the soul and the name first: whatever happens next, the gem no longer carries this soul.
			list->RemoveByType(RE::ExtraDataType::kSoul);
			list->RemoveByType(RE::ExtraDataType::kTextDisplayData);
			logger::info("Shattering gem {:08X}: removing it", obj->GetFormID());
			player->RemoveItem(obj, 1, RE::ITEM_REMOVE_REASON::kRemove, list, nullptr);
			logger::info("Shattering gem: removed");
		}
		std::lock_guard lock(mutex_);
		recipes_.erase(key);
		inPlayer_.erase(key);
		logger::info("Gem '{}' shattered: its soul was called{}", key, found ? "" : " (not in the inventory)");
		return found;
	}

	void SoulStore::SweepEmptied()
	{
		// Reusable gems (Azura's Star, Black Star) stay in the inventory when used; only their soul goes.
		std::vector<std::string> released;
		ForEachPlayerGemList([&](RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list) {
			if (const char* n = NameOf(a_list); n && IsEmptied(a_entry->object, a_list)) {
				released.emplace_back(n);
				a_list->RemoveByType(RE::ExtraDataType::kTextDisplayData);
			}
		});
		if (released.empty()) {
			return;
		}
		std::lock_guard lock(mutex_);
		for (const auto& name : released) {
			recipes_.erase(name);
			inPlayer_.erase(name);
			logger::info("Gem '{}' was emptied, its soul is released", name);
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
			self.SplitMergedGems();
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
		SplitMergedGems();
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
			auto& recipes = j["recipes"] = nlohmann::json::object();
			for (const auto& [name, recipe] : recipes_) {
				recipes[name] = recipe.ToJson();
			}
			auto& order = j["order"] = nlohmann::json::array();
			for (const auto& name : order_) {
				if (recipes_.contains(name)) {
					order.push_back(name);
				}
			}
		}
		const auto text = j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
		const auto size = static_cast<std::uint32_t>(text.size());
		if (!a_intfc->OpenRecord(kRecordType, kRecordVersion) || !a_intfc->WriteRecordData(size) ||
			!a_intfc->WriteRecordData(text.data(), size)) {
			logger::error("Failed to write soul recipes to the co-save");
		}
	}

	void SoulStore::OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version, std::uint32_t a_length)
	{
		if (a_version != 1 && a_version != kRecordVersion) {
			logger::warn("Unknown soul recipe record version {}", a_version);
			return;
		}
		const auto record = ReadRecord(a_intfc, a_length, "soul recipes");
		if (!record) {
			return;
		}
		const auto& j = *record;
		const auto  recipes = a_version == 1 ? j : j.value("recipes", nlohmann::json::object());
		std::lock_guard lock(mutex_);
		recipes_.clear();
		order_.clear();
		for (const auto& [name, recipe] : recipes.items()) {
			try {
				(recipes_[name] = SoulRecipe::FromJson(recipe)).gem = name;
			} catch (const std::exception& e) {
				logger::error("Soul recipe '{}' is damaged, skipped: {}", name, e.what());
			}
		}
		if (a_version != 1 && j.contains("order") && j["order"].is_array()) {
			for (const auto& name : j["order"]) {
				if (name.is_string() && recipes_.contains(name.get<std::string>())) {
					order_.push_back(name.get<std::string>());
				}
			}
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

	bool SoulStore::IsBound(const char* a_name) const
	{
		if (!a_name || !*a_name) {
			return false;
		}
		std::lock_guard lock(mutex_);
		return recipes_.contains(a_name);
	}

	std::optional<SoulRecipe> SoulStore::FindThrown(RE::TESObjectREFR* a_gem) const
	{
		const char* name = a_gem ? NameOf(&a_gem->extraList) : nullptr;
		return name ? Find(name) : std::nullopt;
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

	std::vector<SoulStore::GemInfo> SoulStore::Gems() const
	{
		std::lock_guard      lock(mutex_);
		std::vector<GemInfo> out;
		for (const auto& [name, recipe] : recipes_) {
			out.push_back({ name, recipe.name, inPlayer_.contains(name) });
		}
		return out;
	}

	std::size_t SoulStore::Count() const
	{
		std::lock_guard lock(mutex_);
		return recipes_.size();
	}
}
