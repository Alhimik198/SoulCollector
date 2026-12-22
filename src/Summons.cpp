#include "PCH.h"
#include "Summons.h"
#include "SoulStore.h"
#include "Config.h"
#include "Lang.h"

namespace SoulCollector
{
	namespace
	{
		constexpr RE::FormID kPlayerFaction = 0x00000DB1;
		constexpr RE::FormID kLeftHandSlot = 0x00013F43;
		// Skyrim.esm packages.
		constexpr RE::FormID kFollowPackage = 0x0010ACD1;          // HowlSummonedWolfFollowPlayer
		constexpr RE::FormID kStayPackage = 0x0010FB3F;            // DefaultBardStayAtCurrentLocation
		constexpr RE::FormID kSandboxNPCPackage = 0x0010F587;      // DefaultSandboxEditorLocation1024NoConv
		constexpr RE::FormID kSandboxCreaturePackage = 0x0010F7A5; // EncCreatureSandboxEditorLocation512

		RE::Actor* ActorOf(const RE::ObjectRefHandle& a_handle)
		{
			auto ref = a_handle.get();
			return ref ? ref->As<RE::Actor>() : nullptr;
		}

		void Notify(const std::string& a_text)
		{
			RE::SendHUDMessage::ShowHUDMessage(a_text.c_str());
		}

		std::string PlaceName(RE::Actor* a_actor)
		{
			if (auto* loc = a_actor->GetCurrentLocation(); loc && loc->GetName() && *loc->GetName()) {
				return loc->GetName();
			}
			if (auto* cell = a_actor->GetParentCell(); cell && cell->GetName() && *cell->GetName()) {
				return cell->GetName();
			}
			return "?";
		}
	}

	Summons& Summons::Get()
	{
		static Summons s;
		return s;
	}

	// ---- creating ------------------------------------------------------------------------------------

	RE::Actor* Summons::Place(const SoulRecipe& a_recipe, float a_angleOffset, float a_distance, float a_maxScale, bool a_persist)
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
		auto placed = player->PlaceObjectAtMe(npc, a_persist);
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

	void Summons::Setup(RE::Actor* a_actor, Slot& a_slot)
	{
		Neutralize(a_actor);
		auto* av = a_actor->AsActorValueOwner();
		if (a_slot.kind == SummonKind::kAlly) {
			const auto& cfg = Config::Get();
			a_actor->GetActorRuntimeData().boolBits.set(RE::Actor::BOOL_BITS::kPlayerTeammate);
			for (const auto& [id, value] : a_slot.recipe.values) {
				const bool pool = id == RE::ActorValue::kMagicka || id == RE::ActorValue::kStamina;
				if (id != RE::ActorValue::kHealth) {
					av->SetBaseActorValue(id, pool ? value * cfg.statMultiplier : value);
				}
			}
			av->SetBaseActorValue(RE::ActorValue::kConfidence, 4.0f);  // never flees
			av->SetBaseActorValue(RE::ActorValue::kAssistance, 2.0f);  // helps the player
			if (auto it = std::ranges::find_if(a_slot.recipe.values, [](const auto& v) { return v.av == RE::ActorValue::kHealth; });
				it != a_slot.recipe.values.end() && it->base > 0.0f) {
				av->SetBaseActorValue(RE::ActorValue::kHealth, it->base);  // the soul's own health
			}
			for (const auto& key : a_slot.recipe.spells) {
				if (auto* form = key.Resolve(); form && form->Is(RE::FormType::Spell)) {
					a_actor->AddSpell(form->As<RE::SpellItem>());
				}
			}
			return;
		}
		// Exhibits, hall pieces and memories: ghosts that never fight and cannot be hurt, looted or re-trapped.
		av->SetBaseActorValue(RE::ActorValue::kAggression, 0.0f);
		av->SetBaseActorValue(RE::ActorValue::kAssistance, 0.0f);
		if (!a_actor->extraList.HasType<RE::ExtraGhost>()) {
			if (auto* ghost = RE::BSExtraData::Create<RE::ExtraGhost>()) {
				ghost->ghost = true;
				a_actor->extraList.Add(ghost);
			}
		}
	}

