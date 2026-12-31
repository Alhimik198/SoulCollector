# Changelog

## 1.0.0 (not released yet)

### Changed
- Every summoned soul lives on an NPC record of its own, with the original's looks and abilities but none of its packages, scripts, factions and relations. Allies follow and fight instead of going off to sleep.
- Summoned souls are no longer written into the game's save. The plugin keeps them itself and brings them back after loading. Souls from older saves are moved over when the save is loaded.
- Exhibits and hall pieces keep to their spot: nobody can push them. They vanish for a moment while they change pose.
- Followers left far behind come back to you.
- Recipe and motion logging is off by default (`bLogRecipes`, `bLogMotion`).

### Fixed
- Summons of tall and short races had their height applied twice.
- A soul name with broken UTF-8 could make saving the co-save fail.

### Added
- Test access for automated checks (`SoulCollectorTest.h`).
- Licences of the libraries used, and a script that makes the release archive.

## 0.1.0 development (18 to 22 December 2026)

- Soul recipes captured on soul trap and bound to named gems, kept in the co-save.
- Allies from gems: one call per gem, orders, soul link or magicka upkeep, called by hotkey or by throwing the gem.
- Soul Bestiary with its own window, SKSE Menu Framework support, lore pages, English and Russian.
- Exhibits with poses, placing handles and the Hall of Souls.
- API for other menus; EleriumUI uses it.
- Fixed: heap corruption when naming gems (`ExtraDataList` allocated too small), named gems merging into one stack.
