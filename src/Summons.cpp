#include "PCH.h"
#include "Summons.h"
#include "Config.h"
#include "Lang.h"

namespace SoulCollector
{
	namespace
	{
		constexpr RE::FormID kPlayerFaction = 0x00000DB1;
		constexpr RE::FormID kFollowPackage = 0x0010ACD1;  // HowlSummonedWolfFollowPlayer
		constexpr RE::FormID kLeftHandSlot = 0x00013F43;

		RE::Actor* ActorOf(const RE::ObjectRefHandle& a_handle)
		{
			auto ref = a_handle.get();
			return ref ? ref->As<RE::Actor>() : nullptr;
		}

		void Notify(const std::string& a_text)
		{
			RE::SendHUDMessage::ShowHUDMessage(a_text.c_str());
		}
	}

	Summons& Summons::Get()
	{
		static Summons s;
		return s;
	}

	// ---- placing ---------------------------------------------------------------------------------

	RE::Actor* Summons::Place(const SoulRecipe& a_recipe, float a_angleOffset, float a_distance, float a_maxScale)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell()) {
			return nullptr;
		}
		// The face NPC carries the face that was rolled for generated NPCs; fall back to the base record.
		auto* npc = a_recipe.faceNPC.Resolve() ? a_recipe.faceNPC.Resolve()->As<RE::TESNPC>() : nullptr;
		if (!npc) {
			npc = a_recipe.base.Resolve() ? a_recipe.base.Resolve()->As<RE::TESNPC>() : nullptr;
		}
		if (!npc) {
			logger::warn("Summon of '{}': base record {}|{:06X} is not loaded", a_recipe.name, a_recipe.base.plugin, a_recipe.base.localID);
			Notify(Lang::T("This soul's form is lost (its mod is not loaded)."));
			return nullptr;
		}
		auto placed = player->PlaceObjectAtMe(npc, false);
		auto* actor = placed ? placed->As<RE::Actor>() : nullptr;
		if (!actor) {
			logger::warn("Summon of '{}': could not place the copy", a_recipe.name);
			return nullptr;
		}
		// Around the player, facing them.
		const float yaw = player->data.angle.z + a_angleOffset;
		RE::NiPoint3 pos = player->GetPosition();
		pos.x += std::sin(yaw) * a_distance;
		pos.y += std::cos(yaw) * a_distance;
		actor->SetPosition(pos, true);
		actor->data.angle.z = yaw + std::numbers::pi_v<float>;
		if (a_recipe.scale > 0.0f) {
			actor->GetReferenceRuntimeData().refScale = static_cast<std::uint16_t>(std::clamp(a_recipe.scale, 0.1f, a_maxScale) * 100.0f);
		}
		actor->SetActivationBlocked(true);  // no talking, no looting
		return actor;
	}

	void Summons::Neutralize(RE::Actor* a_actor)
	{
		// Drop the original allegiances (bandits, wolves...), side with the player.
		std::vector<RE::TESFaction*> factions;
		a_actor->VisitFactions([&](RE::TESFaction* a_faction, std::int8_t) {
			if (a_faction) {
				factions.push_back(a_faction);
			}
			return false;
		});
		for (auto* f : factions) {
			a_actor->RemoveFromFaction(f);
		}
		if (auto* playerFaction = RE::TESForm::LookupByID<RE::TESFaction>(kPlayerFaction)) {
			a_actor->AddToFaction(playerFaction, 0);
		}
	}

	void Summons::MakeAlly(RE::Actor* a_actor, const SoulRecipe& a_recipe)
	{
		const auto& cfg = Config::Get();
		Neutralize(a_actor);
		a_actor->GetActorRuntimeData().boolBits.set(RE::Actor::BOOL_BITS::kPlayerTeammate);
		auto* av = a_actor->AsActorValueOwner();
		for (const auto& [id, value] : a_recipe.values) {
			const bool pool = id == RE::ActorValue::kMagicka || id == RE::ActorValue::kStamina;
			if (id != RE::ActorValue::kHealth) {
				av->SetBaseActorValue(id, pool ? value * cfg.statMultiplier : value);
			}
		}
		av->SetBaseActorValue(RE::ActorValue::kAggression, 0.0f);  // never starts a fight on its own
		av->SetBaseActorValue(RE::ActorValue::kConfidence, 4.0f);  // never flees
		av->SetBaseActorValue(RE::ActorValue::kAssistance, 2.0f);  // helps the player
		SyncAllyHealth(a_actor);
		for (const auto& key : a_recipe.spells) {
			if (auto* form = key.Resolve(); form && form->Is(RE::FormType::Spell)) {
				a_actor->AddSpell(form->As<RE::SpellItem>());
			}
		}
	}

	void Summons::SyncAllyHealth(RE::Actor* a_actor)
	{
		// An ally is as tough as the player, whatever the soul was.
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		const float target = player->AsActorValueOwner()->GetPermanentActorValue(RE::ActorValue::kHealth);
		auto* av = a_actor->AsActorValueOwner();
		if (target > 0.0f && std::abs(av->GetPermanentActorValue(RE::ActorValue::kHealth) - target) > 1.0f) {
			av->SetBaseActorValue(RE::ActorValue::kHealth, target);
		}
	}

	void Summons::MakeExhibit(RE::Actor* a_actor)
	{
		Neutralize(a_actor);
		auto* av = a_actor->AsActorValueOwner();
		av->SetBaseActorValue(RE::ActorValue::kAggression, 0.0f);
		av->SetBaseActorValue(RE::ActorValue::kAssistance, 0.0f);
		// Ghost: weapons and spells pass through, nobody can kill, loot or re-trap an exhibit.
		if (!a_actor->extraList.HasType<RE::ExtraGhost>()) {
			if (auto* ghost = RE::BSExtraData::Create<RE::ExtraGhost>()) {
				ghost->ghost = true;
				a_actor->extraList.Add(ghost);
			}
		}
	}

	void Summons::ApplyKind(RE::Actor* a_actor, Slot& a_slot, bool a_fresh)
	{
		switch (a_slot.kind) {
		case SummonKind::kAlly:
			if (a_fresh) {
				MakeAlly(a_actor, a_slot.recipe);
			}
			a_actor->EnableAI(true);
			KeepFollowing(a_actor, true);
			break;
		case SummonKind::kExhibit:
			if (a_fresh) {
				MakeExhibit(a_actor);
			}
			a_actor->EnableAI(a_slot.following);
			if (a_slot.following) {
				a_actor->EvaluatePackage(true, false);
				KeepFollowing(a_actor, true);
			}
			break;
		case SummonKind::kMemory:
			if (a_fresh) {
				MakeExhibit(a_actor);
			}
			a_actor->EnableAI(false);
			a_actor->StopCombat();
			break;
		}
	}

	void Summons::KeepFollowing(RE::Actor* a_actor, bool a_force)
	{
		// Vanilla follow-the-player package. The engine runs it as its own copy, so "is it current" cannot be
		// told by pointer; re-applying it restarts the AI and makes the actor twitch. So it is put once, and
		// again only when the actor has clearly stopped following (fell far behind).
		static auto* follow = RE::TESForm::LookupByID<RE::TESPackage>(kFollowPackage);
		if (!follow || a_actor->IsInCombat()) {
			return;
		}
		if (!a_force) {
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || a_actor->GetPosition().GetDistance(player->GetPosition()) < 1200.0f) {
				return;
			}
		}
		a_actor->PutCreatedPackage(follow, true, false, false);
	}

	void Summons::Dress(RE::Actor* a_actor, const SoulRecipe& a_recipe)
	{
		auto* equip = RE::ActorEquipManager::GetSingleton();
		if (!equip || !a_recipe.isNPC) {
			return;  // creatures wear their body as armor: leave it alone
		}
		// Take off what the copy came with, then put on what the soul wore.
		for (const auto& [obj, data] : a_actor->GetInventory()) {
			if (obj && data.second && data.second->IsWorn()) {
				equip->UnequipObject(a_actor, obj, nullptr, 1, nullptr, false, true, false, true);
			}
		}
		auto* leftSlot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(kLeftHandSlot);
		auto wear = [&](const FormKey& a_key, const RE::BGSEquipSlot* a_slot) {
			auto* form = a_key.Resolve();
			auto* obj = form ? form->As<RE::TESBoundObject>() : nullptr;
			if (!obj || obj->Is(RE::FormType::Spell)) {
				return;
			}
			a_actor->AddObjectToContainer(obj, nullptr, 1, nullptr);
			equip->EquipObject(a_actor, obj, nullptr, 1, a_slot, false, true, false, true);
		};
		for (const auto& key : a_recipe.worn) {
			wear(key, nullptr);
		}
		wear(a_recipe.rightHand, nullptr);
		if (!(a_recipe.leftHand.plugin == a_recipe.rightHand.plugin && a_recipe.leftHand.localID == a_recipe.rightHand.localID)) {
			wear(a_recipe.leftHand, leftSlot);
		}
	}

	// ---- calling -----------------------------------------------------------------------------------

	void Summons::CallFromGem(const SoulRecipe& a_recipe)
	{
		const auto& cfg = Config::Get();
		if (cfg.enableAlly) {
			if (auto it = cooldowns_.find(a_recipe.name); it != cooldowns_.end()) {
				Notify(std::format("{} {} ({:.0f} s).", a_recipe.name, Lang::T("is resting"), it->second));
				return;
			}
		} else {
			// One memory at a time: a new one replaces the old.
			for (auto& s : slots_) {
				if (s.kind == SummonKind::kMemory) {
					Remove(s);
				}
			}
			std::erase_if(slots_, [](const Slot& s) { return !s.handle; });
		}
		const bool ally = cfg.enableAlly;
		auto* actor = Place(a_recipe, 0.0f, cfg.projectionDistance, ally ? cfg.maxAllyScale : 10.0f);
		if (!actor) {
			return;
		}
		Slot slot;
		slot.handle = actor->CreateRefHandle();
		slot.recipe = a_recipe;
		slot.kind = ally ? SummonKind::kAlly : SummonKind::kMemory;
		slot.following = ally;
		ApplyKind(actor, slot, true);
		if (ally) {
			cooldowns_[a_recipe.name] = cfg.allyCooldown + cfg.allyDuration;
		}
		slots_.push_back(std::move(slot));
		logger::info("{} of '{}' called", ally ? "Ally" : "Memory", a_recipe.name);
	}

	int Summons::FreeExhibitIndex() const
	{
		for (int i = 0;; ++i) {
			if (std::ranges::none_of(slots_, [&](const Slot& s) { return s.kind == SummonKind::kExhibit && s.ring == i; })) {
				return i;
			}
		}
	}

	bool Summons::HasExhibit(const std::string& a_name) const
	{
		return std::ranges::any_of(slots_, [&](const Slot& s) { return s.kind == SummonKind::kExhibit && s.recipe.name == a_name && s.handle; });
	}

	bool Summons::SummonExhibit(const SoulRecipe& a_recipe)
	{
		const auto& cfg = Config::Get();
		if (HasExhibit(a_recipe.name)) {
			Notify(std::format("{}: {}", a_recipe.name, Lang::T("already on display")));
			return false;
		}
		const int count = static_cast<int>(std::ranges::count_if(slots_, [](const Slot& s) { return s.kind == SummonKind::kExhibit; }));
		if (count >= cfg.maxExhibits) {
			Notify(Lang::T("Exhibit limit reached."));
			return false;
		}
		// Rings of eight around the player, first one in front; each next ring wider and turned half a step.
		const int   index = FreeExhibitIndex();
		const int   ring = index / 8;
		const float step = std::numbers::pi_v<float> / 4.0f;
		const float angle = step * static_cast<float>(index % 8) + (ring % 2 ? step * 0.5f : 0.0f);
		auto* actor = Place(a_recipe, angle, cfg.exhibitRadius * (1.0f + 0.6f * static_cast<float>(ring)), 10.0f);
		if (!actor) {
			return false;
		}
		Slot slot;
		slot.handle = actor->CreateRefHandle();
		slot.recipe = a_recipe;
		slot.kind = SummonKind::kExhibit;
		slot.ring = index;
		ApplyKind(actor, slot, true);
		slots_.push_back(std::move(slot));
		logger::info("Exhibit of '{}' summoned ({}/{})", a_recipe.name, count + 1, cfg.maxExhibits);
		return true;
	}

	void Summons::SetFollowing(RE::FormID a_id, bool a_follow)
	{
		for (auto& s : slots_) {
			auto* actor = ActorOf(s.handle);
			if (actor && actor->GetFormID() == a_id && s.kind == SummonKind::kExhibit) {
				s.following = a_follow;
				ApplyKind(actor, s, false);
				Notify(std::format("{}: {}", s.recipe.name, Lang::T(a_follow ? "Following" : "Standing")));
			}
		}
	}

	void Summons::ToggleInSight()
	{
		auto* pick = RE::CrosshairPickData::GetSingleton();
		if (!pick) {
			return;
		}
		auto ref = pick->target.get();
		if (!ref) {
			return;
		}
		for (auto& s : slots_) {
			if (s.kind == SummonKind::kExhibit && ActorOf(s.handle) == ref.get()) {
				SetFollowing(ref->GetFormID(), !s.following);
				return;
			}
		}
	}

	void Summons::Remove(Slot& a_slot)
	{
		if (a_slot.kind == SummonKind::kAlly) {
			cooldowns_[a_slot.recipe.name] = Config::Get().allyCooldown;
		}
		if (auto ref = a_slot.handle.get()) {
			ref->Disable();
			ref->SetDelete(true);
		}
		a_slot.handle.reset();
	}

	void Summons::Dismiss(RE::FormID a_id)
	{
		for (auto& s : slots_) {
			if (auto* actor = ActorOf(s.handle); actor && actor->GetFormID() == a_id) {
				Remove(s);
			}
		}
		std::erase_if(slots_, [](const Slot& s) { return !s.handle; });
	}

	void Summons::DismissAll()
	{
		for (auto& s : slots_) {
			Remove(s);
		}
		slots_.clear();
	}

	void Summons::ClearMemories()
	{
		for (auto& s : slots_) {
			if (s.kind == SummonKind::kMemory) {
				Remove(s);
			}
		}
		std::erase_if(slots_, [](const Slot& s) { return !s.handle; });
	}

	// ---- per frame ---------------------------------------------------------------------------------

	void Summons::Tick(float a_delta)
	{
		const auto& cfg = Config::Get();
		for (auto& s : slots_) {
			auto* actor = ActorOf(s.handle);
			if (!actor) {
				s.handle.reset();
				continue;
			}
			s.elapsed += a_delta;
			// Equipment and the shader need the 3D, which only loads while the game runs.
			if (actor->Get3D()) {
				if (!s.dressed && s.elapsed >= 0.3f) {
					s.dressed = true;
					Dress(actor, s.recipe);
				}
				if (!s.shaded && s.elapsed >= 0.3f) {
					s.shaded = true;
					auto* shader = cfg.projectionShader.Resolve();
					if (shader && shader->Is(RE::FormType::EffectShader)) {
						actor->ApplyEffectShader(shader->As<RE::TESEffectShader>(), -1.0f);
					}
				}
			}
			if (actor->IsDead()) {
				// Fade away instead of leaving a corpse to loot.
				if ((s.deadFor += a_delta) >= 2.0f) {
					logger::info("'{}' has fallen", s.recipe.name);
					Remove(s);
				}
				continue;
			}
			if ((s.sinceUpkeep += a_delta) >= 3.0f) {
				s.sinceUpkeep = 0.0f;
				if (s.kind == SummonKind::kAlly) {
					SyncAllyHealth(actor);
				}
				if (s.following) {
					KeepFollowing(actor, false);
				}
			}
			const float limit = s.kind == SummonKind::kAlly ? cfg.allyDuration : s.kind == SummonKind::kMemory ? cfg.projectionDuration : -1.0f;
			if (limit > 0.0f && s.elapsed >= limit) {
				if (s.kind == SummonKind::kAlly) {
					Notify(std::format("{} {}", s.recipe.name, Lang::T("returns to the gem.")));
				}
				Remove(s);
			}
		}
		std::erase_if(slots_, [](const Slot& s) { return !s.handle; });
		auto list = List();
		std::lock_guard lock(publishedMutex_);
		published_ = std::move(list);
	}

	std::vector<SummonInfo> Summons::Published() const
	{
		std::lock_guard lock(publishedMutex_);
		return published_;
	}

	void Summons::TickCooldowns(float a_delta)
	{
		for (auto it = cooldowns_.begin(); it != cooldowns_.end();) {
			it->second -= a_delta;
			it = it->second <= 0.0f ? cooldowns_.erase(it) : std::next(it);
		}
	}

	bool Summons::IsSummon(const RE::TESObjectREFR* a_ref) const
	{
		return a_ref && std::ranges::any_of(slots_, [&](const Slot& s) {
			auto ref = s.handle.get();
			return ref && ref.get() == a_ref;
		});
	}

	std::vector<SummonInfo> Summons::List() const
	{
		const auto& cfg = Config::Get();
		std::vector<SummonInfo> out;
		for (const auto& s : slots_) {
			auto* actor = ActorOf(s.handle);
			if (!actor) {
				continue;
			}
			SummonInfo info;
			info.formID = actor->GetFormID();
			info.name = s.recipe.name;
			info.kind = s.kind;
			info.following = s.following;
			const float limit = s.kind == SummonKind::kAlly ? cfg.allyDuration : s.kind == SummonKind::kMemory ? cfg.projectionDuration : -1.0f;
			info.remaining = limit > 0.0f ? std::max(0.0f, limit - s.elapsed) : -1.0f;
			out.push_back(std::move(info));
		}
		return out;
	}

	// ---- save / load -----------------------------------------------------------------------------

	void Summons::OnSave(SKSE::SerializationInterface* a_intfc)
	{
		nlohmann::json j = nlohmann::json::array();
		for (const auto& s : slots_) {
			auto* actor = ActorOf(s.handle);
			if (!actor || s.kind == SummonKind::kMemory) {
				continue;
			}
			j.push_back({ { "id", actor->GetFormID() }, { "kind", static_cast<int>(s.kind) }, { "follow", s.following },
				{ "elapsed", s.elapsed }, { "recipe", s.recipe.ToJson() } });
		}
		const auto text = j.dump();
		const auto size = static_cast<std::uint32_t>(text.size());
		if (!a_intfc->OpenRecord(kRecordType, kRecordVersion) || !a_intfc->WriteRecordData(size) ||
			!a_intfc->WriteRecordData(text.data(), size)) {
			logger::error("Failed to write summons to the co-save");
		}
	}

	void Summons::OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version)
	{
		pending_.clear();
		if (a_version == 1) {
			// 0.1 stored a lone ally to be removed: forget it, it is adopted as nothing and stays a plain NPC otherwise.
			RE::FormID id = 0;
			if (a_intfc->ReadRecordData(id) && a_intfc->ResolveFormID(id, id)) {
				pending_.push_back({ id, {}, SummonKind::kMemory, false, 0.0f });
			}
			return;
		}
		if (a_version != kRecordVersion) {
			return;
		}
		std::uint32_t size = 0;
		if (!a_intfc->ReadRecordData(size)) {
			return;
		}
		std::string text(size, '\0');
		if (a_intfc->ReadRecordData(text.data(), size) != size) {
			return;
		}
		try {
			for (const auto& item : nlohmann::json::parse(text)) {
				Pending p;
				RE::FormID oldID = item.at("id").get<RE::FormID>();
				if (!a_intfc->ResolveFormID(oldID, p.formID)) {
					continue;
				}
				p.kind = static_cast<SummonKind>(item.value("kind", 2));
				p.following = item.value("follow", false);
				p.elapsed = item.value("elapsed", 0.0f);
				p.recipe = SoulRecipe::FromJson(item.at("recipe"));
				pending_.push_back(std::move(p));
			}
		} catch (const std::exception& e) {
			logger::error("Summons record is damaged: {}", e.what());
		}
	}

	void Summons::OnGameLoaded()
	{
		for (auto& p : pending_) {
			auto* actor = RE::TESForm::LookupByID<RE::Actor>(p.formID);
			if (!actor || actor->IsPlayerRef() || actor->IsDeleted()) {
				continue;
			}
			if (p.kind == SummonKind::kMemory) {
				// Memories never live through a save.
				actor->Disable();
				actor->SetDelete(true);
				continue;
			}
			Slot slot;
			slot.handle = actor->CreateRefHandle();
			slot.recipe = std::move(p.recipe);
			slot.kind = p.kind;
			slot.following = p.following;
			slot.elapsed = p.elapsed;
			slot.dressed = true;  // the outfit was saved with the actor; the shader was not
			if (slot.kind == SummonKind::kExhibit) {
				slot.ring = FreeExhibitIndex();
			}
			ApplyKind(actor, slot, false);
			slots_.push_back(std::move(slot));
		}
		if (!pending_.empty()) {
			logger::info("Adopted {} summons from the save", slots_.size());
		}
		pending_.clear();
	}

	void Summons::OnRevert()
	{
		slots_.clear();  // the references belong to the game being unloaded
		pending_.clear();
		cooldowns_.clear();
	}
}
