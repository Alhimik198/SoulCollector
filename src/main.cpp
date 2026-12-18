#include "PCH.h"
#include "Config.h"
#include "Recipe.h"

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
			// Stage 2: bind the recipe to the filled gem and keep it in the co-save.
			return Ctl::kContinue;
		}
	};

	void MessageHandler(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg && a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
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
	InitializeLog();
	logger::info("Soul Collector {} loading (game {})", SC_VERSION_STRING, a_skse->RuntimeVersion().string());
	SKSE::Init(a_skse);
	SoulCollector::Config::Get().Load();
	SKSE::GetMessagingInterface()->RegisterListener(MessageHandler);
	return true;
}
