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

		class OverlayUi final : public Ui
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
				return ImGui::BeginChild(a_id, ImVec2(a_w, a_h), a_border ? ImGuiChildFlags_Borders : ImGuiChildFlags_None);
			}
			void  EndChild() override { ImGui::EndChild(); }
			bool  BeginTabBar(const char* a_id) override { return ImGui::BeginTabBar(a_id); }
			void  EndTabBar() override { ImGui::EndTabBar(); }
			bool  BeginTabItem(const char* a_label) override { return ImGui::BeginTabItem(a_label); }
			void  EndTabItem() override { ImGui::EndTabItem(); }
			void  PushID(int a_id) override { ImGui::PushID(a_id); }
			void  PopID() override { ImGui::PopID(); }
			void  SetNextItemWidth(float a_w) override { ImGui::SetNextItemWidth(a_w); }
			float AvailWidth() override { return ImGui::GetContentRegionAvail().x; }
			float AvailHeight() override { return ImGui::GetContentRegionAvail().y; }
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
					builder.BuildRanges(&ranges);
				}
				io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 18.0f, nullptr, ranges.Data);
			} else {
				io.Fonts->AddFontDefault();
			}
			ImGui::StyleColorsDark();
			auto& style = ImGui::GetStyle();
			style.WindowRounding = 6.0f;
			style.FrameRounding = 4.0f;
			style.Colors[ImGuiCol_WindowBg].w = 0.94f;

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
			ImGui::SetNextWindowSize(ImVec2(960.0f, 600.0f), ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
			bool open = true;
			const auto title = std::format("{}###SoulCollectorBestiary", Lang::T("Soul Bestiary"));
			if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse)) {
				DrawBestiary(ui);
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
