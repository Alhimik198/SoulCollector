#include "PCH.h"
#include "SpfBridge.h"

#include "Bestiary.h"
#include "Config.h"
#include "Lang.h"
#include "SoulStore.h"
#include "SpfPluginApi.h"
#include "Summons.h"
#include "UI/WindowScript.h"

#include <future>

// SPF calls a command on its Python thread. The souls belong to the game's main thread, so a command is queued there and
// waited for with a time limit; the window's own commands wait for the thread that draws (UI/WindowScript).

namespace SoulCollector::SpfBridge
{
	namespace
	{
		using json = nlohmann::json;
		using namespace std::chrono_literals;

		constexpr const char* kPluginId = "SoulCollector";
		constexpr int         kProtocol = 1;

		struct Error
		{
			std::string code;
			std::string text;
		};
		[[noreturn]] void Fail(std::string a_code, std::string a_text) { throw Error{ std::move(a_code), std::move(a_text) }; }

		struct Command
		{
			const char* name;
			const char* doc;
			const char* signature;
			json (*run)(const json& a_args);
		};

		// ---- the main thread -----------------------------------------------------------------------

		std::atomic<DWORD> g_mainThread{ 0 };

		bool OnMainThread() { return ::GetCurrentThreadId() == g_mainThread.load(); }

		struct Job
		{
			enum State : int { kWaiting, kRunning, kGivenUp };
			std::atomic<int>      state{ kWaiting };
			std::promise<json>    result;
			std::function<json()> fn;
		};

		// "timeout": it never began and never will. "no_answer": it began but did not end in time.
		json OnMain(std::function<json()> a_fn)
		{
			if (OnMainThread()) {
				return a_fn();
			}
			auto job = std::make_shared<Job>();
			job->fn = std::move(a_fn);
			auto future = job->result.get_future();
			SKSE::GetTaskInterface()->AddTask([job]() {
				int expected = Job::kWaiting;
				if (!job->state.compare_exchange_strong(expected, Job::kRunning)) {
					return;
				}
				try {
					job->result.set_value(job->fn());
				} catch (...) {
					job->result.set_exception(std::current_exception());
				}
			});
			if (future.wait_for(2s) != std::future_status::ready) {
				int expected = Job::kWaiting;
				if (job->state.compare_exchange_strong(expected, Job::kGivenUp)) {
					Fail("timeout", "the game did not answer in time; nothing was done");
				}
				if (future.wait_for(5s) != std::future_status::ready) {
					Fail("no_answer", "it began but did not end in time; read the state again");
				}
			}
			return future.get();
		}

		void NeedGame()
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* ui = RE::UI::GetSingleton();
			if (!player || !ui || !player->Is3DLoaded() || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
				Fail("not_in_game", "no game is being played");
			}
		}

		// ---- arguments -----------------------------------------------------------------------------

		const json* Arg(const json& a_args, const char* a_name)
		{
			const auto it = a_args.find(a_name);
			return it == a_args.end() || it->is_null() ? nullptr : &*it;
		}

		std::optional<std::string> Text(const json& a_args, const char* a_name)
		{
			const auto* v = Arg(a_args, a_name);
			if (v && !v->is_string()) {
				Fail("bad_args", std::format("'{}' must be a text", a_name));
			}
			return v ? std::optional(v->get<std::string>()) : std::nullopt;
		}

		std::string NeedText(const json& a_args, const char* a_name)
		{
			auto v = Text(a_args, a_name);
			if (!v || v->empty()) {
				Fail("bad_args", std::format("'{}' is missing", a_name));
			}
			return *v;
		}

		std::optional<bool> Flag(const json& a_args, const char* a_name)
		{
			const auto* v = Arg(a_args, a_name);
			if (v && !v->is_boolean()) {
				Fail("bad_args", std::format("'{}' must be true or false", a_name));
			}
			return v ? std::optional(v->get<bool>()) : std::nullopt;
		}

		std::optional<float> Number(const json& a_args, const char* a_name, float a_min, float a_max)
		{
			const auto* v = Arg(a_args, a_name);
			if (!v) {
				return std::nullopt;
			}
			const float n = v->is_number() ? v->get<float>() : std::numeric_limits<float>::quiet_NaN();
			if (!(n >= a_min && n <= a_max)) {
				Fail("bad_args", std::format("'{}' must be a number from {:g} to {:g}", a_name, a_min, a_max));
			}
			return n;
		}

