#include "PCH.h"
#include "UI/Ui.h"
#include "Bestiary.h"
#include "Config.h"
#include "Lang.h"
#include "Summons.h"
#include "Lore.h"

namespace SoulCollector::UI
{
	namespace
	{
		using Lang::T;

		enum class CaptureTarget
		{
			kNone,
			kBestiary,
			kGem,
			kOrder,
			kDismiss,
		};

		struct ViewState
		{
			std::uint32_t              revision{ ~0u };
			std::vector<BestiaryEntry> entries;
			int                        collection{ -1 };  // -1 = all, else index in kCollections
			char                       search[128]{};
			std::string                selected;
			std::atomic<CaptureTarget> capture{ CaptureTarget::kNone };
			std::array<bool, 256>      heldAtCaptureStart{};
			std::string                status;
			bool                       emptyHall{ false };   // the first of two clicks was made
			bool                       dismissAll{ false };  // the same, asked only when an ally would be lost
		};

		ViewState& State()
		{
			static ViewState s;
			return s;
		}

		bool g_hasFramework = false;

		std::string Lower(std::string_view a_text)
		{
			std::string out(a_text);
			for (auto& c : out) {
				if (c >= 'A' && c <= 'Z') {
					c = static_cast<char>(c - 'A' + 'a');
				}
			}
			return out;
		}

		// Collections and groups are lowercase keys in the saved data.
		std::string KindName(std::string_view a_key)
		{
			std::string name(a_key);
			if (Lang::IsRussian()) {
				return T(name.c_str());
			}
			if (name == "silverhand") {
				return "Silver Hand";
			}
			if (!name.empty() && name[0] >= 'a' && name[0] <= 'z') {
				name[0] = static_cast<char>(name[0] - 'a' + 'A');
			}
			return name;
		}

		std::string KeyName(std::uint32_t a_code)
		{
			if (a_code == 0) {
				return T("not set");
			}
			wchar_t buf[64]{};
			LONG    lparam = static_cast<LONG>((a_code & 0x7F) << 16);
			if (a_code & 0x80) {
				lparam |= 1 << 24;  // extended key
			}
			if (::GetKeyNameTextW(lparam, buf, 64) > 0) {
				const int len = WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
				std::string out(static_cast<std::size_t>(std::max(len - 1, 0)), '\0');
				WideCharToMultiByte(CP_UTF8, 0, buf, -1, out.data(), len, nullptr, nullptr);
				return out;
			}
			return std::format("#{}", a_code);
		}

		std::uint32_t& KeyRef(CaptureTarget a_target)
		{
			auto& cfg = Config::Get();
			switch (a_target) {
			case CaptureTarget::kBestiary:
				return cfg.bestiaryKey;
			case CaptureTarget::kGem:
				return cfg.projectionKey;
			case CaptureTarget::kOrder:
				return cfg.orderKey;
			default:
				return cfg.dismissKey;
			}
		}

		bool IsMouseVk(int a_vk)
		{
			return a_vk == VK_LBUTTON || a_vk == VK_RBUTTON || a_vk == VK_MBUTTON || a_vk == VK_XBUTTON1 || a_vk == VK_XBUTTON2;
		}

		void StartCapture(ViewState& a_s, CaptureTarget a_target)
		{
			// Keys already down (the click that started it) must be released first.
			for (int vk = 1; vk < 256; ++vk) {
				a_s.heldAtCaptureStart[static_cast<std::size_t>(vk)] = (::GetAsyncKeyState(vk) & 0x8000) != 0;
			}
			a_s.capture = a_target;
		}

		// SKSE Menu Framework keeps keyboard events away from the game while its menu is open, so the
		// input sink never sees the key. Poll the keyboard here and translate to a DirectInput scan code.
		void PollCapture(ViewState& a_s)
		{
			if (a_s.capture.load() == CaptureTarget::kNone) {
				return;
			}
			DWORD process = 0;
			::GetWindowThreadProcessId(::GetForegroundWindow(), &process);
			if (process != ::GetCurrentProcessId()) {
				a_s.heldAtCaptureStart.fill(true);  // typed into another program; count keys again once they were released here
				return;
			}
			for (int vk = 8; vk < 256; ++vk) {
				if (IsMouseVk(vk) || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) {
					continue;  // generic modifiers: the left/right variants carry the real key
				}
				const bool down = (::GetAsyncKeyState(vk) & 0x8000) != 0;
				auto&      held = a_s.heldAtCaptureStart[static_cast<std::size_t>(vk)];
				if (!down) {
					held = false;
					continue;
				}
				if (held) {
					continue;
				}
				if (vk == VK_ESCAPE) {
					a_s.capture = CaptureTarget::kNone;
					return;
				}
				const UINT sc = ::MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC_EX);
				if (sc == 0) {
					continue;
				}
				const std::uint32_t dik = (sc & 0xFF) | ((sc & 0xFF00) == 0xE000 ? 0x80u : 0u);
				DeliverCapturedKey(dik);
				return;
			}
		}

