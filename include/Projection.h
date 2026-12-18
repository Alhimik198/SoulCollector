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

	private:
		void Dress(RE::Actor* a_actor, const SoulRecipe& a_recipe);

		RE::ObjectRefHandle current_;
		std::uint32_t       generation_{ 0 };
	};
}
