#include "PCH.h"
#include "Recipe.h"

namespace SoulCollector
{
	namespace
	{
		using AV = RE::ActorValue;

		// Values worth keeping for an ally: pools, skills, resistances, movement.
		constexpr AV kCapturedValues[] = {
			AV::kHealth, AV::kMagicka, AV::kStamina,
			AV::kHealRate, AV::kMagickaRate, AV::kStaminaRate,
			AV::kOneHanded, AV::kTwoHanded, AV::kArchery, AV::kBlock, AV::kSmithing,
			AV::kHeavyArmor, AV::kLightArmor, AV::kPickpocket, AV::kLockpicking, AV::kSneak,
			AV::kAlchemy, AV::kSpeech, AV::kAlteration, AV::kConjuration, AV::kDestruction,
			AV::kIllusion, AV::kRestoration, AV::kEnchanting,
			AV::kDamageResist, AV::kResistFire, AV::kResistFrost, AV::kResistShock,
			AV::kResistMagic, AV::kPoisonResist, AV::kResistDisease,
			AV::kUnarmedDamage, AV::kSpeedMult, AV::kMass,
			AV::kAggression, AV::kConfidence,
		};

		void PushKey(std::vector<FormKey>& a_out, const RE::TESForm* a_form)
		{
			if (auto key = FormKey::Of(a_form); !key.Empty()) {
				if (std::ranges::find_if(a_out, [&](const FormKey& k) { return k.plugin == key.plugin && k.localID == key.localID; }) == a_out.end()) {
					a_out.push_back(std::move(key));
				}
			}
		}

		// Leveled actors get a temporary (FF) base that is gone after reload; walk to a persistent record.
		const RE::TESNPC* PersistentBase(RE::Actor* a_actor)
		{
			const RE::TESNPC* npc = a_actor->GetActorBase();
			if (npc && !npc->IsDynamicForm()) {
				return npc;
			}
			if (auto* tmpl = a_actor->GetTemplateBase(); tmpl && !tmpl->IsDynamicForm()) {
				return tmpl;
			}
			if (npc) {
				if (auto* face = npc->GetRootFaceNPC(); face && !face->IsDynamicForm()) {
					return face;
				}
			}
			return nullptr;
		}

		// GetSoulSize reports none for many creatures; the game derives the soul from the actor level
		// using these settings (defaults 4/16/28/38).
		std::uint32_t CreatureSoulLevel(RE::Actor* a_actor)
		{
			if (const auto direct = static_cast<std::uint32_t>(a_actor->GetSoulSize()); direct != 0) {
				return direct;
			}
			auto setting = [](const char* a_name, int a_def) {
				auto* gs = RE::GameSettingCollection::GetSingleton();
				auto* s = gs ? gs->GetSetting(a_name) : nullptr;
				return s ? static_cast<int>(s->GetInteger()) : a_def;
			};
			const int level = a_actor->GetLevel();
			if (level >= setting("iGrandSoulActorLevel", 38)) {
				return static_cast<std::uint32_t>(RE::SOUL_LEVEL::kGrand);
			}
			if (level >= setting("iGreaterSoulActorLevel", 28)) {
				return static_cast<std::uint32_t>(RE::SOUL_LEVEL::kGreater);
			}
			if (level >= setting("iCommonSoulActorLevel", 16)) {
				return static_cast<std::uint32_t>(RE::SOUL_LEVEL::kCommon);
			}
			if (level >= setting("iLesserSoulActorLevel", 4)) {
				return static_cast<std::uint32_t>(RE::SOUL_LEVEL::kLesser);
			}
			return static_cast<std::uint32_t>(RE::SOUL_LEVEL::kPetty);
		}

