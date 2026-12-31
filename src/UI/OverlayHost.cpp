// Own ImGui overlay, used when SKSE Menu Framework is not installed. Adapted from Krypton's OverlayRenderer.
// This file and the vendored ImGui sources are built with ImGui=SCImGui (see CMakeLists.txt) so they cannot
// clash with the ImGui wrappers in SKSEMenuFramework.h, and they skip the precompiled header.
#include "PCH.h"
#include "UI/Ui.h"
#include "Summons.h"
#include "Config.h"
#include "Lang.h"
#include "UI/WindowScript.h"

#include <d3d11.h>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace SoulCollector::UI::OverlayHost
{
	namespace
	{
		std::atomic<bool>     g_open{ false };
		std::atomic<bool>     g_wantText{ false };
		bool                  g_initialized = false;
		int                   g_initFailures = 0;
		ImGuiContext*         g_context = nullptr;
		ID3D11Device*         g_device = nullptr;
		ID3D11DeviceContext*  g_deviceContext = nullptr;
		HWND                  g_hwnd = nullptr;
		WNDPROC               g_origWndProc = nullptr;
		std::uint32_t         g_disabledControls = 0;
		bool                  g_controlsLocked = false;
		float                 g_scale = 1.0f;          // of the window and its text: screen height times the player's setting
		bool                  g_scaleChanged = false;  // the window takes its size anew

		// Sizes in this file are written for a scale of 1.
		float  Px(float a_v) { return a_v * g_scale; }
		ImVec2 Px(float a_x, float a_y) { return ImVec2(a_x * g_scale, a_y * g_scale); }

		ImFont* g_titleFont = nullptr;

		// ---- a script's mouse (Pointer) ----
		std::mutex                            g_pointerMutex;
		std::deque<PointerStep>               g_pointerSteps;
		std::optional<PointerStep>            g_pointer;  // where it is; empty = the player's own mouse
		std::chrono::steady_clock::time_point g_pointerUntil;
		std::vector<Handle>                   g_handles;  // of the last frame

		std::optional<PointerStep> NextPointerStep()
		{
			std::lock_guard l(g_pointerMutex);
			if (!g_pointerSteps.empty()) {
				g_pointer = g_pointerSteps.front();
				g_pointerSteps.pop_front();
				g_pointerUntil = std::chrono::steady_clock::now() + std::chrono::seconds(10);
			} else if (g_pointer && std::chrono::steady_clock::now() > g_pointerUntil) {
				g_pointer.reset();
			}
			return g_pointer;
		}

		bool ScriptHasPointer()
		{
			std::lock_guard l(g_pointerMutex);
			return g_pointer || !g_pointerSteps.empty();
		}

		// Palette after EleriumUI's inventory skin: warm dark panels, beige frames, gold accents.
		namespace Pal
		{
			constexpr ImVec4 panelBg{ 0.051f, 0.047f, 0.043f, 0.97f };
			constexpr ImVec4 paneBg{ 0.030f, 0.028f, 0.026f, 0.90f };
			constexpr ImVec4 frame{ 0.470f, 0.400f, 0.300f, 1.0f };
			constexpr ImVec4 gold{ 0.930f, 0.760f, 0.420f, 1.0f };
			constexpr ImVec4 title{ 0.960f, 0.930f, 0.860f, 1.0f };
			constexpr ImVec4 label{ 0.843f, 0.824f, 0.784f, 1.0f };
			constexpr ImVec4 desc{ 0.640f, 0.610f, 0.550f, 1.0f };
			constexpr ImVec4 good{ 0.450f, 0.850f, 0.500f, 1.0f };
			constexpr ImVec4 bad{ 0.950f, 0.360f, 0.320f, 1.0f };
			constexpr ImVec4 cellTop{ 0.118f, 0.110f, 0.102f, 1.0f };
			constexpr ImVec4 cellTopHover{ 0.173f, 0.157f, 0.141f, 1.0f };
			constexpr ImVec4 cellBottom{ 0.051f, 0.047f, 0.043f, 1.0f };
			constexpr ImVec4 cellEdge{ 0.227f, 0.204f, 0.176f, 1.0f };
			constexpr ImVec4 cellEdgeHover{ 0.588f, 0.502f, 0.361f, 1.0f };
			constexpr ImVec4 activeTop{ 0.345f, 0.141f, 0.094f, 1.0f };
			constexpr ImVec4 activeTopHover{ 0.431f, 0.180f, 0.118f, 1.0f };
			constexpr ImVec4 activeBottom{ 0.141f, 0.055f, 0.039f, 1.0f };
			constexpr ImVec4 popupTop{ 0.094f, 0.086f, 0.078f, 0.99f };
		}

		ImU32 Col(const ImVec4& a_c, float a_alpha = 1.0f)
		{
			return ImGui::GetColorU32(ImVec4(a_c.x, a_c.y, a_c.z, a_c.w * a_alpha));
		}

		ImVec4 ToneColor(Tone a_tone)
		{
			switch (a_tone) {
			case Tone::kAccent:
				return Pal::gold;
			case Tone::kTitle:
				return Pal::title;
			case Tone::kMuted:
				return Pal::desc;
			case Tone::kGood:
				return Pal::good;
			case Tone::kBad:
				return Pal::bad;
			default:
				return Pal::label;
			}
		}

		void ApplyTheme()
		{
			auto&       st = ImGui::GetStyle();
			const float fontSize = st.FontSizeBase;
			st = ImGuiStyle();  // scaling starts from the plain sizes every time
			st.FontSizeBase = fontSize;
			st.WindowPadding = ImVec2(18, 14);
			st.FramePadding = ImVec2(10, 6);
			st.ItemSpacing = ImVec2(10, 7);
			st.WindowRounding = 6.0f;
			st.ChildRounding = 4.0f;
			st.FrameRounding = 4.0f;
			st.PopupRounding = 4.0f;
			st.TabRounding = 4.0f;
			st.GrabRounding = 4.0f;
			st.ScrollbarSize = 10.0f;
			st.ScrollbarRounding = 4.0f;
			st.WindowBorderSize = 1.0f;
			st.ChildBorderSize = 1.0f;
			st.TabBarBorderSize = 1.0f;
			auto* c = st.Colors;
			c[ImGuiCol_Text] = Pal::label;
			c[ImGuiCol_TextDisabled] = Pal::desc;
			c[ImGuiCol_WindowBg] = Pal::panelBg;
			c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
			c[ImGuiCol_PopupBg] = Pal::popupTop;
			c[ImGuiCol_Border] = ImVec4(Pal::frame.x, Pal::frame.y, Pal::frame.z, 0.55f);
			c[ImGuiCol_FrameBg] = ImVec4(0.09f, 0.08f, 0.07f, 1.0f);
			c[ImGuiCol_FrameBgHovered] = Pal::cellTopHover;
			c[ImGuiCol_FrameBgActive] = Pal::cellTopHover;
			c[ImGuiCol_Button] = Pal::cellTop;
			c[ImGuiCol_ButtonHovered] = Pal::cellTopHover;
			c[ImGuiCol_ButtonActive] = Pal::activeTop;
			c[ImGuiCol_Header] = Pal::activeTop;
			c[ImGuiCol_HeaderHovered] = Pal::cellTopHover;
			c[ImGuiCol_HeaderActive] = Pal::activeTopHover;
			c[ImGuiCol_Tab] = Pal::cellBottom;
			c[ImGuiCol_TabHovered] = Pal::activeTopHover;
			c[ImGuiCol_TabSelected] = Pal::activeTop;
			c[ImGuiCol_TabSelectedOverline] = Pal::gold;
			c[ImGuiCol_TabDimmed] = Pal::cellBottom;
			c[ImGuiCol_TabDimmedSelected] = Pal::activeBottom;
			c[ImGuiCol_SliderGrab] = Pal::gold;
			c[ImGuiCol_SliderGrabActive] = ImVec4(1.0f, 0.86f, 0.56f, 1.0f);
			c[ImGuiCol_CheckMark] = Pal::gold;
			c[ImGuiCol_Separator] = ImVec4(Pal::frame.x, Pal::frame.y, Pal::frame.z, 0.40f);
			c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0.2f);
			c[ImGuiCol_ScrollbarGrab] = Pal::cellEdge;
			c[ImGuiCol_ScrollbarGrabHovered] = Pal::cellEdgeHover;
			c[ImGuiCol_ScrollbarGrabActive] = Pal::gold;
			c[ImGuiCol_TitleBg] = Pal::panelBg;
			c[ImGuiCol_TitleBgActive] = Pal::panelBg;
			st.ScaleAllSizes(g_scale);
			st.FontScaleMain = g_scale;
		}

		// 18 px text suits a screen 960 px high; taller screens get a larger window. Between frames only.
		void UpdateScale(const ImGuiIO& a_io)
		{
			const float screen = std::clamp(std::min(a_io.DisplaySize.x / 1600.0f, a_io.DisplaySize.y / 960.0f), 0.8f, 4.0f);
			const float want = screen * Config::Get().uiScale;
			// Not while the mouse is down: the slider that sets it would run away from the pointer.
			if (a_io.DisplaySize.y <= 0.0f || a_io.MouseDown[0] || std::abs(want - g_scale) < 0.001f) {
				return;
			}
			g_scale = want;
			g_scaleChanged = true;
			ApplyTheme();
		}

		// First UTF-8 character of a name, for the monogram in a card.
		std::string FirstGlyph(const char* a_text)
		{
			if (!a_text || !*a_text) {
				return "?";
			}
			const auto c = static_cast<unsigned char>(*a_text);
			const int  len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : 4;
			return std::string(a_text, static_cast<std::size_t>(len));
		}

		class OverlayUi final : public Ui
		{
		public:
			void Text(const char* a_text) override { ImGui::TextUnformatted(a_text); }
			void TextTone(Tone a_tone, const char* a_text) override { ImGui::TextColored(ToneColor(a_tone), "%s", a_text); }
			void Title(const char* a_text) override
			{
				if (g_titleFont) {
					ImGui::PushFont(g_titleFont);
				}
				ImGui::TextColored(Pal::gold, "%s", a_text);
				if (g_titleFont) {
					ImGui::PopFont();
				}
			}
			void Hint(const char* a_text) override
			{
				auto*        dl = ImGui::GetWindowDrawList();
				const ImVec2 p = ImGui::GetCursorScreenPos();
				ImGui::Indent(Px(10.0f));
				ImGui::PushStyleColor(ImGuiCol_Text, Pal::desc);
				ImGui::TextWrapped("%s", a_text);
				ImGui::PopStyleColor();
				ImGui::Unindent(Px(10.0f));
				const float y1 = ImGui::GetItemRectMax().y;
				dl->AddRectFilled(ImVec2(p.x, p.y + 2), ImVec2(p.x + Px(2.5f), y1 - 1), Col(Pal::gold, 0.55f), 1.0f);
			}
			void Pill(const char* a_text, Tone a_tone) override
			{
				const ImVec2 ts = ImGui::CalcTextSize(a_text);
				const ImVec2 p = ImGui::GetCursorScreenPos();
				const ImVec2 size(ts.x + Px(16.0f), ts.y + Px(6.0f));
				const ImVec4 col = ToneColor(a_tone);
				auto*        dl = ImGui::GetWindowDrawList();
				dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), Col(col, 0.14f), size.y * 0.5f);
				dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), Col(col, 0.6f), size.y * 0.5f);
				dl->AddText(ImVec2(p.x + Px(8.0f), p.y + Px(3.0f)), Col(col), a_text);
				ImGui::Dummy(size);
			}
			void Row(const char* a_label, const char* a_value) override
			{
				const float x = ImGui::GetCursorPosX();
				ImGui::TextColored(Pal::desc, "%s", a_label);
				ImGui::SameLine(x + std::max(Px(140.0f), ImGui::GetContentRegionAvail().x * 0.42f));
				ImGui::TextColored(Pal::title, "%s", a_value);
			}
			void Tooltip(const char* a_text) override
			{
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
					ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Px(12, 9));
					ImGui::PushStyleColor(ImGuiCol_Border, Pal::frame);
					if (ImGui::BeginTooltip()) {
						ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22.0f);
						ImGui::TextUnformatted(a_text);
						ImGui::PopTextWrapPos();
						ImGui::EndTooltip();
					}
					ImGui::PopStyleColor();
					ImGui::PopStyleVar();
				}
			}
			void Separator() override { ImGui::Separator(); }
			void SameLine() override { ImGui::SameLine(); }
			void Spacing() override { ImGui::Spacing(); }
			bool BeginChild(const char* a_id, float a_w, float a_h, bool a_border) override
			{
				ImGui::PushStyleColor(ImGuiCol_ChildBg, Pal::paneBg);
				ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Px(10, 10));
				const bool open = ImGui::BeginChild(a_id, ImVec2(a_w, a_h), ImGuiChildFlags_AlwaysUseWindowPadding | (a_border ? ImGuiChildFlags_Borders : 0));
				ImGui::PopStyleVar();
				ImGui::PopStyleColor();
				return open;
			}
			void EndChild() override { ImGui::EndChild(); }
			void BeginSection(const char* a_title) override
			{
				ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(Pal::cellTop.x, Pal::cellTop.y, Pal::cellTop.z, 0.55f));
				ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(Pal::cellEdge.x, Pal::cellEdge.y, Pal::cellEdge.z, 1.0f));
				ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Px(14, 10));
				ImGui::BeginChild(a_title, ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
				ImGui::TextColored(Pal::gold, "%s", a_title);
				ImGui::Spacing();
			}
			void EndSection() override
			{
				ImGui::EndChild();
				ImGui::PopStyleVar();
				ImGui::PopStyleColor(2);
			}
			bool BeginTabBar(const char* a_id) override { return ImGui::BeginTabBar(a_id); }
			void EndTabBar() override { ImGui::EndTabBar(); }
			bool BeginTabItem(const char* a_label) override
			{
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Px(16, 7));
				const bool open = ImGui::BeginTabItem(a_label, nullptr, TakeTab(a_label) ? ImGuiTabItemFlags_SetSelected : 0);
				ImGui::PopStyleVar();
				if (open) {
					ImGui::Spacing();
				}
				return open;
			}
			void EndTabItem() override { ImGui::EndTabItem(); }
			void PushID(int a_id) override { ImGui::PushID(a_id); }
			void PopID() override { ImGui::PopID(); }
			void SetNextItemWidth(float a_w) override { ImGui::SetNextItemWidth(a_w > 0.0f ? Px(a_w) : a_w); }
			float AvailWidth() override { return ImGui::GetContentRegionAvail().x; }
			float AvailHeight() override { return ImGui::GetContentRegionAvail().y; }
			bool Button(const char* a_label) override { return ImGui::Button(a_label); }
			bool SmallButton(const char* a_label) override
			{
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Px(9, 3));
				const bool clicked = ImGui::Button(a_label);
				ImGui::PopStyleVar();
				return clicked;
			}
			bool PrimaryButton(const char* a_label, bool a_enabled) override
			{
				const ImVec2 p = ImGui::GetCursorScreenPos();
				const ImVec2 size(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() + Px(12.0f));
				ImGui::BeginDisabled(!a_enabled);
				const bool clicked = ImGui::InvisibleButton(a_label, size);
				ImGui::EndDisabled();
				const bool hov = a_enabled && ImGui::IsItemHovered();
				auto*      dl = ImGui::GetWindowDrawList();
				const ImVec2 p1(p.x + size.x, p.y + size.y);
				const ImVec4 top = !a_enabled ? Pal::cellTop : hov ? Pal::activeTopHover : Pal::activeTop;
				const ImVec4 bottom = !a_enabled ? Pal::cellBottom : Pal::activeBottom;
				dl->AddRectFilledMultiColor(p, p1, Col(top), Col(top), Col(bottom), Col(bottom));
				dl->AddRect(p, p1, Col(a_enabled ? Pal::gold : Pal::cellEdge, hov ? 1.0f : 0.7f), 4.0f, 0, 1.2f);
				const char*  end = std::strstr(a_label, "##");
				const ImVec2 ts = ImGui::CalcTextSize(a_label, end);
				dl->AddText(ImVec2(p.x + (size.x - ts.x) * 0.5f, p.y + (size.y - ts.y) * 0.5f), Col(a_enabled ? Pal::title : Pal::desc), a_label, end);
				return clicked && a_enabled;
			}
			bool KeyChip(const char* a_label, bool a_capturing) override
			{
				const ImVec2 ts = ImGui::CalcTextSize(a_label);
				const ImVec2 size(std::max(ts.x + Px(26.0f), Px(96.0f)), ImGui::GetFrameHeight());
				const ImVec2 p = ImGui::GetCursorScreenPos();
				const bool   clicked = ImGui::InvisibleButton("##keychip", size);
				const bool   hov = ImGui::IsItemHovered();
				auto*        dl = ImGui::GetWindowDrawList();
				const ImVec2 p1(p.x + size.x, p.y + size.y);
				const float  pulse = a_capturing ? 0.55f + 0.45f * std::sin(static_cast<float>(ImGui::GetTime()) * 6.0f) : 1.0f;
				dl->AddRectFilledMultiColor(p, p1, Col(hov ? Pal::cellTopHover : Pal::cellTop), Col(hov ? Pal::cellTopHover : Pal::cellTop),
					Col(Pal::cellBottom), Col(Pal::cellBottom));
				dl->AddRect(p, p1, Col(a_capturing ? Pal::gold : hov ? Pal::cellEdgeHover : Pal::cellEdge, pulse), 4.0f, 0, a_capturing ? 1.6f : 1.0f);
				dl->AddLine(ImVec2(p.x + 4, p1.y - 1), ImVec2(p1.x - 4, p1.y - 1), Col(ImVec4(0, 0, 0, 1), 0.6f), 2.0f);
				dl->AddText(ImVec2(p.x + (size.x - ts.x) * 0.5f, p.y + (size.y - ts.y) * 0.5f), Col(a_capturing ? Pal::gold : Pal::title, pulse), a_label);
				return clicked;
			}
			bool NavItem(const char* a_label, const char* a_count, bool a_selected) override
			{
				const ImVec2 p = ImGui::GetCursorScreenPos();
				const ImVec2 size(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() + Px(4.0f));
				const bool   clicked = ImGui::InvisibleButton(a_label, size);
				const bool   hov = ImGui::IsItemHovered();
				auto*        dl = ImGui::GetWindowDrawList();
				const ImVec2 p1(p.x + size.x, p.y + size.y);
				if (a_selected) {
					dl->AddRectFilledMultiColor(p, p1, Col(Pal::activeTop), Col(Pal::activeTop), Col(Pal::activeBottom), Col(Pal::activeBottom));
					dl->AddRectFilled(p, ImVec2(p.x + Px(3.0f), p1.y), Col(Pal::gold), 1.0f);
				} else if (hov) {
					dl->AddRectFilled(p, p1, Col(Pal::cellTopHover, 0.8f), 3.0f);
				}
				const float ty = p.y + (size.y - ImGui::GetFontSize()) * 0.5f;
				dl->AddText(ImVec2(p.x + Px(12.0f), ty), Col(a_selected ? Pal::gold : Pal::label), a_label);
				const ImVec2 cs = ImGui::CalcTextSize(a_count);
				dl->AddText(ImVec2(p1.x - cs.x - Px(10.0f), ty), Col(a_selected ? Pal::title : Pal::desc), a_count);
				return clicked;
			}
			bool Card(const char* a_id, const char* a_title, const char* a_subtitle, const char* a_badge, bool a_selected, bool a_accent,
				bool a_dimmed) override
			{
				ImGui::PushID(a_id);
				const float  fs = ImGui::GetFontSize();
				const ImVec2 p = ImGui::GetCursorScreenPos();
				const ImVec2 size(ImGui::GetContentRegionAvail().x, fs * 2.0f + Px(18.0f));
				const bool   clicked = ImGui::InvisibleButton("##card", size);
				const bool   hov = ImGui::IsItemHovered();
				auto*        dl = ImGui::GetWindowDrawList();
				const ImVec2 p1(p.x + size.x, p.y + size.y);
				const ImVec4 top = hov ? Pal::cellTopHover : Pal::cellTop;
				dl->AddRectFilledMultiColor(p, p1, Col(top), Col(top), Col(Pal::cellBottom), Col(Pal::cellBottom));
				dl->AddRect(p, p1, Col(a_selected ? Pal::gold : hov ? Pal::cellEdgeHover : Pal::cellEdge), 4.0f, 0, a_selected ? 1.6f : 1.0f);
				// Monogram medallion: gold ring for unique characters.
				const float  r = size.y * 0.32f;
				const ImVec2 c(p.x + Px(10.0f) + r, p.y + size.y * 0.5f);
				dl->AddCircleFilled(c, r, Col(Pal::cellBottom), 28);
				dl->AddCircle(c, r, Col(a_accent ? Pal::gold : Pal::frame, a_accent ? 1.0f : 0.7f), 28, a_accent ? 2.0f : 1.2f);
				const auto   glyph = FirstGlyph(a_title);
				const ImVec2 gs = ImGui::CalcTextSize(glyph.c_str());
				dl->AddText(ImVec2(c.x - gs.x * 0.5f, c.y - gs.y * 0.5f), Col(a_accent ? Pal::gold : Pal::label), glyph.c_str());
				// Texts.
				const float tx = c.x + r + Px(12.0f);
				const float badgeW = a_badge && *a_badge ? ImGui::CalcTextSize(a_badge).x + Px(12.0f) : 0.0f;
				dl->PushClipRect(ImVec2(tx, p.y), ImVec2(p1.x - badgeW - Px(6.0f), p1.y), true);
				dl->AddText(ImVec2(tx, p.y + Px(7.0f)), Col(a_selected ? Pal::gold : Pal::title), a_title);
				dl->PopClipRect();
				dl->PushClipRect(ImVec2(tx, p.y), ImVec2(p1.x - Px(a_dimmed ? 18.0f : 6.0f), p1.y), true);  // the badge is on the first line only
				dl->AddText(ImVec2(tx, p.y + Px(9.0f) + fs), Col(Pal::desc), a_subtitle);
				dl->PopClipRect();
				if (badgeW > 0.0f) {
					dl->AddText(ImVec2(p1.x - badgeW, p.y + Px(7.0f)), Col(Pal::gold), a_badge);
				}
				if (a_dimmed) {
					// On display: a green dot in the corner.
					dl->AddCircleFilled(ImVec2(p1.x - Px(10.0f), p1.y - Px(10.0f)), Px(4.0f), Col(Pal::good), 12);
				}
				ImGui::PopID();
				return clicked;
			}
			bool LastRect(std::array<float, 4>& a_out) override
			{
				const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(), s = ImGui::GetIO().DisplaySize;
				if (s.x <= 0.0f || s.y <= 0.0f) {
					return false;
				}
				a_out = { (a.x + b.x) * 0.5f / s.x, (a.y + b.y) * 0.5f / s.y, (b.x - a.x) / s.x, (b.y - a.y) / s.y };
				return true;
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

		// Movement, looking, menus and combat are blocked while the window is up; restored on close.
		void LockGameControls(bool a_lock)
		{
			auto* cm = RE::ControlMap::GetSingleton();
			if (!cm) {
				return;
			}
			using UEFlag = RE::UserEvents::USER_EVENT_FLAG;
			constexpr std::uint32_t kBlockMask =
				static_cast<std::uint32_t>(UEFlag::kMovement) | static_cast<std::uint32_t>(UEFlag::kLooking) |
				static_cast<std::uint32_t>(UEFlag::kActivate) | static_cast<std::uint32_t>(UEFlag::kMenu) |
				static_cast<std::uint32_t>(UEFlag::kConsole) | static_cast<std::uint32_t>(UEFlag::kPOVSwitch) |
				static_cast<std::uint32_t>(UEFlag::kFighting) | static_cast<std::uint32_t>(UEFlag::kSneaking) |
				static_cast<std::uint32_t>(UEFlag::kMainFour) | static_cast<std::uint32_t>(UEFlag::kWheelZoom) |
				static_cast<std::uint32_t>(UEFlag::kJumping);
			if (a_lock && !g_controlsLocked) {
				const auto enabled = cm->GetRuntimeData().enabledControls.underlying();
				const auto toDisable = enabled & kBlockMask;
				if (toDisable != 0) {
					cm->ToggleControls(static_cast<UEFlag>(toDisable), false, true);
				}
				g_disabledControls = toDisable;
				g_controlsLocked = true;
			} else if (!a_lock && g_controlsLocked) {
				if (g_disabledControls != 0) {
					cm->ToggleControls(static_cast<UEFlag>(g_disabledControls), true, true);
				}
				g_disabledControls = 0;
				g_controlsLocked = false;
			}
		}

		LRESULT CALLBACK WndProcHook(HWND a_hwnd, UINT a_msg, WPARAM a_wParam, LPARAM a_lParam)
		{
			const bool mouse = a_msg >= WM_MOUSEFIRST && a_msg <= WM_MOUSELAST;
			if (g_initialized && g_open.load() && !(mouse && ScriptHasPointer())) {
				ImGuiContext* prev = ImGui::GetCurrentContext();
				ImGui::SetCurrentContext(g_context);
				const bool handled = ImGui_ImplWin32_WndProcHandler(a_hwnd, a_msg, a_wParam, a_lParam) != 0;
				ImGui::SetCurrentContext(prev);
				if (handled) {
					return TRUE;
				}
				switch (a_msg) {
				case WM_MOUSEMOVE:
				case WM_LBUTTONDOWN:
				case WM_LBUTTONUP:
				case WM_LBUTTONDBLCLK:
				case WM_RBUTTONDOWN:
				case WM_RBUTTONUP:
				case WM_MBUTTONDOWN:
				case WM_MBUTTONUP:
				case WM_MOUSEWHEEL:
				case WM_CHAR:
				case WM_KEYDOWN:
				case WM_KEYUP:
					return TRUE;
				default:
					break;
				}
			}
			return ::CallWindowProcW(g_origWndProc, a_hwnd, a_msg, a_wParam, a_lParam);
		}

		bool InitImGui()
		{
			if (g_initialized || g_initFailures >= 5) {
				return g_initialized;
			}
			auto* data = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			if (!data) {
				return false;
			}
			g_device = reinterpret_cast<ID3D11Device*>(data->forwarder);
			g_deviceContext = reinterpret_cast<ID3D11DeviceContext*>(data->context);
			g_hwnd = reinterpret_cast<HWND>(data->renderWindows[0].hWnd);
			if (!g_device || !g_deviceContext || !g_hwnd || !::IsWindow(g_hwnd)) {
				++g_initFailures;
				return false;
			}
			IMGUI_CHECKVERSION();
			ImGuiContext* prev = ImGui::GetCurrentContext();
			g_context = ImGui::CreateContext();
			ImGui::SetCurrentContext(g_context);
			ImGuiIO& io = ImGui::GetIO();
			io.IniFilename = nullptr;  // no synchronous writes on MO2's virtual file system
			io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
			if (std::error_code ec; std::filesystem::exists("C:\\Windows\\Fonts\\segoeui.ttf", ec)) {
				static ImVector<ImWchar> ranges;
				if (ranges.empty()) {
					ImFontGlyphRangesBuilder builder;
					builder.AddRanges(io.Fonts->GetGlyphRangesCyrillic());
					static constexpr ImWchar kExtra[] = { 0x2010, 0x2044, 0x2190, 0x21FF, 0x2605, 0x2606, 0 };  // dashes, bullet, arrows, stars
					builder.AddRanges(kExtra);
					builder.BuildRanges(&ranges);
				}
				io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 18.0f, nullptr, ranges.Data);
				const char* titleFile = std::filesystem::exists("C:\\Windows\\Fonts\\seguisb.ttf", ec) ? "C:\\Windows\\Fonts\\seguisb.ttf" : "C:\\Windows\\Fonts\\segoeui.ttf";
				g_titleFont = io.Fonts->AddFontFromFileTTF(titleFile, 27.0f, nullptr, ranges.Data);
			} else {
				io.Fonts->AddFontDefault();
			}
			ApplyTheme();

			const bool win32Ok = ImGui_ImplWin32_Init(g_hwnd);
			if (!win32Ok || !ImGui_ImplDX11_Init(g_device, g_deviceContext)) {
				if (win32Ok) {
					ImGui_ImplWin32_Shutdown();
				}
				ImGui::DestroyContext(g_context);
				g_context = nullptr;
				ImGui::SetCurrentContext(prev);
				++g_initFailures;
				logger::error("Overlay: ImGui backend initialisation failed ({}/5)", g_initFailures);
				return false;
			}
			ImGui::SetCurrentContext(prev);
			if (!g_origWndProc) {
				g_origWndProc = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WndProcHook)));
			}
			g_initialized = true;
			logger::info("Overlay: ImGui initialized");
			return true;
		}


		// ---- Manipulator: move / turn an exhibit with handles drawn over the world (after Krypton's transform gizmo) ----
		std::atomic<RE::FormID> g_arrange{ 0 };

		struct Gizmo
		{
			enum class Mode { kMove, kRotate };
			enum class Handle { kNone, kX, kY, kZ, kPlane, kFree, kRing };
			Mode         mode{ Mode::kMove };
			Handle       hot{ Handle::kNone };
			Handle       active{ Handle::kNone };
			bool         dragging{ false };
			RE::FormID   target{ 0 };
			ImVec2       startMouse{};
			ImVec2       axis2D{}, bx2D{}, by2D{};
			RE::NiPoint3 axisW{}, camRight{}, camUp{};
			RE::NiPoint3 startPos{}, pos{};
			float        startYaw{ 0.0f }, yaw{ 0.0f }, arm{ 60.0f }, pxPerUnit{ 2.0f }, prevAngle{ 0.0f }, accum{ 0.0f };
			ImVec2       origin2D{};
			std::atomic<bool> pending{ false };
		} g_gizmo;

		bool Project(RE::NiCamera* a_cam, const RE::NiPoint3& a_pt, const ImVec2& a_size, ImVec2& a_out)
		{
			float x = 0, y = 0, z = 0;
			if (!a_cam || !RE::NiCamera::WorldPtToScreenPt3(a_cam->GetRuntimeData().worldToCam, a_cam->GetRuntimeData2().port, a_pt, x, y, z, 1e-5f) ||
				z <= 0.0f) {
				return false;
			}
			a_out = ImVec2(x * a_size.x, (1.0f - y) * a_size.y);
			return true;
		}

		float SegDist(const ImVec2& p, const ImVec2& a, const ImVec2& b)
		{
			const float dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
			const float t = l < 1e-4f ? 0.0f : std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l, 0.0f, 1.0f);
			return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
		}

		void SendPlace(RE::FormID a_id, RE::NiPoint3 a_pos, float a_yaw, bool a_commit)
		{
			if (!a_commit && g_gizmo.pending.exchange(true)) {
				return;  // one move per game frame is plenty
			}
			SKSE::GetTaskInterface()->AddTask([a_id, a_pos, a_yaw, a_commit]() {
				Summons::Get().Place(a_id, a_pos, a_yaw, a_commit);
				g_gizmo.pending = false;
			});
		}

		// Works on what the main thread published, never on the actor itself: that one may go away while a frame is drawn.
		void DrawGizmo(const SummonInfo& a_actor, bool a_canInteract)
		{
			auto& g = g_gizmo;
			auto* cam = RE::Main::WorldRootCamera();
			const ImGuiIO& io = ImGui::GetIO();
			const ImVec2 size = io.DisplaySize;
			if (!g.dragging || g.target != a_actor.formID) {
				g.dragging = false;
				g.target = a_actor.formID;
				g.pos = a_actor.pos;
				g.yaw = a_actor.yaw;
			}
			const RE::NiPoint3 origin = g.pos + RE::NiPoint3{ 0.0f, 0.0f, 8.0f };
			ImVec2 o{};
			if (!cam || !Project(cam, origin, size, o)) {
				return;
			}
			std::vector<Handle> handles{ { "center", o.x / size.x, o.y / size.y } };
			const auto          handle = [&](const char* a_name, const ImVec2& a_at) { handles.push_back({ a_name, a_at.x / size.x, a_at.y / size.y }); };
			const float camDist = (origin - cam->world.translate).Length();
			if (!g.dragging) {
				g.arm = std::clamp(camDist * 0.17f, 12.0f, 220.0f);
			}
			const RE::NiPoint3 ax{ 1, 0, 0 }, ay{ 0, 1, 0 }, az{ 0, 0, 1 };
			auto* dl = ImGui::GetBackgroundDrawList();
			const ImVec2 mouse = io.MousePos;
			const bool   down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
			const bool   clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
			const float  fine = (::GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 0.25f : 1.0f;
			const ImU32  orange = IM_COL32(255, 148, 42, 255);

			if (g.dragging && !down) {
				SendPlace(g.target, g.pos, g.yaw, true);
				g.dragging = false;
				g.active = Gizmo::Handle::kNone;
			}
			g.hot = Gizmo::Handle::kNone;
			std::string label;

			if (g.mode == Gizmo::Mode::kMove) {
				ImVec2 tx{}, ty{}, tz{}, q0{}, q1{}, q2{}, q3{};
				const bool okX = Project(cam, origin + ax * g.arm, size, tx), okY = Project(cam, origin + ay * g.arm, size, ty),
						   okZ = Project(cam, origin + az * g.arm, size, tz);
				const float p0 = 0.22f * g.arm, p1 = 0.44f * g.arm;
				const bool okQ = Project(cam, origin + ax * p0 + ay * p0, size, q0) && Project(cam, origin + ax * p1 + ay * p0, size, q1) &&
				                 Project(cam, origin + ax * p1 + ay * p1, size, q2) && Project(cam, origin + ax * p0 + ay * p1, size, q3);
				if (okX) handle("x", tx);
				if (okY) handle("y", ty);
				if (okZ) handle("z", tz);
				if (okQ) handle("plane", ImVec2((q0.x + q2.x) * 0.5f, (q0.y + q2.y) * 0.5f));
				if (!g.dragging && a_canInteract) {
					auto inQuad = [&](const ImVec2& p) {
						auto c = [](const ImVec2& a, const ImVec2& b, const ImVec2& q) { return (b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x); };
						const float s1 = c(q0, q1, p), s2 = c(q1, q2, p), s3 = c(q2, q3, p), s4 = c(q3, q0, p);
						return !((s1 < 0 || s2 < 0 || s3 < 0 || s4 < 0) && (s1 > 0 || s2 > 0 || s3 > 0 || s4 > 0));
					};
					if (std::hypot(mouse.x - o.x, mouse.y - o.y) <= 13.0f) {
						g.hot = Gizmo::Handle::kFree;
					} else if (okQ && inQuad(mouse)) {
						g.hot = Gizmo::Handle::kPlane;
					} else {
						float best = 12.0f;
						if (okX && SegDist(mouse, o, tx) < best) { best = SegDist(mouse, o, tx); g.hot = Gizmo::Handle::kX; }
						if (okY && SegDist(mouse, o, ty) < best) { best = SegDist(mouse, o, ty); g.hot = Gizmo::Handle::kY; }
						if (okZ && SegDist(mouse, o, tz) < best) { best = SegDist(mouse, o, tz); g.hot = Gizmo::Handle::kZ; }
					}
					if (g.hot != Gizmo::Handle::kNone && clicked) {
						g.dragging = true;
						g.active = g.hot;
						g.startMouse = mouse;
						g.startPos = g.pos;
						g.startYaw = g.yaw;
						g.bx2D = okX ? ImVec2(tx.x - o.x, tx.y - o.y) : ImVec2(1, 0);
						g.by2D = okY ? ImVec2(ty.x - o.x, ty.y - o.y) : ImVec2(0, -1);
						if (g.active == Gizmo::Handle::kX) { g.axisW = ax; g.axis2D = g.bx2D; }
						if (g.active == Gizmo::Handle::kY) { g.axisW = ay; g.axis2D = g.by2D; }
						if (g.active == Gizmo::Handle::kZ) { g.axisW = az; g.axis2D = okZ ? ImVec2(tz.x - o.x, tz.y - o.y) : ImVec2(0, -1); }
						if (g.active == Gizmo::Handle::kFree) {
							auto fwd = origin - cam->world.translate;
							fwd = fwd / std::max(fwd.Length(), 1e-4f);
							g.camRight = RE::NiPoint3{ fwd.y, -fwd.x, 0.0f };
							g.camRight = g.camRight / std::max(g.camRight.Length(), 1e-4f);
							g.camUp = az;
							ImVec2 pr{};
							g.pxPerUnit = Project(cam, origin + g.camRight * 20.0f, size, pr) ? std::max(0.25f, std::hypot(pr.x - o.x, pr.y - o.y) / 20.0f) : 2.0f;
						}
					}
				}
				if (g.dragging) {
					const ImVec2 d(mouse.x - g.startMouse.x, mouse.y - g.startMouse.y);
					RE::NiPoint3 delta{};
					if (g.active == Gizmo::Handle::kX || g.active == Gizmo::Handle::kY || g.active == Gizmo::Handle::kZ) {
						const float l = std::max(64.0f, g.axis2D.x * g.axis2D.x + g.axis2D.y * g.axis2D.y);
						delta = g.axisW * ((d.x * g.axis2D.x + d.y * g.axis2D.y) / l * g.arm * fine);
					} else if (g.active == Gizmo::Handle::kPlane) {
						const float det = g.bx2D.x * g.by2D.y - g.bx2D.y * g.by2D.x;
						if (std::abs(det) > 25.0f) {
							const float u = std::clamp((d.x * g.by2D.y - d.y * g.by2D.x) / det, -25.0f, 25.0f) * g.arm * fine;
							const float v = std::clamp((g.bx2D.x * d.y - g.bx2D.y * d.x) / det, -25.0f, 25.0f) * g.arm * fine;
							delta = ax * u + ay * v;
						}
					} else {
						delta = g.camRight * (d.x / g.pxPerUnit * fine) + g.camUp * (-d.y / g.pxPerUnit * fine);
					}
					g.pos = g.startPos + delta;
					label = std::format("{:+.0f}, {:+.0f}, {:+.0f}", delta.x, delta.y, delta.z);
					SendPlace(g.target, g.pos, g.yaw, false);
				}
				const auto hot = g.dragging ? g.active : g.hot;
				if (okQ) {
					const bool h = hot == Gizmo::Handle::kPlane;
					dl->AddQuadFilled(q0, q1, q2, q3, h ? IM_COL32(245, 126, 46, 120) : IM_COL32(232, 107, 26, 48));
					dl->AddQuad(q0, q1, q2, q3, h ? orange : IM_COL32(232, 107, 26, 170), h ? 2.2f : 1.3f);
				}
				auto arrow = [&](bool ok, const ImVec2& tip, Gizmo::Handle h, ImU32 col, const char* name) {
					if (!ok) return;
					const bool  isHot = hot == h;
					const ImU32 c = isHot ? orange : col;
					dl->AddLine(o, tip, IM_COL32(0, 0, 0, 175), isHot ? 6.4f : 5.0f);
					dl->AddLine(o, tip, c, isHot ? 4.2f : 2.8f);
					const float dx = tip.x - o.x, dy = tip.y - o.y, len = std::hypot(dx, dy);
					if (len > 12.0f) {
						const float ux = dx / len, uy = dy / len, hl = isHot ? 14.0f : 11.0f, hw = isHot ? 6.0f : 4.8f;
						const ImVec2 b(tip.x - ux * hl, tip.y - uy * hl);
						dl->AddTriangleFilled(tip, ImVec2(b.x - uy * hw, b.y + ux * hw), ImVec2(b.x + uy * hw, b.y - ux * hw), c);
						dl->AddText(ImVec2(tip.x + ux * 10.0f - 4.0f, tip.y + uy * 10.0f - 7.0f), c, name);
					}
				};
				arrow(okX, tx, Gizmo::Handle::kX, IM_COL32(236, 76, 76, 235), "X");
				arrow(okY, ty, Gizmo::Handle::kY, IM_COL32(72, 206, 112, 235), "Y");
				arrow(okZ, tz, Gizmo::Handle::kZ, IM_COL32(74, 158, 255, 235), "Z");
				const bool ch = hot == Gizmo::Handle::kFree;
				dl->AddCircleFilled(o, ch ? 9.5f : 7.5f, ch ? IM_COL32(255, 140, 42, 240) : IM_COL32(24, 25, 29, 225), 20);
				dl->AddCircle(o, ch ? 9.5f : 7.5f, IM_COL32(232, 107, 26, 255), 20, 2.2f);
			} else {
				// Turning: one ring around the vertical axis (an actor only turns about Z).
				constexpr int kSegs = 48;
				const float   rad = g.arm * 0.85f;
				ImVec2        pts[kSegs + 1]{};
				bool          ok[kSegs + 1]{};
				for (int i = 0; i <= kSegs; ++i) {
					const float t = static_cast<float>(i) / kSegs * 2.0f * std::numbers::pi_v<float>;
					ok[i] = Project(cam, origin + RE::NiPoint3{ std::cos(t) * rad, std::sin(t) * rad, 0.0f }, size, pts[i]);
				}
				if (ok[0]) {
					handle("ring", pts[0]);
				}
				if (!g.dragging && a_canInteract) {
					for (int i = 0; i < kSegs; ++i) {
						if (ok[i] && ok[i + 1] && SegDist(mouse, pts[i], pts[i + 1]) < 11.0f) {
							g.hot = Gizmo::Handle::kRing;
						}
					}
					if (g.hot == Gizmo::Handle::kRing && clicked) {
						g.dragging = true;
						g.active = Gizmo::Handle::kRing;
						g.origin2D = o;
						g.prevAngle = std::atan2(mouse.y - o.y, mouse.x - o.x);
						g.accum = 0.0f;
						g.startPos = g.pos;
						g.startYaw = g.yaw;
					}
				}
				if (g.dragging) {
					const float a = std::atan2(mouse.y - g.origin2D.y, mouse.x - g.origin2D.x);
					float       step = a - g.prevAngle;
					while (step > std::numbers::pi_v<float>) step -= 2.0f * std::numbers::pi_v<float>;
					while (step < -std::numbers::pi_v<float>) step += 2.0f * std::numbers::pi_v<float>;
					g.prevAngle = a;
					g.accum += step * fine;
					// Screen angles grow clockwise, like Skyrim's heading seen from above.
					g.yaw = g.startYaw + g.accum;
					label = std::format("{:+.0f}°", g.accum * 180.0f / std::numbers::pi_v<float>);
					SendPlace(g.target, g.pos, g.yaw, false);
				}
				const bool h = g.dragging || g.hot == Gizmo::Handle::kRing;
				for (int i = 0; i < kSegs; ++i) {
					if (ok[i] && ok[i + 1]) {
						dl->AddLine(pts[i], pts[i + 1], h ? orange : IM_COL32(74, 158, 255, 235), h ? 3.8f : 2.6f);
					}
				}
				ImVec2 nose{};
				if (Project(cam, origin + RE::NiPoint3{ std::sin(g.yaw) * rad, std::cos(g.yaw) * rad, 0.0f }, size, nose)) {
					dl->AddLine(o, nose, Col(Pal::gold), 2.0f);  // where it faces
					dl->AddCircleFilled(nose, 5.0f, Col(Pal::gold), 12);
				}
				dl->AddCircleFilled(o, 4.5f, IM_COL32(238, 118, 34, 235), 16);
			}
			{
				std::lock_guard l(g_pointerMutex);
				g_handles = std::move(handles);
			}
			if (g.dragging && !label.empty()) {
				const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
				const ImVec2 mn(mouse.x + 14.0f, mouse.y - ts.y - 14.0f), mx(mn.x + ts.x + 14.0f, mn.y + ts.y + 8.0f);
				dl->AddRectFilled(mn, mx, IM_COL32(18, 19, 22, 230), 6.0f);
				dl->AddRect(mn, mx, IM_COL32(232, 107, 26, 240), 6.0f, 0, 1.5f);
				dl->AddText(ImVec2(mn.x + 7.0f, mn.y + 4.0f), IM_COL32(248, 248, 250, 255), label.c_str());
			}
		}

		// The small panel shown while arranging; false when the player is done.
		bool DrawArrangePanel(Ui& a_ui, const SummonInfo& a_actor)
		{
			const ImGuiIO& io = ImGui::GetIO();
			ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 24.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
			bool keep = true;
			if (ImGui::Begin("###SoulCollectorArrange", nullptr,
					ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse)) {
				ImGui::TextColored(Pal::gold, "%s", a_actor.name.c_str());
				ImGui::SameLine();
				ImGui::TextColored(Pal::desc, "%s", Lang::T("Arrange"));
				auto& g = g_gizmo;
				if (a_ui.RadioButton(Lang::T("Move"), g.mode == Gizmo::Mode::kMove)) {
					g.mode = Gizmo::Mode::kMove;
				}
				a_ui.SameLine();
				if (a_ui.RadioButton(Lang::T("Turn"), g.mode == Gizmo::Mode::kRotate)) {
					g.mode = Gizmo::Mode::kRotate;
				}
				a_ui.SameLine();
				if (a_ui.SmallButton(Lang::T("Face me"))) {
					const auto id = a_actor.formID;
					g.dragging = false;
					g.target = 0;  // re-read after the turn
					SKSE::GetTaskInterface()->AddTask([id]() { Summons::Get().FaceMe(id); });
				}
				a_ui.SameLine();
				if (a_ui.SmallButton(Lang::T("Done"))) {
					keep = false;
				}
				a_ui.Hint(Lang::T("Drag an arrow to move along it, the square to slide on the floor, the dot to move in view. The ring turns it. Hold Shift for fine steps."));
			}
			const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) || ImGui::IsAnyItemActive();
			ImGui::End();
			DrawGizmo(a_actor, !hovered);
			return keep;
		}

		void RenderFrame()
		{
			ID3D11RenderTargetView* boundRTV = nullptr;
			ID3D11DepthStencilView* boundDSV = nullptr;
			g_deviceContext->OMGetRenderTargets(1, &boundRTV, &boundDSV);
			auto* data = RE::BSGraphics::Renderer::GetRendererDataSingleton();
			if (!boundRTV && data) {
				auto* fallback = reinterpret_cast<ID3D11RenderTargetView*>(data->renderWindows[0].renderView);
				if (!fallback) {
					if (boundDSV) {
						boundDSV->Release();
					}
					return;
				}
				g_deviceContext->OMSetRenderTargets(1, &fallback, nullptr);
			}
			const float width = data ? static_cast<float>(data->renderWindows[0].windowWidth) : 0.0f;
			const float height = data ? static_cast<float>(data->renderWindows[0].windowHeight) : 0.0f;

			ImGuiContext* prev = ImGui::GetCurrentContext();
			ImGui::SetCurrentContext(g_context);
			ImGuiIO& io = ImGui::GetIO();
			ImGui_ImplDX11_NewFrame();
			ImGui_ImplWin32_NewFrame();
			if (width > 0.0f && height > 0.0f) {
				io.DisplaySize = ImVec2(width, height);
			}
			io.MouseDrawCursor = true;
			if (const auto step = NextPointerStep()) {
				io.AddMousePosEvent(step->x * io.DisplaySize.x, step->y * io.DisplaySize.y);
				io.AddMouseButtonEvent(0, step->down);
			} else if (::GetForegroundWindow() == g_hwnd) {
				POINT cursor{};
				RECT  client{};
				if (::GetCursorPos(&cursor) && ::ScreenToClient(g_hwnd, &cursor) && ::GetClientRect(g_hwnd, &client) &&
					client.right > client.left && client.bottom > client.top) {
					io.AddMousePosEvent(static_cast<float>(cursor.x) * io.DisplaySize.x / static_cast<float>(client.right - client.left),
						static_cast<float>(cursor.y) * io.DisplaySize.y / static_cast<float>(client.bottom - client.top));
				}
				io.AddMouseButtonEvent(0, (::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
				io.AddMouseButtonEvent(1, (::GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0);
			}
			UpdateScale(io);
			ImGui::NewFrame();

			static OverlayUi real;
			auto&            ui = WindowScript::Begin(real);
			bool open = true;
			const RE::FormID arranging = g_arrange.load();
			std::optional<SummonInfo> arranged;
			if (arranging) {
				for (auto& s : Summons::Get().Published()) {
					if (s.formID == arranging && s.loaded) {
						arranged = std::move(s);
						break;
					}
				}
				if (!arranged) {
					g_arrange = 0;
				}
			}
			if (arranged) {
				if (!DrawArrangePanel(ui, *arranged)) {
					g_arrange = 0;
					if (SoulCollector::UI::UsesMenuFramework()) {
						open = false;  // back to the framework's window
						SoulCollector::UI::MenuFrameworkHost::SetOpen(true);
					}
				}
			} else {
			// Dim the world behind the book, darker towards the centre, like EleriumUI's inventory.
			{
				auto*       bg = ImGui::GetBackgroundDrawList();
				const ImU32 dimNear = IM_COL32(8, 7, 7, 170);
				const ImU32 dimFar = IM_COL32(20, 17, 15, 90);
				bg->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y), dimFar, dimNear, dimNear, dimFar);
				bg->AddRectFilledMultiColor(ImVec2(io.DisplaySize.x * 0.5f, 0), io.DisplaySize, dimNear, dimFar, dimFar, dimNear);
			}
			const auto place = std::exchange(g_scaleChanged, false) ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
			ImGui::SetNextWindowSize(ImVec2(std::min(Px(1180.0f), io.DisplaySize.x * 0.92f), std::min(Px(720.0f), io.DisplaySize.y * 0.88f)), place);
			ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), place, ImVec2(0.5f, 0.5f));
			if (ImGui::Begin("###SoulCollectorBestiary", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse)) {
				// Header: title, status, close button; a gold rule under it.
				auto*        dl = ImGui::GetWindowDrawList();
				const ImVec2 wp = ImGui::GetWindowPos();
				const ImVec2 ws = ImGui::GetWindowSize();
				dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x, wp.y + Px(64.0f)), Col(Pal::cellTop), Col(Pal::cellTop), Col(Pal::panelBg), Col(Pal::panelBg));
				if (g_titleFont) {
					ImGui::PushFont(g_titleFont);
				}
				ImGui::TextColored(Pal::gold, "%s", Lang::T("Soul Bestiary"));
				if (g_titleFont) {
					ImGui::PopFont();
				}
				ImGui::SameLine();
				ImGui::SetCursorPosY(ImGui::GetCursorPosY() + Px(8.0f));
				ImGui::TextColored(Pal::desc, "%s", HeaderStatus().c_str());
				const float closeW = ImGui::CalcTextSize("×").x + Px(20.0f);
				ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - closeW);
				ImGui::SetCursorPosY(ImGui::GetStyle().WindowPadding.y);
				if (ui.SmallButton("×")) {
					open = false;
				}
				ui.Tooltip(Lang::T("Close (Esc)"));
				const float ry = ImGui::GetCursorScreenPos().y + Px(2.0f);
				dl->AddLine(ImVec2(wp.x + Px(12.0f), ry), ImVec2(wp.x + ws.x - Px(12.0f), ry), Col(Pal::gold, 0.45f), 1.0f);
				ImGui::Dummy(Px(0, 6));
				DrawBestiary(ui);
				dl->AddRect(ImVec2(wp.x + 3, wp.y + 3), ImVec2(wp.x + ws.x - 3, wp.y + ws.y - 3), IM_COL32(0, 0, 0, 120), 5.0f);
			}
			ImGui::End();
			}
			WindowScript::End();
			g_wantText = io.WantTextInput;

			ImGui::Render();
			ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
			ImGui::SetCurrentContext(prev);

			if (boundRTV) {
				g_deviceContext->OMSetRenderTargets(1, &boundRTV, boundDSV);
				boundRTV->Release();
			}
			if (boundDSV) {
				boundDSV->Release();
			}
			if (!open) {
				SoulCollector::UI::Close();
			}
		}

		struct EndFrameHook
		{
			static void thunk(std::uint32_t a_windowID)
			{
				if (g_open.load()) {
					try {
						if (InitImGui()) {
							RenderFrame();
						}
					} catch (...) {
					}
				}
				orig(a_windowID);
			}
			static inline REL::Relocation<decltype(thunk)> orig;
		};
	}

	void Install()
	{
		try {
			// BSGraphics::Renderer::End: call at +0x9 is the per-frame present path Krypton draws from as well.
			REL::Relocation<std::uintptr_t> target{ RELOCATION_ID(75461, 77246), 0x9 };
			if (*reinterpret_cast<const std::uint8_t*>(target.address()) != 0xE8) {
				logger::error("Overlay: Renderer::End+0x9 is not a call; own bestiary window disabled");
				return;
			}
			EndFrameHook::orig = SKSE::GetTrampoline().write_call<5>(target.address(), EndFrameHook::thunk);
		} catch (const std::exception& e) {
			logger::error("Overlay: install failed: {}", e.what());
		}
	}

	void SetOpen(bool a_open)
	{
		if (g_open.exchange(a_open) == a_open) {
			return;
		}
		g_wantText = false;
		if (!a_open) {
			g_arrange = 0;
		}
		SKSE::GetTaskInterface()->AddTask([a_open]() { LockGameControls(a_open); });
	}

	bool IsOpen() { return g_open.load(); }

	void Pointer(std::vector<PointerStep> a_steps)
	{
		std::lock_guard l(g_pointerMutex);
		g_pointerSteps.assign(a_steps.begin(), a_steps.end());
		if (a_steps.empty()) {
			g_pointer.reset();
		}
	}

	bool PointerBusy()
	{
		std::lock_guard l(g_pointerMutex);
		return !g_pointerSteps.empty();
	}

	std::vector<Handle> Handles()
	{
		std::lock_guard l(g_pointerMutex);
		return g_handles;
	}

	void Arrange(RE::FormID a_id)
	{
		g_gizmo.dragging = false;
		g_gizmo.target = 0;
		g_arrange = a_id;
		if (a_id) {
			SetOpen(true);
		}
	}

	RE::FormID Arranging() { return g_arrange.load(); }
	bool WantsTextInput() { return g_wantText.load(); }
}
