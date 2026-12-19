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
				return T("none");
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
				return std::format("{} ({})", out, a_code);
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

		void DrawCollections(Ui& a_ui, ViewState& a_s)
		{
			if (a_ui.Selectable(std::format("{} ({})###col-all", T("All"), a_s.entries.size()).c_str(), a_s.collection < 0)) {
				a_s.collection = -1;
			}
			for (std::size_t i = 0; i < kCollections.size(); ++i) {
				const auto n = CountIn(a_s, static_cast<int>(i));
				const auto label = std::format("{} ({})###col-{}", T(std::string(kCollections[i]).c_str()), n, i);
				if (a_ui.Selectable(label.c_str(), a_s.collection == static_cast<int>(i))) {
					a_s.collection = static_cast<int>(i);
				}
			}
		}

		void DrawList(Ui& a_ui, ViewState& a_s)
		{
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
				const auto label = e.count > 1 ? std::format("{}  x{}###e{}", e.key, e.count, i) : std::format("{}###e{}", e.key, i);
				if (a_ui.Selectable(label.c_str(), a_s.selected == e.key)) {
					a_s.selected = e.key;
				}
			}
			if (a_s.entries.empty()) {
				a_ui.TextDisabled(T("No souls caught yet."));
			}
		}

		void DrawDetails(Ui& a_ui, ViewState& a_s)
		{
			auto it = std::ranges::find(a_s.entries, a_s.selected, &BestiaryEntry::key);
			if (it == a_s.entries.end()) {
				a_ui.TextDisabled(T("Select an entry."));
				return;
			}
			const auto& e = *it;
			const auto& r = e.sample;
			a_ui.Heading(e.key.c_str());
			a_ui.Text(std::format("{}: {}", T("Race"), r.raceName.empty() ? "?" : r.raceName).c_str());
			a_ui.Text(std::format("{}: {}", T("Level"), r.level).c_str());
			a_ui.Text(std::format("{}: {}{}", T("Type"), T(r.isNPC ? "Character" : "Creature"), r.unique ? std::format(", {}", T("Unique")) : "").c_str());
			std::string coll = T(r.category.c_str());
			if (!r.group.empty()) {
				coll += std::format(" / {}", T(r.group.c_str()));
			}
			a_ui.Text(coll.c_str());
			a_ui.Spacing();
			a_ui.Text(std::format("{}: {}", T("Caught"), e.count).c_str());
			a_ui.Text(std::format("{}: {} {:.0f}", T("First caught"), T("Day"), e.firstDay).c_str());
			if (!r.location.empty()) {
				a_ui.Text(std::format("{}: {}", T("Where"), r.location).c_str());
			}
			a_ui.Spacing();
			if (a_ui.Button(T("Summon exhibit"))) {
				SKSE::GetTaskInterface()->AddTask([recipe = r]() { Summons::Get().SummonExhibit(recipe); });
			}
		}

		void DrawBestiaryTab(Ui& a_ui, ViewState& a_s)
		{
			const float h = std::max(a_ui.AvailHeight() - 4.0f, 200.0f);
			const float w = a_ui.AvailWidth();
			if (a_ui.BeginChild("collections", w * 0.24f, h, true)) {
				DrawCollections(a_ui, a_s);
			}
			a_ui.EndChild();
			a_ui.SameLine();
			if (a_ui.BeginChild("list", w * 0.36f, h, true)) {
				a_ui.SetNextItemWidth(-1.0f);
				a_ui.InputTextWithHint("##search", T("Search"), a_s.search, sizeof(a_s.search));
				DrawList(a_ui, a_s);
			}
			a_ui.EndChild();
			a_ui.SameLine();
			if (a_ui.BeginChild("details", 0.0f, h, true)) {
				DrawDetails(a_ui, a_s);
			}
			a_ui.EndChild();
		}

		void DrawExhibitsTab(Ui& a_ui)
		{
			const auto list = Summons::Get().Published();
			const auto& cfg = Config::Get();
			const int exhibits = static_cast<int>(std::ranges::count_if(list, [](const SummonInfo& s) { return s.kind == SummonKind::kExhibit; }));
			a_ui.Text(std::format("{}: {}/{}", T("Exhibits"), exhibits, cfg.maxExhibits).c_str());
			a_ui.SameLine();
			if (a_ui.SmallButton(T("Dismiss all"))) {
				SKSE::GetTaskInterface()->AddTask([]() { Summons::Get().DismissAll(); });
			}
			a_ui.Separator();
			int i = 0;
			for (const auto& s : list) {
				a_ui.PushID(i++);
				const char* kind = s.kind == SummonKind::kAlly ? T("Ally") : s.kind == SummonKind::kMemory ? T("Memory") : T("Exhibit");
				std::string line = std::format("{}  [{}]", s.name, kind);
				if (s.kind == SummonKind::kExhibit) {
					line += std::format("  {}", T(s.following ? "Following" : "Standing"));
				}
				if (s.remaining >= 0.0f) {
					line += std::format("  {:.0f} s", s.remaining);
				}
				a_ui.Text(line.c_str());
				const auto id = s.formID;
				if (s.kind == SummonKind::kExhibit) {
					a_ui.SameLine();
					if (a_ui.SmallButton(T(s.following ? "Stand" : "Follow"))) {
						const bool follow = !s.following;
						SKSE::GetTaskInterface()->AddTask([id, follow]() { Summons::Get().SetFollowing(id, follow); });
					}
				}
				a_ui.SameLine();
				if (a_ui.SmallButton(T("Dismiss"))) {
					SKSE::GetTaskInterface()->AddTask([id]() { Summons::Get().Dismiss(id); });
				}
				a_ui.PopID();
			}
		}

		void HotkeyRow(Ui& a_ui, ViewState& a_s, const char* a_label, CaptureTarget a_target)
		{
			a_ui.PushID(static_cast<int>(a_target));
			const bool capturing = a_s.capture.load() == a_target;
			a_ui.Text(std::format("{}: {}", T(a_label), capturing ? T("Press a key...") : KeyName(KeyRef(a_target))).c_str());
			a_ui.SameLine();
			if (a_ui.SmallButton(T("Set"))) {
				a_s.capture = a_target;
			}
			a_ui.SameLine();
			if (a_ui.SmallButton(T("Clear"))) {
				KeyRef(a_target) = 0;
				Config::Get().Save();
				a_s.status = T("Saved to SoulCollector.ini");
			}
			a_ui.PopID();
		}

		void DrawSettingsTab(Ui& a_ui, ViewState& a_s)
		{
			auto& cfg = Config::Get();
			bool  changed = false;
			a_ui.Heading(T("Hotkeys"));
			HotkeyRow(a_ui, a_s, "Open bestiary", CaptureTarget::kBestiary);
			HotkeyRow(a_ui, a_s, "Call soul from gem", CaptureTarget::kGem);
			HotkeyRow(a_ui, a_s, "Order exhibit in sight", CaptureTarget::kOrder);
			HotkeyRow(a_ui, a_s, "Dismiss all summons", CaptureTarget::kDismiss);

			a_ui.Heading(T("Gem mode"));
			if (a_ui.RadioButton(T("Spectral ally"), cfg.enableAlly)) {
				cfg.enableAlly = true;
				changed = true;
			}
			a_ui.SameLine();
			if (a_ui.RadioButton(T("Memory projection"), !cfg.enableAlly)) {
				cfg.enableAlly = false;
				changed = true;
			}
			a_ui.SetNextItemWidth(220.0f);
			changed |= a_ui.SliderFloat(T("Ally duration (s)"), &cfg.allyDuration, 10.0f, 600.0f, "%.0f");
			a_ui.SetNextItemWidth(220.0f);
			changed |= a_ui.SliderFloat(T("Ally cooldown (s)"), &cfg.allyCooldown, 0.0f, 600.0f, "%.0f");

			a_ui.Heading(T("Exhibits"));
			a_ui.SetNextItemWidth(220.0f);
			changed |= a_ui.SliderInt(T("Max exhibits"), &cfg.maxExhibits, 1, 20);

			a_ui.Heading(T("Language"));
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
			if (changed) {
				cfg.Save();
				a_s.status = T("Saved to SoulCollector.ini");
			}
			if (!a_s.status.empty()) {
				a_ui.Spacing();
				a_ui.TextDisabled(a_s.status.c_str());
			}
		}
	}

	void DrawBestiary(Ui& a_ui)
	{
		auto& s = State();
		Refresh(s);
		if (a_ui.BeginTabBar("##soulcollector")) {
			if (a_ui.BeginTabItem(std::format("{} ({})###tab-bestiary", T("Soul Bestiary"), s.entries.size()).c_str())) {
				DrawBestiaryTab(a_ui, s);
				a_ui.EndTabItem();
			}
			if (a_ui.BeginTabItem(std::format("{}###tab-exhibits", T("Exhibits")).c_str())) {
				DrawExhibitsTab(a_ui);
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
