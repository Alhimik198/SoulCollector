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

	void Projection::Clear()
	{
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

		Clear();
		auto placed = player->PlaceObjectAtMe(npc, false);
		auto* actor = placed ? placed->As<RE::Actor>() : nullptr;
		if (!actor) {
			logger::warn("Projection of '{}': could not place the copy", a_recipe.name);
			return;
		}

		// In front of the player, facing them.
		const auto& cfg = Config::Get();
		const float yaw = player->data.angle.z;
		RE::NiPoint3 pos = player->GetPosition();
		pos.x += std::sin(yaw) * cfg.projectionDistance;
		pos.y += std::cos(yaw) * cfg.projectionDistance;
		actor->SetPosition(pos, true);
		actor->data.angle.z = yaw + std::numbers::pi_v<float>;
		if (a_recipe.scale > 0.0f) {
			actor->GetReferenceRuntimeData().refScale = static_cast<std::uint16_t>(std::clamp(a_recipe.scale, 0.1f, 10.0f) * 100.0f);
		}

		// A memory, not a person: no AI, no talking, no fighting.
		actor->EnableAI(false);
		actor->SetActivationBlocked(true);
		actor->StopCombat();
		if (auto* playerFaction = RE::TESForm::LookupByID<RE::TESFaction>(0x0001DB1)) {
			actor->AddToFaction(playerFaction, 0);
		}

		current_ = actor->CreateRefHandle();
		const auto gen = ++generation_;
		const auto recipe = a_recipe;

		// Equipment and the shader need the actor's 3D; give the game a moment to load it.
		std::thread([gen, recipe, duration = cfg.projectionDuration]() {
			std::this_thread::sleep_for(std::chrono::milliseconds(300));
			SKSE::GetTaskInterface()->AddTask([gen, recipe]() {
				auto& self = Projection::Get();
				if (gen != self.generation_) {
					return;
				}
				if (auto ref = self.current_.get(); ref && ref->As<RE::Actor>()) {
					auto* a = ref->As<RE::Actor>();
					self.Dress(a, recipe);
					auto* shader = Config::Get().projectionShader.Resolve();
					if (shader && shader->Is(RE::FormType::EffectShader)) {
						a->ApplyEffectShader(shader->As<RE::TESEffectShader>(), -1.0f);
					}
				}
			});
			std::this_thread::sleep_for(std::chrono::duration<float>(duration));
			SKSE::GetTaskInterface()->AddTask([gen]() {
				auto& self = Projection::Get();
				if (gen == self.generation_) {
					self.Clear();
				}
			});
		}).detach();

		logger::info("Projection of '{}' shown ({}|{:06X})", a_recipe.name, a_recipe.faceNPC.Empty() ? a_recipe.base.plugin : a_recipe.faceNPC.plugin,
			a_recipe.faceNPC.Empty() ? a_recipe.base.localID : a_recipe.faceNPC.localID);
	}

	void Projection::Dress(RE::Actor* a_actor, const SoulRecipe& a_recipe)
	{
		auto* equip = RE::ActorEquipManager::GetSingleton();
		if (!equip) {
			return;
		}
		// Take off what the copy came with, then put on what the soul wore.
		for (const auto& [obj, data] : a_actor->GetInventory()) {
			if (obj && data.second && data.second->IsWorn()) {
				equip->UnequipObject(a_actor, obj, nullptr, 1, nullptr, false, true, false, true);
			}
		}
		auto wear = [&](const FormKey& a_key) {
			auto* form = a_key.Resolve();
			auto* obj = form ? form->As<RE::TESBoundObject>() : nullptr;
			if (!obj || obj->Is(RE::FormType::Spell)) {
				return;
			}
			a_actor->AddObjectToContainer(obj, nullptr, 1, nullptr);
			equip->EquipObject(a_actor, obj, nullptr, 1, nullptr, false, true, false, true);
		};
		for (const auto& key : a_recipe.worn) {
			wear(key);
		}
		wear(a_recipe.rightHand);
		if (!(a_recipe.leftHand.plugin == a_recipe.rightHand.plugin && a_recipe.leftHand.localID == a_recipe.rightHand.localID)) {
			wear(a_recipe.leftHand);
		}
	}
}
