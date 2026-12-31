#pragma once

#include "Recipe.h"

namespace SoulCollector
{
	// Binds recipes to filled soul gems in the player's inventory and keeps them in the co-save.
	// A bound gem carries a custom name ("Grand Soul Gem (Ulfric)"); the name is the link to its recipe,
	// and also stops the gem from stacking with other filled gems.
	class SoulStore
	{
	public:
		static constexpr std::uint32_t kRecordType = 'RCPS';
		static constexpr std::uint32_t kRecordVersion = 2;

		static SoulStore& Get();
		static void       InstallHooks();  // gems of different souls no longer stack

		void OnSoulTrapped(SoulRecipe a_recipe);    // event thread: defers binding to the main thread
		void OnPlayerGemsChanged(bool a_consumed);  // a soul gem left or entered the player's inventory

		void OnSave(SKSE::SerializationInterface* a_intfc);
		void OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version, std::uint32_t a_length);
		void OnRevert();
		// Main thread: the bound gem shatters, its soul is gone. a_thrown: the gem lies in the world, not in the inventory.
		bool DestroyGemOf(const SoulRecipe& a_recipe, RE::ObjectRefHandle a_thrown = {});
		void SweepEmptied();  // main thread: release souls of reusable gems that were emptied in place
		void OnGameLoaded();  // after the save is fully loaded: remember which bound gems the player holds

		[[nodiscard]] std::optional<SoulRecipe> Find(const std::string& a_gemName) const;
		[[nodiscard]] bool IsBound(const char* a_name) const;  // any thread: is it the name of one of our gems?
		[[nodiscard]] std::optional<SoulRecipe> FindThrown(RE::TESObjectREFR* a_gem) const;  // a gem lying in the world
		[[nodiscard]] std::optional<SoulRecipe> LastInInventory() const;  // newest bound gem the player holds
		[[nodiscard]] std::size_t       Count() const;
		struct GemInfo
		{
			std::string gem;   // its name, the key
			std::string soul;
			bool        carried{ false };  // in the player's inventory when last looked
		};
		[[nodiscard]] std::vector<GemInfo> Gems() const;  // any thread

	private:
		void Bind(const SoulRecipe& a_recipe);
		bool NameGem(RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list, const SoulRecipe& a_recipe, std::string& a_outName);
		static void DumpGems();
		void SplitMergedGems();  // main thread: takes apart stacks of named gems the game merged
		void Trim();  // under the lock: keeps the number of recipes in bounds
		std::string UniqueName(const std::string& a_wanted) const;
		std::set<std::string> PlayerGemNames() const;

		mutable std::mutex                     mutex_;
		std::map<std::string, SoulRecipe>      recipes_;    // key: custom gem name
		std::set<std::string>                  inPlayer_;   // bound gems last seen in the player's inventory
		std::vector<std::string>               order_;      // bind order, newest last, saved in the co-save
	};
}
