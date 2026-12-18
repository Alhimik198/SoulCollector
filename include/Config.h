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

		bool  enableAlly{ false };
		float statMultiplier{ 1.0f };
		float maxAllyScale{ 1.5f };

		static Config& Get();
		void           Load();
	};
}
