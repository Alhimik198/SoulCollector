# Changelog

## 1.0.0

### Changed
- Every summoned soul lives on an NPC record of its own, with the original's looks and abilities but none of its packages, scripts, factions and relations. Allies follow and fight instead of going off to sleep.
- Summoned souls are no longer written into the game's save. The plugin keeps them itself and brings them back after loading. Souls from older saves are moved over when the save is loaded.
- Exhibits and hall pieces keep to their spot: nobody can push them. They vanish for a moment while they change pose.
- Followers left far behind come back to you.
- The bestiary window and its text grow with the screen resolution.
- "Dismiss all" asks first when an ally is among those leaving.
- Collection and group names are capitalised in English.
- Recipe and motion logging is off by default (`bLogRecipes`, `bLogMotion`).

### Fixed
- Summons of tall and short races had their height applied twice.
- An ally made from an essential character could not die, not even from the deadly blow of the soul link.
- Service abilities of other mods (visual effects and the like) were captured with every soul.
- Renamed items of other mods stopped stacking; now only named gems are kept apart.
- An exhibit posed out of sight could freeze halfway into the pose.
- The pose "Arms crossed" left the arms down: the game accepts that animation but does not show it. "Hands behind back" took its place.
- The game could crash when a summoned soul left the world (dismissed, left behind, fallen, or while loading a save).
- The ghost effect of summoned souls was written into the game's save although the souls are not.
- A save made while an ally filled a quest alias of another mod (Campfire takes allies for followers) could crash the game on loading. Such an alias is now saved as empty.
- Draugr and other creatures with gear came without their armour and weapons.
- The ghost effect missed armour whose model was still loading.
- A soul could stay frozen in the next loaded game when a reference got the ID of a posed exhibit.
- A damaged co-save could crash the game while loading.
- Calling one of two gems with the same soul released both.
- The arranging handles could read an exhibit that was just being removed.
- Setting a hotkey in SKSE Menu Framework picked up keys typed in other programs.
- A soul name with broken UTF-8 could make saving the co-save fail.

### Added
- Commands for The Elder Python Scrolls ([SPF_BRIDGE.md](SPF_BRIDGE.md)).
- Window size slider in Settings.
- "Empty the hall" on the Hall of Souls tab.
- The source is open: GPL-3.0-or-later.
- Licences of the libraries used, and a script that makes the release archive.

## 0.1.0 development (18 to 22 December 2026)

- Soul recipes captured on soul trap and bound to named gems, kept in the co-save.
- Allies from gems: one call per gem, orders, soul link or magicka upkeep, called by hotkey or by throwing the gem.
- Soul Bestiary with its own window, SKSE Menu Framework support, lore pages, English and Russian.
- Exhibits with poses, placing handles and the Hall of Souls.
- API for other menus; EleriumUI uses it.
- Fixed: heap corruption when naming gems (`ExtraDataList` allocated too small), named gems merging into one stack.
