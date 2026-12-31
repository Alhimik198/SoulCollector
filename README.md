# Soul Collector

An SKSE plugin for Skyrim SE 1.5.97 and AE 1.6.x (one DLL). No ESP, no scripts.

Tested in the game on 1.6.1170. 1.5.97 is supported, but its addresses were only checked in code; the plugin has not been run on it yet.

When you trap a soul, the gem remembers whose it was. The gem gets a name, the soul gets a page in your bestiary, and both can bring it back.

*[По-русски ниже](#по-русски)*

## What it does

- **Named soul gems.** A trapped soul names its gem, for example "Black Soul Gem (Hulda)". Named gems do not stack with others.
- **Allies.** A named gem calls its soul once, as an ally that fights for you with its own health, skills, spells and gear. The gem shatters at the call; when the ally leaves, it is gone for good.
  - Press **K** with the gem highlighted in the inventory, or anywhere else for the newest soul you carry.
  - Or just throw the gem out of the inventory: the ally rises where it lands and replaces the one already with you.
  - The ally is kept here by a soul link (you share the damage it takes) or by your magicka. You choose in Settings.
- **Soul Bestiary.** Press **B**. Every kind of creature and every named character you caught, with collections, stats and lore.
- **Exhibits.** Free ghostly copies from the bestiary. They never fight. Pose them, move and turn them with handles, or let them follow you.
- **Hall of Souls.** Pin exhibits in place, in your home or anywhere, standing or wandering. They are there when you come back.

The interface is English by default; Russian is in Settings. The window follows your screen resolution, its size can be changed in Settings. All settings are in the bestiary window and in `SKSE/Plugins/SoulCollector.ini`.

## Requirements

SKSE64 and Address Library for SKSE Plugins. Optional: SKSE Menu Framework (adds a menu section and an alternative window), EleriumUI (adds a bestiary tab).

## Good to know

- Summoned souls are never written into the game's save. The plugin keeps them in its own SKSE co-save and brings them back after loading.
- The original characters are not touched: a summon lives on a record of its own.
- Named gems of different souls never stack with each other. Other items are not affected.
- RaceMenu can rarely crash the game while it morphs an NPC's body or armour (`skee64.dll` in the crash log). This happens to ordinary NPCs too, but every summoned human is one more NPC to morph.
- To uninstall: save, leave the game and remove the files. Nobody has to be dismissed first: no summoned soul is in the save. Soul gems stay in your bags with their names; the bestiary and the Hall of Souls are gone after the next save without the plugin.
- If you used a version before 1.0, load and save once with 1.0 before you uninstall: old versions kept exhibits in the save itself, 1.0 takes them out.

## Building

Visual Studio 2022 (MSVC 14.44), CMake 3.23+, vcpkg (`x64-windows-static`: spdlog, nlohmann-json), [CommonLibSSE-NG](https://github.com/alandtse/CommonLibVR) v16.12.0 (commit `7c27a75`) in `../donors/CommonLibSSE-NG-alandtse`, or wherever `COMMONLIB_SSE_FOLDER` points.

```bat
build.bat
```

`SC_DEPLOY_DIR` (SE) and `SC_DEPLOY_DIR_AE` name the `SKSE\Plugins` folders to copy the result to; `none` means do not copy. `tools\package.ps1` collects a test build, `tools\package.ps1 -Release` makes the archive.

- [Architecture](docs/ARCHITECTURE.md)
- [Changelog](docs/CHANGELOG.md)
- [Commands for The Elder Python Scrolls](docs/SPF_BRIDGE.md)
- [EleriumUI integration](docs/ELERIUM_INTEGRATION.md)
- [Third-party licences](licenses/README.md)

## Licence

GNU General Public License, version 3 or later ([LICENSE](LICENSE)), with the same modding and linking exceptions as CommonLibSSE-NG ([text](licenses/CommonLibSSE-NG-EXCEPTIONS.md)). Source: https://github.com/Alhimik198/SoulCollector

---

## По-русски

SKSE-плагин для Skyrim SE 1.5.97 и AE 1.6.x: одна DLL, без ESP и скриптов.

В игре проверен на 1.6.1170. Версия 1.5.97 поддерживается, но адреса для неё сверены только по коду, в игре на ней плагин ещё не запускали.

Захваченная душа помнит, чьей она была: камень получает имя, а душа страницу в бестиарии.

- **Именные камни.** Например, «Чёрный камень душ (Хульда)». С другими камнями они не складываются.
- **Союзники.** Именной камень один раз вызывает союзника с его собственным здоровьем, навыками, заклинаниями и вещами. Камень разбивается при вызове. Когда союзник уходит, это навсегда.
  - Клавиша **K** на выделенном камне в инвентаре, а вне инвентаря вызывается последняя пойманная душа.
  - Или просто выбросьте камень: союзник появится там, где он упал, и заменит прежнего.
  - Союзника держит связь душ (вы делите полученный им урон) или ваша магия, на выбор.
- **Бестиарий душ.** Клавиша **B**: все пойманные виды и именные персонажи.
- **Экспонаты.** Бесплатные призрачные копии. Не сражаются; им можно задать позу, переставить их или вести за собой.
- **Зал душ.** Экспонаты, закреплённые на месте: стоят или бродят и ждут вашего возвращения.

По умолчанию интерфейс английский, русский включается в настройках окна бестиария.

RaceMenu изредка роняет игру, когда меняет форму тела или брони персонажа (в журнале вылета виден `skee64.dll`). Так бывает и с обычными персонажами, но каждый призванный человек добавляет ему ещё одного.

Исходный код открыт: GPL-3.0 или новее, с исключениями для модов, как у CommonLibSSE-NG. https://github.com/Alhimik198/SoulCollector

Призванные не попадают в сохранение игры: плагин хранит их в своём файле SKSE и возвращает после загрузки. Чтобы удалить мод, сохранитесь, выйдите из игры и уберите файлы. Отпускать никого не нужно. Камни душ останутся с именами, а бестиарий и Зал душ исчезнут после первого сохранения без плагина. Если вы играли с версией до 1.0, сначала один раз загрузитесь и сохранитесь с 1.0: старые версии держали экспонаты в самом сохранении.