		RE::FormID NeedId(const json& a_args)
		{
			const auto* v = Arg(a_args, "id");
			if (v && v->is_number_unsigned() && v->get<std::uint64_t>() <= 0xFFFFFFFFu) {
				return v->get<RE::FormID>();
			}
			if (v && v->is_string()) {
				auto text = v->get<std::string>();
				if (text.starts_with("0x") || text.starts_with("0X")) {
					text.erase(0, 2);
				}
				RE::FormID id = 0;
				const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
				if (error == std::errc{} && end == text.data() + text.size()) {
					return id;
				}
			}
			Fail("bad_args", "'id' is the id of a summon from state: a number or a hex text");
		}

		// ---- answers -------------------------------------------------------------------------------

		double Num(float a_v) { return std::isfinite(a_v) ? std::round(static_cast<double>(a_v) * 1000.0) / 1000.0 : 0.0; }
		json   Vec(const RE::NiPoint3& a_v) { return json::array({ Num(a_v.x), Num(a_v.y), Num(a_v.z) }); }
		std::string Hex(RE::FormID a_id) { return std::format("0x{:08X}", a_id); }

		constexpr std::array<const char*, 4> kKinds{ "memory", "ally", "exhibit", "hall" };
		constexpr std::array<const char*, 4> kOrders{ "stand", "follow", "wander", "wait" };

		json SummonJson(const SummonInfo& a_s)
		{
			return { { "id", Hex(a_s.formID) }, { "name", a_s.name }, { "kind", kKinds[static_cast<std::size_t>(a_s.kind) & 3] },
				{ "order", kOrders[static_cast<std::size_t>(a_s.behavior) & 3] }, { "pose", a_s.pose }, { "aggressive", a_s.aggressive },
				{ "awake", a_s.awake }, { "loaded", a_s.loaded }, { "hidden", a_s.hidden }, { "frozen", a_s.frozen }, { "in_combat", a_s.inCombat },
				{ "remaining", Num(a_s.remaining) }, { "health", Num(a_s.health) }, { "max_health", Num(a_s.maxHealth) }, { "record", Hex(a_s.baseID) },
				{ "package", Hex(a_s.packageID) }, { "own_package", Hex(a_s.ownPackageID) }, { "cell", Hex(a_s.cellID) }, { "position", Vec(a_s.pos) },
				{ "yaw", Num(a_s.yaw) }, { "home", a_s.hasHome ? Vec(a_s.home) : json(nullptr) }, { "place", a_s.place } };
		}

		std::optional<SummonInfo> Look(RE::FormID a_id)
		{
			for (auto& s : Summons::Get().List()) {
				if (s.formID == a_id) {
					return std::move(s);
				}
			}
			return std::nullopt;
		}

		SummonInfo Need(RE::FormID a_id)
		{
			auto s = Look(a_id);
			if (!s) {
				Fail("no_such", "no summon has this id; ids change when a soul falls asleep or wakes, read state again");
			}
			return std::move(*s);
		}

		json Settings()
		{
			const auto& c = Config::Get();
			return { { "language", c.language }, { "window", c.windowMode }, { "drop_calls", c.dropCalls }, { "upkeep", c.allyUpkeep },
				{ "magicka_per_second", Num(c.allyMagickaPerSecond) }, { "ally_seconds", Num(c.allyDuration) }, { "max_exhibits", c.maxExhibits },
				{ "max_hall", c.maxHall }, { "ui_scale", Num(c.uiScale) }, { "log_motion", c.logMotion }, { "log_recipes", c.logRecipes }, { "bestiary_key", c.bestiaryKey },
				{ "gem_key", c.projectionKey }, { "order_key", c.orderKey }, { "dismiss_key", c.dismissKey } };
		}

