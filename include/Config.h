#pragma once

namespace SoulCollector
{
	struct Config
	{
		bool  captureNPCs{ true };
		bool  captureCreatures{ true };
		bool  logRecipes{ true };
		bool  enableAlly{ false };
		float statMultiplier{ 1.0f };
		float maxAllyScale{ 1.5f };

		static Config& Get();
		void           Load();
	};
}
