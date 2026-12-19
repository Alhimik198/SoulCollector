#include "PCH.h"
#include "Projection.h"
#include "Config.h"

namespace SoulCollector
{
	Projection& Projection::Get()
	{
		static Projection p;
		return p;
	}

	bool Projection::IsProjection(const RE::TESObjectREFR* a_ref) const
	{
		auto ref = current_.get();
		return a_ref && ref && ref.get() == a_ref;
	}

	void Projection::Tick(float a_delta)
	{
		if (!active_) {
			return;
		}
		auto ref = current_.get();
		auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
		if (!actor) {
			active_ = false;
			return;
		}
		elapsed_ += a_delta;
		if (ally_) {
			if (actor->IsDead()) {
				// Fade away instead of leaving a corpse to loot.
				if ((deadFor_ += a_delta) >= 2.0f) {
					logger::info("Ally '{}' has fallen", recipe_.name);
					Clear();
				}
				return;
			}
			if ((sincePackage_ += a_delta) >= 3.0f) {
				sincePackage_ = 0.0f;
				KeepFollowing(actor);
			}
		}
		// Equipment and the shader need the 3D, which only loads while the game runs.
		if (!dressed_ && elapsed_ >= 0.3f && actor->Get3D()) {
			dressed_ = true;
			Dress(actor, recipe_);
			auto* shader = Config::Get().projectionShader.Resolve();
			if (shader && shader->Is(RE::FormType::EffectShader)) {
				actor->ApplyEffectShader(shader->As<RE::TESEffectShader>(), -1.0f);
			}
		}
		const auto& cfg = Config::Get();
		if (elapsed_ >= (ally_ ? cfg.allyDuration : cfg.projectionDuration)) {
			if (ally_) {
				RE::SendHUDMessage::ShowHUDMessage(std::format("{} returns to the gem.", recipe_.name).c_str());
			}
			Clear();
		}
	}

	void Projection::TickCooldowns(float a_delta)
	{
		for (auto it = cooldowns_.begin(); it != cooldowns_.end();) {
			it->second -= a_delta;
			it = it->second <= 0.0f ? cooldowns_.erase(it) : std::next(it);
		}
	}

	void Projection::KeepFollowing(RE::Actor* a_actor)
	{
		// Vanilla follow-the-player package (Howl of the Pack wolves); re-applied when the AI drops it.
		static auto* follow = RE::TESForm::LookupByID<RE::TESPackage>(0x0010ACD1);
		if (!follow || a_actor->IsInCombat()) {
			return;
		}
		auto* process = a_actor->GetActorRuntimeData().currentProcess;
		if (process && process->currentPackage.package == follow) {
			return;
		}
		a_actor->PutCreatedPackage(follow, true, false, false);
	}

	void Projection::MakeAlly(RE::Actor* a_actor, const SoulRecipe& a_recipe)
	{
		const auto& cfg = Config::Get();
		// Drop the original allegiances (bandits, wolves...), join the player.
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
		if (auto* playerFaction = RE::TESForm::LookupByID<RE::TESFaction>(0x00000DB1)) {
			a_actor->AddToFaction(playerFaction, 0);
		}
		a_actor->GetActorRuntimeData().boolBits.set(RE::Actor::BOOL_BITS::kPlayerTeammate);

		// The soul's own strength.
		auto* av = a_actor->AsActorValueOwner();
		for (const auto& [id, value] : a_recipe.values) {
			const bool pool = id == RE::ActorValue::kHealth || id == RE::ActorValue::kMagicka || id == RE::ActorValue::kStamina;
			av->SetBaseActorValue(id, pool ? value * cfg.statMultiplier : value);
		}
		av->SetBaseActorValue(RE::ActorValue::kAggression, 0.0f);   // never starts a fight on its own
		av->SetBaseActorValue(RE::ActorValue::kConfidence, 4.0f);   // never flees
		av->SetBaseActorValue(RE::ActorValue::kAssistance, 2.0f);   // helps the player
		for (const auto& key : a_recipe.spells) {
			if (auto* form = key.Resolve(); form && form->Is(RE::FormType::Spell)) {
				a_actor->AddSpell(form->As<RE::SpellItem>());
			}
		}
		a_actor->EvaluatePackage(true, false);
		KeepFollowing(a_actor);
	}

	RE::FormID Projection::CurrentFormID() const
	{
		auto ref = current_.get();
		return ref ? ref->GetFormID() : 0;
	}

	void Projection::RemoveLeftover(RE::FormID a_id)
	{
		auto* actor = a_id ? RE::TESForm::LookupByID<RE::Actor>(a_id) : nullptr;
		if (actor && actor->IsPlayerTeammate() && !actor->IsPlayerRef()) {
			actor->Disable();
			actor->SetDelete(true);
			logger::info("Removed an ally left in the save ({:08X})", a_id);
		}
	}

