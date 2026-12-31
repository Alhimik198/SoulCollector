#pragma once

namespace SoulCollector
{
	// A form identified by its plugin and local ID, so it survives load-order changes.
	struct FormKey
	{
		std::string   plugin;
		std::uint32_t localID{ 0 };

		[[nodiscard]] bool     Empty() const { return plugin.empty(); }
		[[nodiscard]] RE::TESForm* Resolve() const;
		static FormKey         Of(const RE::TESForm* a_form);  // empty for dynamic (FF) forms
		[[nodiscard]] std::string Str() const;                 // "Plugin.esp|00ABCD", empty when Empty()
		static FormKey         Parse(std::string_view a_text);
		bool                   operator==(const FormKey&) const = default;
	};

	struct ValueEntry
	{
		RE::ActorValue av{ RE::ActorValue::kNone };
		float          base{ 0.0f };
	};

	// Everything needed to bring the soul back as a projection or an ally.
	// Captured once, while the trapped actor is still loaded.
	struct SoulRecipe
	{
		// identity and appearance
		std::string   name;
		std::string   gem;       // name of the gem it is bound to, "" in the bestiary
		FormKey       base;      // persistent NPC record (template root for leveled actors)
		FormKey       faceNPC;   // NPC whose face is used (differs for generated leveled NPCs)
		FormKey       race;
		bool          isNPC{ false };
		bool          female{ false };
		float         scale{ 1.0f };       // as seen in the world: includes the height of the NPC record
		float         weight{ -1.0f };     // -1: not captured (souls caught before 1.0)
		FormKey       npcClass;            // class, combat style and voice as the game had rolled them
		FormKey       combatStyle;
		FormKey       voice;
		std::string   raceName;
		bool          unique{ false };   // unique NPC record (named character)
		std::string   category;          // bestiary collection: animals, predators, undead, daedra, dragons, dwarven, people, other
		std::string   group;             // people: faction group (bandits, thalmor...)
		std::vector<FormKey> worn;     // armor and clothing that was worn
		FormKey       rightHand;
		FormKey       leftHand;

		// soul
		std::uint32_t soulLevel{ 0 };  // RE::SOUL_LEVEL
		bool          blackSoul{ false };  // NPC soul: needs a black gem, counts as grand
		std::uint32_t trappedFormID{ 0 };

		// stats, used only by the optional ally mode
		std::uint16_t           level{ 1 };
		std::vector<ValueEntry> values;
		std::vector<FormKey>    spells;
		std::vector<FormKey>    perks;

		// memory
		std::string   location;
		float         gameDaysPassed{ 0.0f };
		std::uint16_t playerLevel{ 1 };

		// Is this spell the NPC's own? Mods hand out service abilities (visual effects, body physics...) to everybody while the
		// game starts, straight into the NPC records; they do not belong to the soul.
		static bool OwnSpell(const RE::SpellItem* a_spell, std::initializer_list<const RE::TESForm*> a_records);

		static std::optional<SoulRecipe> Capture(RE::Actor* a_target);
		[[nodiscard]] nlohmann::json     ToJson() const;
		static SoulRecipe                FromJson(const nlohmann::json& a_json);
	};
}
