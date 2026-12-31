#pragma once

#include "UI/Ui.h"

// Lets a script read what the bestiary window shows and press what is in it. Both hosts draw through Begin(): it hands
// back their own widgets as they are, unless a script asked for something.
namespace SoulCollector::UI::WindowScript
{
	struct Item
	{
		std::string          id;     // the same from frame to frame: the row, then the label
		std::string          kind;   // button, card, radio, check, slider, input, tab, text
		std::string          text;
		bool                 enabled{ true };
		bool                 active{ false };
		std::optional<float> value;
		bool                 hasRect{ false };
		std::array<float, 4> rect{};  // x, y (middle), w, h as shares of the screen
	};

	// The thread that draws.
	Ui&  Begin(Ui& a_ui);
	void End();

	// Any thread but the one that draws; both wait for a frame. nullopt / kNoFrame: the window was not drawn in time.
	std::optional<std::vector<Item>> Read();

	enum class Result
	{
		kDone,
		kNoFrame,
		kNoSuch,
		kDisabled,
	};
	// a_id: an Item's id. a_value: for a slider. a_text: for an input field.
	Result Press(const std::string& a_id, std::optional<float> a_value, std::optional<std::string> a_text);
}