		void Refresh(ViewState& a_s)
		{
			const auto rev = Bestiary::Get().Revision();
			if (rev != a_s.revision) {
				a_s.revision = rev;
				a_s.entries = Bestiary::Get().Snapshot();
			}
		}

		std::size_t CountIn(const ViewState& a_s, int a_collection)
		{
			if (a_collection < 0) {
				return a_s.entries.size();
			}
			const auto id = kCollections[static_cast<std::size_t>(a_collection)];
			return static_cast<std::size_t>(std::ranges::count_if(a_s.entries, [&](const BestiaryEntry& e) { return Bestiary::InCollection(e, id); }));
		}

		std::set<std::string> OnDisplay()
		{
			std::set<std::string> names;
			for (const auto& s : Summons::Get().Published()) {
				if (s.kind == SummonKind::kExhibit) {
					names.insert(s.name);
				}
			}
			return names;
		}

		std::string Subtitle(const SoulRecipe& a_r)
		{
			std::string out = a_r.raceName.empty() ? T(a_r.isNPC ? "Character" : "Creature") : a_r.raceName;
			out += std::format("  ·  {} {}", T("Lvl"), a_r.level);
			if (!a_r.group.empty()) {
				out += std::format("  ·  {}", KindName(a_r.group));
			}
			return out;
		}

		// ---- Bestiary tab --------------------------------------------------------------------------

		void DrawCollections(Ui& a_ui, ViewState& a_s)
		{
			a_ui.TextTone(Tone::kMuted, T("COLLECTIONS"));
			a_ui.Spacing();
			if (a_ui.NavItem(T("All"), std::to_string(a_s.entries.size()).c_str(), a_s.collection < 0)) {
				a_s.collection = -1;
			}
			for (std::size_t i = 0; i < kCollections.size(); ++i) {
				a_ui.PushID(static_cast<int>(i));
				const auto n = CountIn(a_s, static_cast<int>(i));
				if (a_ui.NavItem(KindName(kCollections[i]).c_str(), std::to_string(n).c_str(), a_s.collection == static_cast<int>(i))) {
					a_s.collection = static_cast<int>(i);
				}
				a_ui.PopID();
			}
		}

		void DrawList(Ui& a_ui, ViewState& a_s, const std::set<std::string>& a_onDisplay)
		{
			a_ui.SetNextItemWidth(-1.0f);
			a_ui.InputTextWithHint("##search", T("Search by name or race..."), a_s.search, sizeof(a_s.search));
			a_ui.Spacing();
			if (a_s.entries.empty()) {
				a_ui.Hint(T("The bestiary is empty. Trap a soul in a soul gem (Soul Trap, or a weapon enchanted with it) and the creature or character appears here. Every kind gets one entry; named characters get their own."));
				return;
			}
			const auto needle = Lower(a_s.search);
			int        shown = 0;
			for (std::size_t i = 0; i < a_s.entries.size(); ++i) {
				const auto& e = a_s.entries[i];
				if (a_s.collection >= 0 && !Bestiary::InCollection(e, kCollections[static_cast<std::size_t>(a_s.collection)])) {
					continue;
				}
				if (!needle.empty() && Lower(e.key).find(needle) == std::string::npos &&
					Lower(e.sample.raceName).find(needle) == std::string::npos) {
					continue;
				}
				++shown;
				const auto id = std::format("e{}", i);
				const auto sub = Subtitle(e.sample);
				const auto badge = e.count > 1 ? std::format("×{}", e.count) : std::string();
				if (a_ui.Card(id.c_str(), e.key.c_str(), sub.c_str(), badge.c_str(), a_s.selected == e.key, e.sample.unique, a_onDisplay.contains(e.key))) {
					a_s.selected = e.key;
				}
			}
			if (shown == 0) {
				a_ui.Hint(T("Nothing here matches."));
			}
		}