	void Projection::Clear()
	{
		if (active_ && ally_) {
			cooldowns_[recipe_.name] = Config::Get().allyCooldown;
		}
		active_ = false;
		if (auto ref = current_.get()) {
			ref->Disable();
			ref->SetDelete(true);
		}
		current_.reset();
	}

	void Projection::Show(const SoulRecipe& a_recipe)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell()) {
			return;
		}
		// The face NPC carries the face that was rolled for generated NPCs; fall back to the base record.
		auto* npc = a_recipe.faceNPC.Resolve() ? a_recipe.faceNPC.Resolve()->As<RE::TESNPC>() : nullptr;
		if (!npc) {
			npc = a_recipe.base.Resolve() ? a_recipe.base.Resolve()->As<RE::TESNPC>() : nullptr;
		}
		if (!npc) {
			logger::warn("Projection of '{}': base record {}|{:06X} is not loaded", a_recipe.name, a_recipe.base.plugin, a_recipe.base.localID);
			RE::SendHUDMessage::ShowHUDMessage("This soul's form is lost (its mod is not loaded).");
			return;
		}

		const auto& cfg = Config::Get();
		const bool  ally = cfg.enableAlly;
		if (ally) {
			if (auto it = cooldowns_.find(a_recipe.name); it != cooldowns_.end()) {
				RE::SendHUDMessage::ShowHUDMessage(std::format("{} is resting ({:.0f} s).", a_recipe.name, it->second).c_str());
				return;
			}
		}

		Clear();
		auto placed = player->PlaceObjectAtMe(npc, false);
		auto* actor = placed ? placed->As<RE::Actor>() : nullptr;
		if (!actor) {
			logger::warn("Projection of '{}': could not place the copy", a_recipe.name);
			return;
		}

		// In front of the player, facing them.
		const float yaw = player->data.angle.z;
		RE::NiPoint3 pos = player->GetPosition();
		pos.x += std::sin(yaw) * cfg.projectionDistance;
		pos.y += std::cos(yaw) * cfg.projectionDistance;
		actor->SetPosition(pos, true);
		actor->data.angle.z = yaw + std::numbers::pi_v<float>;
		if (a_recipe.scale > 0.0f) {
			actor->GetReferenceRuntimeData().refScale = static_cast<std::uint16_t>(std::clamp(a_recipe.scale, 0.1f, ally ? cfg.maxAllyScale : 10.0f) * 100.0f);
		}

		actor->SetActivationBlocked(true);  // no talking, no looting
		if (ally) {
			MakeAlly(actor, a_recipe);
			cooldowns_[a_recipe.name] = cfg.allyCooldown + cfg.allyDuration;
		} else {
			// A memory, not a person: no AI, no talking, no fighting.
			actor->EnableAI(false);
			actor->StopCombat();
			if (auto* playerFaction = RE::TESForm::LookupByID<RE::TESFaction>(0x00000DB1)) {
				actor->AddToFaction(playerFaction, 0);
			}

			// Ghost flag: weapons and spells pass through, nobody can kill, loot or re-trap the memory.
			if (auto* ghost = RE::BSExtraData::Create<RE::ExtraGhost>()) {
				ghost->ghost = true;
				actor->extraList.Add(ghost);
			}
			actor->SetCollision(false);
		}

		current_ = actor->CreateRefHandle();
		recipe_ = a_recipe;
		elapsed_ = 0.0f;
		dressed_ = false;
		ally_ = ally;
		deadFor_ = 0.0f;
		sincePackage_ = 0.0f;
		active_ = true;

		logger::info("{} of '{}' shown ({}|{:06X})", ally ? "Ally" : "Projection", a_recipe.name, a_recipe.faceNPC.Empty() ? a_recipe.base.plugin : a_recipe.faceNPC.plugin,
			a_recipe.faceNPC.Empty() ? a_recipe.base.localID : a_recipe.faceNPC.localID);
	}

	void Projection::Dress(RE::Actor* a_actor, const SoulRecipe& a_recipe)
	{
		auto* equip = RE::ActorEquipManager::GetSingleton();
		if (!equip) {
			return;
		}
		if (!a_recipe.isNPC) {
			return;  // creatures wear their body as armor: leave it alone
		}
		// Take off what the copy came with, then put on what the soul wore.
		for (const auto& [obj, data] : a_actor->GetInventory()) {
			if (obj && data.second && data.second->IsWorn()) {
				equip->UnequipObject(a_actor, obj, nullptr, 1, nullptr, false, true, false, true);
			}
		}
		auto* leftSlot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(0x00013F43);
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
}
