#pragma once

#include "Recipe.h"

namespace SoulCollector
{
	// Memory projection: a frozen, ghostly copy of the trapped soul next to the player, for a while.
	class Projection
	{
	public:
		static Projection& Get();

		void Show(const SoulRecipe& a_recipe);  // main thread
		void Clear();                           // removes the current projection, if any
		void Tick(float a_delta);               // main thread, every unpaused frame
		void TickCooldowns(float a_delta);
		static void RemoveLeftover(RE::FormID a_id);  // an ally that was saved with the game
		[[nodiscard]] bool IsAlly() const { return active_ && ally_; }
		[[nodiscard]] RE::FormID CurrentFormID() const;
		bool IsProjection(const RE::TESObjectREFR* a_ref) const;

	private:
		void Dress(RE::Actor* a_actor, const SoulRecipe& a_recipe);
		void MakeAlly(RE::Actor* a_actor, const SoulRecipe& a_recipe);
		static void KeepFollowing(RE::Actor* a_actor);

		RE::ObjectRefHandle current_;
		SoulRecipe          recipe_;
		float               elapsed_{ 0.0f };
		bool                dressed_{ false };
		bool                active_{ false };
		bool                ally_{ false };
		float               deadFor_{ 0.0f };
		float               sincePackage_{ 0.0f };
		std::map<std::string, float> cooldowns_;  // soul name -> seconds until it can be called again
	};
}
