# Мост к The Elder Python Scrolls (SPF)

Команды, которыми скрипт или тестировщик видит Soul Collector и управляет им без мыши и клавиатуры. Без SPF ничего из этого не работает и ничего не меняет.

- На `kDataLoaded` мод просит интерфейс SPF и регистрирует команды под именем `SoulCollector`. В логе: *The Elder Python Scrolls found, 13 of 13 commands registered*.
- Вызов: `spf.plugins.invoke_plugin_command("SoulCollector", "state", {})`.
- Код: `src/SpfBridge.cpp`, чтение и нажатие кнопок окна: `src/UI/WindowScript.cpp`. `include/SpfPluginApi.h` — заголовок SPF без изменений.

Ошибка: `{"code": "...", "error": "code: text"}`. Коды: `bad_args`, `not_in_game`, `timeout` (ничего не сделано), `no_answer` (началось, но не закончилось), `failed`, `no_such`, `wrong_kind`, `not_called`, `not_pinned`, `not_loaded`, `window_closed`, `cannot_open`, `disabled`, `not_available`. Если ответ не помещается в 64 КБ, списки укорачиваются и ставится `cut`.

| Команда | Аргументы | Что делает |
|---|---|---|
| `state` | | `summons`, `gems` (в сумке), `gems_elsewhere`, `bestiary`, `poses`, `window`, `settings`, `player` |
| `window` | `open?`, `tab?` | открыть, закрыть, выбрать вкладку: `bestiary`, `display`, `hall`, `arrange`, `settings` |
| `ui` | `filter?`, `texts?` | всё, что показывает открытая вкладка: `kind`, `id`, `text`, `enabled`, `active`, `value`, место на экране |
| `press` | `id`, `value?`, `text?` | нажать кнопку, карточку, вкладку; передвинуть ползунок (`value`); заполнить поле (`text`) |
| `pointer` | `action?` (`move`, `click`, `drag`, `release`), `x`, `y`, `to_x?`, `to_y?` | мышь только для собственного окна и ручек расстановки, координаты от 0 до 1 |
| `call_ally` | `gem?` | вызвать союзника из камня; без имени — последняя душа в сумке |
| `exhibit` | `key` | вызвать экспонат, `key` из `bestiary` |
| `order` | `id`, `do` | союзник: `follow`, `wait`, `aggressive`, `defensive`; экспонат: `follow`, `stand`; зал: `stand`, `wander` |
| `pose` | `id`, `pose` | поза по номеру из `poses`, 0 — без позы |
| `pin` | `id` | закрепить в Зале душ |
| `arrange` | `id`, `x?`, `y?`, `z?`, `yaw?` (градусы), `face?`, `handles?` | поставить, повернуть, показать ручки; `handles: false` убирает их |
| `dismiss` | `id` или `all: true` и/или `hall: true` | отпустить одного, всех кроме зала, весь зал |
| `set` | настройка и значение (`ui_scale` 0.5–3 — размер окна), `save?` | поменять настройку до выхода из игры; `save: true` записывает в INI |

- **`id` призванного меняется**, когда он засыпает (игрок ушёл) и просыпается. Берите свежий из `state`.
- `awake` — актёр есть в мире, `loaded` — у него есть модель, `hidden` — скрыт на время смены позы, `frozen` — застыл в позе.
- `own_package` — единственный пакет записи: следование `0x0010ACD1`, стоять `0x0004D364`, бродить `0x0010F587` / `0x0010F7A5`. `package` — что игра выполняет сейчас; `0xFF...` — временный пакет самого движка (бой, толчок).
- `press` вызывает то же действие, что и щелчок, но не проверяет, попадает ли мышь по кнопке. Для этого есть `pointer`.
- `pointer` держит указатель ещё 10 секунд после последнего шага. Места ручек — `window.arranging.handles`.
- `set` без `save` файл не трогает, но любое изменение на вкладке настроек сохраняет все настройки, показанные в окне.
