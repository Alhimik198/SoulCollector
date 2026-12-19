#pragma once

// Soul Collector public API. Header-only for consumers (EleriumUI, other menus): no link dependency.
//
//   if (auto* api = SoulCollectorAPI::Get()) {
//       api->OpenBestiary();
//       for (std::uint32_t i = 0; i < api->GetEntryCount(); ++i) { SoulCollectorAPI::EntryInfo e{}; api->GetEntry(i, &e); ... }
//   }
//
// Call Get() after kPostLoad (SoulCollector.dll must be loaded). Functions are safe from the main thread and
// from UI/render threads; world changes (summons) are queued to the main thread.

#include <cstdint>
#include <windows.h>

namespace SoulCollectorAPI
{
	inline constexpr std::uint32_t kVersion = 1;

	struct EntryInfo
	{
		char          key[128];        // bestiary key (the soul's name); pass to SummonExhibit
		char          name[128];
		char          race[128];
		char          category[32];    // animals, predators, undead, daedra, dragons, dwarven, people, other
		char          group[32];       // people only: bandits, thalmor, guards, townsfolk...
		char          location[128];   // where it was first caught
		std::uint16_t level;
		std::uint32_t count;           // souls of this name caught
		float         firstDay;        // game days passed at first capture
		float         lastDay;
		bool          isNPC;
		bool          unique;          // named unique character
	};

	using NewEntryCallback = void (*)(const char* a_key, void* a_user);

	struct Interface
	{
		std::uint32_t version;  // kVersion of the providing DLL

		void (*OpenBestiary)();
		void (*CloseBestiary)();
		bool (*IsBestiaryOpen)();

		std::uint32_t (*GetEntryCount)();
		bool (*GetEntry)(std::uint32_t a_index, EntryInfo* a_out);         // discovery order
		bool (*GetEntryByKey)(const char* a_key, EntryInfo* a_out);

		bool (*SummonExhibit)(const char* a_key);                         // queued; false if the key is unknown
		void (*DismissAll)();
		std::uint32_t (*GetActiveSummonCount)();

		void (*AddNewEntryListener)(NewEntryCallback a_fn, void* a_user);  // called on the main thread

		const char* (*GetCollectionLabel)(const char* a_id);              // localized tab name for a category/group id
	};

	// Returns nullptr when Soul Collector is not installed or is older than a_minVersion.
	inline const Interface* Get(std::uint32_t a_minVersion = kVersion)
	{
		HMODULE dll = ::GetModuleHandleW(L"SoulCollector.dll");
		if (!dll) {
			return nullptr;
		}
		using Fn = const Interface* (*)(std::uint32_t);
		auto fn = reinterpret_cast<Fn>(::GetProcAddress(dll, "SoulCollector_GetAPI"));
		return fn ? fn(a_minVersion) : nullptr;
	}
}
