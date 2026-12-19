// Own ImGui overlay, used when SKSE Menu Framework is not installed. Adapted from Krypton's OverlayRenderer.
// This file and the vendored ImGui sources are built with ImGui=SCImGui (see CMakeLists.txt) so they cannot
// clash with the ImGui wrappers in SKSEMenuFramework.h, and they skip the precompiled header.
#include "PCH.h"
#include "UI/Ui.h"
#include "Config.h"
#include "Lang.h"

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

		ImFont* g_titleFont = nullptr;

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
			auto& st = ImGui::GetStyle();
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
				ImGui::Indent(10.0f);
				ImGui::PushStyleColor(ImGuiCol_Text, Pal::desc);
				ImGui::TextWrapped("%s", a_text);
				ImGui::PopStyleColor();
				ImGui::Unindent(10.0f);
				const float y1 = ImGui::GetItemRectMax().y;
				dl->AddRectFilled(ImVec2(p.x, p.y + 2), ImVec2(p.x + 2.5f, y1 - 1), Col(Pal::gold, 0.55f), 1.0f);
			}
			void Pill(const char* a_text, Tone a_tone) override
			{
				const ImVec2 ts = ImGui::CalcTextSize(a_text);
				const ImVec2 p = ImGui::GetCursorScreenPos();
				const ImVec2 size(ts.x + 16.0f, ts.y + 6.0f);
				const ImVec4 col = ToneColor(a_tone);
				auto*        dl = ImGui::GetWindowDrawList();
				dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), Col(col, 0.14f), size.y * 0.5f);
				dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), Col(col, 0.6f), size.y * 0.5f);
				dl->AddText(ImVec2(p.x + 8.0f, p.y + 3.0f), Col(col), a_text);
				ImGui::Dummy(size);
			}
			void Row(const char* a_label, const char* a_value) override
			{
				const float x = ImGui::GetCursorPosX();
				ImGui::TextColored(Pal::desc, "%s", a_label);
				ImGui::SameLine(x + std::max(140.0f, ImGui::GetContentRegionAvail().x * 0.42f));
				ImGui::TextColored(Pal::title, "%s", a_value);
			}
			void Tooltip(const char* a_text) override
			{
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
					ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 9));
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
				ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 10));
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
				ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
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
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(16, 7));
				const bool open = ImGui::BeginTabItem(a_label);
				ImGui::PopStyleVar();
				if (open) {
					ImGui::Spacing();
				}
				return open;
			}
			void EndTabItem() override { ImGui::EndTabItem(); }
			void PushID(int a_id) override { ImGui::PushID(a_id); }
			void PopID() override { ImGui::PopID(); }
			void SetNextItemWidth(float a_w) override { ImGui::SetNextItemWidth(a_w); }
			float AvailWidth() override { return ImGui::GetContentRegionAvail().x; }
			float AvailHeight() override { return ImGui::GetContentRegionAvail().y; }
			bool Button(const char* a_label) override { return ImGui::Button(a_label); }
			bool SmallButton(const char* a_label) override
			{
				ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(9, 3));
				const bool clicked = ImGui::Button(a_label);
				ImGui::PopStyleVar();
				return clicked;
			}
			bool PrimaryButton(const char* a_label, bool a_enabled) override
			{
				const ImVec2 p = ImGui::GetCursorScreenPos();
				const ImVec2 size(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() + 12.0f);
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
				const ImVec2 size(std::max(ts.x + 26.0f, 96.0f), ImGui::GetFrameHeight());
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
				const ImVec2 size(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() + 4.0f);
				const bool   clicked = ImGui::InvisibleButton(a_label, size);
				const bool   hov = ImGui::IsItemHovered();
				auto*        dl = ImGui::GetWindowDrawList();
				const ImVec2 p1(p.x + size.x, p.y + size.y);
				if (a_selected) {
					dl->AddRectFilledMultiColor(p, p1, Col(Pal::activeTop), Col(Pal::activeTop), Col(Pal::activeBottom), Col(Pal::activeBottom));
					dl->AddRectFilled(p, ImVec2(p.x + 3.0f, p1.y), Col(Pal::gold), 1.0f);
				} else if (hov) {
					dl->AddRectFilled(p, p1, Col(Pal::cellTopHover, 0.8f), 3.0f);
				}
				const float ty = p.y + (size.y - ImGui::GetFontSize()) * 0.5f;
				dl->AddText(ImVec2(p.x + 12.0f, ty), Col(a_selected ? Pal::gold : Pal::label), a_label);
				const ImVec2 cs = ImGui::CalcTextSize(a_count);
				dl->AddText(ImVec2(p1.x - cs.x - 10.0f, ty), Col(a_selected ? Pal::title : Pal::desc), a_count);
				return clicked;
			}
			bool Card(const char* a_id, const char* a_title, const char* a_subtitle, const char* a_badge, bool a_selected, bool a_accent,
				bool a_dimmed) override
			{
				ImGui::PushID(a_id);
				const float  fs = ImGui::GetFontSize();
				const ImVec2 p = ImGui::GetCursorScreenPos();
				const ImVec2 size(ImGui::GetContentRegionAvail().x, fs * 2.0f + 18.0f);
				const bool   clicked = ImGui::InvisibleButton("##card", size);
				const bool   hov = ImGui::IsItemHovered();
				auto*        dl = ImGui::GetWindowDrawList();
				const ImVec2 p1(p.x + size.x, p.y + size.y);
				const ImVec4 top = hov ? Pal::cellTopHover : Pal::cellTop;
				dl->AddRectFilledMultiColor(p, p1, Col(top), Col(top), Col(Pal::cellBottom), Col(Pal::cellBottom));
				dl->AddRect(p, p1, Col(a_selected ? Pal::gold : hov ? Pal::cellEdgeHover : Pal::cellEdge), 4.0f, 0, a_selected ? 1.6f : 1.0f);
				// Monogram medallion: gold ring for unique characters.
				const float  r = size.y * 0.32f;
				const ImVec2 c(p.x + 10.0f + r, p.y + size.y * 0.5f);
				dl->AddCircleFilled(c, r, Col(Pal::cellBottom), 28);
				dl->AddCircle(c, r, Col(a_accent ? Pal::gold : Pal::frame, a_accent ? 1.0f : 0.7f), 28, a_accent ? 2.0f : 1.2f);
				const auto   glyph = FirstGlyph(a_title);
				const ImVec2 gs = ImGui::CalcTextSize(glyph.c_str());
				dl->AddText(ImVec2(c.x - gs.x * 0.5f, c.y - gs.y * 0.5f), Col(a_accent ? Pal::gold : Pal::label), glyph.c_str());
				// Texts.
				const float tx = c.x + r + 12.0f;
				const float badgeW = a_badge && *a_badge ? ImGui::CalcTextSize(a_badge).x + 12.0f : 0.0f;
				dl->PushClipRect(ImVec2(tx, p.y), ImVec2(p1.x - badgeW - 6.0f, p1.y), true);
				dl->AddText(ImVec2(tx, p.y + 7.0f), Col(a_selected ? Pal::gold : Pal::title), a_title);
				dl->AddText(ImVec2(tx, p.y + 9.0f + fs), Col(Pal::desc), a_subtitle);
				dl->PopClipRect();
				if (badgeW > 0.0f) {
					dl->AddText(ImVec2(p1.x - badgeW, p.y + 7.0f), Col(Pal::gold), a_badge);
				}
				if (a_dimmed) {
					// On display: a green dot in the corner.
					dl->AddCircleFilled(ImVec2(p1.x - 10.0f, p1.y - 10.0f), 4.0f, Col(Pal::good), 12);
				}
				ImGui::PopID();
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
			if (g_initialized && g_open.load()) {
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
			io.FontGlobalScale = Config::Get().uiScale;
			if (::GetForegroundWindow() == g_hwnd) {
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
			ImGui::NewFrame();

			static OverlayUi ui;
			// Dim the world behind the book, darker towards the centre, like EleriumUI's inventory.
			{
				auto*       bg = ImGui::GetBackgroundDrawList();
				const ImU32 dimNear = IM_COL32(8, 7, 7, 170);
				const ImU32 dimFar = IM_COL32(20, 17, 15, 90);
				bg->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y), dimFar, dimNear, dimNear, dimFar);
				bg->AddRectFilledMultiColor(ImVec2(io.DisplaySize.x * 0.5f, 0), io.DisplaySize, dimNear, dimFar, dimFar, dimNear);
			}
			ImGui::SetNextWindowSize(ImVec2(std::min(1180.0f, io.DisplaySize.x * 0.9f), std::min(720.0f, io.DisplaySize.y * 0.85f)), ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
			bool open = true;
			if (ImGui::Begin("###SoulCollectorBestiary", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse)) {
				// Header: title, status, close button; a gold rule under it.
				auto*        dl = ImGui::GetWindowDrawList();
				const ImVec2 wp = ImGui::GetWindowPos();
				const ImVec2 ws = ImGui::GetWindowSize();
				dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x, wp.y + 64.0f), Col(Pal::cellTop), Col(Pal::cellTop), Col(Pal::panelBg), Col(Pal::panelBg));
				if (g_titleFont) {
					ImGui::PushFont(g_titleFont);
				}
				ImGui::TextColored(Pal::gold, "%s", Lang::T("Soul Bestiary"));
				if (g_titleFont) {
					ImGui::PopFont();
				}
				ImGui::SameLine();
				ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 8.0f);
				ImGui::TextColored(Pal::desc, "%s", HeaderStatus().c_str());
				const float closeW = ImGui::CalcTextSize("×").x + 20.0f;
				ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - closeW);
				ImGui::SetCursorPosY(ImGui::GetStyle().WindowPadding.y);
				if (ui.SmallButton("×")) {
					open = false;
				}
				ui.Tooltip(Lang::T("Close (Esc)"));
				const float ry = ImGui::GetCursorScreenPos().y + 2.0f;
				dl->AddLine(ImVec2(wp.x + 12.0f, ry), ImVec2(wp.x + ws.x - 12.0f, ry), Col(Pal::gold, 0.45f), 1.0f);
				ImGui::Dummy(ImVec2(0, 6));
				DrawBestiary(ui);
				dl->AddRect(ImVec2(wp.x + 3, wp.y + 3), ImVec2(wp.x + ws.x - 3, wp.y + ws.y - 3), IM_COL32(0, 0, 0, 120), 5.0f);
			}
			ImGui::End();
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
		SKSE::GetTaskInterface()->AddTask([a_open]() { LockGameControls(a_open); });
	}

	bool IsOpen() { return g_open.load(); }
	bool WantsTextInput() { return g_wantText.load(); }
}
