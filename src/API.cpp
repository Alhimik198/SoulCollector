#include "PCH.h"
#include "SoulCollectorAPI.h"
#include "Bestiary.h"
#include "Lang.h"
#include "Summons.h"
#include "UI/Ui.h"

namespace
{
	using namespace SoulCollector;

	template <std::size_t N>
	void Copy(char (&a_dst)[N], std::string_view a_src)
	{
		const auto n = std::min(a_src.size(), N - 1);
		std::memcpy(a_dst, a_src.data(), n);
		a_dst[n] = '\0';
	}

	void Fill(const BestiaryEntry& a_e, SoulCollectorAPI::EntryInfo* a_out)
	{
		*a_out = {};
		Copy(a_out->key, a_e.key);
		Copy(a_out->name, a_e.sample.name);
		Copy(a_out->race, a_e.sample.raceName);
		Copy(a_out->category, a_e.sample.category);
		Copy(a_out->group, a_e.sample.group);
		Copy(a_out->location, a_e.sample.location);
		a_out->level = a_e.sample.level;
		a_out->count = a_e.count;
		a_out->firstDay = a_e.firstDay;
		a_out->lastDay = a_e.lastDay;
		a_out->isNPC = a_e.sample.isNPC;
		a_out->unique = a_e.sample.unique;
	}

	std::uint32_t GetEntryCount() { return static_cast<std::uint32_t>(Bestiary::Get().Count()); }

	bool GetEntry(std::uint32_t a_index, SoulCollectorAPI::EntryInfo* a_out)
	{
		if (!a_out) {
			return false;
		}
		const auto all = Bestiary::Get().Snapshot();
		if (a_index >= all.size()) {
			return false;
		}
		Fill(all[a_index], a_out);
		return true;
	}

	bool GetEntryByKey(const char* a_key, SoulCollectorAPI::EntryInfo* a_out)
	{
		if (!a_key || !a_out) {
			return false;
		}
		auto e = Bestiary::Get().Find(a_key);
		if (!e) {
			return false;
		}
		Fill(*e, a_out);
		return true;
	}

	bool SummonExhibit(const char* a_key)
	{
		auto e = a_key ? Bestiary::Get().Find(a_key) : std::nullopt;
		if (!e) {
			return false;
		}
		SKSE::GetTaskInterface()->AddTask([recipe = e->sample]() { Summons::Get().SummonExhibit(recipe); });
		return true;
	}

	void DismissAll()
	{
		SKSE::GetTaskInterface()->AddTask([]() { Summons::Get().DismissAll(); });
	}

	// What DismissAll would send away: the Hall of Souls stays, so it isn't counted.
	std::uint32_t GetActiveSummonCount()
	{
		const auto list = Summons::Get().Published();
		return static_cast<std::uint32_t>(std::ranges::count_if(list, [](const SummonInfo& s) { return s.kind != SummonKind::kHall; }));
	}

	void AddNewEntryListener(SoulCollectorAPI::NewEntryCallback a_fn, void* a_user)
	{
		if (a_fn) {
			Bestiary::Get().AddListener([a_fn, a_user](const std::string& a_key) { a_fn(a_key.c_str(), a_user); });
		}
	}

	const char* GetCollectionLabel(const char* a_id) { return Lang::T(a_id); }

	const SoulCollectorAPI::Interface g_api{
		SoulCollectorAPI::kVersion,
		[]() { UI::Open(); },
		[]() { UI::Close(); },
		[]() { return UI::IsOpen(); },
		GetEntryCount,
		GetEntry,
		GetEntryByKey,
		SummonExhibit,
		DismissAll,
		GetActiveSummonCount,
		AddNewEntryListener,
		GetCollectionLabel,
	};
}

extern "C" __declspec(dllexport) const SoulCollectorAPI::Interface* SoulCollector_GetAPI(std::uint32_t a_minVersion)
{
	return a_minVersion <= SoulCollectorAPI::kVersion ? &g_api : nullptr;
}
