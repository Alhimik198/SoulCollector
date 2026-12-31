#pragma once

#include "Recipe.h"

namespace SoulCollector
{
	struct Config
	{
		bool  captureNPCs{ true };
		bool  captureCreatures{ true };
		bool  logRecipes{ false };
		bool  logMotion{ false };   // how each summon moves, once a second for 15 s after every order
		std::string gemNameFormat{ "{gem} ({soul})" };
		std::uint32_t projectionKey{ 0x25 };  // DIK_K
		float         projectionDuration{ 30.0f };
		float         projectionDistance{ 150.0f };
		FormKey       projectionShader{ "Skyrim.esm", 0x03B6CB };  // GhostFXShader

		bool  enableAlly{ true };   // the gem calls an ally; 0 = memory projection
		bool  dropCalls{ true };    // throwing a named gem out of the inventory calls its ally
		float allyDuration{ 120.0f };
		float allyCooldown{ 60.0f };
		std::string allyUpkeep{ "link" };  // link (shares the damage it takes) | magicka (drains magicka per second)
		float allyMagickaPerSecond{ 1.0f };
		float statMultiplier{ 1.0f };
		float maxAllyScale{ 1.5f };

		// [Bestiary] and hotkeys; a key of 0 means the action has no hotkey.
		std::uint32_t bestiaryKey{ 0x30 };  // DIK_B
		std::uint32_t orderKey{ 0 };
		std::uint32_t dismissKey{ 0 };
		int           maxExhibits{ 10 };
		int           maxHall{ 100 };
		std::string   windowMode{ "own" };  // own | framework (SKSE Menu Framework window, when installed)
		float         exhibitRadius{ 200.0f };
		std::string   language{ "en" };
		float         uiScale{ 1.0f };

		static Config& Get();
		void           Load();
		void           Save() const;  // writes the settings editable in the menu back to the INI
	};
}