		void DrawDetails(Ui& a_ui, ViewState& a_s, const std::set<std::string>& a_onDisplay)
		{
			auto it = std::ranges::find(a_s.entries, a_s.selected, &BestiaryEntry::key);
			if (it == a_s.entries.end()) {
				a_ui.Hint(T("Pick an entry on the left to see what is known about it and to call it as an exhibit."));
				return;
			}
			const auto& e = *it;
			const auto& r = e.sample;
			a_ui.Title(e.key.c_str());
			if (r.unique) {
				a_ui.Pill(T("Unique"), Tone::kAccent);
				a_ui.SameLine();
			}
			a_ui.Pill(T(r.isNPC ? "Character" : "Creature"), Tone::kMuted);
			a_ui.SameLine();
			a_ui.Pill(KindName(r.category).c_str(), Tone::kMuted);
			if (!r.group.empty()) {
				a_ui.SameLine();
				a_ui.Pill(KindName(r.group).c_str(), Tone::kMuted);
			}
			a_ui.Spacing();

			a_ui.BeginSection(T("Record"));
			a_ui.Row(T("Race"), r.raceName.empty() ? "?" : r.raceName.c_str());
			a_ui.Row(T("Level"), std::to_string(r.level).c_str());
			a_ui.Row(T("Souls taken"), std::to_string(e.count).c_str());
			a_ui.Row(T("First caught"), std::format("{} {:.0f}", T("day"), std::floor(e.firstDay) + 1.0f).c_str());
			if (e.count > 1) {
				a_ui.Row(T("Last caught"), std::format("{} {:.0f}", T("day"), std::floor(e.lastDay) + 1.0f).c_str());
			}
			if (!r.location.empty()) {
				a_ui.Row(T("Where"), r.location.c_str());
			}
			a_ui.EndSection();
			a_ui.Spacing();

			if (const auto lore = Lore::For(r); !lore.empty()) {
				a_ui.BeginSection(T("Lore"));
				a_ui.Text(lore.c_str());
				a_ui.EndSection();
				a_ui.Spacing();
			}
			a_ui.BeginSection(T("Field notes"));
			for (const auto& line : Lore::FieldNotes(r)) {
				a_ui.Text(line.c_str());
			}
			a_ui.EndSection();
			a_ui.Spacing();

			const bool shown = a_onDisplay.contains(e.key);
			const bool full = static_cast<int>(a_onDisplay.size()) >= Config::Get().maxExhibits;
			if (shown) {
				a_ui.TextTone(Tone::kGood, T("On display near you."));
				if (a_ui.PrimaryButton(T("Dismiss exhibit"), true)) {
					SKSE::GetTaskInterface()->AddTask([name = e.key]() {
						for (const auto& s : Summons::Get().List()) {
							if (s.kind == SummonKind::kExhibit && s.name == name) {
								Summons::Get().Dismiss(s.formID);
							}
						}
					});
				}
			} else {
				if (a_ui.PrimaryButton(T("Summon exhibit"), !full)) {
					SKSE::GetTaskInterface()->AddTask([recipe = r]() { Summons::Get().SummonExhibit(recipe); });
				}
				a_ui.Tooltip(full ? T("All exhibit places are taken. Dismiss one, or raise the limit in Settings.") :
				                    T("Calls a ghostly copy of this soul to stand near you. Free, and the gem is not needed. Exhibits never fight; one of each kind."));
			}
		}

		void DrawBestiaryTab(Ui& a_ui, ViewState& a_s)
		{
			const auto  onDisplay = OnDisplay();
			const float h = std::max(a_ui.AvailHeight() - 4.0f, 240.0f);
			const float w = a_ui.AvailWidth();
			if (a_ui.BeginChild("collections", w * 0.20f, h, false)) {
				DrawCollections(a_ui, a_s);
			}
			a_ui.EndChild();
			a_ui.SameLine();
			if (a_ui.BeginChild("list", w * 0.38f, h, false)) {
				DrawList(a_ui, a_s, onDisplay);
			}
			a_ui.EndChild();
			a_ui.SameLine();
			if (a_ui.BeginChild("details", 0.0f, h, false)) {
				DrawDetails(a_ui, a_s, onDisplay);
			}
			a_ui.EndChild();
		}

		// ---- On display / Hall tabs ---------------------------------------------------------------------

		void Queue(std::function<void()> a_fn)
		{
			SKSE::GetTaskInterface()->AddTask(std::move(a_fn));
		}

