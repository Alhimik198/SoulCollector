# Soul Collector (`SoulCollector`)

SKSE-плагин для Skyrim SE (`1.5.97`) и AE (`1.6.x`) без `.esp` и Papyrus-скриптов: сохраняет «снимок души» при захвате, именует камень душ и позволяет вызвать призрачную проекцию памяти захваченного существа или NPC.

> [!CAUTION]
> **Текущая сборка v0.1.0 (`7f503da`) содержит подтверждённый критический баг порчи кучи (`C1`)** при создании `RE::ExtraDataList` в мульти-рантайм режиме `CommonLibSSE-NG`, а также ряд высоких и средних дефектов (`C2–C3`, `H1–H6`). Не используйте текущую DLL в постоянном прохождении до внесения исправлений. Подробности и варианты решения — в [отчёте аудита](file:///D:/SKSE_dev/SoulCollector/docs/AUDIT_REPORT.md).

## Статус этапов

- **Stage 1 (Capture):** снимок характеристик, заклинаний, перков, экипировки и места/времени захвата (`SoulRecipe`).
- **Stage 2 (SoulStore & Co-save):** именование заполненных камней душ (`ExtraTextDisplayData`) и хранение рецептов в SKSE косейве (`'SCOL'` / `'RCPS'`).
- **Stage 3 (Memory Projection — прототип):** вызов призрачной копии по клавише `K` (`iHotkey = 37`).
- **Stage 4 (Spectral Ally — запланировано):** секция `[Ally]` присутствует в конфиге, боевой призыв ещё не реализован.

## Сборка

Требования: Visual Studio 2022 (`MSVC 14.44`), CMake ≥ 3.23, `vcpkg` (`x64-windows-static`: `spdlog`, `nlohmann-json`), локальный `CommonLibSSE-NG` (`../donors/CommonLibSSE-NG-alandtse`).

```bat
build.bat
```

Для чистой пересборки:

```bat
build.bat clean
```

Переменные окружения `SC_DEPLOY_DIR` и `SC_DEPLOY_DIR_AE` (значение `none` отключает деплой) управляют копированием `SoulCollector.dll` и стартового `SoulCollector.ini`.

## Документация

- [AUDIT_REPORT.md](file:///D:/SKSE_dev/SoulCollector/docs/AUDIT_REPORT.md) — полный аудит кода, разбор бага `18.12.2026`, концепции и решений донорских модов
- [ARCHITECTURE.md](file:///D:/SKSE_dev/SoulCollector/docs/ARCHITECTURE.md) — устройство модулей, событий и сериализации
- [CHANGELOG.md](file:///D:/SKSE_dev/SoulCollector/docs/CHANGELOG.md) — история изменений
