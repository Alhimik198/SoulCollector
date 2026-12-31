#include "PCH.h"
#include "UI/WindowScript.h"

namespace SoulCollector::UI::WindowScript
{
	namespace
	{
		using namespace std::chrono_literals;

		struct Job
		{
			// what is asked
			bool                       press{ false };
			std::string                id;
			std::optional<float>       value;
			std::optional<std::string> text;
			// what came of it
			std::vector<Item> items;
			Result            result{ Result::kNoSuch };
			bool              done{ false };
		};

		std::mutex              g_mutex;
		std::condition_variable g_ready;
		std::shared_ptr<Job>    g_waiting;  // under the lock
		std::shared_ptr<Job>    g_job;      // of the frame being drawn; the drawing thread only

		// "Label###stable" -> what is shown, and what stays the same in any language and state.
		std::pair<std::string, std::string> Split(std::string_view a_label)
		{
			const auto at = a_label.find("###");
			if (at == std::string_view::npos) {
				return { std::string(a_label), std::string(a_label) };
			}
			return { std::string(a_label.substr(0, at)), std::string(a_label.substr(at + 3)) };
		}

		class Recorder final : public Ui
		{
		public:
			void Start(Ui& a_real)
			{
				real_ = &a_real;
				path_.clear();
				seen_.clear();
			}

			void Text(const char* a_t) override { Note(a_t); real_->Text(a_t); }
			void TextTone(Tone a_tone, const char* a_t) override { Note(a_t); real_->TextTone(a_tone, a_t); }
			void Title(const char* a_t) override { Note(a_t); real_->Title(a_t); }
			void Hint(const char* a_t) override { Note(a_t); real_->Hint(a_t); }
			void Pill(const char* a_t, Tone a_tone) override { Note(a_t); real_->Pill(a_t, a_tone); }
			void Row(const char* a_l, const char* a_v) override { Note(std::format("{}: {}", a_l, a_v)); real_->Row(a_l, a_v); }
			void Tooltip(const char* a_t) override { real_->Tooltip(a_t); }

			void Separator() override { real_->Separator(); }
			void SameLine() override { real_->SameLine(); }
			void Spacing() override { real_->Spacing(); }
			bool BeginChild(const char* a_id, float a_w, float a_h, bool a_b) override { return real_->BeginChild(a_id, a_w, a_h, a_b); }
			void EndChild() override { real_->EndChild(); }
			void BeginSection(const char* a_t) override { Note(a_t); real_->BeginSection(a_t); }
			void EndSection() override { real_->EndSection(); }
			bool BeginTabBar(const char* a_id) override { return real_->BeginTabBar(a_id); }
			void EndTabBar() override { real_->EndTabBar(); }
			bool BeginTabItem(const char* a_label) override
			{
				const bool open = real_->BeginTabItem(a_label);
				auto&      item = Add("tab", a_label);
				item.active = open;
				if (Pressed(item)) {
					constexpr std::string_view kPrefix = "tab-";
					if (const auto id = Split(a_label).second; id.starts_with(kPrefix)) {
						SelectTab(std::string_view(id).substr(kPrefix.size()));
					}
				}
				return open;
			}
			void EndTabItem() override { real_->EndTabItem(); }
			void PushID(int a_id) override { path_.push_back(a_id); real_->PushID(a_id); }
			void PopID() override { path_.pop_back(); real_->PopID(); }
			void SetNextItemWidth(float a_w) override { real_->SetNextItemWidth(a_w); }
			float AvailWidth() override { return real_->AvailWidth(); }
			float AvailHeight() override { return real_->AvailHeight(); }

