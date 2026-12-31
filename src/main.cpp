#include "PCH.h"
#include "Config.h"
#include "Recipe.h"
#include "SoulStore.h"
#include "Summons.h"
#include "Bestiary.h"
#include "Lang.h"
#include "UI/Ui.h"
#include "Lore.h"
#include "SpfBridge.h"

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
			if (SoulCollector::Summons::Get().IsSummon(a_event->target)) {
				return Ctl::kContinue;  // a summoned soul has no soul to take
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
				logger::info("Recipe: {}", recipe->ToJson().dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
			}
			SoulCollector::Bestiary::Get().Record(*recipe);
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
					// CommonLib calls this field a handle, but the game writes the form ID of the dropped reference there.
					const RE::FormID refID = a_event->reference.native_handle();
					const bool consumed = a_event->oldContainer == kPlayer && a_event->newContainer == 0 && refID == 0;
					SoulCollector::SoulStore::Get().OnPlayerGemsChanged(consumed);
					// Thrown on the ground (any menu, vanilla or not, ends up here).
					if (a_event->oldContainer == kPlayer && a_event->newContainer == 0 && refID != 0 &&
						SoulCollector::Config::Get().dropCalls) {
						auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(refID);
						logger::info("Soul gem {:08X} thrown, reference {:08X}{}", a_event->baseObj, refID, ref ? "" : " (not found)");
						if (ref) {
							SoulCollector::Summons::Get().OnGemThrown(ref->CreateRefHandle());
						}
					}
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	// Hotkeys: gem call (in the inventory: the highlighted gem, elsewhere the newest soul), bestiary, orders.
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
			namespace UI = SoulCollector::UI;
			const auto& cfg = SoulCollector::Config::Get();
			for (auto* e = a_event ? *a_event : nullptr; e; e = e->next) {
				auto* button = e->AsButtonEvent();
				if (!button || !button->IsDown() || e->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
					continue;
				}
				const auto key = button->GetIDCode();
				if (UI::IsCapturingKey()) {
					UI::DeliverCapturedKey(key);
					continue;
				}
				if (UI::IsOpen()) {
					// Our own window: Escape or the bestiary key closes it, unless the user is typing.
					if (UI::OverlayHost::IsOpen() && !UI::OverlayHost::WantsTextInput() && (key == 0x01 || key == cfg.bestiaryKey)) {
						UI::Close();
					}
					continue;
				}
				if (key == 0) {
					continue;
				}
				if (key == cfg.bestiaryKey) {
					SKSE::GetTaskInterface()->AddTask([]() {
						auto* ui = RE::UI::GetSingleton();
						if (ui && !ui->GameIsPaused() && !ui->IsMenuOpen(RE::Console::MENU_NAME)) {
							SoulCollector::UI::Open();
						}
					});
				} else if (key == cfg.projectionKey) {
					SKSE::GetTaskInterface()->AddTask([]() { Trigger(); });
				} else if (key == cfg.orderKey) {
					SKSE::GetTaskInterface()->AddTask([]() { SoulCollector::Summons::Get().ToggleInSight(); });
				} else if (key == cfg.dismissKey) {
					SKSE::GetTaskInterface()->AddTask([]() { SoulCollector::Summons::Get().DismissAll(); });
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}

	private:
		// An inventory replacement that does not pause the game: we cannot tell which gem is highlighted there,
		// and calling the newest soul instead would shatter the wrong gem.
		static bool ForeignMenuOpen(RE::UI* a_ui)
		{
			for (auto& menu : a_ui->menuStack) {
				if (menu && !menu->AlwaysOpen() && (menu->UsesCursor() || menu->InventoryItemMenu() || menu->Modal())) {
					return true;
				}
			}
			return false;
		}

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
			} else if (ForeignMenuOpen(ui)) {
				logger::info("Gem hotkey ignored: another menu is open");
				return;
			} else {
				recipe = SoulCollector::SoulStore::Get().LastInInventory();
				if (!recipe) {
					RE::SendHUDMessage::ShowHUDMessage(SoulCollector::Lang::T("You carry no captured souls."));
					return;
				}
			}
			SoulCollector::Summons::Get().CallFromGem(*recipe);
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
			SoulCollector::Summons::Get().Tick(a_delta);
			SoulCollector::Summons::Get().TickCooldowns(a_delta);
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

	void OnSave(SKSE::SerializationInterface* a_intfc)
	{
		SoulCollector::SoulStore::Get().OnSave(a_intfc);
		SoulCollector::Bestiary::Get().OnSave(a_intfc);
		SoulCollector::Summons::Get().OnSave(a_intfc);
	}
	void OnRevert(SKSE::SerializationInterface*)
	{
		SoulCollector::Summons::Get().OnRevert();
		SoulCollector::SoulStore::Get().OnRevert();
		SoulCollector::Bestiary::Get().OnRevert();
	}
	void OnLoad(SKSE::SerializationInterface* a_intfc)
	{
		std::uint32_t type = 0, version = 0, length = 0;
		while (a_intfc->GetNextRecordInfo(type, version, length)) {
			if (type == SoulCollector::SoulStore::kRecordType) {
				SoulCollector::SoulStore::Get().OnLoad(a_intfc, version, length);
			} else if (type == SoulCollector::Bestiary::kRecordType) {
				SoulCollector::Bestiary::Get().OnLoad(a_intfc, version, length);
			} else if (type == SoulCollector::Summons::kRecordType) {
				SoulCollector::Summons::Get().OnLoad(a_intfc, version, length);
			}
		}
	}

	void MessageHandler(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg && (a_msg->type == SKSE::MessagingInterface::kPostLoadGame || a_msg->type == SKSE::MessagingInterface::kNewGame)) {
			SoulCollector::SoulStore::Get().OnGameLoaded();
			SoulCollector::Summons::Get().OnGameLoaded();
		}
		if (a_msg && a_msg->type == SKSE::MessagingInterface::kPreLoadGame) {
			SoulCollector::Summons::Get().OnPreLoad();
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
			SoulCollector::Lore::Load();
			SoulCollector::UI::Install();
			SoulCollector::SpfBridge::Request();  // commands for The Elder Python Scrolls, if it is there
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse, { .log = false });  // our own log; log_directory() needs Init first
	InitializeLog();
	logger::info("Soul Collector {} loading (game {})", SC_VERSION_STRING, a_skse->RuntimeVersion().string());
	SoulCollector::Config::Get().Load();
	SoulCollector::Lang::SetLanguage(SoulCollector::Config::Get().language);
	SKSE::AllocTrampoline(64);  // own bestiary window: Renderer::End call hook
	SKSE::GetMessagingInterface()->RegisterListener(MessageHandler);
	SKSE::GetMessagingInterface()->RegisterListener(nullptr, SoulCollector::SpfBridge::OnMessage);  // answers of other plugins
	PlayerUpdateHook::Install();
	SoulCollector::Summons::InstallHooks();
	SoulCollector::SoulStore::InstallHooks();
	auto* ser = SKSE::GetSerializationInterface();
	ser->SetUniqueID('SCOL');
	ser->SetSaveCallback(OnSave);
	ser->SetLoadCallback(OnLoad);
	ser->SetRevertCallback(OnRevert);
	return true;
}
