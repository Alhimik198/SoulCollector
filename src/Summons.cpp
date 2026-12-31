#include "PCH.h"
#include "Summons.h"
#include "Record.h"
#include "SoulBody.h"
#include "SoulStore.h"
#include "Config.h"
#include "Lang.h"

namespace SoulCollector
{
	namespace
	{
		constexpr RE::FormID kLeftHandSlot = 0x00013F43;
		// Skyrim.esm packages.
		constexpr RE::FormID kFollowPackage = 0x0010ACD1;          // HowlSummonedWolfFollowPlayer
		constexpr RE::FormID kStayPackage = 0x0004D364;            // DefaultStayAtCurrentLocationSkipFallout: no conditions
		constexpr RE::FormID kSandboxNPCPackage = 0x0010F587;      // DefaultSandboxEditorLocation1024NoConv
		constexpr RE::FormID kSandboxCreaturePackage = 0x0010F7A5; // EncCreatureSandboxEditorLocation512

		// IDs of sleeping souls. Load order slot FD with these low numbers belongs to no form, and is neither ESL nor created.
		constexpr RE::FormID kFirstUID = 0xFDF00000;
		RE::FormID           g_nextUID = kFirstUID;

		constexpr float kHideNew = 0.45f;       // seconds: undressed, without the shader
		constexpr float kSettleTime = 0.6f;     // a new exhibit falls to the floor under it
		constexpr float kPoseTime = 1.5f;       // the instant idles need this to blend in
		constexpr float kLostDistance = 4500.0f;  // a follower left this far behind is brought back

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

	namespace
	{
		void Freeze(RE::Actor* a_actor, bool a_on);
		void LetGo(RE::Actor* a_actor);
	}

	// ---- creating ------------------------------------------------------------------------------------

	Summons::Slot Summons::NewSlot(const SoulRecipe& a_recipe, SummonKind a_kind, Behavior a_behavior) const
	{
		Slot s;
		s.uid = g_nextUID++;
		s.recipe = a_recipe;
		s.kind = a_kind;
		s.behavior = a_behavior;
		return s;
	}

	RE::Actor* Summons::Spawn(Slot& a_slot, const RE::NiPoint3& a_pos, float a_yaw)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* cell = player ? player->GetParentCell() : nullptr;
		auto* data = RE::TESDataHandler::GetSingleton();
		if (!cell || !data) {
			return nullptr;
		}
		const auto& r = a_slot.recipe;
		auto*       npc = a_slot.body ? RE::TESForm::LookupByID<RE::TESNPC>(a_slot.body) : SoulBody::Acquire(r);
		if (!npc) {
			logger::warn("Summon of '{}': base record {} is not loaded", r.name, r.base.Str());
			return nullptr;
		}
		a_slot.body = npc->GetFormID();
		a_slot.package = 0;
		// The record gets its package before the actor exists, so the actor never picks another one.
		SoulBody::SetPackage(npc, a_slot.behavior == Behavior::kFollow ? kFollowPackage : kStayPackage);
		const auto handle = data->CreateReferenceAtLocation(npc, a_pos, { 0.0f, 0.0f, a_yaw }, cell, player->GetWorldspace(),
			nullptr, nullptr, RE::ObjectRefHandle(), false, true);
		auto* actor = ActorOf(handle);
		if (!actor) {
			logger::warn("Summon of '{}': could not place the copy", r.name);
			return nullptr;
		}
		SoulBody::KeepOutOfSave(actor);
		if (r.scale > 0.0f) {
			// The captured scale includes the height of the record, which the copy has too.
			const float height = npc->height > 0.01f ? npc->height : 1.0f;
			const float limit = a_slot.kind == SummonKind::kAlly ? Config::Get().maxAllyScale : 10.0f;
			actor->GetReferenceRuntimeData().refScale =
				static_cast<std::uint16_t>(std::lround(std::clamp(r.scale, 0.1f, limit) / height * 100.0f));
		}
		actor->SetActivationBlocked(true);  // no talking, no looting
		a_slot.handle = handle;
		a_slot.age = a_slot.away = a_slot.deadFor = a_slot.doomed = 0.0f;
		a_slot.dressed = a_slot.shaded = a_slot.loaded = false;
		a_slot.hidden = true;
		a_slot.lastHealth = -1.0f;
		Setup(actor, a_slot);
		Apply(actor, a_slot);
		return actor;
	}