		void PoseButton(Ui& a_ui, const SummonInfo& a_s)
		{
			if (!a_s.isNPC || a_s.behavior != Behavior::kStand) {
				return;
			}
			const int n = static_cast<int>(kPoses.size());
			const auto id = a_s.formID;
			if (a_ui.SmallButton("<###posePrev")) {
				const int prev = (a_s.pose + n - 1) % n;
				Queue([id, prev]() { Summons::Get().SetPose(id, prev); });
			}
			a_ui.Tooltip(T("Previous pose"));
			a_ui.SameLine();
			const auto label = std::format("{}: {} >###pose", T("Pose"), T(kPoses[static_cast<std::size_t>(a_s.pose)].name));
			if (a_ui.SmallButton(label.c_str())) {
				const int next = (a_s.pose + 1) % n;
				Queue([id, next]() { Summons::Get().SetPose(id, next); });
			}
			a_ui.Tooltip(T("Next pose. The exhibit vanishes for a moment and comes back in it, still as a statuette."));
			a_ui.SameLine();
		}

		void BehaviorButton(Ui& a_ui, const SummonInfo& a_s, Behavior a_a, const char* a_aLabel, const char* a_aTip, Behavior a_b,
			const char* a_bLabel, const char* a_bTip)
		{
			const bool isA = a_s.behavior == a_a;
			if (a_ui.SmallButton(T(isA ? a_bLabel : a_aLabel))) {
				const auto id = a_s.formID;
				const auto to = isA ? a_b : a_a;
				Queue([id, to]() { Summons::Get().SetBehavior(id, to); });
			}
			a_ui.Tooltip(T(isA ? a_bTip : a_aTip));
			a_ui.SameLine();
		}

		void ArrangeButtons(Ui& a_ui, const SummonInfo& a_s)
		{
			const auto id = a_s.formID;
			if (a_ui.SmallButton(T("Arrange"))) {
				MenuFrameworkHost::SetOpen(false);
				OverlayHost::Arrange(id);
			}
			a_ui.Tooltip(T("Move and turn it with handles drawn over the world, like an editor's gizmo."));
			a_ui.SameLine();
			if (a_ui.SmallButton(T("Face me"))) {
				Queue([id]() { Summons::Get().FaceMe(id); });
			}
			a_ui.Tooltip(T("Turns it to look at you."));
			a_ui.SameLine();
		}

		void DismissButton(Ui& a_ui, const SummonInfo& a_s)
		{
			if (a_ui.SmallButton(T("Dismiss"))) {
				const auto id = a_s.formID;
				Queue([id]() { Summons::Get().Dismiss(id); });
			}
		}

		const char* BehaviorName(Behavior a_b)
		{
			switch (a_b) {
			case Behavior::kFollow:
				return "Following you";
			case Behavior::kWander:
				return "Wandering";
			case Behavior::kWait:
				return "Waiting";
			default:
				return "Standing still";
			}
		}

