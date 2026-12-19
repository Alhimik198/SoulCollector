#include "PCH.h"
#include "Lang.h"

namespace SoulCollector::Lang
{
	namespace
	{
		std::atomic<bool> g_russian{ false };

		const std::unordered_map<std::string_view, const char*>& Russian()
		{
			static const std::unordered_map<std::string_view, const char*> map{
				{ "Soul Bestiary", "Бестиарий душ" },
				{ "New bestiary entry", "Новая запись в бестиарии" },
				{ "All", "Все" },
				{ "animals", "Животные" },
				{ "predators", "Хищники" },
				{ "undead", "Нежить" },
				{ "daedra", "Даэдра" },
				{ "dragons", "Драконы" },
				{ "dwarven", "Двемерские механизмы" },
				{ "people", "Люди" },
				{ "unique", "Уникальные" },
				{ "other", "Прочее" },
				{ "vampires", "Вампиры" },
				{ "bandits", "Бандиты" },
				{ "forsworn", "Изгои" },
				{ "thalmor", "Талмор" },
				{ "necromancers", "Некроманты" },
				{ "warlocks", "Колдуны" },
				{ "silverhand", "Серебряная Рука" },
				{ "imperials", "Имперский легион" },
				{ "stormcloaks", "Братья Бури" },
				{ "guards", "Стража" },
				{ "townsfolk", "Горожане" },
				{ "Search", "Поиск" },
				{ "Race", "Раса" },
				{ "Level", "Уровень" },
				{ "Type", "Тип" },
				{ "Character", "Персонаж" },
				{ "Creature", "Существо" },
				{ "Unique", "Уникальный" },
				{ "Caught", "Поймано" },
				{ "First caught", "Впервые пойман" },
				{ "Where", "Где" },
				{ "Day", "День" },
				{ "Summon exhibit", "Вызвать экспонат" },
				{ "Exhibits", "Экспонаты" },
				{ "Stand", "Стоять" },
				{ "Follow", "За мной" },
				{ "Dismiss", "Убрать" },
				{ "Dismiss all", "Убрать всех" },
				{ "Ally", "Союзник" },
				{ "Exhibit", "Экспонат" },
				{ "Memory", "Воспоминание" },
				{ "No souls caught yet.", "Ещё не поймано ни одной души." },
				{ "Select an entry.", "Выберите запись." },
				{ "Settings", "Настройки" },
				{ "Hotkeys", "Горячие клавиши" },
				{ "Open bestiary", "Открыть бестиарий" },
				{ "Call soul from gem", "Вызвать душу из камня" },
				{ "Order exhibit in sight", "Приказ экспонату под прицелом" },
				{ "Dismiss all summons", "Убрать всех призванных" },
				{ "Press a key...", "Нажмите клавишу..." },
				{ "none", "нет" },
				{ "Set", "Задать" },
				{ "Clear", "Сбросить" },
				{ "Gem mode", "Режим камня" },
				{ "Spectral ally", "Призрачный союзник" },
				{ "Memory projection", "Проекция-воспоминание" },
				{ "Max exhibits", "Макс. экспонатов" },
				{ "Ally duration (s)", "Время союзника (с)" },
				{ "Ally cooldown (s)", "Перезарядка союзника (с)" },
				{ "Language", "Язык" },
				{ "Saved to SoulCollector.ini", "Сохранено в SoulCollector.ini" },
				{ "Close", "Закрыть" },
				{ "Exhibit limit reached.", "Достигнут предел экспонатов." },
				{ "This soul's form is lost (its mod is not loaded).", "Облик души утерян (мод не загружен)." },
				{ "You carry no captured souls.", "У вас нет камней с пойманными душами." },
				{ "returns to the gem.", "возвращается в камень." },
				{ "is resting", "отдыхает" },
				{ "Following", "Следует" },
				{ "Standing", "Стоит" },
				{ "entries", "записей" },
			};
			return map;
		}
	}

	const char* T(const char* a_english)
	{
		if (!g_russian.load(std::memory_order_relaxed) || !a_english) {
			return a_english;
		}
		const auto& map = Russian();
		auto it = map.find(a_english);
		return it != map.end() ? it->second : a_english;
	}

	void SetLanguage(std::string_view a_code)
	{
		g_russian = a_code == "ru" || a_code == "RU" || a_code == "russian";
	}

	bool IsRussian()
	{
		return g_russian.load();
	}
}
