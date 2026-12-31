#include "PCH.h"
#include "Bestiary.h"
#include "Config.h"
#include "SoulCollectorTest.h"
#include "SoulStore.h"
#include "Summons.h"
#include "UI/Ui.h"

namespace
{
	using namespace SoulCollector;

	std::atomic<std::uint32_t> g_nextCommand{ 1 };
	std::mutex                 g_resultMutex;
	nlohmann::json             g_last = nullptr;

	constexpr std::array<const char*, 4> kKinds{ "memory", "ally", "exhibit", "hall" };
	constexpr std::array<const char*, 4> kOrders{ "stand", "follow", "wander", "wait" };

	std::string Hex(RE::FormID a_id) { return std::format("{:08X}", a_id); }

	nlohmann::json State()
	{
		nlohmann::json j;
		j["version"] = SC_VERSION_STRING;
		{
			std::lock_guard l(g_resultMutex);
			j["lastCommand"] = g_last;
		}
		j["window"] = { { "open", UI::IsOpen() }, { "host", UI::UsesMenuFramework() ? "framework" : "own" }, { "tab", UI::CurrentTab() },
			{ "arranging", Hex(UI::OverlayHost::Arranging()) } };
		auto gems = nlohmann::json::array();
		for (const auto& g : SoulStore::Get().Gems()) {
			gems.push_back({ { "gem", g.gem }, { "soul", g.soul }, { "carried", g.carried } });
		}
		j["gems"] = std::move(gems);
		auto entries = nlohmann::json::array();
		for (const auto& e : Bestiary::Get().Snapshot()) {
			entries.push_back({ { "key", e.key }, { "count", e.count }, { "npc", e.sample.isNPC } });
		}
		j["bestiary"] = std::move(entries);
		auto poses = nlohmann::json::array();
		for (const auto& p : kPoses) {
			poses.push_back(p.name);
		}
		j["poses"] = std::move(poses);
		auto summons = nlohmann::json::array();
		for (const auto& s : Summons::Get().Published()) {
			nlohmann::json item{ { "id", Hex(s.formID) }, { "name", s.name }, { "kind", kKinds[static_cast<std::size_t>(s.kind) & 3] },
				{ "order", kOrders[static_cast<std::size_t>(s.behavior) & 3] }, { "pose", s.pose }, { "aggressive", s.aggressive },
				{ "awake", s.awake }, { "loaded", s.loaded }, { "hidden", s.hidden }, { "frozen", s.frozen }, { "inCombat", s.inCombat },
				{ "remaining", s.remaining }, { "health", s.health }, { "maxHealth", s.maxHealth }, { "record", Hex(s.baseID) },
				{ "package", Hex(s.packageID) }, { "ownPackage", Hex(s.ownPackageID) }, { "cell", Hex(s.cellID) },
				{ "pos", { s.pos.x, s.pos.y, s.pos.z } }, { "yaw", s.yaw }, { "place", s.place } };
			item["home"] = s.hasHome ? nlohmann::json{ s.home.x, s.home.y, s.home.z } : nlohmann::json(nullptr);
			summons.push_back(std::move(item));
		}
		j["summons"] = std::move(summons);
		return j;
	}

	std::string_view Word(std::string_view& a_text)
	{
		const auto end = a_text.find(' ');
		const auto word = a_text.substr(0, end);
		a_text = end == std::string_view::npos ? std::string_view{} : a_text.substr(end + 1);
		return word;
	}

	// A command ready to run on the main thread; it answers "ok" or why not.
	using Action = std::function<std::string()>;

	bool Known(RE::FormID a_id)
	{
		return std::ranges::any_of(Summons::Get().List(), [&](const SummonInfo& s) { return s.formID == a_id; });
	}