		void DrawOnDisplayTab(Ui& a_ui, ViewState& a_s)
		{
			const auto  list = Summons::Get().Published();
			const auto& cfg = Config::Get();
			const int   exhibits = static_cast<int>(std::ranges::count_if(list, [](const SummonInfo& s) { return s.kind == SummonKind::kExhibit; }));
			a_ui.Hint(T("Souls you have called that travel with you. Exhibits come from the bestiary and never fight; an ally comes from a soul gem and fights for you. Pin an exhibit to leave it standing where it is, in your Hall of Souls."));
			a_ui.Spacing();
			a_ui.TextTone(Tone::kAccent, std::format("{}: {} / {}", T("Exhibits"), exhibits, cfg.maxExhibits).c_str());
			const bool any = std::ranges::any_of(list, [](const SummonInfo& s) { return s.kind != SummonKind::kHall; });
			if (!any) {
				a_ui.Spacing();
				a_ui.Hint(T("Nobody is here yet. Open the Bestiary tab, pick an entry and press Summon exhibit."));
				return;
			}
			a_ui.SameLine();
			// An exhibit can be called again, an ally cannot: only that is worth a question.
			const bool ally = std::ranges::any_of(list, [](const SummonInfo& s) { return s.kind == SummonKind::kAlly; });
			a_s.dismissAll = a_s.dismissAll && ally;
			if (!a_s.dismissAll) {
				if (a_ui.SmallButton(std::format("{}###dismissAll", T("Dismiss all")).c_str())) {
					a_s.dismissAll = ally;
					if (!ally) {
						Queue([]() { Summons::Get().DismissAll(); });
					}
				}
				a_ui.Tooltip(T("Removes every exhibit, memory and ally travelling with you. The Hall of Souls stays."));
			} else {
				a_ui.TextTone(Tone::kBad, T("The ally's soul will be gone for good. Dismiss everyone?"));
				a_ui.SameLine();
				if (a_ui.SmallButton(std::format("{}###dismissAllYes", T("Yes, everyone")).c_str())) {
					a_s.dismissAll = false;
					Queue([]() { Summons::Get().DismissAll(); });
				}
				a_ui.SameLine();
				if (a_ui.SmallButton(std::format("{}###dismissAllNo", T("Cancel")).c_str())) {
					a_s.dismissAll = false;
				}
			}
			a_ui.Spacing();
			int i = 0;
			for (const auto& s : list) {
				if (s.kind == SummonKind::kHall) {
					continue;
				}
				a_ui.PushID(i++);
				std::string sub = s.kind == SummonKind::kAlly ? T("Ally") : s.kind == SummonKind::kMemory ? T("Memory") : T("Exhibit");
				if (s.kind != SummonKind::kMemory) {
					sub += std::format("  ·  {}", T(BehaviorName(s.behavior)));
				}
				if (s.kind == SummonKind::kAlly) {
					sub += std::format("  ·  {}", T(s.aggressive ? "Aggressive" : "Defensive"));
				}
				if (s.remaining >= 0.0f) {
					sub += std::format("  ·  {:.0f} s", s.remaining);
				}
				a_ui.Card("row", s.name.c_str(), sub.c_str(), "", false, s.kind == SummonKind::kAlly, false);
				if (s.kind == SummonKind::kExhibit) {
					BehaviorButton(a_ui, s, Behavior::kStand, "Stand here", "The exhibit stops and stays frozen where it is.", Behavior::kFollow,
						"Follow me", "The exhibit walks after you. It still never fights.");
					PoseButton(a_ui, s);
					if (a_ui.SmallButton(T("Pin to Hall"))) {
						const auto id = s.formID;
						Queue([id]() { Summons::Get().Pin(id); });
					}
					a_ui.Tooltip(T("Leaves this exhibit here for good: it stays when you go away and waits for you when you come back. Best done in your home."));
					a_ui.SameLine();
					ArrangeButtons(a_ui, s);
				} else if (s.kind == SummonKind::kAlly) {
					BehaviorButton(a_ui, s, Behavior::kFollow, "Follow me", "The ally walks after you and joins your fights.", Behavior::kWait,
						"Wait here", "The ally holds this spot. It still defends itself and fights enemies that come close.");
					if (a_ui.SmallButton(T(s.aggressive ? "Defensive" : "Aggressive"))) {
						const auto id = s.formID;
						const bool to = !s.aggressive;
						Queue([id, to]() { Summons::Get().SetAggressive(id, to); });
					}
					a_ui.Tooltip(s.aggressive ? T("Defensive: fights only when you or it are attacked.") :
					                            T("Aggressive: attacks your enemies on sight, before they attack you."));
					a_ui.SameLine();
				}
				DismissButton(a_ui, s);
				a_ui.Spacing();
				a_ui.PopID();
			}
		}

		void DrawArrangeTab(Ui& a_ui)
		{
			a_ui.Hint(T("Place exhibits exactly where you want them. Press Arrange: the window steps aside and handles appear on the exhibit. Drag the coloured arrows to move it along an axis, the orange square to slide it over the floor, the centre dot to move it in your view; switch to Turn and drag the ring to rotate it. Hold Shift for fine steps, press Done to come back. Set up your view before you start: the camera stays put while arranging."));
			a_ui.Spacing();
			int i = 0;
			for (const auto& s : Summons::Get().Published()) {
				if (s.kind != SummonKind::kExhibit && s.kind != SummonKind::kHall) {
					continue;
				}
				a_ui.PushID(i++);
				const auto sub = s.kind == SummonKind::kHall ? std::format("{}  ·  {}", T("Hall of Souls"), s.place) : std::string(T("Exhibit"));
				a_ui.Card("arr", s.name.c_str(), sub.c_str(), "", false, false, false);
				ArrangeButtons(a_ui, s);
				a_ui.Spacing();
				a_ui.PopID();
			}
			if (i == 0) {
				a_ui.Hint(T("Nobody to arrange yet: summon an exhibit from the Bestiary tab first."));
			}
		}