		json WindowJson()
		{
			json out{ { "open", UI::IsOpen() }, { "host", UI::UsesMenuFramework() ? "framework" : "own" }, { "tab", UI::CurrentTab() },
				{ "capturing_key", UI::IsCapturingKey() }, { "arranging", nullptr } };
			if (const auto id = UI::OverlayHost::Arranging()) {
				json handles = json::object();
				for (const auto& [name, x, y] : UI::OverlayHost::Handles()) {
					handles[name] = json::array({ Num(x), Num(y) });
				}
				out["arranging"] = { { "id", Hex(id) }, { "handles", std::move(handles) } };
			}
			return out;
		}

		// ---- commands ------------------------------------------------------------------------------

		json State(const json&)
		{
			return OnMain([]() {
				NeedGame();
				auto* player = RE::PlayerCharacter::GetSingleton();
				auto* av = player->AsActorValueOwner();
				json  out{ { "protocol", kProtocol }, { "version", SC_VERSION_STRING }, { "window", WindowJson() }, { "settings", Settings() },
                    { "player", { { "health", Num(av->GetActorValue(RE::ActorValue::kHealth)) }, { "magicka", Num(av->GetActorValue(RE::ActorValue::kMagicka)) },
                                    { "position", Vec(player->GetPosition()) } } } };
				json poses = json::array();
				for (const auto& p : kPoses) {
					poses.push_back(p.name);
				}
				out["poses"] = std::move(poses);
				json summons = json::array(), gems = json::array(), entries = json::array();
				for (const auto& s : Summons::Get().List()) {
					summons.push_back(SummonJson(s));
				}
				const auto all = SoulStore::Get().Gems();
				for (const auto& g : all) {
					if (g.carried) {
						gems.push_back({ { "gem", g.gem }, { "soul", g.soul } });
					}
				}
				for (const auto& e : Bestiary::Get().Snapshot()) {
					entries.push_back({ { "key", e.key }, { "count", e.count }, { "npc", e.sample.isNPC }, { "spells", e.sample.spells.size() } });
				}
				out["gems_elsewhere"] = all.size() - gems.size();
				out["summons"] = std::move(summons);
				out["gems"] = std::move(gems);
				out["bestiary"] = std::move(entries);
				return out;
			});
		}

		json Window(const json& a_args)
		{
			const auto tab = Text(a_args, "tab");
			const auto open = Flag(a_args, "open");
			if (tab && std::ranges::find(UI::kTabs, *tab) == UI::kTabs.end()) {
				Fail("bad_args", "'tab' must be one of: bestiary, display, hall, arrange, settings");
			}
			if (tab && open && !*open) {
				Fail("bad_args", "a closed window has no tab");
			}
			if (tab || open) {
				OnMain([&tab, &open]() -> json {
					NeedGame();
					if (open && !*open) {
						UI::Close();
						return {};
					}
					if (tab) {
						UI::SelectTab(*tab);
					}
					UI::Open();
					return {};
				});
				if (!OnMainThread() && (!open || *open)) {
					// two frames: the first one only selects the tab
					if (!UI::WindowScript::Read() || !UI::WindowScript::Read()) {
						Fail("cannot_open", "the window was not drawn in time");
					}
				}
			}
			return WindowJson();
		}

		json Look(const json& a_args)
		{
			const auto filter = Text(a_args, "filter").value_or("");
			const bool texts = Flag(a_args, "texts").value_or(true);
			if (!UI::IsOpen()) {
				Fail("window_closed", "the bestiary window is closed");
			}
			if (OnMainThread()) {
				Fail("not_available", "this waits for a drawn frame and cannot run on the main thread");
			}
			const auto items = UI::WindowScript::Read();
			if (!items) {
				Fail("timeout", "no frame was drawn in time");
			}
			json list = json::array();
			for (const auto& it : *items) {
				const bool isText = it.kind == "text";
				if ((isText && !texts) || (!filter.empty() && it.text.find(filter) == std::string::npos && it.id.find(filter) == std::string::npos)) {
					continue;
				}
				json line{ { "kind", it.kind }, { "text", it.text } };
				if (!isText) {
					line["id"] = it.id;
					line["enabled"] = it.enabled;
					line["active"] = it.active;
					if (it.value) {
						line["value"] = Num(*it.value);
					}
					if (it.hasRect) {
						line["x"] = Num(it.rect[0]);
						line["y"] = Num(it.rect[1]);
						line["w"] = Num(it.rect[2]);
						line["h"] = Num(it.rect[3]);
					}
				}
				list.push_back(std::move(line));
			}
			return { { "window", WindowJson() }, { "items", std::move(list) } };
		}