		// Bestiary collection from race keywords and, for people and beasts, the factions they belonged to.
		void Classify(RE::Actor* a_actor, const RE::TESRace* a_race, SoulRecipe& a_r)
		{
			auto has = [&](const char* a_kw) { return a_race && a_race->HasKeywordString(a_kw); };
			auto inFaction = [&](RE::FormID a_id) {
				auto* f = RE::TESForm::LookupByID<RE::TESFaction>(a_id);
				return f && a_actor->IsInFaction(f);
			};
			if (has("ActorTypeDragon")) {
				a_r.category = "dragons";
			} else if (has("ActorTypeDaedra")) {
				a_r.category = "daedra";
			} else if (has("ActorTypeDwarven")) {
				a_r.category = "dwarven";
			} else if (has("ActorTypeUndead") && !a_r.isNPC) {
				a_r.category = "undead";
			} else if (a_r.isNPC) {
				a_r.category = "people";
				struct G { RE::FormID id; const char* group; };
				static constexpr G kGroups[] = {
					{ 0x027242, "vampires" }, { 0x01BCC0, "bandits" }, { 0x043599, "forsworn" },
					{ 0x039F26, "thalmor" }, { 0x034B74, "necromancers" }, { 0x026724, "warlocks" },
					{ 0x0AA0A4, "silverhand" }, { 0x02BF9A, "imperials" }, { 0x02BF9B, "stormcloaks" },
				};
				for (const auto& g : kGroups) {
					if (inFaction(g.id)) {
						a_r.group = g.group;
						break;
					}
				}
				if (a_r.group.empty()) {
					a_r.group = a_actor->IsGuard() ? "guards" : "townsfolk";
				}
			} else if (has("ActorTypeAnimal")) {
				a_r.category = inFaction(0x02E893) || inFaction(0x03E093) ? "predators" : "animals";
			} else if (has("ActorTypeUndead")) {
				a_r.category = "undead";
			} else {
				a_r.category = "other";
			}
		}

		nlohmann::json KeyJson(const FormKey& a_key)
		{
			return a_key.Empty() ? nlohmann::json(nullptr) : nlohmann::json(a_key.Str());
		}

		FormKey KeyFromJson(const nlohmann::json& a_json)
		{
			return a_json.is_string() ? FormKey::Parse(a_json.get<std::string>()) : FormKey{};
		}

		nlohmann::json KeysJson(const std::vector<FormKey>& a_keys)
		{
			auto arr = nlohmann::json::array();
			for (const auto& k : a_keys) {
				arr.push_back(KeyJson(k));
			}
			return arr;
		}

		std::vector<FormKey> KeysFromJson(const nlohmann::json& a_json)
		{
			std::vector<FormKey> out;
			if (a_json.is_array()) {
				for (const auto& j : a_json) {
					if (auto k = KeyFromJson(j); !k.Empty()) {
						out.push_back(std::move(k));
					}
				}
			}
			return out;
		}
	}

	FormKey FormKey::Of(const RE::TESForm* a_form)
	{
		if (!a_form || a_form->IsDynamicForm()) {
			return {};
		}
		const auto* file = a_form->GetFile(0);
		if (!file) {
			return {};
		}
		FormKey key;
		key.plugin = std::string(file->GetFilename());
		key.localID = a_form->GetLocalFormID();
		return key;
	}

	std::string FormKey::Str() const
	{
		return Empty() ? std::string() : std::format("{}|{:06X}", plugin, localID);
	}

	FormKey FormKey::Parse(std::string_view a_text)
	{
		const auto bar = a_text.rfind('|');
		if (bar == std::string_view::npos) {
			return {};
		}
		FormKey key;
		key.plugin = a_text.substr(0, bar);
		if (std::from_chars(a_text.data() + bar + 1, a_text.data() + a_text.size(), key.localID, 16).ec != std::errc{}) {
			return {};
		}
		return key;
	}

	RE::TESForm* FormKey::Resolve() const
	{
		if (Empty()) {
			return nullptr;
		}
		auto* dh = RE::TESDataHandler::GetSingleton();
		return dh ? dh->LookupForm(localID, plugin) : nullptr;
	}