			bool Button(const char* a_l) override { return Click(real_->Button(a_l), "button", a_l); }
			bool SmallButton(const char* a_l) override { return Click(real_->SmallButton(a_l), "button", a_l); }
			bool PrimaryButton(const char* a_l, bool a_enabled) override { return Click(real_->PrimaryButton(a_l, a_enabled), "button", a_l, false, a_enabled); }
			bool KeyChip(const char* a_l, bool a_capturing) override
			{
				return Click(real_->KeyChip(a_l, a_capturing), "button", std::format("{}###key", a_l), a_capturing);
			}
			bool NavItem(const char* a_l, const char* a_count, bool a_selected) override
			{
				return Click(real_->NavItem(a_l, a_count, a_selected), "button", a_l, a_selected);
			}
			bool Card(const char* a_id, const char* a_title, const char* a_sub, const char* a_badge, bool a_selected, bool a_accent, bool a_dimmed) override
			{
				const bool hit = real_->Card(a_id, a_title, a_sub, a_badge, a_selected, a_accent, a_dimmed);
				return Click(hit, "card", std::format("{} | {}###{}", a_title, a_sub, a_id), a_selected);
			}
			bool RadioButton(const char* a_l, bool a_active) override { return Click(real_->RadioButton(a_l, a_active), "radio", a_l, a_active); }
			bool InputTextWithHint(const char* a_id, const char* a_hint, char* a_buf, std::size_t a_size) override
			{
				bool  changed = real_->InputTextWithHint(a_id, a_hint, a_buf, a_size);
				auto& item = Add("input", a_id);
				item.text = *a_buf ? a_buf : a_hint;
				if (Pressed(item) && g_job->text && a_size) {
					const auto n = std::min(a_size - 1, g_job->text->size());
					std::memcpy(a_buf, g_job->text->data(), n);
					a_buf[n] = '\0';
					changed = true;
				}
				return changed;
			}
			bool SliderInt(const char* a_l, int* a_v, int a_min, int a_max) override
			{
				bool  changed = real_->SliderInt(a_l, a_v, a_min, a_max);
				auto& item = Add("slider", a_l);
				item.value = static_cast<float>(*a_v);
				if (Pressed(item) && g_job->value) {
					*a_v = std::clamp(static_cast<int>(std::lround(*g_job->value)), a_min, a_max);
					changed = true;
				}
				return changed;
			}
			bool SliderFloat(const char* a_l, float* a_v, float a_min, float a_max, const char* a_fmt) override
			{
				bool  changed = real_->SliderFloat(a_l, a_v, a_min, a_max, a_fmt);
				auto& item = Add("slider", a_l);
				item.value = *a_v;
				if (Pressed(item) && g_job->value) {
					*a_v = std::clamp(*g_job->value, a_min, a_max);
					changed = true;
				}
				return changed;
			}

		private:
			Item& Add(const char* a_kind, std::string_view a_label)
			{
				auto [text, stable] = Split(a_label);
				Item item;
				for (const int p : path_) {
					item.id += std::format("{}/", p);
				}
				item.id += stable;
				if (const int n = ++seen_[item.id]; n > 1) {
					item.id += std::format("#{}", n);
				}
				item.kind = a_kind;
				item.text = std::move(text);
				item.hasRect = real_->LastRect(item.rect);
				return g_job->items.emplace_back(std::move(item));
			}

			void Note(std::string_view a_text)
			{
				if (!a_text.empty()) {
					g_job->items.push_back({ .kind = "text", .text = std::string(a_text) });
				}
			}

			static bool Pressed(const Item& a_item)
			{
				if (!g_job->press || g_job->result != Result::kNoSuch || a_item.id != g_job->id) {
					return false;
				}
				g_job->result = a_item.enabled ? Result::kDone : Result::kDisabled;
				return a_item.enabled;
			}

			bool Click(bool a_real, const char* a_kind, std::string_view a_label, bool a_active = false, bool a_enabled = true)
			{
				auto& item = Add(a_kind, a_label);
				item.active = a_active;
				item.enabled = a_enabled;
				return Pressed(item) || a_real;
			}

			Ui*                        real_{ nullptr };
			std::vector<int>           path_;
			std::map<std::string, int> seen_;
		};

		std::shared_ptr<Job> Run(Job a_job)
		{
			auto job = std::make_shared<Job>(std::move(a_job));
			std::unique_lock l(g_mutex);
			g_waiting = job;
			if (!g_ready.wait_for(l, 2s, [&]() { return job->done; })) {
				if (g_waiting == job) {
					g_waiting.reset();  // it never will run
				}
				return nullptr;
			}
			return job;
		}
	}

	Ui& Begin(Ui& a_ui)
	{
		{
			std::lock_guard l(g_mutex);
			g_job = std::exchange(g_waiting, nullptr);
		}
		if (!g_job) {
			return a_ui;
		}
		static Recorder recorder;
		recorder.Start(a_ui);
		return recorder;
	}

	void End()
	{
		if (g_job) {
			{
				std::lock_guard l(g_mutex);
				g_job->done = true;
			}
			g_job.reset();
			g_ready.notify_all();
		}
	}

	std::optional<std::vector<Item>> Read()
	{
		auto job = Run({});
		return job ? std::optional(std::move(job->items)) : std::nullopt;
	}

	Result Press(const std::string& a_id, std::optional<float> a_value, std::optional<std::string> a_text)
	{
		auto job = Run({ .press = true, .id = a_id, .value = a_value, .text = std::move(a_text) });
		return job ? job->result : Result::kNoFrame;
	}
}