		json Press(const json& a_args)
		{
			const auto id = NeedText(a_args, "id");
			const auto value = Number(a_args, "value", -1e9f, 1e9f);
			const auto text = Text(a_args, "text");
			if (!UI::IsOpen()) {
				Fail("window_closed", "the bestiary window is closed");
			}
			if (OnMainThread()) {
				Fail("not_available", "this waits for a drawn frame and cannot run on the main thread");
			}
			switch (UI::WindowScript::Press(id, value, text)) {
			case UI::WindowScript::Result::kNoFrame:
				Fail("timeout", "no frame was drawn in time; nothing was pressed");
			case UI::WindowScript::Result::kNoSuch:
				Fail("no_such", "the open tab has nothing with this id, see ui");
			case UI::WindowScript::Result::kDisabled:
				Fail("disabled", "it cannot be pressed now");
			default:
				break;
			}
			// What it started waits in the main thread's queue: come back after it.
			return OnMain([]() { return json{ { "pressed", true }, { "window", WindowJson() } }; });
		}

		json Pointer(const json& a_args)
		{
			using Step = UI::OverlayHost::PointerStep;
			const auto action = Text(a_args, "action").value_or("move");
			if (action == "release") {
				UI::OverlayHost::Pointer({});
				return { { "held", false } };
			}
			const auto x = Number(a_args, "x", 0.0f, 1.0f), y = Number(a_args, "y", 0.0f, 1.0f);
			const auto tx = Number(a_args, "to_x", 0.0f, 1.0f), ty = Number(a_args, "to_y", 0.0f, 1.0f);
			if (!x || !y || (action == "drag" && (!tx || !ty))) {
				Fail("bad_args", "'x' and 'y' are needed, and for drag 'to_x' and 'to_y'");
			}
			if (!UI::OverlayHost::IsOpen()) {
				Fail("window_closed", "Soul Collector's own window is not open");
			}
			std::vector<Step> steps{ { *x, *y, false }, { *x, *y, false } };
			if (action == "click") {
				steps.insert(steps.end(), { { *x, *y, true }, { *x, *y, true }, { *x, *y, false } });
			} else if (action == "drag") {
				steps.push_back({ *x, *y, true });
				for (int i = 1; i <= 10; ++i) {
					const float t = static_cast<float>(i) / 10.0f;
					steps.push_back({ *x + (*tx - *x) * t, *y + (*ty - *y) * t, true });
				}
				steps.insert(steps.end(), { { *tx, *ty, true }, { *tx, *ty, false } });
			} else if (action != "move") {
				Fail("bad_args", "'action' must be one of: move, click, drag, release");
			}
			UI::OverlayHost::Pointer(std::move(steps));
			if (!OnMainThread()) {
				for (int i = 0; i < 150 && UI::OverlayHost::PointerBusy(); ++i) {
					std::this_thread::sleep_for(20ms);
				}
			}
			const bool done = !UI::OverlayHost::PointerBusy();
			return OnMain([done]() { return json{ { "done", done }, { "held", true }, { "window", WindowJson() } }; });
		}

		// Runs a_call and answers with the summon that was not there before.
		json Newcomer(const std::function<void()>& a_call)
		{
			std::set<RE::FormID> before;
			for (const auto& s : Summons::Get().List()) {
				before.insert(s.formID);
			}
			a_call();
			for (const auto& s : Summons::Get().List()) {
				if (!before.contains(s.formID)) {
					return { { "summon", SummonJson(s) } };
				}
			}
			Fail("not_called", "nobody came; the game showed the player why (and see SoulCollector.log)");
		}

		json CallAlly(const json& a_args)
		{
			const auto gem = Text(a_args, "gem");
			return OnMain([&gem]() {
				NeedGame();
				const auto recipe = gem ? SoulStore::Get().Find(*gem) : SoulStore::Get().LastInInventory();
				if (!recipe) {
					Fail("no_such", "no soul is bound to a gem of this name, see gems in state");
				}
				return Newcomer([&]() { Summons::Get().CallFromGem(*recipe); });
			});
		}

