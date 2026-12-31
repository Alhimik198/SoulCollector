#pragma once

#include "Recipe.h"

namespace SoulCollector
{
	// One catalog entry per soul name: every wolf is "Wolf" (counted), a named character is its own entry.
	struct BestiaryEntry
	{
		std::string   key;          // display name, the dedupe key
		SoulRecipe    sample;       // first capture: used to call the exhibit
		std::uint32_t count{ 0 };   // souls of this name taken
		float         firstDay{ 0.0f };
		float         lastDay{ 0.0f };
		std::uint32_t order{ 0 };   // discovery order
	};

	// Collections shown as tabs, in this order.
	inline constexpr std::array<std::string_view, 9> kCollections{
		"animals", "predators", "undead", "daedra", "dragons", "dwarven", "people", "unique", "other"
	};

	class Bestiary
	{
	public:
		static constexpr std::uint32_t kRecordType = 'BSTY';
		static constexpr std::uint32_t kRecordVersion = 1;

		using NewEntryListener = std::function<void(const std::string& a_key)>;

		static Bestiary& Get();

		void Record(const SoulRecipe& a_recipe);  // any thread

		[[nodiscard]] std::vector<BestiaryEntry> Snapshot() const;  // sorted by discovery
		[[nodiscard]] std::optional<BestiaryEntry> Find(const std::string& a_key) const;
		[[nodiscard]] std::size_t Count() const;
		[[nodiscard]] std::uint32_t Revision() const { return revision_.load(); }  // changes whenever entries change
		[[nodiscard]] static bool InCollection(const BestiaryEntry& a_entry, std::string_view a_collection);

		void AddListener(NewEntryListener a_fn);

		void OnSave(SKSE::SerializationInterface* a_intfc);
		void OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version, std::uint32_t a_length);
		void OnRevert();

	private:
		mutable std::mutex                   mutex_;
		std::map<std::string, BestiaryEntry> entries_;
		std::uint32_t                        nextOrder_{ 0 };
		std::vector<NewEntryListener>        listeners_;
		std::atomic<std::uint32_t>           revision_{ 0 };
	};
}
