#include "PCH.h"
#include "Config.h"
#include "Recipe.h"
#include "SoulStore.h"
#include "Projection.h"

namespace
{
	void InitializeLog()
	{
		auto path = logger::log_directory();
		if (!path) {
			return;
		}
		*path /= "SoulCollector.log"sv;
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global log"s, std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v"s);
	}

	class SoulTrapSink : public RE::BSTEventSink<RE::SoulsTrapped::Event>
	{
	public:
		static SoulTrapSink* Get()
		{
			static SoulTrapSink sink;
			return &sink;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::SoulsTrapped::Event* a_event, RE::BSTEventSource<RE::SoulsTrapped::Event>*) override
		{
			using Ctl = RE::BSEventNotifyControl;
			if (!a_event || !a_event->target || a_event->trapper != RE::PlayerCharacter::GetSingleton()) {
				return Ctl::kContinue;
			}
			if (SoulCollector::Projection::Get().IsProjection(a_event->target)) {
				return Ctl::kContinue;  // a memory has no soul to take
			}
			const auto& cfg = SoulCollector::Config::Get();
			auto recipe = SoulCollector::SoulRecipe::Capture(a_event->target);
			if (!recipe) {
				return Ctl::kContinue;
			}
			if ((recipe->isNPC && !cfg.captureNPCs) || (!recipe->isNPC && !cfg.captureCreatures)) {
				logger::info("Soul of '{}' trapped, capture disabled for this kind", recipe->name);
				return Ctl::kContinue;
			}
			logger::info("Soul of '{}' trapped ({}, soul level {}, {} worn items, {} spells)",
				recipe->name, recipe->isNPC ? "NPC" : "creature", recipe->soulLevel,
				recipe->worn.size(), recipe->spells.size());
			if (cfg.logRecipes) {
				logger::info("Recipe: {}", recipe->ToJson().dump());
			}
			SoulCollector::SoulStore::Get().OnSoulTrapped(std::move(*recipe));
			return Ctl::kContinue;
		}
	};

	// Soul gems leaving or entering the player's inventory; "consumed" = removed with no destination.
	class GemChangeSink : public RE::BSTEventSink<RE::TESContainerChangedEvent>
	{
	public:
		static GemChangeSink* Get()
		{
			static GemChangeSink sink;
			return &sink;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
		{
			constexpr RE::FormID kPlayer = 0x14;
			if (a_event && (a_event->oldContainer == kPlayer || a_event->newContainer == kPlayer)) {
				auto* obj = RE::TESForm::LookupByID(a_event->baseObj);
				if (obj && obj->Is(RE::FormType::SoulGem)) {
					const bool consumed = a_event->oldContainer == kPlayer && a_event->newContainer == 0 && !a_event->reference;
					SoulCollector::SoulStore::Get().OnPlayerGemsChanged(consumed);
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	// Projection hotkey: in the inventory it uses the highlighted gem, elsewhere the newest captured soul.
	class InputSink : public RE::BSTEventSink<RE::InputEvent*>
	{
	public:
		static InputSink* Get()
		{
			static InputSink sink;
			return &sink;
		}

		RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
		{
			for (auto* e = a_event ? *a_event : nullptr; e; e = e->next) {
				auto* button = e->AsButtonEvent();
				if (!button || !button->IsDown() || e->GetDevice() != RE::INPUT_DEVICE::kKeyboard ||
					button->GetIDCode() != SoulCollector::Config::Get().projectionKey) {
					continue;
				}
				SKSE::GetTaskInterface()->AddTask([]() { Trigger(); });
			}
			return RE::BSEventNotifyControl::kContinue;
		}

	private:
		static void Trigger()
		{
			auto* ui = RE::UI::GetSingleton();
			if (!ui) {
				return;
			}
			std::optional<SoulCollector::SoulRecipe> recipe;
			if (ui->IsMenuOpen(RE::InventoryMenu::MENU_NAME)) {
				auto menu = ui->GetMenu<RE::InventoryMenu>();
				auto* list = menu ? menu->GetRuntimeData().itemList : nullptr;
				auto* item = list ? list->GetSelectedItem() : nullptr;
				const char* name = item ? item->data.GetName() : nullptr;
				if (!name || !(recipe = SoulCollector::SoulStore::Get().Find(name))) {
					return;  // not one of our gems: leave the key to the game
				}
			} else if (ui->GameIsPaused() || ui->IsMenuOpen(RE::Console::MENU_NAME)) {
				return;
			} else {
				recipe = SoulCollector::SoulStore::Get().LastInInventory();
				if (!recipe) {
					RE::SendHUDMessage::ShowHUDMessage("You carry no captured souls.");
					return;
				}
			}
			SoulCollector::Projection::Get().Show(*recipe);
		}
	};

	// Per-frame tick on the main thread: drives the projection timer and notices emptied reusable gems.
	struct PlayerUpdateHook
	{
		static void thunk(RE::PlayerCharacter* a_player, float a_delta)
		{
			func(a_player, a_delta);
			auto* ui = RE::UI::GetSingleton();
			if (ui && ui->GameIsPaused()) {
				return;
			}
			SoulCollector::Projection::Get().Tick(a_delta);
			SoulCollector::Projection::Get().TickCooldowns(a_delta);
			static float sinceSweep = 0.0f;
			if ((sinceSweep += a_delta) >= 2.0f) {
				sinceSweep = 0.0f;
				SoulCollector::SoulStore::Get().SweepEmptied();
			}
		}
		static inline REL::Relocation<decltype(thunk)> func;

		static void Install()
		{
			REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
			func = vtbl.write_vfunc(0xAD, thunk);
		}
	};

	constexpr std::uint32_t kAllyRecord = 'SUMN';
	RE::FormID              g_leftoverAlly = 0;

	void OnSave(SKSE::SerializationInterface* a_intfc)
	{
		SoulCollector::SoulStore::Get().OnSave(a_intfc);
		const RE::FormID ally = SoulCollector::Projection::Get().IsAlly() ? SoulCollector::Projection::Get().CurrentFormID() : 0;
		if (ally && a_intfc->OpenRecord(kAllyRecord, 1)) {
			a_intfc->WriteRecordData(ally);
		}
	}
	void OnRevert(SKSE::SerializationInterface*)
	{
		SoulCollector::Projection::Get().Clear();
		SoulCollector::SoulStore::Get().OnRevert();
	}
	void OnLoad(SKSE::SerializationInterface* a_intfc)
	{
		std::uint32_t type = 0, version = 0, length = 0;
		while (a_intfc->GetNextRecordInfo(type, version, length)) {
			if (type == SoulCollector::SoulStore::kRecordType) {
				SoulCollector::SoulStore::Get().OnLoad(a_intfc, version, length);
			} else if (type == kAllyRecord) {
				RE::FormID id = 0;
				if (a_intfc->ReadRecordData(id) && a_intfc->ResolveFormID(id, id)) {
					g_leftoverAlly = id;
				}
			}
		}
	}

	void MessageHandler(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg && (a_msg->type == SKSE::MessagingInterface::kPostLoadGame || a_msg->type == SKSE::MessagingInterface::kNewGame)) {
			SoulCollector::SoulStore::Get().OnGameLoaded();
			SoulCollector::Projection::RemoveLeftover(std::exchange(g_leftoverAlly, 0));
		}
		if (a_msg && a_msg->type == SKSE::MessagingInterface::kSaveGame && !SoulCollector::Projection::Get().IsAlly()) {
			SoulCollector::Projection::Get().Clear();  // never bake a memory into the save; an ally is noted in the co-save
		}
		if (a_msg && a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
			if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
				input->AddEventSink(InputSink::Get());
			}
			if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
				holder->AddEventSink<RE::TESContainerChangedEvent>(GemChangeSink::Get());
			}
			if (auto* src = RE::SoulsTrapped::GetEventSource()) {
				src->AddEventSink(SoulTrapSink::Get());
				logger::info("Soul trap listener registered");
			} else {
				logger::error("SoulsTrapped event source not found");
			}
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse, { .log = false });  // our own log; log_directory() needs Init first
	InitializeLog();
	logger::info("Soul Collector {} loading (game {})", SC_VERSION_STRING, a_skse->RuntimeVersion().string());
	SoulCollector::Config::Get().Load();
	SKSE::GetMessagingInterface()->RegisterListener(MessageHandler);
	PlayerUpdateHook::Install();
	auto* ser = SKSE::GetSerializationInterface();
	ser->SetUniqueID('SCOL');
	ser->SetSaveCallback(OnSave);
	ser->SetLoadCallback(OnLoad);
	ser->SetRevertCallback(OnRevert);
	return true;
}