	void Summons::UsePackage(RE::Actor* a_actor, RE::FormID a_package)
	{
		if (auto* pkg = RE::TESForm::LookupByID<RE::TESPackage>(a_package)) {
			a_actor->PutCreatedPackage(pkg, true, false, false);
		}
	}

	void Summons::Follow(RE::Actor* a_actor, bool a_force)
	{
		// The engine runs the package as its own copy, so "is it current" cannot be told by pointer, and
		// re-applying it restarts the AI (twitching). Put once; again only when the actor fell far behind.
		if (a_actor->IsInCombat()) {
			return;
		}
		if (!a_force) {
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || a_actor->GetPosition().GetDistance(player->GetPosition()) < 1200.0f) {
				return;
			}
		}
		UsePackage(a_actor, kFollowPackage);
	}

	namespace
	{
		// A posed exhibit is a statuette: once it has taken its pose its animation stops dead (Character::UpdateAnimation
		// gets no time), its AI is off, and nothing moves it. Same idea as figures that are a frozen skeleton.
		std::shared_mutex                 g_frozenLock;
		std::unordered_set<RE::FormID>    g_frozen;

		void Freeze(RE::Actor* a_actor, bool a_on)
		{
			std::unique_lock l{ g_frozenLock };
			a_on ? (void)g_frozen.insert(a_actor->GetFormID()) : (void)g_frozen.erase(a_actor->GetFormID());
		}

		bool IsFrozen(RE::FormID a_id)
		{
			std::shared_lock l{ g_frozenLock };
			return g_frozen.contains(a_id);
		}

		struct UpdateAnimationHook
		{
			static void thunk(RE::Character* a_this, float a_delta)
			{
				func(a_this, IsFrozen(a_this->GetFormID()) ? 0.0f : a_delta);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void Summons::InstallHooks()
	{
		REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_Character[0] };
		UpdateAnimationHook::func = vtbl.write_vfunc(0x7D, UpdateAnimationHook::thunk);
		logger::info("Summons: statuette freeze installed");
	}

	void Summons::Apply(RE::Actor* a_actor, Slot& a_slot)
	{
		a_slot.poseStage = 0;
		a_slot.reportFor = 15.0f;
		a_slot.reportWindow = 0.0f;
		a_slot.lastPos = a_actor->GetPosition();
		Freeze(a_actor, false);
		if (a_actor->AsActorState()->GetLifeState() == RE::ACTOR_LIFE_STATE::kRestrained) {
			a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
		}
		if (a_slot.kind == SummonKind::kMemory) {
			a_actor->EnableAI(false);
			a_actor->StopCombat();
			return;
		}
		if (a_slot.kind == SummonKind::kAlly) {
			a_actor->AsActorValueOwner()->SetBaseActorValue(RE::ActorValue::kAggression, a_slot.aggressive ? 1.0f : 0.0f);
			a_actor->EnableAI(true);
			if (a_slot.behavior == Behavior::kWait) {
				// Rooted to the spot (no package that walks it off); Tick lets it loose while it fights.
				a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kRestrained);
				a_actor->StopMoving(1.0f);
			} else {
				Follow(a_actor, true);
			}
			return;
		}
		switch (a_slot.behavior) {
		case Behavior::kFollow:
			a_actor->EnableAI(true);
			a_actor->EvaluatePackage(true, false);
			Follow(a_actor, true);
			break;
		case Behavior::kWander:
			a_actor->EnableAI(true);
			UsePackage(a_actor, a_slot.recipe.isNPC ? kSandboxNPCPackage : kSandboxCreaturePackage);
			break;
		default:
			// Pinned to the spot (restrained: it animates but cannot take a step), with the AI running, because an actor
			// with its AI off doesn't animate at all. Tick sends the pose to the animation graph, lets it settle, then
			// freezes the skeleton and turns the AI off: a statuette.
			a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kRestrained);
			a_actor->EnableAI(true);
			a_actor->StopMoving(1.0f);
			a_slot.poseStage = 1;
			a_slot.poseTimer = 0.0f;
			break;
		}
	}

	namespace
	{
		// Pelvis and head tell whether the pose itself jumps, the breast bone whether body physics (CBPC, HDT-SMP) does.
		constexpr std::array<const char*, 3> kReportBones{ "NPC Pelvis [Pelv]", "NPC Head [Head]", "NPC L Breast" };
	}

	void Summons::Report(RE::Actor* a_actor, Slot& a_slot, float a_delta)
	{
		if (a_slot.reportFor <= 0.0f) {
			return;
		}
		a_slot.reportFor -= a_delta;
		const auto  pos = a_actor->GetPosition();
		const float step = pos.GetDistance(a_slot.lastPos);
		a_slot.lastPos = pos;
		a_slot.reportWindow += a_delta;
		++a_slot.frames;
		a_slot.movedFrames += step > 0.01f ? 1 : 0;
		a_slot.path += step;
		a_slot.longestStep = std::max(a_slot.longestStep, step);
		if (auto* root = a_actor->Get3D()) {
			for (std::size_t i = 0; i < kReportBones.size(); ++i) {
				if (auto* bone = root->GetObjectByName(kReportBones[i])) {
					const auto rel = bone->world.translate - root->world.translate;
					if (a_slot.frames > 1) {
						a_slot.boneStep[i] = std::max(a_slot.boneStep[i], rel.GetDistance(a_slot.lastBone[i]));
					}
					a_slot.lastBone[i] = rel;
				}
			}
		}
		if (a_slot.reportWindow < 1.0f) {
			return;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* package = a_actor->GetCurrentPackage();
		logger::info("Motion '{}' kind={} behavior={}: {} frames, moved in {}, path {:.1f}, longest step {:.2f}, to player {:.0f}, package {:08X}, AI {}, life {}, frozen {}",
			a_slot.recipe.name, static_cast<int>(a_slot.kind), static_cast<int>(a_slot.behavior), a_slot.frames, a_slot.movedFrames,
			a_slot.path, a_slot.longestStep, player ? player->GetPosition().GetDistance(pos) : 0.0f, package ? package->GetFormID() : 0,
			a_actor->GetActorRuntimeData().boolBits.any(RE::Actor::BOOL_BITS::kProcessMe),
			static_cast<int>(a_actor->AsActorState()->GetLifeState()), IsFrozen(a_actor->GetFormID()));
		logger::info("  longest bone step: pelvis {:.3f}, head {:.3f}, breast {:.3f}", a_slot.boneStep[0], a_slot.boneStep[1], a_slot.boneStep[2]);
		a_slot.boneStep = {};
		a_slot.reportWindow = a_slot.path = a_slot.longestStep = 0.0f;
		a_slot.frames = a_slot.movedFrames = 0;
	}

	void Summons::Shatter(Slot& a_slot, const char* a_why, const char* a_message)
	{
		if (a_slot.shattered) {
			return;
		}
		a_slot.shattered = true;
		logger::info("Ally '{}' gone ({})", a_slot.recipe.name, a_why);  // its gem shattered when it was called
		Notify(std::format("{}: {}", a_slot.recipe.name, Lang::T(a_message)));
	}

	bool Summons::Upkeep(RE::Actor* a_actor, Slot& a_slot, float a_delta)
	{
		// false: the ally is gone (destroyed, its gem shattered).
		const auto& cfg = Config::Get();
		auto*       player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return true;
		}
		auto* pav = player->AsActorValueOwner();
		if (cfg.allyUpkeep == "magicka") {
			const float cost = cfg.allyMagickaPerSecond * a_delta;
			if (cost <= 0.0f) {
				return true;
			}
			if (pav->GetActorValue(RE::ActorValue::kMagicka) < cost) {
				Shatter(a_slot, "out of magicka", "is destroyed. Its soul is gone.");
				Remove(a_slot);
				return false;
			}
			pav->DamageActorValue(RE::ActorValue::kMagicka, cost);
			return true;
		}
		// link: the player feels every blow the ally takes; one that would kill the player falls on the ally alone.
		const float now = a_actor->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
		if (a_slot.lastHealth > 0.0f && now < a_slot.lastHealth - 0.01f) {
			const float damage = a_slot.lastHealth - now;
			if (damage >= pav->GetActorValue(RE::ActorValue::kHealth)) {
				a_slot.lastHealth = -1.0f;
				a_actor->KillImmediate();  // the death is handled (and the gem shattered) by Tick
				return true;
			}
			pav->DamageActorValue(RE::ActorValue::kHealth, damage);
		}
		a_slot.lastHealth = now;
		return true;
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

	void Summons::OnGemThrown(RE::ObjectRefHandle a_gem)
	{
		// Only the last one counts: each call replaces the ally before it, so several thrown at once would waste souls.
		std::lock_guard lock(thrownMutex_);
		thrown_ = a_gem;
		thrownFor_ = 0.0f;
	}

	void Summons::TickThrown(float a_delta)
	{
		RE::ObjectRefHandle handle;
		{
			std::lock_guard lock(thrownMutex_);
			if (!thrown_ || (thrownFor_ += a_delta) < 0.8f) {
				return;  // nothing thrown, or still falling
			}
			handle = thrown_;
			thrown_.reset();
		}
		SKSE::GetTaskInterface()->AddTask([handle]() {
			auto gem = handle.get();
			if (!gem || gem->IsDeleted() || gem->IsDisabled() || !gem->GetParentCell()) {
				logger::info("The thrown gem is gone before it could call");
				return;  // picked up again
			}
			if (auto recipe = SoulStore::Get().FindThrown(gem.get())) {
				Summons::Get().CallFromGem(*recipe, gem.get());
			} else {
				logger::info("The thrown gem '{}' holds no captured soul", gem->GetDisplayFullName());
			}
		});
	}

	void Summons::CallFromGem(const SoulRecipe& a_recipe, RE::TESObjectREFR* a_thrown)
	{
		const auto& cfg = Config::Get();
		const bool  ally = cfg.enableAlly;
		if (ally) {
			// One call per soul, even if its gem somehow survived the first.
			if (std::ranges::any_of(slots_, [&](const Slot& s) {
					return s.kind == SummonKind::kAlly && s.handle && s.recipe.name == a_recipe.name &&
				           s.recipe.trappedFormID == a_recipe.trappedFormID && s.recipe.gameDaysPassed == a_recipe.gameDaysPassed;
				})) {
				Notify(std::format("{}: {}", a_recipe.name, Lang::T("already answers your call.")));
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
		auto* actor = Place(a_recipe, 0.0f, cfg.projectionDistance, ally ? cfg.maxAllyScale : 10.0f, false);
		if (!actor) {
			return;
		}
		if (a_thrown) {
			// It rises where the gem fell, unless that is underfoot or out of reach (rolled off a cliff).
			auto*       player = RE::PlayerCharacter::GetSingleton();
			const auto  pos = a_thrown->GetPosition();
			const auto  to = player->GetPosition() - pos;
			const float flat = std::hypot(to.x, to.y);
			if (flat > 70.0f && flat < 600.0f && std::abs(to.z) < 200.0f) {
				actor->SetPosition(pos, true);
				actor->data.angle.z = std::atan2(to.x, to.y);
			}
			if (ally) {
				// A thrown gem replaces the ally that is already out.
				for (auto& s : slots_) {
					if (s.kind == SummonKind::kAlly) {
						Remove(s);
					}
				}
				std::erase_if(slots_, [](const Slot& s) { return !s.handle; });
			}
		}
		Slot slot;
		slot.handle = actor->CreateRefHandle();
		slot.recipe = a_recipe;
		slot.kind = ally ? SummonKind::kAlly : SummonKind::kMemory;
		slot.behavior = ally ? Behavior::kFollow : Behavior::kStand;
		Setup(actor, slot);
		Apply(actor, slot);
		if (ally) {
			// The gem shatters the moment it calls: nothing left to sell, drop or lose while the ally is out.
			SKSE::GetTaskInterface()->AddTask([recipe = a_recipe, thrown = a_thrown ? a_thrown->CreateRefHandle() : RE::ObjectRefHandle{}]() {
				SoulStore::Get().DestroyGemOf(recipe, thrown);
			});
			Notify(cfg.allyDuration > 0.0f ? std::format("{}: {} {:.0f} s.", a_recipe.name, Lang::T("answers your call for"), cfg.allyDuration) :
			                                 std::format("{}: {}", a_recipe.name, Lang::T("answers your call.")));
		}
		slots_.push_back(std::move(slot));
		logger::info("{} of '{}' called{}", ally ? "Ally" : "Memory", a_recipe.name, a_thrown ? " by throwing its gem" : "");
	}

	int Summons::FreeExhibitIndex() const
	{
		for (int i = 0;; ++i) {
			if (std::ranges::none_of(slots_, [&](const Slot& s) { return s.kind == SummonKind::kExhibit && s.ring == i; })) {
				return i;
			}
		}
	}

	bool Summons::HasExhibit(const std::string& a_name, bool a_hall) const
	{
		const auto kind = a_hall ? SummonKind::kHall : SummonKind::kExhibit;
		return std::ranges::any_of(slots_, [&](const Slot& s) { return s.kind == kind && s.recipe.name == a_name && s.handle; });
	}

	bool Summons::SummonExhibit(const SoulRecipe& a_recipe)
	{
		const auto& cfg = Config::Get();
		if (HasExhibit(a_recipe.name, false)) {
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
		auto* actor = Place(a_recipe, angle, cfg.exhibitRadius * (1.0f + 0.6f * static_cast<float>(ring)), 10.0f, true);
		if (!actor) {
			return false;
		}
		Slot slot;
		slot.handle = actor->CreateRefHandle();
		slot.recipe = a_recipe;
		slot.kind = SummonKind::kExhibit;
		slot.ring = index;
		Setup(actor, slot);
		Apply(actor, slot);
		slots_.push_back(std::move(slot));
		logger::info("Exhibit of '{}' summoned ({}/{})", a_recipe.name, count + 1, cfg.maxExhibits);
		return true;
	}

	Summons::Slot* Summons::Find(RE::FormID a_id)
	{
		for (auto& s : slots_) {
			if (auto* actor = ActorOf(s.handle); actor && actor->GetFormID() == a_id) {
				return &s;
			}
		}
		return nullptr;
	}

	void Summons::SetBehavior(RE::FormID a_id, Behavior a_behavior)
	{
		auto* s = Find(a_id);
		auto* actor = s ? ActorOf(s->handle) : nullptr;
		if (!actor) {
			return;
		}
		s->behavior = a_behavior;
		Apply(actor, *s);
		const char* text = a_behavior == Behavior::kFollow ? "Following you" : a_behavior == Behavior::kWander ? "Wandering" :
		                   a_behavior == Behavior::kWait   ? "Waiting"       : "Standing still";
		Notify(std::format("{}: {}", s->recipe.name, Lang::T(text)));
	}

	void Summons::SetPose(RE::FormID a_id, int a_pose)
	{
		auto* s = Find(a_id);
		auto* actor = s ? ActorOf(s->handle) : nullptr;
		if (!actor || a_pose < 0 || a_pose >= static_cast<int>(kPoses.size())) {
			return;
		}
		s->pose = a_pose;
		s->behavior = Behavior::kStand;
		Apply(actor, *s);
	}

	void Summons::SetAggressive(RE::FormID a_id, bool a_aggressive)
	{
		auto* s = Find(a_id);
		auto* actor = s ? ActorOf(s->handle) : nullptr;
		if (!actor || s->kind != SummonKind::kAlly) {
			return;
		}
		s->aggressive = a_aggressive;
		Apply(actor, *s);
		Notify(std::format("{}: {}", s->recipe.name, Lang::T(a_aggressive ? "Aggressive" : "Defensive")));
	}

	void Summons::Place(RE::FormID a_id, const RE::NiPoint3& a_pos, float a_yaw, bool a_commit)
	{
		auto* s = Find(a_id);
		auto* actor = s ? ActorOf(s->handle) : nullptr;
		if (!actor || (s->kind != SummonKind::kExhibit && s->kind != SummonKind::kHall)) {
			return;
		}
		actor->SetPosition(a_pos, true);
		actor->SetAngle(RE::NiPoint3{ 0.0f, 0.0f, a_yaw });
		if (a_commit) {
			if (s->kind == SummonKind::kHall) {
				actor->extraList.SetStartingPosition(actor, a_pos, actor->data.angle, actor->GetCurrentLocation());
			}
			if (s->behavior == Behavior::kFollow) {
				s->behavior = Behavior::kStand;
				Apply(actor, *s);
			}
		}
	}

	void Summons::FaceMe(RE::FormID a_id)
	{
		auto* s = Find(a_id);
		auto* actor = s ? ActorOf(s->handle) : nullptr;
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!actor || !player) {
			return;
		}
		const auto d = player->GetPosition() - actor->GetPosition();
		Place(a_id, actor->GetPosition(), std::atan2(d.x, d.y), true);
	}

	void Summons::Pin(RE::FormID a_id)
	{
		auto* s = Find(a_id);
		auto* actor = s ? ActorOf(s->handle) : nullptr;
		if (!actor || s->kind != SummonKind::kExhibit) {
			return;
		}
		const auto& cfg = Config::Get();
		if (HasExhibit(s->recipe.name, true)) {
			Notify(std::format("{}: {}", s->recipe.name, Lang::T("already in the Hall of Souls")));
			return;
		}
		const auto halls = std::ranges::count_if(slots_, [](const Slot& x) { return x.kind == SummonKind::kHall; });
		if (halls >= cfg.maxHall) {
			Notify(Lang::T("The Hall of Souls is full."));
			return;
		}
		// The spot it stands on becomes its home: wandering stays around it.
		actor->extraList.SetStartingPosition(actor, actor->GetPosition(), actor->data.angle, actor->GetCurrentLocation());
		s->kind = SummonKind::kHall;
		s->ring = -1;
		s->place = PlaceName(actor);
		if (s->behavior == Behavior::kFollow) {
			s->behavior = Behavior::kStand;
		}
		Apply(actor, *s);
		Notify(std::format("{}: {} ({})", s->recipe.name, Lang::T("now stays here in the Hall of Souls"), s->place));
	}

	void Summons::ToggleInSight()
	{
		auto* pick = RE::CrosshairPickData::GetSingleton();
		auto  ref = pick ? pick->target.get() : RE::NiPointer<RE::TESObjectREFR>();
		auto* s = ref ? Find(ref->GetFormID()) : nullptr;
		if (!s) {
			return;
		}
		switch (s->kind) {
		case SummonKind::kAlly:
			SetBehavior(ref->GetFormID(), s->behavior == Behavior::kWait ? Behavior::kFollow : Behavior::kWait);
			break;
		case SummonKind::kExhibit:
			SetBehavior(ref->GetFormID(), s->behavior == Behavior::kFollow ? Behavior::kStand : Behavior::kFollow);
			break;
		case SummonKind::kHall:
			SetBehavior(ref->GetFormID(), s->behavior == Behavior::kWander ? Behavior::kStand : Behavior::kWander);
			break;
		default:
			break;
		}
	}

	void Summons::Remove(Slot& a_slot)
	{
		if (a_slot.kind == SummonKind::kAlly) {
			Shatter(a_slot, "left", "leaves. Its soul is gone.");  // a gem gives one call
		}
		if (auto ref = a_slot.handle.get()) {
			std::unique_lock l{ g_frozenLock };
			g_frozen.erase(ref->GetFormID());
		}
		if (auto ref = a_slot.handle.get()) {
			ref->Disable();
			ref->SetDelete(true);
		}
		a_slot.handle.reset();
	}

	void Summons::Dismiss(RE::FormID a_id)
	{
		if (auto* s = Find(a_id)) {
			Remove(*s);
		}
		std::erase_if(slots_, [](const Slot& s) { return !s.handle; });
	}

	void Summons::DismissAll()
	{
		for (auto& s : slots_) {
			if (s.kind != SummonKind::kHall) {
				Remove(s);
			}
		}
		std::erase_if(slots_, [](const Slot& s) { return !s.handle; });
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

	float Summons::Limit(const Slot& a_slot) const
	{
		const auto& cfg = Config::Get();
		if (a_slot.kind == SummonKind::kAlly) {
			return cfg.allyDuration > 0.0f ? cfg.allyDuration : -1.0f;
		}
		return a_slot.kind == SummonKind::kMemory ? cfg.projectionDuration : -1.0f;
	}

	void Summons::Tick(float a_delta)
	{
		TickThrown(a_delta);
		const auto& cfg = Config::Get();
		for (auto& s : slots_) {
			auto* actor = ActorOf(s.handle);
			if (!actor) {
				s.handle.reset();
				continue;
			}
			s.elapsed += a_delta;
			const bool has3D = actor->Get3D() != nullptr;
			if (!has3D) {
				s.loaded = false;  // hall pieces in cells the player left
				continue;
			}
			if (IsFrozen(actor->GetFormID())) {
				// With its AI off the game no longer writes the pose to the skeleton, while body physics mods go on pushing
				// the bones from wherever they left them: the statuette jerks. Write the same pose again, without time passing.
				actor->UpdateAnimation(0.0f);
			}
			Report(actor, s, a_delta);
			if (!s.loaded) {
				// 3D (re)loaded: shaders and temporary packages do not survive that.
				s.loaded = true;
				s.shaded = false;
				if (s.elapsed > 0.5f) {
					Apply(actor, s);
				}
			}
			if (s.elapsed >= 0.3f) {
				if (!s.dressed) {
					s.dressed = true;
					Dress(actor, s.recipe);
				}
				if (!s.shaded) {
					s.shaded = true;
					auto* shader = cfg.projectionShader.Resolve();
					if (shader && shader->Is(RE::FormType::EffectShader)) {
						actor->ApplyEffectShader(shader->As<RE::TESEffectShader>(), -1.0f);
					}
				}
			}
			if (s.poseStage > 0) {
				s.poseTimer += a_delta;
				if (s.poseStage == 1 && s.poseTimer >= 0.3f) {
					actor->NotifyAnimationGraph("IdleForceDefaultState");  // out of whatever it was doing
					s.poseStage = 2;
					s.poseTimer = 0.0f;
				} else if (s.poseStage == 2 && s.poseTimer >= 0.4f) {
					auto* idle = s.pose > 0 && s.recipe.isNPC ?
					                 RE::TESForm::LookupByID<RE::TESIdleForm>(kPoses[static_cast<std::size_t>(s.pose)].idle) :
					                 nullptr;
					if (idle && !idle->animEventName.empty()) {
						const bool ok = actor->NotifyAnimationGraph(idle->animEventName);
						logger::info("'{}' takes pose {} ({}): {}", s.recipe.name, kPoses[static_cast<std::size_t>(s.pose)].name,
							idle->animEventName.c_str(), ok ? "playing" : "REFUSED by the graph");
						if (!ok) {
							auto* process = actor->GetActorRuntimeData().currentProcess;
							if (process) {
								process->PlayIdle(actor, idle, nullptr);  // second chance through the idle system
							}
						}
					}
					s.poseStage = 3;
					s.poseTimer = 0.0f;
				} else if (s.poseStage == 3 && s.poseTimer >= (s.pose > 0 ? 2.5f : 0.3f)) {
					Freeze(actor, true);  // hold it like a statuette
					actor->EnableAI(false);
					s.poseStage = 0;
				}
			}
			if (actor->IsDead()) {
				// Fade away instead of leaving a corpse to loot.
				if (s.deadFor == 0.0f && s.kind == SummonKind::kAlly) {
					Shatter(s, "fell", "is destroyed. Its soul is gone.");
				}
				if ((s.deadFor += a_delta) >= 2.0f) {
					logger::info("'{}' has fallen", s.recipe.name);
					Remove(s);
				}
				continue;
			}
			if (s.kind == SummonKind::kAlly && !Upkeep(actor, s, a_delta)) {
				continue;
			}
			if (s.kind == SummonKind::kAlly && s.behavior == Behavior::kWait) {
				const bool fighting = actor->IsInCombat();
				const auto life = actor->AsActorState()->GetLifeState();
				if (fighting && life == RE::ACTOR_LIFE_STATE::kRestrained) {
					actor->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
				} else if (!fighting && life == RE::ACTOR_LIFE_STATE::kAlive) {
					actor->SetLifeState(RE::ACTOR_LIFE_STATE::kRestrained);
					actor->StopMoving(1.0f);
				}
			}
			if ((s.sinceUpkeep += a_delta) >= 3.0f) {
				s.sinceUpkeep = 0.0f;
				if (s.behavior == Behavior::kFollow) {
					Follow(actor, false);
				}
			}
			if (const float limit = Limit(s); limit > 0.0f && s.elapsed >= limit) {
				Remove(s);
			}
		}
		std::erase_if(slots_, [](const Slot& s) { return !s.handle; });
		auto list = List();
		std::lock_guard lock(publishedMutex_);
		published_ = std::move(list);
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
			info.behavior = s.behavior;
			info.pose = s.pose;
			info.aggressive = s.aggressive;
			info.isNPC = s.recipe.isNPC;
			info.place = s.place;
			const float limit = Limit(s);
			info.remaining = limit > 0.0f ? std::max(0.0f, limit - s.elapsed) : -1.0f;
			out.push_back(std::move(info));
		}
		return out;
	}

	std::vector<SummonInfo> Summons::Published() const
	{
		std::lock_guard lock(publishedMutex_);
		return published_;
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
			j.push_back({ { "id", actor->GetFormID() }, { "kind", static_cast<int>(s.kind) }, { "behavior", static_cast<int>(s.behavior) },
				{ "pose", s.pose }, { "aggressive", s.aggressive }, { "elapsed", s.elapsed }, { "place", s.place },
				{ "recipe", s.recipe.ToJson() } });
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
		pendingIDs_.clear();
		if (a_version < 2 || a_version > kRecordVersion) {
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
				RE::FormID id = item.at("id").get<RE::FormID>();
				if (!a_intfc->ResolveFormID(id, id)) {
					continue;
				}
				Slot s;
				s.kind = static_cast<SummonKind>(item.value("kind", 2));
				if (a_version == 2) {
					s.behavior = item.value("follow", false) ? Behavior::kFollow : Behavior::kStand;
				} else {
					s.behavior = static_cast<Behavior>(item.value("behavior", 0));
					s.pose = std::clamp(item.value("pose", 0), 0, static_cast<int>(kPoses.size()) - 1);
					s.aggressive = item.value("aggressive", false);
					s.place = item.value("place", "");
				}
				s.elapsed = item.value("elapsed", 0.0f);
				s.recipe = SoulRecipe::FromJson(item.at("recipe"));
				pending_.push_back(std::move(s));
				pendingIDs_.push_back(id);
			}
		} catch (const std::exception& e) {
			logger::error("Summons record is damaged: {}", e.what());
		}
	}

	void Summons::OnGameLoaded()
	{
		for (std::size_t i = 0; i < pending_.size(); ++i) {
			auto* actor = RE::TESForm::LookupByID<RE::Actor>(pendingIDs_[i]);
			if (!actor || actor->IsPlayerRef() || actor->IsDeleted()) {
				continue;
			}
			auto& s = pending_[i];
			s.handle = actor->CreateRefHandle();
			s.dressed = true;  // the outfit was saved with the actor; the shader and packages were not
			if (s.kind == SummonKind::kExhibit) {
				s.ring = FreeExhibitIndex();
			}
			if (actor->Get3D()) {
				s.loaded = true;
				Apply(actor, s);
			}
			slots_.push_back(std::move(s));
		}
		if (!pending_.empty()) {
			logger::info("Adopted {} summons from the save", slots_.size());
		}
		pending_.clear();
		pendingIDs_.clear();
	}

	void Summons::OnRevert()
	{
		{
			std::lock_guard lock(thrownMutex_);
			thrown_.reset();
		}
		slots_.clear();  // the references belong to the game being unloaded
		pending_.clear();
		pendingIDs_.clear();
		cooldowns_.clear();
	}
}