	RE::Actor* Summons::SpawnNearPlayer(Slot& a_slot)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return nullptr;
		}
		const auto& cfg = Config::Get();
		float       angle = 0.0f;
		float       distance = cfg.projectionDistance;
		if (a_slot.kind == SummonKind::kExhibit) {
			// Rings of eight around the player, first one in front; each next ring wider and turned half a step.
			const int   index = std::max(a_slot.ring, 0);
			const int   ring = index / 8;
			const float step = std::numbers::pi_v<float> / 4.0f;
			angle = step * static_cast<float>(index % 8) + (ring % 2 ? step * 0.5f : 0.0f);
			distance = cfg.exhibitRadius * (1.0f + 0.6f * static_cast<float>(ring));
		}
		const float yaw = player->data.angle.z + angle;
		auto        pos = player->GetPosition();
		pos.x += std::sin(yaw) * distance;
		pos.y += std::cos(yaw) * distance;
		a_slot.settle = true;
		return Spawn(a_slot, pos, yaw + std::numbers::pi_v<float>);
	}

	void Summons::SetHome(Slot& a_slot, RE::Actor* a_actor)
	{
		auto* cell = a_actor->GetParentCell();
		if (!cell) {
			return;
		}
		a_slot.hasHome = true;
		a_slot.home = a_actor->GetPosition();
		a_slot.homeYaw = a_actor->data.angle.z;
		a_slot.homeCell = cell->IsInteriorCell() ? FormKey::Of(cell) : FormKey{};
		a_slot.homeWorld = cell->IsInteriorCell() ? FormKey{} : FormKey::Of(a_actor->GetWorldspace());
	}

	bool Summons::HomeLoaded(const Slot& a_slot)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* cell = player ? player->GetParentCell() : nullptr;
		if (!cell) {
			return false;
		}
		if (cell->IsInteriorCell()) {
			return !a_slot.homeCell.Empty() && a_slot.homeCell.Resolve() == cell;
		}
		if (a_slot.homeWorld.Empty() || a_slot.homeWorld.Resolve() != player->GetWorldspace()) {
			return false;
		}
		auto* tes = RE::TES::GetSingleton();
		auto* there = tes ? tes->GetCell(a_slot.home) : nullptr;
		return there && there->IsAttached();
	}

	void Summons::Sleep(Slot& a_slot)
	{
		if (auto* actor = ActorOf(a_slot.handle)) {
			Leave(actor, a_slot.body);
		}
		a_slot.handle.reset();
		a_slot.poseStage = 0;
	}

	void Summons::Leave(RE::Actor* a_actor, RE::FormID a_body)
	{
		Freeze(a_actor, false);
		if (auto* root = a_actor->Get3D()) {
			root->SetAppCulled(true);
		}
		Leaving l;
		l.handle = a_actor->CreateRefHandle();
		l.body = a_body;
		leaving_.push_back(std::move(l));
	}

	void Summons::TickLeaving(float a_delta)
	{
		// Actor::Disable only queues the work for the game's task thread. An actor that is marked as deleted before that
		// work is done can be destroyed by the process lists first. So: disable, wait until the game has taken it apart,
		// and only then delete.
		constexpr float kQuiet = 0.25f;   // this long without 3D and AI process
		constexpr float kPatience = 5.0f;
		std::erase_if(leaving_, [&](Leaving& l) {
			auto* actor = ActorOf(l.handle);
			if (actor && actor->GetFormID() != 0 && !actor->IsDeleted()) {
				l.time += a_delta;
				if (!l.asked || (!actor->IsDisabled() && l.time >= kPatience)) {
					l.asked = true;
					l.time = 0.0f;
					actor->Disable();
					return false;
				}
				if (!actor->IsDisabled()) {
					return false;
				}
				const bool apart = !actor->Get3D() && !actor->GetActorRuntimeData().currentProcess;
				l.quiet = apart ? l.quiet + a_delta : 0.0f;
				if (l.quiet < kQuiet && l.time < kPatience) {
					return false;
				}
				logger::info("Actor {:08X} has left{}", actor->GetFormID(), apart ? "" : " (the game still holds parts of it)");
				actor->SetDelete(true);
			}
			if (l.release) {
				SoulBody::Release(l.recipe, l.body);
			}
			return true;
		});
	}

	bool Summons::Wake(Slot& a_slot)
	{
		if (a_slot.Stays() && a_slot.hasHome) {
			if (!HomeLoaded(a_slot)) {
				return false;
			}
			a_slot.settle = false;
			return Spawn(a_slot, a_slot.home, a_slot.homeYaw) != nullptr;
		}
		return SpawnNearPlayer(a_slot) != nullptr;
	}

	void Summons::Setup(RE::Actor* a_actor, Slot& a_slot)
	{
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
				auto* form = key.Resolve();
				auto* spell = form ? form->As<RE::SpellItem>() : nullptr;
				// Souls caught before 1.0 also remember the service abilities of other mods.
				if (spell && SoulRecipe::OwnSpell(spell, { a_slot.recipe.base.Resolve(), a_slot.recipe.faceNPC.Resolve() })) {
					a_actor->AddSpell(spell);
				}
			}
			if (a_slot.health > 0.0f) {
				// Wounds it had before it fell asleep or the game was saved.
				if (const float wound = av->GetActorValue(RE::ActorValue::kHealth) - a_slot.health; wound > 0.5f) {
					av->DamageActorValue(RE::ActorValue::kHealth, wound);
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

	void Summons::UsePackage(RE::Actor* a_actor, Slot& a_slot, RE::FormID a_package)
	{
		// It is the record's own and only package, so nothing can push it out.
		SoulBody::SetPackage(a_actor->GetActorBase(), a_package);
		if (a_slot.package != a_package) {
			a_slot.package = a_package;
			if (a_actor->GetActorRuntimeData().currentProcess) {
				a_actor->EvaluatePackage(true, false);
			}
		}
	}

	void Summons::Hide(RE::Actor* a_actor, Slot& a_slot, bool a_hide)
	{
		if (!a_hide && !a_slot.hidden) {
			return;
		}
		a_slot.hidden = a_hide;
		if (auto* root = a_actor->Get3D()) {
			root->SetAppCulled(a_hide);
		}
	}

	void Summons::Hold(RE::Actor* a_actor, Slot& a_slot)
	{
		// While it settles gravity still works; after that nothing may move it: neither physics nor someone walking by.
		const bool settling = a_slot.settle;
		if (auto* controller = a_actor->GetCharController()) {
			controller->flags.set(RE::CHARACTER_FLAGS::kNoCharacterCollisions);
			if (!settling) {
				controller->flags.set(RE::CHARACTER_FLAGS::kNoSim);
			}
		}
		if (!settling && a_slot.hasHome && a_actor->GetPosition().GetDistance(a_slot.home) > 0.05f) {
			a_actor->SetPosition(a_slot.home, true);
		}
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
			if (!a_actor) {
				return;
			}
			a_on ? (void)g_frozen.insert(a_actor->GetFormID()) : (void)g_frozen.erase(a_actor->GetFormID());
		}

		void LetGo(RE::Actor* a_actor)
		{
			if (auto* controller = a_actor->GetCharController()) {
				controller->flags.reset(RE::CHARACTER_FLAGS::kNoSim, RE::CHARACTER_FLAGS::kNoCharacterCollisions);
			}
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

		// The game destroys a reference by giving it the form ID 0. It expects a temporary one to be out of the table of
		// forms already; ours are not (see SoulBody::KeepOutOfSave), and the table would keep a pointer to freed memory.
		struct SetFormIDHook
		{
			static void thunk(RE::Character* a_this, RE::FormID a_id, bool a_updateFile)
			{
				if (a_id == 0 && a_this->GetFormID() != 0 && SoulBody::IsKeptOut(a_this) &&
					RE::TESForm::LookupByID(a_this->GetFormID()) == a_this) {
					SoulBody::Unregister(a_this);
				}
				func(a_this, a_id, a_updateFile);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// The game saves running visual effects together with the ID of the reference they play on. Ours is not in the
		// save, so the effect would be restored without a target, or on whoever gets that ID next: leave it out.
		// The game asks this both when it counts the effects and when it writes them; the answer must not change between.
		template <class Effect>
		struct SaveEffectHook
		{
			static bool thunk(const RE::ReferenceEffect* a_this)
			{
				const auto target = a_this->target.get();
				return !(target && target->IsDynamicForm() && target->Is(RE::FormType::ActorCharacter) && SoulBody::IsKeptOut(target.get())) &&
				       func(a_this);
			}
			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				REL::Relocation<std::uintptr_t> vtbl{ Effect::VTABLE[0] };
				func = vtbl.write_vfunc(0x2A, thunk);
			}
		};

		// A quest saves the references its aliases hold. Of one with the "temporary" flag it saves a stand-in: the ID of the
		// reference and of its NPC record. Ours has the flag and neither form is in the save, so on loading the stand-in
		// takes whatever record got that ID, and destroys it a second time when it is thrown away: a crash. The alias of a
		// summon is saved as empty; in the running game it stays filled.
		struct SaveAliasHook
		{
			static void thunk(const RE::ObjectRefHandle* a_handle, RE::NiPointer<RE::TESObjectREFR>& a_out)
			{
				func(a_handle, a_out);
				if (a_out && a_out->IsDynamicForm() && a_out->Is(RE::FormType::ActorCharacter) && SoulBody::IsKeptOut(a_out.get())) {
					logger::debug("Alias with {:08X} saved as empty", a_out->GetFormID());
					a_out.reset();
				}
			}
			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				// The only place where the function that saves an alias resolves its handle.
				const REL::Relocation<std::uintptr_t> call{ RELOCATION_ID(24648, 25120), REL::VariantOffset(0x26, 0xB5, 0) };
				const REL::Relocation<std::uintptr_t> resolve{ RELOCATION_ID(12203, 12331) };
				const auto at = call.address();
				if (*reinterpret_cast<const std::uint8_t*>(at) != 0xE8 ||
					at + 5 + *reinterpret_cast<const std::int32_t*>(at + 1) != resolve.address()) {
					logger::error("Summons: the alias hook does not fit this game, saves with an ally in a quest alias may crash on loading");
					return;
				}
				func = SKSE::GetTrampoline().write_call<5>(at, thunk);
			}
		};
	}

	void Summons::InstallHooks()
	{
		REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_Character[0] };
		UpdateAnimationHook::func = vtbl.write_vfunc(0x7D, UpdateAnimationHook::thunk);
		SetFormIDHook::func = vtbl.write_vfunc(0x38, SetFormIDHook::thunk);
		SaveEffectHook<RE::ShaderReferenceEffect>::Install();
		SaveEffectHook<RE::ModelReferenceEffect>::Install();
		SaveAliasHook::Install();
		logger::info("Summons: hooks installed");
	}

	void Summons::Apply(RE::Actor* a_actor, Slot& a_slot)
	{
		a_slot.poseStage = 0;
		a_slot.reportFor = Config::Get().logMotion ? 15.0f : 0.0f;
		a_slot.reportWindow = 0.0f;
		a_slot.lastPos = a_actor->GetPosition();
		Freeze(a_actor, false);
		if (!a_slot.Pinned()) {
			LetGo(a_actor);
		}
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
		}
		a_actor->EnableAI(true);
		switch (a_slot.behavior) {
		case Behavior::kFollow:
			a_slot.hasHome = false;
			UsePackage(a_actor, a_slot, kFollowPackage);
			break;
		case Behavior::kWander:
			if (!a_slot.hasHome) {
				SetHome(a_slot, a_actor);
			}
			// The sandbox package keeps to the actor's starting position.
			a_actor->extraList.SetStartingPosition(a_actor, a_slot.home, { 0.0f, 0.0f, a_slot.homeYaw }, a_actor->GetCurrentLocation());
			UsePackage(a_actor, a_slot, a_slot.recipe.isNPC ? kSandboxNPCPackage : kSandboxCreaturePackage);
			break;
		case Behavior::kWait:
			if (!a_slot.hasHome) {
				SetHome(a_slot, a_actor);
			}
			UsePackage(a_actor, a_slot, kStayPackage);
			// Rooted to the spot; Tick lets it loose while it fights.
			a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kRestrained);
			a_actor->StopMoving(1.0f);
			break;
		default:
			// Pinned to the spot (restrained: it animates but cannot take a step), with the AI running, because an actor
			// with its AI off doesn't animate at all. TickPose sends the pose to the animation graph, lets it settle, then
			// freezes the skeleton and turns the AI off: a statuette. The player sees none of it.
			if (!a_slot.hasHome) {
				SetHome(a_slot, a_actor);
			}
			UsePackage(a_actor, a_slot, kStayPackage);
			a_actor->SetLifeState(RE::ACTOR_LIFE_STATE::kRestrained);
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
		// A bone far away from its actor stretches the mesh across the whole view: name the part.
		if (auto* root = a_actor->Get3D()) {
			RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* a_part) {
				const auto& skin = a_part->GetGeometryRuntimeData().skinInstance;
				if (skin && skin->skinData && skin->bones) {
					for (std::uint32_t i = 0; i < skin->skinData->GetBoneCount(); ++i) {
						const auto* bone = skin->bones[i];
						if (const float off = bone ? bone->world.translate.GetDistance(root->world.translate) : 0.0f; !(off < 1500.0f)) {
							logger::warn("  stretched part '{}': bone '{}' is {:.0f} away, at {:.0f} {:.0f} {:.0f}", a_part->name.c_str(),
								bone->name.c_str(), off, bone->world.translate.x, bone->world.translate.y, bone->world.translate.z);
							break;
						}
					}
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
		}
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
				a_slot.doomed = std::max(a_slot.doomed, 0.001f);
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
		if (!equip) {
			return;
		}
		if (!a_recipe.isNPC) {
			// Creatures keep what they came with, their body may be armor. Draugr and the like also carry gear that their
			// record got from a template: add only what is missing.
			std::set<const RE::TESBoundObject*> on;
			for (const auto& [obj, data] : a_actor->GetInventory()) {
				if (obj && data.second && data.second->IsWorn()) {
					on.insert(obj);
				}
			}
			auto add = [&](const FormKey& a_key) {
				auto* form = a_key.Resolve();
				auto* obj = form ? form->As<RE::TESBoundObject>() : nullptr;
				if (obj && (obj->IsArmor() || obj->IsWeapon()) && on.insert(obj).second) {
					a_actor->AddObjectToContainer(obj, nullptr, 1, nullptr);
					equip->EquipObject(a_actor, obj, nullptr, 1, nullptr, false, true, false, true);
				}
			};
			for (const auto& key : a_recipe.worn) {
				add(key);
			}
			add(a_recipe.rightHand);
			add(a_recipe.leftHand);
			return;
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
					return s.kind == SummonKind::kAlly && !s.gone && s.recipe.name == a_recipe.name &&
				           s.recipe.trappedFormID == a_recipe.trappedFormID && s.recipe.gameDaysPassed == a_recipe.gameDaysPassed &&
				           s.recipe.gem == a_recipe.gem;
				})) {
				Notify(std::format("{}: {}", a_recipe.name, Lang::T("already answers your call.")));
				return;
			}
		} else {
			ClearMemories();  // one memory at a time: a new one replaces the old
		}
		auto slot = NewSlot(a_recipe, ally ? SummonKind::kAlly : SummonKind::kMemory, ally ? Behavior::kFollow : Behavior::kStand);
		RE::Actor* actor = nullptr;
		if (auto* player = RE::PlayerCharacter::GetSingleton(); a_thrown && player) {
			// It rises where the gem fell, unless that is underfoot or out of reach (rolled off a cliff).
			const auto  pos = a_thrown->GetPosition();
			const auto  to = player->GetPosition() - pos;
			const float flat = std::hypot(to.x, to.y);
			if (flat > 70.0f && flat < 600.0f && std::abs(to.z) < 200.0f) {
				actor = Spawn(slot, pos, std::atan2(to.x, to.y));
			}
		}
		if (!actor) {
			actor = SpawnNearPlayer(slot);
		}
		if (!actor) {
			SoulBody::Release(slot.recipe, slot.body);
			Notify(Lang::T("This soul's form is lost (its mod is not loaded)."));
			return;
		}
		if (ally) {
			if (a_thrown) {
				// A thrown gem replaces the ally that is already out.
				for (auto& s : slots_) {
					if (s.kind == SummonKind::kAlly) {
						Remove(s);
					}
				}
				EraseGone();
			}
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
			if (std::ranges::none_of(slots_, [&](const Slot& s) { return s.kind == SummonKind::kExhibit && !s.gone && s.ring == i; })) {
				return i;
			}
		}
	}

	bool Summons::HasExhibit(const std::string& a_name, bool a_hall) const
	{
		const auto kind = a_hall ? SummonKind::kHall : SummonKind::kExhibit;
		return std::ranges::any_of(slots_, [&](const Slot& s) { return s.kind == kind && !s.gone && s.recipe.name == a_name; });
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
		auto slot = NewSlot(a_recipe, SummonKind::kExhibit, Behavior::kStand);
		slot.ring = FreeExhibitIndex();
		if (!SpawnNearPlayer(slot)) {
			SoulBody::Release(slot.recipe, slot.body);
			Notify(Lang::T("This soul's form is lost (its mod is not loaded)."));
			return false;
		}
		slots_.push_back(std::move(slot));
		logger::info("Exhibit of '{}' summoned ({}/{})", a_recipe.name, count + 1, cfg.maxExhibits);
		return true;
	}

	Summons::Slot* Summons::Find(RE::FormID a_id)
	{
		for (auto& s : slots_) {
			if (s.gone) {
				continue;
			}
			if (s.uid == a_id) {
				return &s;
			}
			if (auto* actor = ActorOf(s.handle); actor && actor->GetFormID() == a_id) {
				return &s;
			}
		}
		return nullptr;
	}

	void Summons::SetBehavior(RE::FormID a_id, Behavior a_behavior)
	{
		auto* s = Find(a_id);
		if (!s || s->kind == SummonKind::kMemory) {
			return;
		}
		auto* actor = ActorOf(s->handle);
		if (actor) {
			s->hasHome = false;  // it stays, waits or wanders where it stands now
			s->settle = a_behavior == Behavior::kStand;
		}
		s->behavior = a_behavior;
		if (actor) {
			Apply(actor, *s);
		}
		const char* text = a_behavior == Behavior::kFollow ? "Following you" : a_behavior == Behavior::kWander ? "Wandering" :
		                   a_behavior == Behavior::kWait   ? "Waiting"       : "Standing still";
		Notify(std::format("{}: {}", s->recipe.name, Lang::T(text)));
	}

	void Summons::SetPose(RE::FormID a_id, int a_pose)
	{
		auto* s = Find(a_id);
		if (!s || s->kind == SummonKind::kAlly || s->kind == SummonKind::kMemory || a_pose < 0 || a_pose >= static_cast<int>(kPoses.size())) {
			return;
		}
		auto* actor = ActorOf(s->handle);
		if (actor && !s->Pinned()) {
			s->hasHome = false;
			s->settle = true;
		}
		s->pose = a_pose;
		s->behavior = Behavior::kStand;
		if (actor) {
			Apply(actor, *s);
		}
	}

	void Summons::SetAggressive(RE::FormID a_id, bool a_aggressive)
	{
		auto* s = Find(a_id);
		if (!s || s->kind != SummonKind::kAlly) {
			return;
		}
		s->aggressive = a_aggressive;
		if (auto* actor = ActorOf(s->handle)) {
			Apply(actor, *s);
		}
		Notify(std::format("{}: {}", s->recipe.name, Lang::T(a_aggressive ? "Aggressive" : "Defensive")));
	}

	void Summons::Place(RE::FormID a_id, const RE::NiPoint3& a_pos, float a_yaw, bool a_commit)
	{
		auto* s = Find(a_id);
		auto* actor = s ? ActorOf(s->handle) : nullptr;
		if (!actor || (s->kind != SummonKind::kExhibit && s->kind != SummonKind::kHall)) {
			return;
		}
		s->settle = false;  // exactly where the player puts it, in the air too
		actor->SetPosition(a_pos, true);
		actor->SetAngle(RE::NiPoint3{ 0.0f, 0.0f, a_yaw });
		SetHome(*s, actor);
		s->home = a_pos;
		s->homeYaw = a_yaw;
		if (a_commit) {
			if (s->behavior == Behavior::kWander) {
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
		s->kind = SummonKind::kHall;
		s->ring = -1;
		s->place = PlaceName(actor);
		if (s->behavior == Behavior::kFollow) {
			s->behavior = Behavior::kStand;
			s->hasHome = false;
			s->settle = true;
			Apply(actor, *s);
		}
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
		if (a_slot.gone) {
			return;
		}
		if (a_slot.kind == SummonKind::kAlly) {
			Shatter(a_slot, "left", "leaves. Its soul is gone.");  // a gem gives one call
		}
		Sleep(a_slot);
		// Its record is free for the next summon once no actor of it is on the way out.
		if (auto it = std::ranges::find_if(leaving_, [&](const Leaving& l) { return a_slot.body && l.body == a_slot.body; });
			it != leaving_.end()) {
			it->release = true;
			it->recipe = a_slot.recipe;
		} else {
			SoulBody::Release(a_slot.recipe, a_slot.body);
		}
		a_slot.body = 0;
		a_slot.gone = true;
	}

	void Summons::EraseGone()
	{
		std::erase_if(slots_, [](const Slot& s) { return s.gone; });
	}

	void Summons::Dismiss(RE::FormID a_id)
	{
		if (auto* s = Find(a_id)) {
			Remove(*s);
		}
		EraseGone();
	}

	void Summons::DismissAll()
	{
		for (auto& s : slots_) {
			if (s.kind != SummonKind::kHall) {
				Remove(s);
			}
		}
		EraseGone();
	}

	void Summons::DismissHall()
	{
		for (auto& s : slots_) {
			if (s.kind == SummonKind::kHall) {
				Remove(s);
			}
		}
		EraseGone();
	}

	void Summons::ClearMemories()
	{
		for (auto& s : slots_) {
			if (s.kind == SummonKind::kMemory) {
				Remove(s);
			}
		}
		EraseGone();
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

	namespace
	{
		constexpr float kStillLimit = 4.0f;  // seen by the camera and motionless this long: it has no animation to wait for

		// Sum of a hand's and the head's place: changes with every step of the animation, even plain breathing.
		std::optional<RE::NiPoint3> Probe(RE::Actor* a_actor)
		{
			auto* root = a_actor->Get3D();
			auto* hand = root ? root->GetObjectByName("NPC L Hand [LHnd]") : nullptr;
			auto* head = root ? root->GetObjectByName("NPC Head [Head]") : nullptr;
			if (!hand || !head) {
				return std::nullopt;
			}
			return hand->world.translate + head->world.translate;
		}

		bool InFrontOfCamera(RE::Actor* a_actor)
		{
			auto* cam = RE::Main::WorldRootCamera();
			if (!cam) {
				return false;
			}
			const auto to = a_actor->GetPosition() - cam->world.translate;
			const auto ahead = cam->world.rotate * RE::NiPoint3{ 1.0f, 0.0f, 0.0f };
			return to.Dot(ahead) > 0.7f * to.Length();
		}
	}

	void Summons::TickPose(RE::Actor* a_actor, Slot& a_slot, float a_delta)
	{
		if (a_slot.poseStage == 0) {
			return;
		}
		// The game animates an actor behind the camera rarely or not at all. Only the time its skeleton moves counts,
		// or it would freeze halfway into the pose.
		if (const auto probe = a_slot.poseStage > 1 && a_slot.recipe.isNPC ? Probe(a_actor) : std::nullopt) {
			const bool moved = probe->GetDistance(a_slot.poseProbe) > 0.0001f;
			a_slot.poseProbe = *probe;
			a_slot.poseStill = moved ? 0.0f : a_slot.poseStill + (InFrontOfCamera(a_actor) ? a_delta : 0.0f);
			if (!moved && a_slot.poseStill < kStillLimit) {
				return;
			}
		}
		a_slot.poseTimer += a_delta;
		if (a_slot.poseStage == 1 && a_slot.poseTimer >= (a_slot.settle ? kSettleTime : 0.2f)) {
			if (a_slot.settle) {
				// Only the height is taken from the fall: whatever pushed it sideways meanwhile does not count.
				a_slot.home.z = a_actor->GetPosition().z;
				a_slot.settle = false;
			}
			if (a_slot.recipe.isNPC) {
				a_actor->NotifyAnimationGraph("IdleForceDefaultState");  // out of whatever it was doing
			}
			a_slot.poseStage = 2;
			a_slot.poseTimer = 0.0f;
			a_slot.poseStill = 0.0f;
		} else if (a_slot.poseStage == 2 && a_slot.poseTimer >= 0.4f) {
			const auto& pose = kPoses[static_cast<std::size_t>(a_slot.pose)];
			auto*       idle = a_slot.pose > 0 && a_slot.recipe.isNPC ? RE::TESForm::LookupByID<RE::TESIdleForm>(pose.idle) : nullptr;
			if (idle && !idle->animEventName.empty()) {
				const bool ok = a_actor->NotifyAnimationGraph(idle->animEventName);
				logger::info("'{}' takes pose {} ({}): {}", a_slot.recipe.name, pose.name, idle->animEventName.c_str(),
					ok ? "playing" : "REFUSED by the graph");
				if (!ok) {
					if (auto* process = a_actor->GetActorRuntimeData().currentProcess) {
						process->PlayIdle(a_actor, idle, nullptr);  // second chance through the idle system
					}
				}
			}
			a_slot.poseStage = 3;
			a_slot.poseTimer = 0.0f;
		} else if (a_slot.poseStage == 3 && a_slot.poseTimer >= (a_slot.pose > 0 || !a_slot.recipe.isNPC ? kPoseTime : 0.3f)) {
			Freeze(a_actor, true);  // hold it like a statuette
			a_actor->EnableAI(false);
			a_slot.poseStage = 0;
		}
	}

	void Summons::Tick(float a_delta)
	{
		if (loading_) {
			return;
		}
		TickThrown(a_delta);
		const auto& cfg = Config::Get();
		auto*       player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->GetParentCell()) {
			return;
		}
		TickLeaving(a_delta);
		// Sleepers are looked at five times a second and wake one at a time, so a full hall does not stall a frame.
		bool mayWake = false;
		if ((wakeTimer_ += a_delta) >= 0.2f) {
			wakeTimer_ = 0.0f;
			mayWake = player->Is3DLoaded();
		}
		for (auto& s : slots_) {
			if (s.gone) {
				continue;
			}
			s.elapsed += a_delta;
			if (const float limit = Limit(s); limit > 0.0f && s.elapsed >= limit) {
				Remove(s);
				continue;
			}
			auto* actor = ActorOf(s.handle);
			if (!actor || actor->IsDeleted()) {
				if (s.deadFor > 0.0f) {
					Remove(s);  // it had fallen
					continue;
				}
				Freeze(actor, false);
				s.handle.reset();
				if (mayWake && Wake(s)) {
					mayWake = false;
					logger::info("'{}' is back ({:08X})", s.recipe.name, ActorOf(s.handle)->GetFormID());
				}
				continue;
			}
			s.age += a_delta;
			if (!actor->Get3D()) {
				// Still loading, or the player left it behind.
				s.loaded = false;
				s.away += a_delta;
				if (s.away >= (s.Stays() && HomeLoaded(s) ? 10.0f : 2.0f)) {
					logger::info("'{}' was left behind", s.recipe.name);
					Sleep(s);
				}
				continue;
			}
			if (IsFrozen(actor->GetFormID())) {
				// With its AI off the game no longer writes the pose to the skeleton, while body physics mods go on pushing
				// the bones from wherever they left them: the statuette jerks. Write the same pose again, without time passing.
				actor->UpdateAnimation(0.0f);
			}
			Report(actor, s, a_delta);
			if (!s.loaded) {
				// 3D (re)loaded: shaders and life state do not survive that.
				s.loaded = true;
				s.shaded = false;
				s.shadeIn = 0.5f;
				if (s.age > 0.5f) {
					Apply(actor, s);
				}
			}
			if (s.age >= 0.3f) {
				if (!s.dressed) {
					s.dressed = true;
					Dress(actor, s.recipe);
					s.shadeIn = 0.5f;
				}
				if (!s.shaded && (s.shadeIn -= a_delta) <= 0.0f) {
					s.shaded = true;
					auto* shader = cfg.projectionShader.Resolve();
					if (shader && shader->Is(RE::FormType::EffectShader)) {
						actor->ApplyEffectShader(shader->As<RE::TESEffectShader>(), -1.0f);
					}
				}
			}
			if (s.Stays() && !s.hasHome) {
				SetHome(s, actor);  // it had no cell yet when it was placed
			}
			if (s.Pinned()) {
				Hold(actor, s);
				TickPose(actor, s, a_delta);
			}
			Hide(actor, s, s.age < kHideNew || s.poseStage > 0);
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
			if (s.doomed > 0.0f && (s.doomed += a_delta) >= 1.0f) {
				// Something keeps it from dying (another mod's protection): the blow was deadly all the same.
				logger::info("'{}' took a deadly blow but does not die; it leaves", s.recipe.name);
				Shatter(s, "fell", "is destroyed. Its soul is gone.");
				Remove(s);
				continue;
			}
			if (s.kind == SummonKind::kAlly) {
				s.health = actor->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
				if (!Upkeep(actor, s, a_delta)) {
					continue;
				}
			}
			const bool fighting = actor->IsInCombat();
			if (s.behavior == Behavior::kWait) {
				const auto life = actor->AsActorState()->GetLifeState();
				if (fighting && life == RE::ACTOR_LIFE_STATE::kRestrained) {
					actor->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
				} else if (!fighting && life == RE::ACTOR_LIFE_STATE::kAlive) {
					actor->SetLifeState(RE::ACTOR_LIFE_STATE::kRestrained);
					actor->StopMoving(1.0f);
				}
			}
			// A follower that lost its way (a cliff, a fast horse) comes back to the player.
			const bool lost = s.behavior == Behavior::kFollow && !fighting &&
			                  actor->GetPosition().GetDistance(player->GetPosition()) > kLostDistance;
			s.away = lost ? s.away + a_delta : 0.0f;
			if (s.away >= 2.0f) {
				logger::info("'{}' fell too far behind", s.recipe.name);
				Sleep(s);
			}
		}
		EraseGone();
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
		}) || (a_ref && std::ranges::any_of(leaving_, [&](const Leaving& l) {
			auto ref = l.handle.get();
			return ref && ref.get() == a_ref;
		}));
	}

	std::vector<SummonInfo> Summons::List() const
	{
		std::vector<SummonInfo> out;
		for (const auto& s : slots_) {
			if (s.gone) {
				continue;
			}
			auto*      actor = ActorOf(s.handle);
			SummonInfo info;
			info.formID = actor ? actor->GetFormID() : s.uid;
			info.hidden = s.hidden;
			info.home = s.home;
			info.hasHome = s.hasHome;
			info.ownPackageID = s.package;
			info.pos = s.home;
			info.yaw = s.homeYaw;
			if (actor) {
				auto* package = actor->GetCurrentPackage();
				auto* cell = actor->GetParentCell();
				auto* av = actor->AsActorValueOwner();
				info.awake = true;
				info.loaded = actor->Get3D() != nullptr;
				info.frozen = IsFrozen(info.formID);
				info.inCombat = actor->IsInCombat();
				info.baseID = actor->GetActorBase() ? actor->GetActorBase()->GetFormID() : 0;
				info.packageID = package ? package->GetFormID() : 0;
				info.cellID = cell ? cell->GetFormID() : 0;
				info.health = av->GetActorValue(RE::ActorValue::kHealth);
				info.maxHealth = av->GetPermanentActorValue(RE::ActorValue::kHealth);
				info.pos = actor->GetPosition();
				info.yaw = actor->data.angle.z;
			}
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
			if (s.gone || s.kind == SummonKind::kMemory || s.deadFor > 0.0f) {
				continue;
			}
			nlohmann::json item{ { "kind", static_cast<int>(s.kind) }, { "behavior", static_cast<int>(s.behavior) }, { "pose", s.pose },
				{ "aggressive", s.aggressive }, { "elapsed", s.elapsed }, { "place", s.place }, { "health", s.health },
				{ "recipe", s.recipe.ToJson() } };
			if (s.hasHome) {
				item["home"] = { s.home.x, s.home.y, s.home.z, s.homeYaw };
				item["cell"] = s.homeCell.Str();
				item["world"] = s.homeWorld.Str();
			}
			j.push_back(std::move(item));
		}
		const auto text = j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
		const auto size = static_cast<std::uint32_t>(text.size());
		if (!a_intfc->OpenRecord(kRecordType, kRecordVersion) || !a_intfc->WriteRecordData(size) ||
			!a_intfc->WriteRecordData(text.data(), size)) {
			logger::error("Failed to write summons to the co-save");
		}
	}

	void Summons::OnLoad(SKSE::SerializationInterface* a_intfc, std::uint32_t a_version, std::uint32_t a_length)
	{
		pending_.clear();
		pendingIDs_.clear();
		if (a_version < 2 || a_version > kRecordVersion) {
			return;
		}
		const auto record = ReadRecord(a_intfc, a_length, "summons");
		if (!record) {
			return;
		}
		try {
			for (const auto& item : *record) {
				RE::FormID id = 0;
				if (a_version < 4 && !a_intfc->ResolveFormID(item.at("id").get<RE::FormID>(), id)) {
					id = 0;
				}
				auto s = NewSlot(SoulRecipe::FromJson(item.at("recipe")), static_cast<SummonKind>(item.value("kind", 2)), Behavior::kStand);
				if (a_version == 2) {
					s.behavior = item.value("follow", false) ? Behavior::kFollow : Behavior::kStand;
				} else {
					s.behavior = static_cast<Behavior>(item.value("behavior", 0));
					s.pose = std::clamp(item.value("pose", 0), 0, static_cast<int>(kPoses.size()) - 1);
					s.aggressive = item.value("aggressive", false);
					s.place = item.value("place", "");
				}
				s.elapsed = item.value("elapsed", 0.0f);
				s.health = item.value("health", -1.0f);
				if (auto it = item.find("home"); it != item.end() && it->is_array() && it->size() == 4) {
					s.hasHome = true;
					s.home = { (*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>() };
					s.homeYaw = (*it)[3].get<float>();
					s.homeCell = FormKey::Parse(item.value("cell", ""));
					s.homeWorld = FormKey::Parse(item.value("world", ""));
				}
				pending_.push_back(std::move(s));
				pendingIDs_.push_back(id);
			}
		} catch (const std::exception& e) {
			logger::error("Summons record is damaged: {}", e.what());
		}
	}

	void Summons::OnGameLoaded()
	{
		loading_ = false;
		for (std::size_t i = 0; i < pending_.size(); ++i) {
			auto& s = pending_[i];
			if (auto* actor = pendingIDs_[i] ? RE::TESForm::LookupByID<RE::Actor>(pendingIDs_[i]) : nullptr;
				actor && !actor->IsPlayerRef() && actor->IsDynamicForm() && !actor->IsDeleted()) {
				// Saved before 1.0: an actor on the original's record sits in the save. Take its place and remove it.
				auto*       cell = actor->GetParentCell() ? actor->GetParentCell() : actor->GetSaveParentCell();
				const auto* base = actor->GetActorBase();
				if (base && (base == s.recipe.faceNPC.Resolve() || base == s.recipe.base.Resolve())) {
					if (cell && s.Stays()) {
						s.hasHome = true;
						s.home = actor->GetPosition();
						s.homeYaw = actor->data.angle.z;
						s.homeCell = cell->IsInteriorCell() ? FormKey::Of(cell) : FormKey{};
						s.homeWorld = cell->IsInteriorCell() ? FormKey{} : FormKey::Of(actor->GetWorldspace());
					}
					Leave(actor, 0);
					logger::info("'{}' of an older save moves to its own record ({})", s.recipe.name, s.hasHome ? "place kept" : "near you");
				}
			}
			if (s.kind == SummonKind::kExhibit) {
				s.ring = FreeExhibitIndex();
			}
			slots_.push_back(std::move(s));
		}
		if (!pending_.empty()) {
			logger::info("{} summons in the save; each wakes when its place is loaded", slots_.size());
		}
		pending_.clear();
		pendingIDs_.clear();
	}

	void Summons::OnPreLoad()
	{
		loading_ = true;
		ClearWorld();
	}

	void Summons::ClearWorld()
	{
		// No time to wait: the work that Actor::Disable would queue is done here at once.
		using func_t = void(RE::TESObjectREFR*);
		static REL::Relocation<func_t> disableNow{ RELOCATION_ID(19374, 19801) };
		for (auto& s : slots_) {
			Sleep(s);
			s.body = 0;
		}
		for (auto& l : leaving_) {
			if (auto* actor = ActorOf(l.handle)) {
				const bool ours = l.body != 0;
				disableNow(actor);
				actor->SetDelete(true);
				if (ours) {
					SoulBody::Unregister(actor);  // the loaded game may have a form with its ID
				}
			}
		}
		if (!leaving_.empty()) {
			logger::info("{} summons taken out of the game that ends", leaving_.size());
		}
		leaving_.clear();
		SoulBody::Forget();
	}

	void Summons::OnRevert()
	{
		{
			std::lock_guard lock(thrownMutex_);
			thrown_.reset();
		}
		{
			// Created forms get their IDs again in the next game: nothing of this one may be remembered.
			std::unique_lock l{ g_frozenLock };
			g_frozen.clear();
		}
		ClearWorld();  // a new game from the menu comes without OnPreLoad
		slots_.clear();
		pending_.clear();
		pendingIDs_.clear();
		cooldowns_.clear();
		std::lock_guard lock(publishedMutex_);
		published_.clear();
	}
}
