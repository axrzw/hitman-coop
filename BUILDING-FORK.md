# This fork: games of three or four

axrzw/hitman-coop is JordanRodrigues021/hitman-coop (GPL-3.0) with games of up to four players
(branch `multiplayer`). Everything in BUILDING.md still applies; this file is what differs.

## What's new and where
- `core/src/SocketHub.cpp`: one socket for several sessions (one per guest).
- `core/src/PlayerHub.cpp`: the host runs a session per guest over its own game, which is where
  they meet (one game runs each NPC; kills, alerts, items, pauses, chat reach everyone).
- `core/src/Party.cpp`: what the plugin holds (a plain session for a game of two).
- Protocol stays 19. Our mod says `0.15.0+mp1` (`kMultiTag`); only such guests get the new
  messages (OtherAvatar/OtherPose/OtherInfo). A 0.15.0 guest plays a game of two with the host.
- Plugin: setting "Players when you host" (2/3/4), other players' name tags, the Players list in F2.

## Tests
- `core` tests (123), `tools/gametest/fourplayers.py <nettest>` (a game of four, direct and
  through a relay, 14 checks), and `gametest.py ... multi` in the game (three bots).
- CI (`build.yml`) runs all but the in-game one, and assembles the one-PC test kit
  (artifact `HitmanCoop-TestKit`, `testkit/run-test.bat`).

## Updates from this fork
The mod updates itself from this repo (updates branch, then the latest release), only with an
update.txt signed by this fork's key. Before the first release:
1. On Windows: `powershell -ExecutionPolicy Bypass -File tools\make-update-key.ps1`. It makes the
   key, puts its private half on the clipboard and opens the repo's new-secret page: name it
   `UPDATE_KEY_BLOB`, paste, save. Keep `tools\update-key.blob` as a backup (it is git-ignored).
2. Put the `UpdateKey.h` it wrote into `plugin/Src/`, and set `c_SelfUpdate = true` in `CoopText.h`.
3. The repo must be public for players' games to read it (raw.githubusercontent.com and release
   downloads need no login only then).
4. Release: set `c_ModVersion` (four numbers, e.g. `0.15.0.1`, newer than upstream's 0.15.0),
   write `installer/WHATSNEW.txt` with that version, push a tag `v0.15.0.1`. CI builds, signs,
   makes the release and the updates branch.
