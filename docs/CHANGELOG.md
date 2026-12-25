# Changelog — Soul Collector

Все значимые изменения проекта фиксируются в этом файле.

## [Не выпущено / Аудит] — 2026-12-18
### Проведён полный аудит
- Выполнен аудит исходного кода, конфигурации, задеплоенного `SoulCollector.dll`, косейва `Save76` и донорских проектов. Результаты зафиксированы в [AUDIT_REPORT.md](file:///D:/SKSE_dev/SoulCollector/docs/AUDIT_REPORT.md).
- Подтверждена корневая причина зависания/вылета `18.12.2026 15:15:39`: недоаллокация `new RE::ExtraDataList()` (`0x0C` байт вместо `0x20` в мульти-рантайм `CommonLibSSE-NG` сборке), приводящая к перезаписи `BSReadWriteLock` соседних объектов и вечному спин-локу в `ImmersiveEquipmentDisplays.dll` (`SkyrimSE.exe+0xCC9113`).
- Выявлены критические и высокие дефекты: неверный FormID `PlayerFaction` (`0x0001DB1` → `0x00000DB1`), отсутствие защиты от запекания живой проекции в сейв, отсутствие `ExtraGhost` и фильтра проекции в `SoulsTrapped`, поломка многоразовых камней душ, гонки фоновых `std::thread`, перезапись лога в `SKSE::Init`, неполная десериализация JSON и устаревший деплойный `SoulCollector.ini`.
- Создана документация проекта: [README.md](file:///D:/SKSE_dev/SoulCollector/README.md), [ARCHITECTURE.md](file:///D:/SKSE_dev/SoulCollector/docs/ARCHITECTURE.md), [AUDIT_REPORT.md](file:///D:/SKSE_dev/SoulCollector/docs/AUDIT_REPORT.md). Изменения в C++-код на данном этапе не вносились.

## История разработки (Git)

### `7f503da` — Stage 3: memory projection (2026-12-18)
- Добавлен модуль [Projection](file:///D:/SKSE_dev/SoulCollector/src/Projection.cpp) и секция `[Projection]` в [SoulCollector.ini](file:///D:/SKSE_dev/SoulCollector/config/SoulCollector.ini) (`iHotkey = 37`, `fDuration`, `fDistance`, `sShader`, `sGemNameFormat`).
- Добавлен перехват клавиатуры (`InputSink`), выбор выделенного камня в `InventoryMenu` или последнего захваченного камня в мире, спавн призрачной копии и одевание снятой экипировки.

### `45a62b4` — Skip constant-effect spells added at runtime (2026-12-18)
- В `SoulRecipe::Capture` добавлена фильтрация заклинаний по `CastingType::kConstantEffect` наряду с `SpellType::kAbility`.

### `32619ae` — Derive creature soul level from actor level (2026-12-18)
- Добавлен `CreatureSoulLevel()` для расчёта размера души существ по GMST (`iPetty..iGrandSoulActorLevel`), когда `Actor::GetSoulSize()` возвращает `kNone`.

### `6dd52b4` — Bind to the filled gem that is already in the inventory (2026-12-18)
- Переработан `SoulStore::Bind`: отказ от диффа до/после; привязка к уже заполненному камню в инвентаре в два прохода (точное совпадение уровня/чёрного камня → любой заполненный).

### `0d63827` — Find the filled gem by watching what changes after the soul trap (2026-12-18)
- Экспериментальная логика отслеживания изменений инвентаря после события `SoulsTrapped`.

### `41e82d5` — Bind soul recipes to gems and keep them in the co-save (2026-12-18)
- Реализован `SoulStore`: именование камней через `ExtraTextDisplayData`, разделение стаков, отслеживание расхода через `TESContainerChangedEvent`, сериализация в SKSE косейв (`'SCOL'`/`'RCPS'`).

### `dae5232` — Soul Collector: project skeleton and soul recipe capture (2026-12-18)
- Создана структура проекта, CMake + `CommonLibSSE-NG` (`SE+AE`), `Config`, `SoulRecipe::Capture` и базовый слушатель `SoulsTrapped::Event`.