		json Exhibit(const json& a_args)
		{
			const auto key = NeedText(a_args, "key");
			return OnMain([&key]() {
				NeedGame();
				const auto entry = Bestiary::Get().Find(key);
				if (!entry) {
					Fail("no_such", "the bestiary has no such entry");
				}
				return Newcomer([&]() { Summons::Get().SummonExhibit(entry->sample); });
			});
		}

		json After(RE::FormID a_id)
		{
			const auto s = Look(a_id);
			return { { "summon", s ? SummonJson(*s) : json(nullptr) } };
		}

		json Order(const json& a_args)
		{
			const auto id = NeedId(a_args);
			const auto to = NeedText(a_args, "do");
			return OnMain([id, &to]() {
				NeedGame();
				const auto s = Need(id);
				auto&      all = Summons::Get();
				if (to == "aggressive" || to == "defensive") {
					if (s.kind != SummonKind::kAlly) {
						Fail("wrong_kind", "only an ally fights");
					}
					all.SetAggressive(id, to == "aggressive");
					return After(id);
				}
				const auto it = std::ranges::find_if(kOrders, [&](const char* o) { return to == o; });
				if (it == kOrders.end()) {
					Fail("bad_args", "'do' must be one of: follow, stand, wander, wait, aggressive, defensive");
				}
				// The same choice as in the window.
				const auto b = static_cast<Behavior>(it - kOrders.begin());
				const bool fits = s.kind == SummonKind::kAlly   ? b == Behavior::kFollow || b == Behavior::kWait :
				                  s.kind == SummonKind::kExhibit ? b == Behavior::kFollow || b == Behavior::kStand :
				                  s.kind == SummonKind::kHall    ? b == Behavior::kStand || b == Behavior::kWander :
				                                                   false;
				if (!fits) {
					Fail("wrong_kind", "ally: follow, wait; exhibit: follow, stand; hall: stand, wander");
				}
				all.SetBehavior(id, b);
				return After(id);
			});
		}

		json Pose(const json& a_args)
		{
			const auto id = NeedId(a_args);
			const auto pose = Number(a_args, "pose", 0.0f, static_cast<float>(kPoses.size() - 1));
			if (!pose) {
				Fail("bad_args", "'pose' is missing");
			}
			return OnMain([id, n = static_cast<int>(*pose)]() {
				NeedGame();
				const auto s = Need(id);
				if (s.kind != SummonKind::kExhibit && s.kind != SummonKind::kHall) {
					Fail("wrong_kind", "only exhibits take poses");
				}
				Summons::Get().SetPose(id, n);
				return After(id);
			});
		}

		json Pin(const json& a_args)
		{
			const auto id = NeedId(a_args);
			return OnMain([id]() {
				NeedGame();
				if (Need(id).kind != SummonKind::kExhibit) {
					Fail("wrong_kind", "only an exhibit can be pinned");
				}
				Summons::Get().Pin(id);
				if (const auto s = Look(id); !s || s->kind != SummonKind::kHall) {
					Fail("not_pinned", "the hall is full, has this soul already, or the exhibit is asleep");
				}
				return After(id);
			});
		}

		json Arrange(const json& a_args)
		{
			constexpr float kFar = 1e7f;
			const auto x = Number(a_args, "x", -kFar, kFar), y = Number(a_args, "y", -kFar, kFar), z = Number(a_args, "z", -kFar, kFar);
			const auto yaw = Number(a_args, "yaw", -360.0f, 360.0f);
			const bool face = Flag(a_args, "face").value_or(false);
			const auto handles = Flag(a_args, "handles");
			if (handles && !*handles) {
				UI::OverlayHost::Arrange(0);
				return { { "window", WindowJson() } };
			}
			const auto id = NeedId(a_args);
			return OnMain([=]() {
				NeedGame();
				const auto s = Need(id);
				if (s.kind != SummonKind::kExhibit && s.kind != SummonKind::kHall) {
					Fail("wrong_kind", "only exhibits can be arranged");
				}
				if (!s.loaded) {
					Fail("not_loaded", "it is not here now");
				}
				if (x || y || z || yaw) {
					const RE::NiPoint3 pos{ x.value_or(s.pos.x), y.value_or(s.pos.y), z.value_or(s.pos.z) };
					Summons::Get().Place(id, pos, yaw ? *yaw * std::numbers::pi_v<float> / 180.0f : s.yaw, true);
				}
				if (face) {
					Summons::Get().FaceMe(id);
				}
				if (handles) {
					UI::OverlayHost::Arrange(id);
				}
				auto out = After(id);
				out["window"] = WindowJson();
				return out;
			});
		}

