#include "PCH.h"
#include "UI/Ui.h"
#include "Lang.h"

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

		class FrameworkUi final : public Ui
		{
		public:
			void  Text(const char* a_text) override { ImGui::TextUnformatted(a_text); }
			void  TextDisabled(const char* a_text) override { ImGui::TextDisabled("%s", a_text); }
			void  TextWrapped(const char* a_text) override { ImGui::TextWrapped("%s", a_text); }
			void  Heading(const char* a_text) override { ImGui::SeparatorText(a_text); }
			void  Separator() override { ImGui::Separator(); }
			void  SameLine() override { ImGui::SameLine(); }
			void  Spacing() override { ImGui::Spacing(); }
			bool  Button(const char* a_label) override { return ImGui::Button(a_label); }
			bool  SmallButton(const char* a_label) override { return ImGui::SmallButton(a_label); }
			bool  Selectable(const char* a_label, bool a_selected) override { return ImGui::Selectable(a_label, a_selected); }
			bool  RadioButton(const char* a_label, bool a_active) override { return ImGui::RadioButton(a_label, a_active); }
			bool  InputTextWithHint(const char* a_id, const char* a_hint, char* a_buf, std::size_t a_size) override
			{
				return ImGui::InputTextWithHint(a_id, a_hint, a_buf, a_size);
			}
			bool  SliderInt(const char* a_label, int* a_v, int a_min, int a_max) override { return ImGui::SliderInt(a_label, a_v, a_min, a_max); }
			bool  SliderFloat(const char* a_label, float* a_v, float a_min, float a_max, const char* a_fmt) override
			{
				return ImGui::SliderFloat(a_label, a_v, a_min, a_max, a_fmt);
			}
			bool  BeginChild(const char* a_id, float a_w, float a_h, bool a_border) override
			{
				return ImGui::BeginChild(a_id, ImVec2(a_w, a_h), a_border ? 1 : 0);
			}
			void  EndChild() override { ImGui::EndChild(); }
			bool  BeginTabBar(const char* a_id) override { return ImGui::BeginTabBar(a_id); }
			void  EndTabBar() override { ImGui::EndTabBar(); }
			bool  BeginTabItem(const char* a_label) override { return ImGui::BeginTabItem(a_label); }
			void  EndTabItem() override { ImGui::EndTabItem(); }
			void  PushID(int a_id) override { ImGui::PushID(a_id); }
			void  PopID() override { ImGui::PopID(); }
			void  SetNextItemWidth(float a_w) override { ImGui::SetNextItemWidth(a_w); }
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
		};

		FrameworkUi& TheUi()
		{
			static FrameworkUi ui;
			return ui;
		}

		void __stdcall RenderSection()
		{
			DrawBestiary(TheUi());
		}

		void __stdcall RenderWindow()
		{
			ImGui::SetNextWindowSize(ImVec2(960.0f, 600.0f), ImGuiCond_FirstUseEver);
			bool open = true;
			if (ImGui::Begin(std::format("{}###SoulCollectorBestiary", Lang::T("Soul Bestiary")).c_str(), &open, 0)) {
				DrawBestiary(TheUi());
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
