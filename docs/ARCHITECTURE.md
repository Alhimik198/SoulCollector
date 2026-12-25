# Архитектура Soul Collector

Нативный SKSE-плагин (`C++23`, `CommonLibSSE-NG`), не требующий `.esp`/`.esl` файлов и Papyrus-скриптов. Собирается в единую DLL для `Skyrim SE 1.5.97` и `Skyrim AE 1.6.x` ([CMakeLists.txt](file:///D:/SKSE_dev/SoulCollector/CMakeLists.txt)).

---

## Модули

| Модуль | Файлы | Ответственность |
|---|---|---|
| **Entry & Events** | [src/main.cpp](file:///D:/SKSE_dev/SoulCollector/src/main.cpp) | Регистрация логера, подписка на `SoulsTrapped::Event`, `TESContainerChangedEvent`, `InputEvent*` и SKSE Serialization (`'SCOL'`). |
| **Config** | [include/Config.h](file:///D:/SKSE_dev/SoulCollector/include/Config.h), [src/Config.cpp](file:///D:/SKSE_dev/SoulCollector/src/Config.cpp) | Чтение `SoulCollector.ini` рядом с DLL через `GetPrivateProfile*`. |
| **Recipe** | [include/Recipe.h](file:///D:/SKSE_dev/SoulCollector/include/Recipe.h), [src/Recipe.cpp](file:///D:/SKSE_dev/SoulCollector/src/Recipe.cpp) | Портативный снимок захваченного актёра (`FormKey`, внешность/экипировка, характеристики, заклинания, перки, контекст места/времени) и сериализация в JSON. |
| **SoulStore** | [include/SoulStore.h](file:///D:/SKSE_dev/SoulCollector/include/SoulStore.h), [src/SoulStore.cpp](file:///D:/SKSE_dev/SoulCollector/src/SoulStore.cpp) | Хранилище рецептов (потокобезопасное через `mutex_`), привязка рецепта к заполненному камню душ через `RE::ExtraTextDisplayData`, удаление рецепта при расходе камня, запись/чтение косейва `'SCOL'`/`'RCPS'`. |
| **Projection** | [include/Projection.h](file:///D:/SKSE_dev/SoulCollector/include/Projection.h), [src/Projection.cpp](file:///D:/SKSE_dev/SoulCollector/src/Projection.cpp) | Спавн призрачной пассивной копии по хоткею (`PlaceObjectAtMe`, `GhostFXShader`, экипировка через `Dress`) и удаление по таймеру/при сбросе. |

---

## Потоки выполнения и события

1. **Захват души (`SoulsTrapped::Event`):**
   - `SoulTrapSink::ProcessEvent` фильтрует события (`trapper == player`) и вызывает `SoulRecipe::Capture(target)`.
   - `SoulStore::OnSoulTrapped` переносит привязку в главный поток через `SKSE::GetTaskInterface()->AddTask` (`SoulStore::Bind`).
2. **Привязка к камню душ (`SoulStore::Bind` / `NameGem`):**
   - Ищет подходящий безымянный заполненный камень в `player->GetInventoryChanges()->entryList` (включая `ExtraSoul` и заполненные базовые `TESSoulGem`).
   - Присваивает уникальное имя (`ExtraTextDisplayData`), разделяя стак при `count > 1` (чтобы камень не стаковался с обычными камнями), и сохраняет связь `gemName -> SoulRecipe`.
3. **Расход камня (`TESContainerChangedEvent`):**
   - `GemChangeSink` отслеживает уход/появление `FormType::SoulGem` у игрока (`0x14`) и ставит задачу в `AddTask` для сверки `PlayerGemNames()` с `recipes_`. Если предмет исчез с `newContainer == 0` и без `reference` (`consumed`), рецепт освобождается.
4. **Проекция памяти (`InputEvent*` → `Projection::Show`):**
   - При нажатии клавиши `projectionKey` (по умолчанию `0x25` / `DIK_K`): если открыт ванильный `InventoryMenu`, берётся выделенный предмет и его `SoulRecipe` по имени; иначе берётся последний пойманный камень в инвентаре (`LastInInventory()`).
   - Вызывается `PlaceObjectAtMe`, выставляется масштаб, отключается AI и активация; через фоновый `std::thread` в `AddTask` откладываются экипировка (`Dress`), наложение шейдера и последующее удаление (`Clear()`).
5. **Сохранение (`'SCOL'` / `'RCPS'` v1):**
   - В SKSE косейв пишется JSON-словарь `{ "Имя камня": SoulRecipe }`. На `OnRevert` проекция очищается, а `SoulStore` сбрасывается.

---

## Известные архитектурные ограничения и дефекты

Подробный разбор всех подтверждённых дефектов приведён в [AUDIT_REPORT.md](file:///D:/SKSE_dev/SoulCollector/docs/AUDIT_REPORT.md). Ключевые риски текущей архитектуры:
- **Порча кучи `RE::ExtraDataList` (`C1`):** в мульти-рантайм сборке `CommonLibSSE-NG` (`SE+AE`) `new RE::ExtraDataList()` выделяет `0x0C` байт вместо `0x20` (`AE 1.6.629+`) / `0x18` (`SE`), что ведёт к переполнению кучи и зависаниям в `BSReadWriteLock`.
- **Ключ по имени предмета вместо `ExtraUniqueID`:** при смене формата имени или дублях имён ключ становится хрупким; у многоразовых камней (`Звезда Азуры`) имя при разрядке не сбрасывается (`H2`).
- **Жизненный цикл временного актора и потоки (`C2`, `C3`, `H1`):** несохранение `current_` при сохранении игры, неверный FormID `PlayerFaction` (`0x0001DB1` вместо `0x00000DB1`), отсутствие `ExtraGhost` и отсоединяемые `std::thread` в `Projection.cpp`.
- **Отсутствие интеграции с `EleriumUI` и несохранение внешности `FF`-NPC (`H6`, `M7`).**