	bool SoulRecipe::OwnSpell(const RE::SpellItem* a_spell, std::initializer_list<const RE::TESForm*> a_records)
	{
		if (!a_spell) {
			return false;
		}
		if (a_spell->GetSpellType() == RE::MagicSystem::SpellType::kSpell && a_spell->GetAssociatedSkill() != RE::ActorValue::kNone &&
			a_spell->CalculateMagickaCost(nullptr) > 0.0f) {
			return true;
		}
		// Anything else is the NPC's own when it comes from a plugin that made or changed the NPC, or from a master of one.
		const auto* origin = a_spell->GetFile(0);
		if (!origin) {
			return false;
		}
		for (const auto* record : a_records) {
			if (!record || !record->sourceFiles.array) {
				continue;
			}
			for (const auto* file : *record->sourceFiles.array) {
				if (!file) {
					continue;
				}
				if (file == origin) {
					return true;
				}
				for (std::uint32_t i = 0; file->masterPtrs && i < file->masterCount; ++i) {
					if (file->masterPtrs[i] == origin) {
						return true;
					}
				}
			}
		}
		return false;
	}

	std::optional<SoulRecipe> SoulRecipe::Capture(RE::Actor* a_target)
	{
		if (!a_target) {
			return std::nullopt;
		}
		const auto* base = PersistentBase(a_target);
		if (!base) {
			logger::warn("Capture: {:08X} has no persistent base record, skipped", a_target->GetFormID());
			return std::nullopt;
		}

		SoulRecipe r;
		r.trappedFormID = a_target->GetFormID();
		if (const char* n = a_target->GetDisplayFullName(); n && *n) {
			r.name = n;
		}
		r.base = FormKey::Of(base);

		const auto* liveBase = a_target->GetActorBase();
		if (liveBase) {
			r.female = liveBase->IsFemale();
			if (const auto* face = const_cast<RE::TESNPC*>(liveBase)->GetRootFaceNPC()) {
				r.faceNPC = FormKey::Of(face);
			}
			r.npcClass = FormKey::Of(liveBase->npcClass);
			r.combatStyle = FormKey::Of(liveBase->combatStyle);
			r.voice = FormKey::Of(liveBase->voiceType);
			r.weight = liveBase->weight;
		}
		auto* race = a_target->GetRace();
		r.race = FormKey::Of(race);
		r.isNPC = race && race->HasKeywordString("ActorTypeNPC");
		r.scale = a_target->GetScale();
		if (race && race->GetName()) {
			r.raceName = race->GetName();
		}
		r.unique = r.isNPC && base->IsUnique();
		Classify(a_target, race, r);
		// NPC souls are black: GetSoulSize reports none for them, the game stores them as grand.
		r.blackSoul = r.isNPC;
		r.soulLevel = r.isNPC ? static_cast<std::uint32_t>(RE::SOUL_LEVEL::kGrand) : CreatureSoulLevel(a_target);

		// Worn armor and clothing straight from the inventory, so generated outfits are kept as rolled.
		for (const auto& [obj, data] : a_target->GetInventory()) {
			const auto& entry = data.second;
			if (obj && entry && entry->IsWorn() && obj->Is(RE::FormType::Armor)) {
				PushKey(r.worn, obj);
			}
		}
		r.rightHand = FormKey::Of(a_target->GetEquippedObject(false));
		r.leftHand = FormKey::Of(a_target->GetEquippedObject(true));

		// Stats for the optional ally mode.
		r.level = a_target->GetLevel();
		auto* avOwner = a_target->AsActorValueOwner();
		for (auto av : kCapturedValues) {
			if (avOwner) {
				r.values.push_back({ av, avOwner->GetBaseActorValue(av) });
			}
		}
		if (liveBase) {
			if (const auto* list = liveBase->actorEffects; list && list->spells) {
				for (std::uint32_t i = 0; i < list->numSpells; ++i) {
					if (OwnSpell(list->spells[i], { base, r.faceNPC.Resolve() })) {
						PushKey(r.spells, list->spells[i]);
					}
				}
			}
			for (std::uint32_t i = 0; liveBase->perks && i < liveBase->perkCount; ++i) {
				PushKey(r.perks, liveBase->perks[i].perk);
			}
		}
		// Spells added while playing: only real ones, with a school and a price. Whatever else mods add is their own business.
		for (auto* spell : a_target->GetActorRuntimeData().addedSpells) {
			if (spell && OwnSpell(spell, {})) {
				PushKey(r.spells, spell);
			}
		}

		// Memory: where and when.
		if (auto* loc = a_target->GetCurrentLocation(); loc && loc->GetName() && *loc->GetName()) {
			r.location = loc->GetName();
		} else if (auto* cell = a_target->GetParentCell(); cell && cell->GetName()) {
			r.location = cell->GetName();
		}
		if (auto* cal = RE::Calendar::GetSingleton()) {
			r.gameDaysPassed = cal->GetDaysPassed();
		}
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			r.playerLevel = player->GetLevel();
		}
		return r;
	}

	nlohmann::json SoulRecipe::ToJson() const
	{
		nlohmann::json j;
		j["v"] = 1;
		j["name"] = name;
		j["base"] = KeyJson(base);
		j["face"] = KeyJson(faceNPC);
		j["race"] = KeyJson(race);
		j["npc"] = isNPC;
		j["raceName"] = raceName;
		j["unique"] = unique;
		j["category"] = category;
		j["group"] = group;
		j["female"] = female;
		j["scale"] = scale;
		j["weight"] = weight;
		j["class"] = KeyJson(npcClass);
		j["style"] = KeyJson(combatStyle);
		j["voice"] = KeyJson(voice);
		j["worn"] = KeysJson(worn);
		j["right"] = KeyJson(rightHand);
		j["left"] = KeyJson(leftHand);
		j["soul"] = soulLevel;
		j["black"] = blackSoul;
		j["trapped"] = std::format("{:08X}", trappedFormID);
		j["level"] = level;
		auto vals = nlohmann::json::object();
		for (const auto& v : values) {
			vals[std::to_string(static_cast<int>(v.av))] = v.base;
		}
		j["values"] = vals;
		j["spells"] = KeysJson(spells);
		j["perks"] = KeysJson(perks);
		j["location"] = location;
		j["day"] = gameDaysPassed;
		j["playerLevel"] = playerLevel;
		return j;
	}

	SoulRecipe SoulRecipe::FromJson(const nlohmann::json& a_json)
	{
		SoulRecipe r;
		r.name = a_json.value("name", "");
		r.base = KeyFromJson(a_json.value("base", nlohmann::json()));
		r.faceNPC = KeyFromJson(a_json.value("face", nlohmann::json()));
		r.race = KeyFromJson(a_json.value("race", nlohmann::json()));
		r.isNPC = a_json.value("npc", false);
		r.raceName = a_json.value("raceName", "");
		r.unique = a_json.value("unique", false);
		r.category = a_json.value("category", r.isNPC ? "people" : "other");
		r.group = a_json.value("group", "");
		r.female = a_json.value("female", false);
		r.scale = a_json.value("scale", 1.0f);
		r.weight = a_json.value("weight", -1.0f);
		r.npcClass = KeyFromJson(a_json.value("class", nlohmann::json()));
		r.combatStyle = KeyFromJson(a_json.value("style", nlohmann::json()));
		r.voice = KeyFromJson(a_json.value("voice", nlohmann::json()));
		r.worn = KeysFromJson(a_json.value("worn", nlohmann::json()));
		r.rightHand = KeyFromJson(a_json.value("right", nlohmann::json()));
		r.leftHand = KeyFromJson(a_json.value("left", nlohmann::json()));
		r.soulLevel = a_json.value("soul", 0u);
		r.blackSoul = a_json.value("black", false);
		if (auto it = a_json.find("trapped"); it != a_json.end() && it->is_string()) {
			const auto t = it->get<std::string>();
			std::from_chars(t.data(), t.data() + t.size(), r.trappedFormID, 16);
		}
		r.level = a_json.value("level", static_cast<std::uint16_t>(1));
		if (auto it = a_json.find("values"); it != a_json.end() && it->is_object()) {
			for (const auto& [k, v] : it->items()) {
				int id = 0;
				if (v.is_number() && std::from_chars(k.data(), k.data() + k.size(), id).ec == std::errc{}) {
					r.values.push_back({ static_cast<RE::ActorValue>(id), v.get<float>() });
				}
			}
		}
		r.spells = KeysFromJson(a_json.value("spells", nlohmann::json()));
		r.perks = KeysFromJson(a_json.value("perks", nlohmann::json()));
		r.location = a_json.value("location", "");
		r.gameDaysPassed = a_json.value("day", 0.0f);
		r.playerLevel = a_json.value("playerLevel", static_cast<std::uint16_t>(1));
		return r;
	}
}
