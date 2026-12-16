# Audio & input verify-by-ear / by-hand checklist (Phase 5)

The automated gate (7 suites, 13,900 checks) covers logic, geometry, config
persistence and scene flow. The items below need human ears / hands and cannot
be checked headlessly. Run them from `.build\cmake` with the Steam data dir
(default) or `--data-dir <path>`.

## Tools

| What | Command |
|---|---|
| The game (menus + play) | `w3d_app.exe [--data-dir PATH]` |
| Every 1992 SFX in order | `w3d_tool_sfx_all.exe [gamedir]` |
| All SFX as WAV + soundboard site | `w3d_tool_sfx_dump.exe [gamedir] [outdir]` |

## Ears checklist

1. **Menu music** — on the Title / episode-select / level-intro screens the
   intro theme plays (1992 `StartCPMusic(INTROSONG)` stand-in). It should NOT
   be silence and NOT a floor track. If the wrong tune plays, the intro-track
   name pick in `main.cpp` needs adjusting.
2. **Menu navigation tick** — arrow keys / mouse over a menu item play a short
   tick (1992 `MOVEGUN1SND`, soundname `MoveGun1`). It must not be a gunshot.
   Value changes in Options (e.g. sensitivity) tick too.
3. **Level music** — in play, the per-level track loops; it switches on level
   change and stops when music is off.
4. **Positional SFX** — shoot / door / pickup pan left-right with the source
   relative to the player; a sound at your own position is centred.
5. **Live audio settings** — Options → Audio: master / music / sfx volumes and
   Music on/off apply immediately; Music OFF silences music but leaves SFX.
6. **Device change** — Options → Audio output device takes effect (stored, may
   need relaunch for the capture device).

## Hands checklist

7. **F12 screenshot** — pressing F12 (or the rebound screenshot key) writes a
   PNG to `%APPDATA%\Wolf3DRemake\screenshots\` (game frame in play, menu
   elsewhere). Open one to confirm it is a valid image.
8. **F11 window modes** — F11 cycles windowed → borderless → exclusive
   fullscreen; window resize keeps the 8:5 letterbox.
9. **Rebind survives restart** — bind a key in Options → Controls, quit and
   relaunch, confirm the new key works and the built-in primary is replaced.
10. **Episode titles** — the four episode-select names match the original
    (WS10 transcription re-verify; not an ears item but listed for completeness).

Mark each item done (or note a mismatch) against the commit it was checked on.