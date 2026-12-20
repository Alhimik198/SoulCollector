#pragma once

#include "Recipe.h"

namespace SoulCollector::Lore
{
	// Loads every *.json in SoulCollector/Lore next to the DLL (alphabetical; later files override).
	void Load();

	// Lore text for a soul in the current language: by exact name first, then by race. Empty if none.
	[[nodiscard]] std::string For(const SoulRecipe& a_recipe);

	// Field notes built from the captured data: toughness, resistances, best skills.
	[[nodiscard]] std::vector<std::string> FieldNotes(const SoulRecipe& a_recipe);
}
