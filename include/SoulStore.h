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
		static constexpr std::uint32_t kRecordVersion = 1;

		static SoulStore& Get();

		void OnSoulTrapped(SoulRecipe a_recipe);    // event thread: defers binding to the main thread
		void OnPlayerGemsChanged(bool a_consumed);  // a soul gem left or entered the player's inventory

		void OnSave(SKSE::SerializationInterface* a_intfc);
		void OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version, std::uint32_t a_length);
		void OnRevert();
		void OnGameLoaded();  // after the save is fully loaded: remember which bound gems the player holds

		[[nodiscard]] const SoulRecipe* Find(const std::string& a_gemName) const;
		[[nodiscard]] std::size_t       Count() const;

		struct GemSnapshot
		{
			std::map<std::pair<RE::FormID, int>, int> unnamedSouls;  // (gem base, soul level) -> unnamed ExtraSoul count
			std::map<RE::FormID, int>                 totals;        // gem base -> total count
		};

	private:
		static GemSnapshot TakeSnapshot();
		void TryBind(std::shared_ptr<SoulRecipe> a_recipe, GemSnapshot a_before, int a_attempt);
		bool NameGem(RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_list, const SoulRecipe& a_recipe, std::string& a_outName);
		static void DumpGems();
		std::string UniqueName(const std::string& a_wanted) const;
		std::set<std::string> PlayerGemNames() const;

		mutable std::mutex                     mutex_;
		std::map<std::string, SoulRecipe>      recipes_;    // key: custom gem name
		std::set<std::string>                  inPlayer_;   // bound gems last seen in the player's inventory
	};
}
