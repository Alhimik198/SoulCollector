#pragma once

#include "Recipe.h"

namespace SoulCollector
{
	struct Config
	{
		bool  captureNPCs{ true };
		bool  captureCreatures{ true };
		bool  logRecipes{ true };
		std::string gemNameFormat{ "{gem} ({soul})" };
		std::uint32_t projectionKey{ 0x25 };  // DIK_K
		float         projectionDuration{ 30.0f };
		float         projectionDistance{ 150.0f };
		FormKey       projectionShader{ "Skyrim.esm", 0x03B6CB };  // GhostFXShader

		bool  enableAlly{ true };   // the gem calls an ally; 0 = memory projection
		float allyDuration{ 120.0f };
		float allyCooldown{ 60.0f };
		float statMultiplier{ 1.0f };
		float maxAllyScale{ 1.5f };

		static Config& Get();
		void           Load();
	};
}
