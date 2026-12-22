# Brief: Soul Bestiary tab in EleriumUI's inventory

This is a task for the agent working on EleriumUI (D:\SKSE_dev\EleriumUI). Soul Collector (D:\SKSE_dev\SoulCollector) exposes a header-only API. EleriumUI should show the bestiary as an extra tab in its inventory UI, but only when Soul Collector is installed.

## What to do

1. Copy `D:\SKSE_dev\SoulCollector\include\SoulCollectorAPI.h` into EleriumUI, for example `include/API/SoulCollectorAPI.h`. It has no link dependency.
2. After `kPostLoad` (or lazily on first inventory open), call `SoulCollectorAPI::Get()`.
   - `nullptr` means Soul Collector is not installed, or it is older than API version 1. In that case show no tab and keep no other trace.
3. When the API is present, add a "Soul Bestiary" tab to the inventory UI.
   - The UI is bilingual with English as the main language. For collection names use `GetCollectionLabel(id)`, which already returns the localized text.
   - **List:** `GetEntryCount()` / `GetEntry(i, &info)`. Entries come in discovery order. Group or filter them by `info.category`; the ids are animals, predators, undead, daedra, dragons, dwarven, people, other. "Unique" is not a category: it is the `info.unique` flag. For people, `info.group` holds the faction group: bandits, thalmor, guards, townsfolk, and so on.
   - **Card:** name, race, level, NPC or creature, unique, number caught (`count`), first caught (`firstDay`, in game days), and where (`location`).
   - **Button "Summon exhibit":** `SummonExhibit(info.key)`. The call is queued to the main thread. If the exhibit limit is reached, Soul Collector shows its own notification.
   - **Button "Dismiss all":** `DismissAll()`. Show the active count with `GetActiveSummonCount()` (exhibits pinned in the Hall of Souls are not counted: they stay). Ask for confirmation first: allies leave for good. Their soul gems already shattered when they were called, so do not mention gems breaking on dismissal.
   - Optionally, a "Open full bestiary" button: `OpenBestiary()` opens Soul Collector's own window, or its SKSE Menu Framework window when that framework is installed.
4. **Live updates:** `AddNewEntryListener(cb, user)`. It is called on the main thread when a new species or character enters the bestiary. Use it to mark the tab dirty, show a badge, or refresh the list.

## Notes

- All API functions are safe to call from the UI or render thread. Calls that change the world are queued by Soul Collector.
- There is one entry per soul name: every wolf is one "Wolf" entry with a count, and named characters get their own entry.
- Do not rely on `EntryInfo` buffer sizes beyond those in the header. Check `Interface::version` before using functions added in later versions.
