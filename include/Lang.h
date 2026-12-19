#pragma once

namespace SoulCollector::Lang
{
	// UI text: English is the source and the default; Russian when sLanguage = ru.
	const char* T(const char* a_english);
	void        SetLanguage(std::string_view a_code);
	[[nodiscard]] bool IsRussian();
}
