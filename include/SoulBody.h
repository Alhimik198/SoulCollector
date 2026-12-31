#pragma once

#include "Recipe.h"

namespace SoulCollector
{
	// The NPC record a summoned soul lives on. It is a copy of the original's looks and abilities made for the
	// summon alone, without the original's packages, scripts, factions and relations: a copy placed on the original
	// record would live the original's life (go home to sleep in the middle of a fight). The original is never changed.
	//
	// The engine's own TESNPC::Copy also sets faceNPC to the source, and the head file is found by following faceNPC
	// to its root, exactly as for randomly generated bandits: the face is the original's, face mods included.
	//
	// Records are temporary forms: never saved. Main thread only.
	class SoulBody
	{
	public:
		static RE::TESNPC* Acquire(const SoulRecipe& a_recipe);  // a free record of this soul, or a new one
		static void        Release(const SoulRecipe& a_recipe, RE::FormID a_body);  // the summon is gone: may be reused
		static void        Forget();                                               // the game is being unloaded, its forms with it
		static void        SetPackage(RE::TESNPC* a_body, RE::FormID a_package);   // the only package the record has
		static void        KeepOutOfSave(RE::TESForm* a_form);                     // a created form that the game can still find by ID
		static bool        IsKeptOut(const RE::TESForm* a_form);
		static void        Unregister(RE::TESForm* a_form);                        // frees its ID; only for what is out of use
	};
}