	Action Parse(std::string_view a_text)
	{
		const auto verb = Word(a_text);
		if (verb == "call" && !a_text.empty()) {
			return [gem = std::string(a_text)]() -> std::string {
				const auto recipe = SoulStore::Get().Find(gem);
				if (!recipe) {
					return "no soul is bound to a gem of this name";
				}
				const auto count = Summons::Get().List().size();
				Summons::Get().CallFromGem(*recipe);
				return Summons::Get().List().size() > count ? "ok" : "not called, see the message on the screen and the log";
			};
		}
		if (verb == "exhibit" && !a_text.empty()) {
			return [key = std::string(a_text)]() -> std::string {
				const auto entry = Bestiary::Get().Find(key);
				if (!entry) {
					return "not in the bestiary";
				}
				return Summons::Get().SummonExhibit(entry->sample) ? "ok" : "not summoned, see the message on the screen and the log";
			};
		}
		if (verb == "open") {
			const std::string tab(a_text);
			if (!tab.empty() && std::ranges::find(UI::kTabs, tab) == UI::kTabs.end()) {
				return {};
			}
			return [tab]() -> std::string {
				if (!tab.empty()) {
					UI::SelectTab(tab);
				}
				UI::Open();
				return "ok";
			};
		}
		if (verb == "close" && a_text.empty()) {
			return []() -> std::string {
				UI::Close();
				return "ok";
			};
		}
		if (verb == "dismiss" && a_text == "all") {
			return []() -> std::string {
				Summons::Get().DismissAll();
				return "ok";
			};
		}
		if (verb != "order" && verb != "pose" && verb != "dismiss") {
			return {};
		}
		RE::FormID id = 0;
		const auto idText = Word(a_text);
		const auto [end, error] = std::from_chars(idText.data(), idText.data() + idText.size(), id, 16);
		if (error != std::errc{} || end != idText.data() + idText.size()) {
			return {};
		}
		std::function<void()> run;
		auto&                 summons = Summons::Get();
		if (verb == "dismiss" && a_text.empty()) {
			run = [&summons, id]() { summons.Dismiss(id); };
		} else if (verb == "pose") {
			int pose = -1;
			std::from_chars(a_text.data(), a_text.data() + a_text.size(), pose);
			if (pose < 0 || pose >= static_cast<int>(kPoses.size())) {
				return {};
			}
			run = [&summons, id, pose]() { summons.SetPose(id, pose); };
		} else if (verb == "order") {
			if (a_text == "pin") {
				run = [&summons, id]() { summons.Pin(id); };
			} else if (a_text == "face") {
				run = [&summons, id]() { summons.FaceMe(id); };
			} else if (a_text == "aggressive" || a_text == "defensive") {
				run = [&summons, id, on = a_text == "aggressive"]() { summons.SetAggressive(id, on); };
			} else if (auto it = std::ranges::find_if(kOrders, [&](const char* o) { return a_text == o; }); it != kOrders.end()) {
				run = [&summons, id, to = static_cast<Behavior>(it - kOrders.begin())]() { summons.SetBehavior(id, to); };
			}
		}
		if (!run) {
			return {};
		}
		return [id, run]() -> std::string {
			if (!Known(id)) {
				return "no summon has this id";
			}
			run();
			return "ok";
		};
	}
}

extern "C" __declspec(dllexport) std::uint32_t SoulCollector_TestState(char* a_buffer, std::uint32_t a_size)
{
	try {
		// Names come from other mods and may be broken UTF-8: replace, do not throw.
		const auto text = State().dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
		const auto need = static_cast<std::uint32_t>(text.size() + 1);
		if (a_buffer && a_size >= need) {
			std::memcpy(a_buffer, text.c_str(), need);
		} else if (a_buffer && a_size) {
			a_buffer[0] = '\0';
		}
		return need;
	} catch (const std::exception& e) {
		logger::error("Test state: {}", e.what());
		return 0;
	}
}

extern "C" __declspec(dllexport) std::uint32_t SoulCollector_TestCommand(const char* a_command)
{
	const std::string text = a_command ? a_command : "";
	auto              action = Parse(text);
	if (!action) {
		logger::warn("Test command not understood: '{}'", text);
		return 0;
	}
	const auto id = g_nextCommand++;
	SKSE::GetTaskInterface()->AddTask([id, text, action = std::move(action)]() {
		const auto result = action();
		logger::info("Test command {} '{}': {}", id, text, result);
		std::lock_guard l(g_resultMutex);
		g_last = { { "id", id }, { "command", text }, { "result", result } };
	});
	return id;
}
