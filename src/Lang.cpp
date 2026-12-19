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
				{ "Close (Esc)", "Закрыть (Esc)" },
				{ "not set", "не задана" },
				{ "Lvl", "ур." },
				{ "COLLECTIONS", "КОЛЛЕКЦИИ" },
				{ "Search by name or race...", "Поиск по имени или расе..." },
				{ "The bestiary is empty. Trap a soul in a soul gem (Soul Trap, or a weapon enchanted with it) and the creature or character appears here. Every kind gets one entry; named characters get their own.", "Бестиарий пуст. Поймайте душу в камень душ (заклинанием «Захват души» или зачарованным оружием) — существо или персонаж появится здесь. Каждый вид — одна запись, у именных персонажей — своя." },
				{ "Nothing here matches.", "Ничего не найдено." },
				{ "Pick an entry on the left to see what is known about it and to call it as an exhibit.", "Выберите запись слева, чтобы увидеть, что о ней известно, и вызвать её как экспонат." },
				{ "Record", "Запись" },
				{ "Souls taken", "Поймано душ" },
				{ "day", "день" },
				{ "Last caught", "Последний раз" },
				{ "On display near you.", "Стоит рядом с вами." },
				{ "Dismiss exhibit", "Убрать экспонат" },
				{ "All exhibit places are taken. Dismiss one, or raise the limit in Settings.", "Все места для экспонатов заняты. Уберите один или увеличьте предел в настройках." },
				{ "Calls a ghostly copy of this soul to stand near you. Free, and the gem is not needed. Exhibits never fight; one of each kind.", "Вызывает призрачную копию этой души рядом с вами. Бесплатно, камень не нужен. Экспонаты не сражаются; по одному каждого вида." },
				{ "Bestiary", "Бестиарий" },
				{ "On display", "На виду" },
				{ "Everything you have called into the world. Exhibits come from the bestiary and only stand or follow; an ally comes from a soul gem and fights for you.", "Всё, что вы вызвали в мир. Экспонаты — из бестиария, они только стоят или следуют; союзник — из камня душ и сражается за вас." },
				{ "Nobody is here yet. Open the Bestiary tab, pick an entry and press Summon exhibit.", "Пока никого нет. Откройте вкладку «Бестиарий», выберите запись и нажмите «Вызвать экспонат»." },
				{ "Removes every exhibit, memory and ally at once.", "Убирает сразу всех экспонатов, воспоминания и союзников." },
				{ "Following you", "Следует за вами" },
				{ "Standing still", "Стоит на месте" },
				{ "Stand here", "Стоять здесь" },
				{ "Follow me", "За мной" },
				{ "The exhibit stops and stays frozen where it is.", "Экспонат останавливается и замирает на месте." },
				{ "The exhibit walks after you. It still never fights.", "Экспонат идёт за вами. Сражаться он всё равно не будет." },
				{ "Press the new key now. Esc cancels.", "Нажмите новую клавишу. Esc — отмена." },
				{ "Click, then press the key you want.", "Щёлкните, затем нажмите нужную клавишу." },
				{ "Remove this hotkey. The action stays available from this window.", "Убрать клавишу. Действие останется доступным в этом окне." },
				{ "Click a key cap and press the new key. A removed key means that action has no hotkey.", "Щёлкните по клавише и нажмите новую. Без клавиши действие работает только из этого окна." },
				{ "Open the bestiary", "Открыть бестиарий" },
				{ "Opens this window.", "Открывает это окно." },
				{ "Call the soul from a gem", "Вызвать душу из камня" },
				{ "In the inventory: calls the highlighted named soul gem. Anywhere else: the soul you caught last.", "В инвентаре — душу из выделенного именного камня. В мире — последнюю пойманную душу." },
				{ "Order the exhibit in sight", "Приказ экспонату под прицелом" },
				{ "Look at an exhibit and press: it switches between standing still and following you.", "Наведите прицел на экспонат и нажмите: он переключится между «стоять» и «за мной»." },
				{ "Dismiss everyone", "Убрать всех" },
				{ "What a soul gem calls", "Кого вызывает камень душ" },
				{ "A real copy of the soul that follows you and fights. Its health equals your maximum health; everything else is the soul's own.", "Настоящая копия души, которая следует за вами и сражается. Здоровье равно вашему максимальному, остальное — как у самой души." },
				{ "A frozen ghost of the soul that stands in front of you for a short while. It cannot fight.", "Застывший призрак души, который ненадолго появляется перед вами. Сражаться не может." },
				{ "Ally stays (seconds)", "Союзник остаётся (сек)" },
				{ "After this time the ally returns to its gem.", "По истечении времени союзник возвращается в камень." },
				{ "Rest before next call (seconds)", "Отдых до следующего вызова (сек)" },
				{ "How long the same soul rests after it leaves or falls.", "Сколько душа отдыхает после ухода или гибели." },
				{ "Exhibits at once", "Экспонатов одновременно" },
				{ "How many exhibits can stand around you at the same time. Many actors at once cost frame rate.", "Сколько экспонатов может стоять вокруг вас одновременно. Много актёров сразу снижают FPS." },
				{ "One of each kind. They stand in rings around you, eight per ring.", "По одному каждого вида. Встают кольцами вокруг вас, по восемь в кольце." },
				{ "on display", "на виду" },
				{ "already on display", "уже стоит рядом" },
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
