#include "PCH.h"
#include "UI/Ui.h"
#include "Bestiary.h"
#include "Config.h"
#include "Lang.h"
#include "Summons.h"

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
		};

		ViewState& State()
		{
			static ViewState s;
			return s;
		}

		bool g_useMenuFramework = false;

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
				out += std::format("  ·  {}", T(a_r.group.c_str()));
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
				if (a_ui.NavItem(T(std::string(kCollections[i]).c_str()), std::to_string(n).c_str(), a_s.collection == static_cast<int>(i))) {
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
			a_ui.Pill(T(r.category.c_str()), Tone::kMuted);
			if (!r.group.empty()) {
				a_ui.SameLine();
				a_ui.Pill(T(r.group.c_str()), Tone::kMuted);
			}
			a_ui.Spacing();

			a_ui.BeginSection(T("Record"));
			a_ui.Row(T("Race"), r.raceName.empty() ? "?" : r.raceName.c_str());
			a_ui.Row(T("Level"), std::to_string(r.level).c_str());
			a_ui.Row(T("Souls taken"), std::to_string(e.count).c_str());
			a_ui.Row(T("First caught"), std::format("{} {:.0f}", T("day"), e.firstDay).c_str());
			if (e.count > 1) {
				a_ui.Row(T("Last caught"), std::format("{} {:.0f}", T("day"), e.lastDay).c_str());
			}
			if (!r.location.empty()) {
				a_ui.Row(T("Where"), r.location.c_str());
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

		// ---- On display tab ------------------------------------------------------------------------

		void DrawOnDisplayTab(Ui& a_ui)
		{
			const auto  list = Summons::Get().Published();
			const auto& cfg = Config::Get();
			const int   exhibits = static_cast<int>(std::ranges::count_if(list, [](const SummonInfo& s) { return s.kind == SummonKind::kExhibit; }));
			a_ui.Hint(T("Everything you have called into the world. Exhibits come from the bestiary and only stand or follow; an ally comes from a soul gem and fights for you."));
			a_ui.Spacing();
			a_ui.TextTone(Tone::kAccent, std::format("{}: {} / {}", T("Exhibits"), exhibits, cfg.maxExhibits).c_str());
			if (list.empty()) {
				a_ui.Spacing();
				a_ui.Hint(T("Nobody is here yet. Open the Bestiary tab, pick an entry and press Summon exhibit."));
				return;
			}
			a_ui.SameLine();
			if (a_ui.SmallButton(T("Dismiss all"))) {
				SKSE::GetTaskInterface()->AddTask([]() { Summons::Get().DismissAll(); });
			}
			a_ui.Tooltip(T("Removes every exhibit, memory and ally at once."));
			a_ui.Spacing();
			int i = 0;
			for (const auto& s : list) {
				a_ui.PushID(i++);
				const char* kind = s.kind == SummonKind::kAlly ? T("Ally") : s.kind == SummonKind::kMemory ? T("Memory") : T("Exhibit");
				std::string sub = kind;
				if (s.kind == SummonKind::kExhibit) {
					sub += std::format("  ·  {}", T(s.following ? "Following you" : "Standing still"));
				}
				if (s.remaining >= 0.0f) {
					sub += std::format("  ·  {:.0f} s", s.remaining);
				}
				a_ui.Card("row", s.name.c_str(), sub.c_str(), "", false, s.kind == SummonKind::kAlly, false);
				const auto id = s.formID;
				if (s.kind == SummonKind::kExhibit) {
					if (a_ui.SmallButton(T(s.following ? "Stand here" : "Follow me"))) {
						const bool follow = !s.following;
						SKSE::GetTaskInterface()->AddTask([id, follow]() { Summons::Get().SetFollowing(id, follow); });
					}
					a_ui.Tooltip(s.following ? T("The exhibit stops and stays frozen where it is.") : T("The exhibit walks after you. It still never fights."));
					a_ui.SameLine();
				}
				if (a_ui.SmallButton(T("Dismiss"))) {
					SKSE::GetTaskInterface()->AddTask([id]() { Summons::Get().Dismiss(id); });
				}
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

			a_ui.BeginSection(T("Hotkeys"));
			a_ui.Hint(T("Click a key cap and press the new key. A removed key means that action has no hotkey."));
			a_ui.Spacing();
			HotkeyRow(a_ui, a_s, "Open the bestiary", "Opens this window.", CaptureTarget::kBestiary);
			HotkeyRow(a_ui, a_s, "Call the soul from a gem", "In the inventory: calls the highlighted named soul gem. Anywhere else: the soul you caught last.", CaptureTarget::kGem);
			HotkeyRow(a_ui, a_s, "Order the exhibit in sight", "Look at an exhibit and press: it switches between standing still and following you.", CaptureTarget::kOrder);
			HotkeyRow(a_ui, a_s, "Dismiss everyone", "Removes every exhibit, memory and ally at once.", CaptureTarget::kDismiss);
			a_ui.EndSection();
			a_ui.Spacing();

			a_ui.BeginSection(T("What a soul gem calls"));
			if (a_ui.RadioButton(T("Spectral ally"), cfg.enableAlly)) {
				cfg.enableAlly = true;
				changed = true;
			}
			a_ui.Tooltip(T("A real copy of the soul that follows you and fights. Its health equals your maximum health; everything else is the soul's own."));
			a_ui.SameLine();
			if (a_ui.RadioButton(T("Memory projection"), !cfg.enableAlly)) {
				cfg.enableAlly = false;
				changed = true;
			}
			a_ui.Tooltip(T("A frozen ghost of the soul that stands in front of you for a short while. It cannot fight."));
			if (cfg.enableAlly) {
				a_ui.SetNextItemWidth(260.0f);
				changed |= a_ui.SliderFloat(T("Ally stays (seconds)"), &cfg.allyDuration, 10.0f, 600.0f, "%.0f");
				a_ui.Tooltip(T("After this time the ally returns to its gem."));
				a_ui.SetNextItemWidth(260.0f);
				changed |= a_ui.SliderFloat(T("Rest before next call (seconds)"), &cfg.allyCooldown, 0.0f, 600.0f, "%.0f");
				a_ui.Tooltip(T("How long the same soul rests after it leaves or falls."));
			}
			a_ui.EndSection();
			a_ui.Spacing();

			a_ui.BeginSection(T("Exhibits"));
			a_ui.SetNextItemWidth(260.0f);
			changed |= a_ui.SliderInt(T("Exhibits at once"), &cfg.maxExhibits, 1, 50);
			a_ui.Tooltip(T("How many exhibits can stand around you at the same time. Many actors at once cost frame rate."));
			a_ui.Hint(T("One of each kind. They stand in rings around you, eight per ring."));
			a_ui.EndSection();
			a_ui.Spacing();

			a_ui.BeginSection(T("Language"));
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

	void DrawBestiary(Ui& a_ui)
	{
		auto& s = State();
		Refresh(s);
		if (a_ui.BeginTabBar("##soulcollector")) {
			if (a_ui.BeginTabItem(std::format("{}###tab-bestiary", T("Bestiary")).c_str())) {
				DrawBestiaryTab(a_ui, s);
				a_ui.EndTabItem();
			}
			const auto shown = Summons::Get().Published().size();
			if (a_ui.BeginTabItem(std::format("{} ({})###tab-display", T("On display"), shown).c_str())) {
				DrawOnDisplayTab(a_ui);
				a_ui.EndTabItem();
			}
			if (a_ui.BeginTabItem(std::format("{}###tab-settings", T("Settings")).c_str())) {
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
		g_useMenuFramework = MenuFrameworkHost::Install();
		if (!g_useMenuFramework) {
			OverlayHost::Install();
		}
		logger::info("Bestiary UI: {}", g_useMenuFramework ? "SKSE Menu Framework" : "own overlay");
	}

	bool UsesMenuFramework() { return g_useMenuFramework; }

	void Open()
	{
		g_useMenuFramework ? MenuFrameworkHost::SetOpen(true) : OverlayHost::SetOpen(true);
	}

	void Close()
	{
		State().capture = CaptureTarget::kNone;
		g_useMenuFramework ? MenuFrameworkHost::SetOpen(false) : OverlayHost::SetOpen(false);
	}

	bool IsOpen()
	{
		return g_useMenuFramework ? MenuFrameworkHost::IsOpen() : OverlayHost::IsOpen();
	}

	void Toggle()
	{
		IsOpen() ? Close() : Open();
	}
}
