# Architecture

A C++23 SKSE plugin on CommonLibSSE-NG (alandtse). One DLL for SE 1.5.97 and AE 1.6.x: no ESP, no Papyrus.

## Modules

| Module | Files | Job |
|---|---|---|
| Entry | `src/main.cpp` | Log, event sinks (soul trapped, gems leaving the inventory, keys), per-frame tick on the player's update, SKSE messages, co-save callbacks. |
| Config | `Config.*` | `SoulCollector.ini` next to the DLL. |
| Recipe | `Recipe.*` | `SoulRecipe`: everything needed to bring a soul back. Forms are kept as `Plugin.esp\|00ABCD`, so load order may change. |
| SoulStore | `SoulStore.*` | Names gems and binds recipes to them; the gem's name is the key. |
| Bestiary | `Bestiary.*`, `Lore.*` | One entry per soul name; lore pages from `SoulCollector/Lore/*.json`. |
| SoulBody | `SoulBody.*` | The clean NPC record a summon lives on. |
| Summons | `Summons.*` | Allies, exhibits, hall pieces, memories: placing, orders, poses, upkeep, sleep and waking. |
| UI | `UI/BestiaryView.cpp` | The window's content, drawn through the `Ui` interface by two hosts: our overlay (`OverlayHost`, vendored Dear ImGui as `SCImGui`) and SKSE Menu Framework (`MenuFrameworkHost`). |
| API | `SoulCollectorAPI.h`, `API.cpp` | Versioned interface for other menus (EleriumUI). |
| Scripts | `SpfBridge.*`, `UI/WindowScript.*` | Commands for The Elder Python Scrolls ([SPF_BRIDGE.md](SPF_BRIDGE.md)); reads and presses the window's widgets by wrapping `Ui`. |

## The record of a summon (SoulBody)

A copy placed on the original's NPC record lives the original's life: its schedule packages replaced ours within a second and allies went to bed. So each summon gets a record of its own:

1. The form factory creates a `TESNPC`; the engine's `TESNPC::Copy` fills it from the face record.
2. Packages, factions, override lists, crime faction, death item, template and the essential, protected, unique and respawn flags are removed. Scripts and relations are not copied by the engine at all.
3. Class, combat style, voice, weight and race are set as they were captured, then the player faction and exactly one package.
4. Service abilities that mods hand out to every NPC record at start (visual effects, physics) are dropped: `SoulRecipe::OwnSpell`.
5. `SetTemporary` keeps the record out of the save.

**Face.** `TESNPC::Copy` sets `faceNPC` to the source, and the engine finds the head file by following `faceNPC` to its root (SE id 24222, AE id 24726). Generated bandits work the same way, so face mods apply.

**Packages.** An order swaps the record's only package (follow, stay or sandbox, all from Skyrim.esm), so there is nothing to push it out. Combat stays the game's own.

Records are reused by later summons of the same soul and forgotten when a game is unloaded.

## Sleep, saves and loading

Actors are temporary forms and never enter the game's save. The co-save has the recipe, orders, wounds, elapsed time and place.

- A soul that stays somewhere falls asleep when the player leaves: the actor is removed, its `Slot` remains. It wakes when its place is loaded again.
- Followers are brought back to the player when they lose their 3D or fall far behind.
- Every actor leaves through `Summons::Leave`: hidden, then disabled, and deleted by `TickLeaving` only when it has neither 3D nor an AI process. `Actor::Disable` merely queues a task. Before a load `ClearWorld` does the same work at once and frees the IDs.
- Actors and records get the form flag `0x4000` and lose their save changes (`SoulBody::KeepOutOfSave`), but stay in the table of all forms. The engine's `SetTemporary` removes them from it, and disabling an actor that cannot be found by ID crashes: its new movement controller has no actor. In return `SetFormIDHook` takes an actor out of the table when the game destroys it (form ID 0); otherwise the table keeps a pointer to freed memory and the next load crashes.
- After loading, all summons start asleep and wake one at a time.
- Saves made before 1.0 hold real actors: `OnGameLoaded` takes their place over and deletes them.

## Statuettes

A posed exhibit is hidden, sinks to the floor if it is new, takes the pose with its AI on (an actor without AI does not animate), then its animation time stops and its AI goes off. Every frame the same pose is written again, because body physics mods keep moving the bones, and `Hold` keeps it on its spot with its character controller switched off.

## Co-save (`SCOL`)

| Record | Version | Content |
|---|---|---|
| `RCPS` | 2 | gem name → recipe, bind order |
| `BSTY` | 1 | bestiary entries |
| `SUMN` | 4 | summons; 2 and 3 are still read |

## Hooks

| Target | Why |
|---|---|
| `PlayerCharacter` vtable 0xAD | per-frame tick |
| `Character` vtable 0x7D (`UpdateAnimation`) | statuettes get no animation time |
| `ExtraTextDisplayData` vtable 0x02 | named gems of different souls no longer stack (the game says all names are equal); other items are left to the game |
| `Renderer::End` + 0x9 | our window |

## Pitfalls

- `new RE::ExtraDataList` allocates too little in the cross-runtime build: use `NewExtraList()` in `SoulStore.cpp`.
- `TESContainerChangedEvent::reference` holds a form ID, not a handle.
- `GetScale()` includes the height of the NPC record.