		json Dismiss(const json& a_args)
		{
			const bool all = Flag(a_args, "all").value_or(false), hall = Flag(a_args, "hall").value_or(false);
			const auto id = all || hall ? 0 : NeedId(a_args);
			return OnMain([=]() {
				NeedGame();
				if (all) {
					Summons::Get().DismissAll();
				}
				if (hall) {
					Summons::Get().DismissHall();
				}
				if (id) {
					Need(id);
					Summons::Get().Dismiss(id);
				}
				return json{ { "left", Summons::Get().List().size() } };
			});
		}

		json Set(const json& a_args)
		{
			const auto language = Text(a_args, "language"), window = Text(a_args, "window"), upkeep = Text(a_args, "upkeep");
			const auto drop = Flag(a_args, "drop_calls"), motion = Flag(a_args, "log_motion"), recipes = Flag(a_args, "log_recipes");
			const auto magicka = Number(a_args, "magicka_per_second", 0.0f, 50.0f), seconds = Number(a_args, "ally_seconds", 0.0f, 900.0f);
			const auto exhibits = Number(a_args, "max_exhibits", 1.0f, 50.0f), hall = Number(a_args, "max_hall", 1.0f, 500.0f);
			const auto scale = Number(a_args, "ui_scale", 0.5f, 3.0f);
			const bool save = Flag(a_args, "save").value_or(false);
			const auto oneOf = [](const std::optional<std::string>& a_v, const char* a_name, const char* a_a, const char* a_b) {
				if (a_v && *a_v != a_a && *a_v != a_b) {
					Fail("bad_args", std::format("'{}' must be {} or {}", a_name, a_a, a_b));
				}
			};
			oneOf(language, "language", "en", "ru");
			oneOf(window, "window", "own", "framework");
			oneOf(upkeep, "upkeep", "link", "magicka");
			return OnMain([&]() {
				auto&      c = Config::Get();
				const auto put = [](const auto& a_from, auto& a_to) {
					if (a_from) {
						a_to = static_cast<std::remove_reference_t<decltype(a_to)>>(*a_from);
					}
				};
				put(language, c.language);
				if (language) {
					Lang::SetLanguage(*language);
				}
				put(window, c.windowMode);
				put(upkeep, c.allyUpkeep);
				put(drop, c.dropCalls);
				put(motion, c.logMotion);
				put(recipes, c.logRecipes);
				put(magicka, c.allyMagickaPerSecond);
				put(seconds, c.allyDuration);
				put(exhibits, c.maxExhibits);
				put(hall, c.maxHall);
				put(scale, c.uiScale);
				if (save) {
					c.Save();
				}
				return json{ { "settings", Settings() }, { "saved", save } };
			});
		}

