#pragma once

namespace SoulCollector::UI
{
	enum class Tone
	{
		kNormal,
		kAccent,  // gold
		kTitle,
		kMuted,
		kGood,
		kBad,
	};

	// The widgets the bestiary needs. Two backends implement it: SKSE Menu Framework (its own ImGui in its
	// DLL, plain look) and our own overlay (ImGui linked here, styled after EleriumUI). Their ImGui headers
	// cannot share a translation unit, so the view talks to this interface only.
	class Ui
	{
	public:
		virtual ~Ui() = default;

		// text
		virtual void Text(const char* a_text) = 0;
		virtual void TextTone(Tone a_tone, const char* a_text) = 0;
		virtual void Title(const char* a_text) = 0;  // large accent heading
		virtual void Hint(const char* a_text) = 0;   // wrapped explanation in muted colour
		virtual void Pill(const char* a_text, Tone a_tone) = 0;
		virtual void Row(const char* a_label, const char* a_value) = 0;  // label / value pair
		virtual void Tooltip(const char* a_text) = 0;                    // for the item drawn last

		// layout
		virtual void Separator() = 0;
		virtual void SameLine() = 0;
		virtual void Spacing() = 0;
		virtual bool BeginChild(const char* a_id, float a_w, float a_h, bool a_border) = 0;
		virtual void EndChild() = 0;
		virtual void BeginSection(const char* a_title) = 0;  // a framed card with a title
		virtual void EndSection() = 0;
		virtual bool BeginTabBar(const char* a_id) = 0;
		virtual void EndTabBar() = 0;
		virtual bool BeginTabItem(const char* a_label) = 0;
		virtual void EndTabItem() = 0;
		virtual void PushID(int a_id) = 0;
		virtual void PopID() = 0;
		virtual void SetNextItemWidth(float a_w) = 0;
		virtual float AvailWidth() = 0;
		virtual float AvailHeight() = 0;
		// Of the widget drawn last: middle x, y and w, h as shares of the screen. For scripts; false where unknown.
		virtual bool LastRect(std::array<float, 4>&) { return false; }

		// controls
		virtual bool Button(const char* a_label) = 0;
		virtual bool SmallButton(const char* a_label) = 0;
		virtual bool PrimaryButton(const char* a_label, bool a_enabled) = 0;  // full-width call to action
		virtual bool KeyChip(const char* a_label, bool a_capturing) = 0;      // a hotkey shown as a key cap
		virtual bool NavItem(const char* a_label, const char* a_count, bool a_selected) = 0;
		virtual bool Card(const char* a_id, const char* a_title, const char* a_subtitle, const char* a_badge, bool a_selected,
			bool a_accent, bool a_dimmed) = 0;
		virtual bool RadioButton(const char* a_label, bool a_active) = 0;
		virtual bool InputTextWithHint(const char* a_id, const char* a_hint, char* a_buf, std::size_t a_size) = 0;
		virtual bool SliderInt(const char* a_label, int* a_v, int a_min, int a_max) = 0;
		virtual bool SliderFloat(const char* a_label, float* a_v, float a_min, float a_max, const char* a_fmt) = 0;
	};

	// The bestiary content, drawn into whatever window the backend provides.
	void DrawBestiary(Ui& a_ui);
	// One-line status for the window header ("12 entries, 3 on display").
	std::string HeaderStatus();

	// Control, usable from any thread.
	void Install();  // after kDataLoaded: Menu Framework if present, else our overlay
	void Open();
	void Close();
	void Toggle();
	[[nodiscard]] bool IsOpen();
	[[nodiscard]] bool UsesMenuFramework();

	inline constexpr std::array<std::string_view, 5> kTabs{ "bestiary", "display", "hall", "arrange", "settings" };
	void                      SelectTab(std::string_view a_tab);  // shown the next time the window is drawn
	[[nodiscard]] std::string CurrentTab();                       // the one drawn last
	[[nodiscard]] bool        TakeTab(const char* a_label);       // backends: true once for the tab to be selected

	// Hotkey capture from the settings tab. Keys come from the game's input events (own window) or, where
	// those are swallowed (SKSE Menu Framework), from polling the keyboard while the settings are drawn.
	[[nodiscard]] bool IsCapturingKey();
	void               DeliverCapturedKey(std::uint32_t a_scanCode);

	// Backends.
	namespace MenuFrameworkHost
	{
		bool Install();  // false when the framework is not loaded
		void SetOpen(bool a_open);
		bool IsOpen();
	}
	namespace OverlayHost
	{
		void Install();
		void SetOpen(bool a_open);
		bool IsOpen();
		bool WantsTextInput();
		void Arrange(RE::FormID a_id);  // 0 = back to the window
		RE::FormID Arranging();

		// For scripts: a mouse of its own. It plays the steps, one a frame, and stays at the last one for ten seconds more or
		// until no steps are sent.
		struct PointerStep
		{
			float x{ 0.0f }, y{ 0.0f };  // shares of the screen
			bool  down{ false };
		};
		void Pointer(std::vector<PointerStep> a_steps);
		bool PointerBusy();
		struct Handle
		{
			std::string name;  // center, x, y, z, plane, ring
			float       x{ 0.0f }, y{ 0.0f };
		};
		std::vector<Handle> Handles();  // the arranging handles on the screen now
	}
}
