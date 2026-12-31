#include "PCH.h"
#include "UI/Ui.h"
#include "Lang.h"
#include "UI/WindowScript.h"

#define GetModuleHandle GetModuleHandleW  // the framework header passes a wide string
#pragma warning(push, 0)
#include "SKSEMenuFramework.h"
#pragma warning(pop)
#undef GetModuleHandle

namespace SoulCollector::UI::MenuFrameworkHost
{
	namespace
	{
		MENU_WINDOW g_window = nullptr;

		ImVec4 ToneColor(Tone a_tone)
		{
			switch (a_tone) {
			case Tone::kAccent:
				return ImVec4{ 0.93f, 0.76f, 0.42f, 1.0f };
			case Tone::kTitle:
				return ImVec4{ 0.96f, 0.93f, 0.86f, 1.0f };
			case Tone::kMuted:
				return ImVec4{ 0.62f, 0.60f, 0.56f, 1.0f };
			case Tone::kGood:
				return ImVec4{ 0.45f, 0.85f, 0.50f, 1.0f };
			case Tone::kBad:
				return ImVec4{ 0.95f, 0.36f, 0.32f, 1.0f };
			default:
				return ImVec4{ 0.85f, 0.83f, 0.79f, 1.0f };
			}
		}

		// SKSE Menu Framework draws with its own theme; keep to plain widgets with a few accent colours.
		class FrameworkUi final : public Ui
		{
		public:
			void Text(const char* a_text) override { ImGui::TextUnformatted(a_text); }
			void TextTone(Tone a_tone, const char* a_text) override { ImGui::TextColored(ToneColor(a_tone), "%s", a_text); }
			void Title(const char* a_text) override { ImGui::TextColored(ToneColor(Tone::kAccent), "%s", a_text); }
			void Hint(const char* a_text) override
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ToneColor(Tone::kMuted));
				ImGui::TextWrapped("%s", a_text);
				ImGui::PopStyleColor();
			}
			void Pill(const char* a_text, Tone a_tone) override { ImGui::TextColored(ToneColor(a_tone), "[%s]", a_text); }
			void Row(const char* a_label, const char* a_value) override
			{
				ImGui::TextColored(ToneColor(Tone::kMuted), "%s:", a_label);
				ImGui::SameLine();
				ImGui::TextUnformatted(a_value);
			}
			void Tooltip(const char* a_text) override
			{
				if (ImGui::IsItemHovered(0)) {
					ImGui::SetTooltip("%s", a_text);
				}
			}
			void Separator() override { ImGui::Separator(); }
			void SameLine() override { ImGui::SameLine(); }
			void Spacing() override { ImGui::Spacing(); }
			bool BeginChild(const char* a_id, float a_w, float a_h, bool a_border) override
			{
				return ImGui::BeginChild(a_id, ImVec2(a_w, a_h), a_border ? 1 : 0);
			}
			void EndChild() override { ImGui::EndChild(); }
			void BeginSection(const char* a_title) override { ImGui::SeparatorText(a_title); }
			void EndSection() override {}
			bool BeginTabBar(const char* a_id) override { return ImGui::BeginTabBar(a_id); }
			void EndTabBar() override { ImGui::EndTabBar(); }
			bool BeginTabItem(const char* a_label) override { return ImGui::BeginTabItem(a_label, nullptr, TakeTab(a_label) ? ImGuiTabItemFlags_SetSelected : 0); }
			void EndTabItem() override { ImGui::EndTabItem(); }
			void PushID(int a_id) override { ImGui::PushID(a_id); }
			void PopID() override { ImGui::PopID(); }
			void SetNextItemWidth(float a_w) override { ImGui::SetNextItemWidth(a_w); }
			float AvailWidth() override
			{
				ImVec2 v{};
				ImGui::GetContentRegionAvail(&v);
				return v.x;
			}
			float AvailHeight() override
			{
				ImVec2 v{};
				ImGui::GetContentRegionAvail(&v);
				return v.y;
			}
			bool Button(const char* a_label) override { return ImGui::Button(a_label); }
			bool SmallButton(const char* a_label) override { return ImGui::SmallButton(a_label); }
			bool PrimaryButton(const char* a_label, bool a_enabled) override
			{
				ImGui::BeginDisabled(!a_enabled);
				const bool clicked = ImGui::Button(a_label, ImVec2(-1.0f, 0.0f));
				ImGui::EndDisabled();
				return clicked;
			}
			bool KeyChip(const char* a_label, bool a_capturing) override
			{
				const auto label = std::format("[ {} ]###key", a_label);
				if (a_capturing) {
					ImGui::PushStyleColor(ImGuiCol_Text, ToneColor(Tone::kAccent));
				}
				const bool clicked = ImGui::Button(label.c_str());
				if (a_capturing) {
					ImGui::PopStyleColor();
				}
				return clicked;
			}
			bool NavItem(const char* a_label, const char* a_count, bool a_selected) override
			{
				return ImGui::Selectable(std::format("{}  ({})", a_label, a_count).c_str(), a_selected);
			}
			bool Card(const char* a_id, const char* a_title, const char* a_subtitle, const char* a_badge, bool a_selected,
				bool a_accent, bool a_dimmed) override
			{
				std::string label = a_accent ? std::format("* {}", a_title) : std::string(a_title);
				if (a_badge && *a_badge) {
					label += std::format("  {}", a_badge);
				}
				label += std::format("\n    {}###{}", a_subtitle, a_id);
				if (a_dimmed) {
					ImGui::PushStyleColor(ImGuiCol_Text, ToneColor(Tone::kGood));
				}
				const bool clicked = ImGui::Selectable(label.c_str(), a_selected);
				if (a_dimmed) {
					ImGui::PopStyleColor();
				}
				return clicked;
			}
			bool RadioButton(const char* a_label, bool a_active) override { return ImGui::RadioButton(a_label, a_active); }
			bool InputTextWithHint(const char* a_id, const char* a_hint, char* a_buf, std::size_t a_size) override
			{
				return ImGui::InputTextWithHint(a_id, a_hint, a_buf, a_size);
			}
			bool SliderInt(const char* a_label, int* a_v, int a_min, int a_max) override { return ImGui::SliderInt(a_label, a_v, a_min, a_max); }
			bool SliderFloat(const char* a_label, float* a_v, float a_min, float a_max, const char* a_fmt) override
			{
				return ImGui::SliderFloat(a_label, a_v, a_min, a_max, a_fmt);
			}
		};

		FrameworkUi& TheUi()
		{
			static FrameworkUi ui;
			return ui;
		}

		void __stdcall RenderSection()
		{
			DrawBestiary(WindowScript::Begin(TheUi()));
			WindowScript::End();
		}

		void __stdcall RenderWindow()
		{
			ImGui::SetNextWindowSize(ImVec2(960.0f, 600.0f), ImGuiCond_FirstUseEver);
			bool open = true;
			if (ImGui::Begin(std::format("{}  —  {}###SoulCollectorBestiary", Lang::T("Soul Bestiary"), HeaderStatus()).c_str(), &open, 0)) {
				DrawBestiary(WindowScript::Begin(TheUi()));
				WindowScript::End();
			}
			ImGui::End();
			if (!open && g_window) {
				g_window->IsOpen = false;
			}
		}
	}

	bool Install()
	{
		if (!::GetModuleHandleW(L"SKSEMenuFramework.dll") || !menuFramework) {
			return false;
		}
		SKSEMenuFramework::SetSection("Soul Collector");
		SKSEMenuFramework::AddSectionItem("Bestiary", RenderSection);
		g_window = SKSEMenuFramework::AddWindow(RenderWindow);
		return true;
	}

	void SetOpen(bool a_open)
	{
		if (g_window) {
			g_window->IsOpen = a_open;
		}
	}

	bool IsOpen()
	{
		return g_window && g_window->IsOpen.load();
	}
}
