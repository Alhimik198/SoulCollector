#pragma once

#include "Recipe.h"

namespace SoulCollector
{
	enum class SummonKind : std::uint8_t
	{
		kMemory,   // from a gem, frozen ghost for a while (bEnableAlly = 0)
		kAlly,     // from a gem, fights for the player
		kExhibit,  // from the bestiary, free, never fights
	};

	struct SummonInfo
	{
		RE::FormID    formID{ 0 };
		std::string   name;
		SummonKind    kind{ SummonKind::kExhibit };
		bool          following{ false };
		float         remaining{ -1.0f };  // seconds, -1 = no limit
	};

	// All souls called into the world: memories, allies and bestiary exhibits. Main thread only.
	class Summons
	{
	public:
		static constexpr std::uint32_t kRecordType = 'SUMN';
		static constexpr std::uint32_t kRecordVersion = 2;

		static Summons& Get();

		void CallFromGem(const SoulRecipe& a_recipe);   // ally or memory, by config
		bool SummonExhibit(const SoulRecipe& a_recipe); // false when the limit is reached
		void SetFollowing(RE::FormID a_id, bool a_follow);
		void ToggleInSight();                           // the exhibit under the crosshair
		void Dismiss(RE::FormID a_id);
		void DismissAll();
		void ClearMemories();                           // before saving

		void Tick(float a_delta);
		void TickCooldowns(float a_delta);

		[[nodiscard]] bool HasExhibit(const std::string& a_name) const;
		[[nodiscard]] bool IsSummon(const RE::TESObjectREFR* a_ref) const;
		[[nodiscard]] std::vector<SummonInfo> List() const;       // main thread
		[[nodiscard]] std::vector<SummonInfo> Published() const;  // any thread: copy refreshed every tick

		void OnSave(SKSE::SerializationInterface* a_intfc);
		void OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version);
		void OnGameLoaded();  // adopts summons saved with the game
		void OnRevert();

	private:
		struct Slot
		{
			RE::ObjectRefHandle handle;
			SoulRecipe          recipe;
			SummonKind          kind{ SummonKind::kExhibit };
			bool                following{ false };
			float               elapsed{ 0.0f };
			bool                dressed{ false };
			bool                shaded{ false };
			float               deadFor{ 0.0f };
			float               sinceUpkeep{ 0.0f };
			int                 ring{ -1 };  // exhibit place around the player
		};

		struct Pending
		{
			RE::FormID  formID{ 0 };
			SoulRecipe  recipe;
			SummonKind  kind{ SummonKind::kExhibit };
			bool        following{ false };
			float       elapsed{ 0.0f };
		};

		RE::Actor* Place(const SoulRecipe& a_recipe, float a_angleOffset, float a_distance, float a_maxScale);
		void       ApplyKind(RE::Actor* a_actor, Slot& a_slot, bool a_fresh);
		void       MakeAlly(RE::Actor* a_actor, const SoulRecipe& a_recipe);
		void       MakeExhibit(RE::Actor* a_actor);
		void       SyncAllyHealth(RE::Actor* a_actor);
		void       Remove(Slot& a_slot);
		static void Dress(RE::Actor* a_actor, const SoulRecipe& a_recipe);
		static void KeepFollowing(RE::Actor* a_actor, bool a_force);
		static void Neutralize(RE::Actor* a_actor);
		int        FreeExhibitIndex() const;

		std::vector<Slot>            slots_;
		std::vector<Pending>         pending_;
		std::map<std::string, float> cooldowns_;  // soul name -> seconds until it can be called from a gem again
		mutable std::mutex           publishedMutex_;
		std::vector<SummonInfo>      published_;
	};
}