		constexpr Command kCommands[] = {
			{ "state", "Summons, carried gems, bestiary, window and settings.", "{}", &State },
			{ "window", "Open or close the bestiary window, choose a tab.", R"({"open":"bool?","tab":"str?"})", &Window },
			{ "ui", "What the open window shows: everything one can press, and the texts.", R"({"filter":"str?","texts":"bool?"})", &Look },
			{ "press", "Press a button, card, tab or radio of the window; move a slider (value); fill a field (text).",
				R"({"id":"str","value":"float?","text":"str?"})", &Press },
			{ "pointer", "A mouse for Soul Collector's own window and the arranging handles alone.",
				R"({"action":"str?","x":"float?","y":"float?","to_x":"float?","to_y":"float?"})", &Pointer },
			{ "call_ally", "Call the ally of a named gem, as the hotkey does; without a name the newest soul carried.", R"({"gem":"str?"})", &CallAlly },
			{ "exhibit", "Summon an exhibit from the bestiary.", R"({"key":"str"})", &Exhibit },
			{ "order", "Give a summon an order.", R"({"id":"str","do":"str"})", &Order },
			{ "pose", "Give an exhibit a pose by its number.", R"({"id":"str","pose":"int"})", &Pose },
			{ "pin", "Pin an exhibit to the Hall of Souls.", R"({"id":"str"})", &Pin },
			{ "arrange", "Put an exhibit somewhere, turn it (degrees), or show the handles.",
				R"({"id":"str?","x":"float?","y":"float?","z":"float?","yaw":"float?","face":"bool?","handles":"bool?"})", &Arrange },
			{ "dismiss", "Send away one summon, everybody but the hall (all), the hall (hall).", R"({"id":"str?","all":"bool?","hall":"bool?"})", &Dismiss },
			{ "set", "Change settings for this session; save writes them to the INI.",
				R"({"language":"str?","window":"str?","drop_calls":"bool?","upkeep":"str?","magicka_per_second":"float?","ally_seconds":"float?","max_exhibits":"int?","max_hall":"int?","ui_scale":"float?","log_motion":"bool?","log_recipes":"bool?","save":"bool?"})", &Set },
		};

		// ---- SPF's side ----------------------------------------------------------------------------

		std::string Dump(const json& a_json) { return a_json.dump(-1, ' ', false, json::error_handler_t::replace); }

		bool Reply(json a_json, bool a_ok, char* a_out, std::uint32_t a_cap)
		{
			auto text = Dump(a_json);
			while (text.size() + 1 > a_cap) {
				// Too long: halve the longest list and say so.
				json* longest = nullptr;
				for (auto& [key, value] : a_json.items()) {
					if (value.is_array() && value.size() > 1 && (!longest || Dump(value).size() > Dump(*longest).size())) {
						longest = &value;
					}
				}
				if (!longest) {
					return false;
				}
				longest->erase(longest->begin() + static_cast<std::ptrdiff_t>(longest->size() / 2), longest->end());
				a_json["cut"] = true;
				text = Dump(a_json);
			}
			std::memcpy(a_out, text.c_str(), text.size() + 1);
			return a_ok;
		}

		bool Run(const char* a_args, char* a_out, std::uint32_t a_cap, void* a_user)
		{
			if (!a_out || a_cap == 0 || !a_user) {
				return false;
			}
			a_out[0] = '\0';
			try {
				Error error;
				try {
					const auto args = a_args && *a_args ? json::parse(a_args) : json::object();
					if (!args.is_object()) {
						Fail("bad_args", "the arguments must be an object");
					}
					return Reply(static_cast<const Command*>(a_user)->run(args), true, a_out, a_cap);
				} catch (Error& e) {
					error = std::move(e);
				} catch (const std::exception& e) {
					error = { "failed", e.what() };
				}
				return Reply(json{ { "code", error.code }, { "error", error.code + ": " + error.text } }, false, a_out, a_cap);
			} catch (...) {
				return false;  // nothing may leave through SPF's C interface
			}
		}
	}

	void Request()
	{
		g_mainThread = ::GetCurrentThreadId();
		// To everyone; nobody answers when SPF is not there.
		SKSE::GetMessagingInterface()->Dispatch(SPF_MSG_REQUEST_API, nullptr, 0, nullptr);
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		// Another plugin's own request comes without a table.
		if (!a_msg || a_msg->type != SPF_MSG_REQUEST_API || !a_msg->data || a_msg->dataLen < sizeof(SPF_PluginApiV1)) {
			return;
		}
		static bool s_done = false;
		const auto* api = static_cast<const SPF_PluginApiV1*>(a_msg->data);
		if (api->api_version < SPF_PLUGIN_API_VERSION || !api->register_plugin || !api->register_command || std::exchange(s_done, true)) {
			return;
		}
		std::size_t count = 0;
		if (api->register_plugin(kPluginId, SC_VERSION_STRING)) {
			for (const auto& c : kCommands) {
				count += api->register_command(kPluginId, c.name, c.doc, c.signature, &Run, const_cast<Command*>(&c)) ? 1 : 0;
			}
		}
		logger::info("The Elder Python Scrolls found, {} of {} commands registered", count, std::size(kCommands));
	}
}
