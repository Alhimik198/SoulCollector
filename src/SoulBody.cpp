#include "PCH.h"
#include "SoulBody.h"

namespace SoulCollector
{
	namespace
	{
		constexpr RE::FormID kPlayerFaction = 0x00000DB1;

		constexpr std::uint32_t kTemporary = 0x4000;  // form flag: the save system skips it

		std::multimap<std::string, RE::FormID> g_free;
		std::vector<RE::TESNPC*>               g_all;  // every record made in this game

		std::string Signature(const SoulRecipe& a_r)
		{
			return std::format("{}|{}|{}|{}", a_r.name, a_r.base.Str(), a_r.faceNPC.Str(), a_r.trappedFormID);
		}

		template <class T>
		T* Form(const FormKey& a_key)
		{
			auto* form = a_key.Resolve();
			return form ? form->As<T>() : nullptr;
		}

		void DropServiceSpells(RE::TESNPC* a_npc, const RE::TESForm* a_source, const RE::TESForm* a_base)
		{
			auto* list = a_npc->actorEffects;
			std::vector<RE::SpellItem*> foreign;
			for (std::uint32_t i = 0; list && list->spells && i < list->numSpells; ++i) {
				if (list->spells[i] && !SoulRecipe::OwnSpell(list->spells[i], { a_source, a_base })) {
					foreign.push_back(list->spells[i]);
				}
			}
			for (auto* spell : foreign) {
				list->RemoveSpell(spell);
			}
		}

		void Strip(RE::TESNPC* a_npc)
		{
			// The lists are the copy's own (the engine copies them element by element), so clearing them is safe.
			a_npc->aiPackages.packages.clear();
			a_npc->factions.clear();
			if (auto* player = RE::TESForm::LookupByID<RE::TESFaction>(kPlayerFaction)) {
				RE::FACTION_RANK rank{};
				rank.faction = player;
				rank.rank = 0;
				a_npc->factions.push_back(rank);
			}
			a_npc->spectatorOverRidePackList = nullptr;
			a_npc->observeCorpseOverRidePackList = nullptr;
			a_npc->guardWarnOverRidePackList = nullptr;
			a_npc->enterCombatOverRidePackList = nullptr;
			a_npc->crimeFaction = nullptr;
			a_npc->giftFilter = nullptr;
			a_npc->deathItem = nullptr;
			// No template: the game must not fill the record from a leveled list again.
			a_npc->baseTemplateForm = nullptr;
			a_npc->actorData.templateUseFlags = {};
			using Flag = RE::ACTOR_BASE_DATA::Flag;
			a_npc->actorData.actorBaseFlags.reset(Flag::kEssential, Flag::kProtected, Flag::kUnique, Flag::kRespawn,
				Flag::kUsesTemplate, Flag::kPCLevelMult, Flag::kIsChargenFacePreset, Flag::kIsGhost, Flag::kInvulnerable);
		}
	}

	void SoulBody::KeepOutOfSave(RE::TESForm* a_form)
	{
		// The engine's own SetTemporary also takes the form out of the table of all forms. An actor must stay there: when
		// the game disables it, it makes a new movement controller, which finds its actor by form ID, and crashes on none.
		using func_t = void(RE::BGSSaveLoadGame*, RE::TESForm*);
		static REL::Relocation<func_t> dropChanges{ RELOCATION_ID(34660, 35583) };
		if (auto* saves = RE::BGSSaveLoadGame::GetSingleton()) {
			dropChanges(saves, a_form);
		}
		a_form->formFlags |= kTemporary;
	}

	bool SoulBody::IsKeptOut(const RE::TESForm* a_form) { return (a_form->formFlags & kTemporary) != 0; }

	void SoulBody::Unregister(RE::TESForm* a_form)
	{
		using func_t = void(RE::TESForm*);
		static REL::Relocation<func_t> setTemporary{ RELOCATION_ID(14485, 14642) };
		a_form->formFlags &= ~kTemporary;  // it does nothing to a form that has the flag already
		setTemporary(a_form);
	}

	RE::TESNPC* SoulBody::Acquire(const SoulRecipe& a_recipe)
	{
		if (auto it = g_free.find(Signature(a_recipe)); it != g_free.end()) {
			auto* npc = RE::TESForm::LookupByID<RE::TESNPC>(it->second);
			g_free.erase(it);
			if (npc && npc->IsDynamicForm()) {
				return npc;
			}
		}
		// The face NPC carries the face that was rolled for generated NPCs; fall back to the base record.
		auto* base = Form<RE::TESNPC>(a_recipe.base);
		auto* source = Form<RE::TESNPC>(a_recipe.faceNPC);
		if (!source) {
			source = base;
		}
		if (!source) {
			return nullptr;
		}
		auto* factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::TESNPC>();
		auto* npc = factory ? factory->Create() : nullptr;
		if (!npc) {
			logger::error("Could not create an NPC record for '{}'", a_recipe.name);
			return nullptr;
		}
		npc->Copy(source);
		Strip(npc);
		DropServiceSpells(npc, source, base);
		if (npc->faceNPC != source) {
			logger::warn("Record {:08X} of '{}': the face was not linked, linking it", npc->GetFormID(), a_recipe.name);
			npc->faceNPC = source;
		}
		// What a generated NPC took from its template and not from its face record.
		if (auto* race = Form<RE::TESRace>(a_recipe.race)) {
			npc->race = race;
		}
		if (auto* cls = Form<RE::TESClass>(a_recipe.npcClass); cls || base) {
			npc->npcClass = cls ? cls : base->npcClass;
		}
		if (auto* style = Form<RE::TESCombatStyle>(a_recipe.combatStyle); style || base) {
			npc->combatStyle = style ? style : base->combatStyle;
		}
		if (auto* voice = Form<RE::BGSVoiceType>(a_recipe.voice)) {
			npc->voiceType = voice;
		}
		if (a_recipe.weight >= 0.0f) {
			npc->weight = a_recipe.weight;
		}
		npc->actorData.level = std::max<std::uint16_t>(a_recipe.level, 1);
		if (a_recipe.isNPC) {
			npc->defaultOutfit = nullptr;  // the soul wears what it was caught in (Summons::Dress)
			npc->sleepOutfit = nullptr;
		}
		if (!a_recipe.name.empty()) {
			npc->fullName = a_recipe.name;
		}
		g_all.push_back(npc);
		KeepOutOfSave(npc);  // last: also drops the changes the copying registered
		logger::info("Record {:08X} made for '{}' from {:08X}", npc->GetFormID(), a_recipe.name, source->GetFormID());
		return npc;
	}

	void SoulBody::Release(const SoulRecipe& a_recipe, RE::FormID a_body)
	{
		// Kept, not deleted: the game may still hold the record for a while after the actor is gone. The next summon
		// of the same soul takes it, so there are never more records than souls called at once.
		if (a_body) {
			g_free.emplace(Signature(a_recipe), a_body);
		}
	}

	void SoulBody::Forget()
	{
		// The loaded game may have forms of its own with these IDs.
		for (auto* npc : g_all) {
			Unregister(npc);
		}
		g_all.clear();
		g_free.clear();
	}

	void SoulBody::SetPackage(RE::TESNPC* a_body, RE::FormID a_package)
	{
		auto* package = RE::TESForm::LookupByID<RE::TESPackage>(a_package);
		if (!a_body || !package) {
			return;
		}
		auto& list = a_body->aiPackages.packages;
		if (list.empty()) {
			list.push_front(package);
		} else {
			list.front() = package;  // one pointer changes: AI threads never see a half-built list
		}
	}
}