		void DrawHallTab(Ui& a_ui, ViewState& a_s)
		{
			const auto  list = Summons::Get().Published();
			const auto& cfg = Config::Get();
			const int   halls = static_cast<int>(std::ranges::count_if(list, [](const SummonInfo& s) { return s.kind == SummonKind::kHall; }));
			a_ui.Hint(T("Exhibits you pinned in place. They stay where you left them, even after you leave and come back, and live there: standing in a pose or wandering around their spot. To add one, summon an exhibit, walk it where you want it and press Pin to Hall on the On display tab."));
			a_ui.Spacing();
			a_ui.TextTone(Tone::kAccent, std::format("{}: {} / {}", T("Hall of Souls"), halls, cfg.maxHall).c_str());
			a_ui.Spacing();
			if (halls == 0) {
				a_s.emptyHall = false;
				a_ui.Hint(T("The hall is empty."));
				return;
			}
			if (!a_s.emptyHall) {
				a_s.emptyHall = a_ui.SmallButton(std::format("{}###emptyHall", T("Empty the hall")).c_str());
				a_ui.Tooltip(T("Sends away everyone in the Hall of Souls, wherever they stand. Their bestiary pages stay."));
			} else {
				a_ui.TextTone(Tone::kBad, T("Send away everyone in the hall?"));
				a_ui.SameLine();
				if (a_ui.SmallButton(std::format("{}###emptyHallYes", T("Yes, everyone")).c_str())) {
					a_s.emptyHall = false;
					Queue([]() { Summons::Get().DismissHall(); });
				}
				a_ui.SameLine();
				if (a_ui.SmallButton(std::format("{}###emptyHallNo", T("Cancel")).c_str())) {
					a_s.emptyHall = false;
				}
			}
			a_ui.Spacing();
			int i = 0;
			for (const auto& s : list) {
				if (s.kind != SummonKind::kHall) {
					continue;
				}
				a_ui.PushID(i++);
				const auto sub = std::format("{}  ·  {}", s.place, T(BehaviorName(s.behavior)));
				a_ui.Card("hall", s.name.c_str(), sub.c_str(), "", false, false, false);
				BehaviorButton(a_ui, s, Behavior::kStand, "Stand", "Stands still on its spot, in its pose.", Behavior::kWander, "Wander",
					"Lives around its spot: walks, looks around, sits down. It never leaves the place.");
				PoseButton(a_ui, s);
				ArrangeButtons(a_ui, s);
				DismissButton(a_ui, s);
				a_ui.Spacing();
				a_ui.PopID();
			}
		}

		// ---- Settings tab --------------------------------------------------------------------------

		void HotkeyRow(Ui& a_ui, ViewState& a_s, const char* a_label, const char* a_tip, CaptureTarget a_target)
		{
			a_ui.PushID(static_cast<int>(a_target));
			const bool capturing = a_s.capture.load() == a_target;
			a_ui.Text(T(a_label));
			a_ui.Tooltip(T(a_tip));
			a_ui.SameLine();
			const auto label = capturing ? std::string(T("Press a key...")) : KeyName(KeyRef(a_target));
			if (a_ui.KeyChip(label.c_str(), capturing)) {
				if (capturing) {
					a_s.capture = CaptureTarget::kNone;
				} else {
					StartCapture(a_s, a_target);
				}
			}
			a_ui.Tooltip(capturing ? T("Press the new key now. Esc cancels.") : T("Click, then press the key you want."));
			if (KeyRef(a_target) != 0 && !capturing) {
				a_ui.SameLine();
				if (a_ui.SmallButton("×")) {
					KeyRef(a_target) = 0;
					Config::Get().Save();
					a_s.status = T("Saved to SoulCollector.ini");
				}
				a_ui.Tooltip(T("Remove this hotkey. The action stays available from this window."));
			}
			a_ui.PopID();
		}

