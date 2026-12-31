#pragma once

// Soul Collector test access: what the plugin sees, and commands, as plain text. For automated tests and bug
// reports; other mods should use SoulCollectorAPI.h. Not a stable interface: fields may be added at any time.
//
//   std::uint32_t SoulCollector_TestState(char* buffer, std::uint32_t size);
//       Writes UTF-8 JSON with a closing zero. Returns the bytes needed, the zero included: when that is more than
//       `size`, nothing useful was written, so call again with a larger buffer. (nullptr, 0) just asks for the size.
//
//   std::uint32_t SoulCollector_TestCommand(const char* command);
//       Queues a command for the main thread. Returns its number, 0 when the command is unknown or malformed.
//       When it has run, state.lastCommand has the same "id" and says how it went. UTF-8, words split by spaces:
//         call <gem name>             the ally of a named gem in the inventory; the gem shatters, as with the hotkey
//         exhibit <bestiary key>      the key is the soul's name
//         order <id> follow|stand|wait|wander|pin|face|aggressive|defensive
//         pose <id> <number>          0 = none, see state.poses
//         dismiss <id>  |  dismiss all
//         open [bestiary|display|hall|arrange|settings]
//         close
//       <id> is a summon's "id" from the state, in hex.
//
// Commands run while the game is paused by a menu too; the list of summons changes only while it is not.
