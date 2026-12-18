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
		bool IsProjection(const RE::TESObjectREFR* a_ref) const;

	private:
		void Dress(RE::Actor* a_actor, const SoulRecipe& a_recipe);

		RE::ObjectRefHandle current_;
		SoulRecipe          recipe_;
		float               elapsed_{ 0.0f };
		bool                dressed_{ false };
		bool                active_{ false };
	};
}