		void DrawSettingsTab(Ui& a_ui, ViewState& a_s)
		{
			PollCapture(a_s);
			auto& cfg = Config::Get();
			bool  changed = false;

			a_ui.BeginSection(T("Interface"));
			if (a_ui.RadioButton("English", !Lang::IsRussian())) {
				cfg.language = "en";
				Lang::SetLanguage("en");
				changed = true;
			}
			a_ui.SameLine();
			if (a_ui.RadioButton("Русский", Lang::IsRussian())) {
				cfg.language = "ru";
				Lang::SetLanguage("ru");
				changed = true;
			}
			if (g_hasFramework) {
				if (a_ui.RadioButton(T("Styled window"), cfg.windowMode != "framework")) {
					cfg.windowMode = "own";
					changed = true;
				}
				a_ui.Tooltip(T("The bestiary key opens Soul Collector's own window."));
				a_ui.SameLine();
				if (a_ui.RadioButton(T("SKSE Menu Framework window"), cfg.windowMode == "framework")) {
					cfg.windowMode = "framework";
					changed = true;
				}
				a_ui.Tooltip(T("The bestiary key opens a window drawn by SKSE Menu Framework, in its theme. The bestiary is in the framework's menu either way."));
			}
			if (!UsesMenuFramework()) {
				float percent = std::round(cfg.uiScale * 100.0f);
				a_ui.SetNextItemWidth(260.0f);
				if (a_ui.SliderFloat(std::format("{}###uiScale", T("Window size")).c_str(), &percent, 50.0f, 200.0f, "%.0f%%")) {
					cfg.uiScale = std::round(percent / 5.0f) * 0.05f;
					changed = true;
				}
				a_ui.Tooltip(T("Size of this window and its text. 100% already follows your screen's resolution. Applied when you let go of the slider."));
			}
			a_ui.EndSection();
			a_ui.Spacing();

			a_ui.BeginSection(T("Hotkeys"));
			a_ui.Hint(T("Click a key cap and press the new key. A removed key means that action has no hotkey."));
			a_ui.Spacing();
			HotkeyRow(a_ui, a_s, "Open the bestiary", "Opens this window.", CaptureTarget::kBestiary);
			HotkeyRow(a_ui, a_s, "Call the ally from a gem", "In the inventory: calls the soul of the highlighted named soul gem. Anywhere else: the soul you caught last.", CaptureTarget::kGem);
			HotkeyRow(a_ui, a_s, "Order the one in sight", "Look at a soul you called and press. Ally: follow / wait here. Exhibit: stand / follow. Hall of Souls: stand / wander.", CaptureTarget::kOrder);
			HotkeyRow(a_ui, a_s, "Dismiss everyone", "Sends away every exhibit and ally around you (not the Hall of Souls). An ally that leaves is gone for good.", CaptureTarget::kDismiss);
			a_ui.EndSection();
			a_ui.Spacing();

			a_ui.BeginSection(T("Ally from a soul gem"));
			a_ui.Hint(T("A named soul gem calls its soul as an ally that fights for you with its own health and skills. A gem gives one call: it shatters the moment the soul answers, and when the ally leaves it is gone for good."));
			a_ui.Spacing();
			a_ui.Text(T("Throwing a named gem out of the inventory"));
			if (a_ui.RadioButton(T("Calls its ally"), cfg.dropCalls)) {
				cfg.dropCalls = true;
				changed = true;
			}
			a_ui.Tooltip(T("Drop the gem and close the inventory: it shatters where it lands and the ally rises there, replacing the ally already with you. Drop several at once and only the last one calls."));
			a_ui.SameLine();
			if (a_ui.RadioButton(T("Just drops it"), !cfg.dropCalls)) {
				cfg.dropCalls = false;
				changed = true;
			}
			a_ui.Tooltip(T("The gem lies on the ground with its soul inside. Call allies with the hotkey."));
			a_ui.Text(T("What keeps the ally here"));
			if (a_ui.RadioButton(T("Soul link"), cfg.allyUpkeep != "magicka")) {
				cfg.allyUpkeep = "link";
				changed = true;
			}
			a_ui.Tooltip(T("Costs nothing, but every blow the ally takes hurts you too. A blow that would kill you hits only the ally and destroys it."));
			a_ui.SameLine();
			if (a_ui.RadioButton(T("Magicka"), cfg.allyUpkeep == "magicka")) {
				cfg.allyUpkeep = "magicka";
				changed = true;
			}
			a_ui.Tooltip(T("Drains your magicka every second. When you run dry the ally is destroyed."));
			if (cfg.allyUpkeep == "magicka") {
				a_ui.SetNextItemWidth(260.0f);
				changed |= a_ui.SliderFloat(T("Magicka per second"), &cfg.allyMagickaPerSecond, 0.0f, 50.0f, "%.1f");
			}
			a_ui.SetNextItemWidth(260.0f);
			changed |= a_ui.SliderFloat(T("Ally stays (seconds)"), &cfg.allyDuration, 0.0f, 900.0f, cfg.allyDuration <= 0.0f ? T("until dismissed") : "%.0f");
			a_ui.Tooltip(T("After this time the ally leaves. Drag fully left: it stays until it falls or you dismiss it."));
			a_ui.EndSection();
			a_ui.Spacing();

			a_ui.BeginSection(T("Bestiary exhibits"));
			a_ui.Hint(T("Free, need no gem, never fight. Summoned from the bestiary, one of each kind; they stand in rings around you, eight per ring."));
			a_ui.Spacing();
			a_ui.SetNextItemWidth(260.0f);
			changed |= a_ui.SliderInt(T("Exhibits at once"), &cfg.maxExhibits, 1, 50);
			a_ui.Tooltip(T("How many exhibits can stand around you at the same time. Many actors at once cost frame rate."));
			a_ui.SetNextItemWidth(260.0f);
			changed |= a_ui.SliderInt(T("Hall of Souls places"), &cfg.maxHall, 1, 500);
			a_ui.Tooltip(T("How many exhibits can be pinned in place across the world."));
			a_ui.EndSection();

			if (changed) {
				cfg.Save();
				a_s.status = T("Saved to SoulCollector.ini");
			}
			if (!a_s.status.empty()) {
				a_ui.Spacing();
				a_ui.TextTone(Tone::kGood, a_s.status.c_str());
			}
		}
	}

	std::string HeaderStatus()
	{
		const auto entries = Bestiary::Get().Count();
		const auto shown = Summons::Get().Published().size();
		return std::format("{} {}  ·  {} {}", entries, T("entries"), shown, T("on display"));
	}

	namespace
	{
		std::atomic<const char*> g_tab{ "bestiary" };
		std::mutex               g_wantedTabMutex;
		std::string              g_wantedTab;
	}

	std::string CurrentTab() { return g_tab.load(); }

	void SelectTab(std::string_view a_tab)
	{
		std::lock_guard l(g_wantedTabMutex);
		g_wantedTab = a_tab;
	}

	bool TakeTab(const char* a_label)
	{
		std::lock_guard l(g_wantedTabMutex);
		if (g_wantedTab.empty() || !std::string_view(a_label).ends_with("###tab-" + g_wantedTab)) {
			return false;
		}
		g_wantedTab.clear();
		return true;
	}

	void DrawBestiary(Ui& a_ui)
	{
		auto& s = State();
		Refresh(s);
		if (a_ui.BeginTabBar("##soulcollector")) {
			if (a_ui.BeginTabItem(std::format("{}###tab-bestiary", T("Bestiary")).c_str())) {
				g_tab = "bestiary";
				DrawBestiaryTab(a_ui, s);
				a_ui.EndTabItem();
			}
			const auto shown = std::ranges::count_if(Summons::Get().Published(), [](const SummonInfo& x) { return x.kind != SummonKind::kHall; });
			if (a_ui.BeginTabItem(std::format("{} ({})###tab-display", T("On display"), shown).c_str())) {
				g_tab = "display";
				DrawOnDisplayTab(a_ui, s);
				a_ui.EndTabItem();
			}
			const auto halls = std::ranges::count_if(Summons::Get().Published(), [](const SummonInfo& x) { return x.kind == SummonKind::kHall; });
			if (a_ui.BeginTabItem(std::format("{} ({})###tab-hall", T("Hall of Souls"), halls).c_str())) {
				g_tab = "hall";
				DrawHallTab(a_ui, s);
				a_ui.EndTabItem();
			}
			if (a_ui.BeginTabItem(std::format("{}###tab-arrange", T("Arrange")).c_str())) {
				g_tab = "arrange";
				DrawArrangeTab(a_ui);
				a_ui.EndTabItem();
			}
			if (a_ui.BeginTabItem(std::format("{}###tab-settings", T("Settings")).c_str())) {
				g_tab = "settings";
				DrawSettingsTab(a_ui, s);
				a_ui.EndTabItem();
			}
			a_ui.EndTabBar();
		}
	}

	bool IsCapturingKey()
	{
		return State().capture.load() != CaptureTarget::kNone;
	}

	void DeliverCapturedKey(std::uint32_t a_scanCode)
	{
		auto&      s = State();
		const auto target = s.capture.exchange(CaptureTarget::kNone);
		if (target == CaptureTarget::kNone) {
			return;
		}
		if (a_scanCode != 0x01) {  // Escape cancels
			KeyRef(target) = a_scanCode;
			Config::Get().Save();
			s.status = T("Saved to SoulCollector.ini");
			logger::info("Hotkey set to scan code {}", a_scanCode);
		}
	}

	void Install()
	{
		// Our window always; SKSE Menu Framework, when present, adds its menu section and an optional window.
		g_hasFramework = MenuFrameworkHost::Install();
		OverlayHost::Install();
		logger::info("Bestiary UI: own window{}", g_hasFramework ? " + SKSE Menu Framework" : "");
	}

	bool UsesMenuFramework() { return g_hasFramework && Config::Get().windowMode == "framework"; }

	void Open()
	{
		UsesMenuFramework() ? MenuFrameworkHost::SetOpen(true) : OverlayHost::SetOpen(true);
	}

	void Close()
	{
		State().capture = CaptureTarget::kNone;
		State().dismissAll = State().emptyHall = false;
		MenuFrameworkHost::SetOpen(false);
		OverlayHost::SetOpen(false);
	}

	bool IsOpen()
	{
		return MenuFrameworkHost::IsOpen() || OverlayHost::IsOpen();
	}

	void Toggle()
	{
		IsOpen() ? Close() : Open();
	}
}
