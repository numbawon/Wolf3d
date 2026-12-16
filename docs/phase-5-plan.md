# Phase 5 Plan — UI/HUD, Menus, Settings, Input

Status: IN PROGRESS on branch phase-5-ui-hud.
- WS1 (VGAGRAPH decode) DONE fba657c (docs de2582c, 2026-11-15) — see
  docs/formats.md: Huffman 255 nodes / 4-plane 4bpp / kVgaGamepal, golden
  tests; GOG deviations pinned (TILE8 2240 B, extern screens).
- WS2 (scene skeleton + menus) DONE 13d1bc5 + audit a93a1e2 (2026-11-15) —
  src/app/scene.* + menu.* + font8x16, full-res menu pass (window-sized
  image, 1:1 blit, per Decision 1), w3d_scene_tests.
- WS3 (windowing + internal resolution) DONE f508bdd (2026-11-16) — res_scale
  1..4 (--res-scale, clamped), 8:5 letterbox blit with linear/nearest/
  integer filters, F11 windowed->borderless->exclusive cycle (exclusive
  verified working on the N1X; latched degradation if a driver lacks it),
  walls split into two compute passes (walls1/walls2), resize-safe
  swapchain. S=1 stays 0/64000 in the pixel-diff harness; 6 suites green
  (2224 checks) incl. new w3d_scale_tests (1314) + w3d_window_tests (7).
  Bench (N1X, scripted 4000 frames, last second): S=1 ~1600 fps,
  S=2 ~735, S=3 ~517, S=4 ~323 — 4x is ~5x the cost of 1x, sublinear in
  pixel count; all well above 60.
- WS4 (config + options/pause scenes) DONE e4d981c (2026-11-16) —
  src/app/config.* (pure C++ v1 JSON schema, strict parser + tolerant
  mapping, deterministic writer, load/save, CLI overrides),
  Scene::Pause + Scene::Options (4 tabs; live-apply of video/sensitivity,
  stored-only audio + difficulty with PENDING markers), save-on-change +
  clean-exit save for interactive runs only. 7 suites green (2464 checks)
  incl. new w3d_config_tests (97) + rewritten w3d_scene_tests (201).
  Evidence: scratch/w3d_ref ws4_title/ws4_pause/ws4_opt0..3.bmp (by eye);
  first-boot interactive run wrote the default config; harness runs write
  nothing.
- WS5 (audio device) DONE 0e1a6f3 + 2d16db2 (2026-11-16) —
  miniaudio (v0.11 single header, fetched by fetch_deps.py into
  .build/deps, compiled into app/audio_device.cpp only) drives a
  48 kHz float32 stereo pull callback that draws from the Phase 4
  mixer; the sim emits per-tick events (weapon/door/pickup/enemy
  death/level exit) and main maps them to panned/attenuated SFX
  voices (FM by chunk name, PCM by index); level music set on level
  entry; volumes + music_on apply LIVE from options (WS4's PENDING
  markers on those rows retired; the output device row stays
  stored-only — no hot device switch, applies next launch); at exit
  the app prints one audio stats line (device, frames pulled, peak)
  as a headless smoke check. Smoke: scripted 600-tick run pulled
  73 440 frames, peak 0.456. All 7 suites green (2466 checks).
  VERIFY-BY-EAR (user, 2026-11-16, interactive run): gunfire, doors,
  per-level music CONFIRMED correct. Remaining: PCM SFX (pickups etc.) +
  the 11025 Hz rate assumption, untested (needs a pickup on the route).
- WS6 (gamepad) DONE 89082d4 (2026-11-16) — standard mapping,
  digitalized (kickoff decisions confirmed as recommended): left stick
  (deadzone 0.25) = turn/move, right stick unused; A = shoot, B =
  activate, Start = Esc (pause in game, back in menus); menus: A =
  confirm, B/Start = back, D-pad + stick = navigation with repeat
  (16-frame delay, 8-frame period). Damage-only rumble ->
  SDL_RumbleGamepad (the sim's Rumble event; the sim does not emit one
  yet — damage lands with later work). LiveInput gamepad state
  (game/input.*, edge one-shots + digitalized stick bits OR-merged
  into the same SimInput), app/repeat.hpp MenuRepeat (pure logic),
  SDL wiring in the scene loop (SDL_INIT_GAMEPAD; ADDED/REMOVED/
  AXIS_MOTION/BUTTON events). No config change (per-button gamepad
  rebinds stay P6). ALSO FIXED A WS4 GAP: Esc in the Game scene was
  never routed to the scene machine (every key went to LiveInput), so
  Esc -> Pause was dead code — Esc (and Start) now reach it. Tests:
  input_gamepad (w3d_sim_tests) + menu_repeat (w3d_scene_tests); all 7
  suites green (2516 checks). PENDING: hardware playtest (no pad
  attached to this box; synthetic input cannot reach SDL gamepad
  handlers).
- BUGFIX (pre-WS7, 2026-11-17): user report "the game isn't rendering
  like it used to" — screenshot showed a small zoomed 3D block in the
  left quarter plus flat ceiling/floor bands across the rest. Root
  cause: main.cpp built the CPU frame with args.res_scale (CLI value,
  default 1) while the renderer ran at the config's res_scale (4, set
  via Options and saved to config.json) — columns 320..320*S were
  unwritten default records (h = 0) that the wall pass draws as flat
  ceiling/floor, and the 1x column/sprite geometry landed in the top-
  left quarter of the 4x image. CLI-launched runs (with --res-scale)
  matched by luck, which is why WS3/WS4 evidence was clean. Fix: both
  build_frame call sites now pass renderer.res_scale() (single source
  of truth, clamped); render_frame warns once on a scale mismatch;
  new scale test (columns_all_written: every 320*S column has h > 0).
  SECOND BUG FOUND WHILE DIAGNOSING: --window-shot captures came out
  R/B-swapped — the swapchain is B8G8R8A8 but write_bmp expects RGBA
  input; readback_window now normalizes. Verified: same-frame
  screenshot vs window-shot are pixel-identical (0/64000 at 1:1), and
  no-flag (config 4x) vs --res-scale 4 captures are pixel-identical
  (0/307200 at 640x480). NOTE: rapid consecutive app runs on this box
  intermittently hit VK_ERROR_DEVICE_LOST (-4) / partial frames (a
  driver transient, not a code defect — re-run after ~20s). All 7
  suites green (5716 checks).
- BUGFIX (pre-WS7, 2026-11-18): user capture showed a "lensing" door
  (barrel/lens shape), blue walls warping while passing through the
  near doorway, and a distant door whose apparent size grew when going
  forward and squished when backing up. Diagnosis chain: CPU DDA
  geometry verified correct at 9 door ticks (uniform t across the door
  width at every open state; the single-sliding-panel model matches the
  original id source exactly); GPU wall/door pixels match the CPU
  reference at every tick (Python re-render of the CPU S=1 dumps vs
  S=4 window shots ~100% on wall/door regions; residual diffs = sprites
  + ceiling fog quantization, not geometry). Root cause: the window
  blit defaulted to LINEAR (renderer blit_filter_, config
  scale_filter=0). The user played at res_scale=1 in an 850x588 window
  (measured from the capture): the 320x200 frame is upscaled 2.656x —
  a non-integer scale — so every 1-px pixel-art edge is bilinearly
  interpolated (3-px blended door edges measured in the capture) and
  the sub-pixel resampling phase shifts as the camera moves, which
  reads as edge breathing on doors/walls and as size jitter on small
  distant features. The original displayed 320x200 at 1:1 — never
  interpolated. Fix: NEAREST is the default filter (renderer.hpp
  blit_filter_, config.hpp VideoSettings, config_from_json fallback);
  linear/integer remain selectable (Options menu + --blit-filter).
  Evidence: window-shot pair at the user's window (850x588, S=1,
  doorway pose): nearest = hard 1-px edge step, linear = 3-px gradient
  (measured); side-by-side + blue-wall zoom in scratch/verify. All 7
  suites green (5716 checks; config + scene tests updated for the new
  default).
- BUGFIX (pre-WS7, 2026-12-06): user report — hallways/doorways
  "shrink": the far end of a long hall and the door at its end look ~30%
  too small, and the side walls wrap/curve into the frame more than the
  original 1992 game. Diagnosis: the JS-reference camera our DDA
  ported is a simplification — a 90-deg FOV pinhole AT the player
  (per-column ray atan(shift), shift = (2i-W)/W; wall half-height
  160/(2t)). The original id camera (derived from the 1992 source —
  WL_MAIN.C CalcProjection, WL_DEF.H, WL_DRAW.C; the JS reference used
  only as context): a 72-deg FOV pinhole whose focal point sits
  FOCALLENGTH = 0x5700 = 0.33984375 tiles BEHIND the player (viewx =
  player - focal*viewcos), image plane at the player; the pixelangle
  table quantizes atan(j*VIEWGLOBAL/viewwidth/facedist) to FINEANGLES
  (10/deg) and the edge pixels land on exactly 36.0 deg; vertical scale
  is the heightnumerator chain (65536*218>>6 = 223232): wall px =
  (223232 // (nx>>8)) >> 2 with nx the perpendicular distance from the
  FOCAL point; things (sprites): nx -= 0x2000 ("object size"), not
  drawn below MINDIST = 0x5800, x offset = ny*218/nx ('fixed' scale
  218). Consequence: a feature at perpendicular distance D scales as
  ~109.375/(D+0.3398) in the original vs 80/D in the reference — ratio
  1.20 at D=2, 1.25 at D=4, ~1.28 at D=7: far objects up to ~30%
  larger, and the narrower FOV stops the side walls wrapping — exactly
  the reported symptom. Fix (frame.cpp/hpp): per-column ray tangent
  from the original pixelangle geometry (ray_tangent_base; faithful to
  CalcProjection's mixed arithmetic — (long)i*VIEWGLOBAL/viewwidth is
  INTEGER division, only the final /facedist is floating point; the
  all-double variant disagrees by one fine unit (0.1 deg) at columns
  122/197, verified by a 320-column table diff; S>1 = tangent-space
  supersampling — even columns the exact S=1 value, odd columns the
  tan-midpoint, keeping the exact even-column identity for the scale
  tests); wall height = the original heightnumerator chain at the FOCAL
  distance (rec.h = (raw & ~7) >> 3 half, even-px quantized; rec.rawh
  = raw for the sprite z test); sprite projection = the original thing
  code (TransformTile/TransformActor: focal distance minus the
  object-size fudge — 0x4000 active actors / 0x2000 statics — MINDIST
  cull, C-integer ny*218/nx x offset, centerx = viewwidth/2 - 1 bias
  after scaling, height (raw & ~7) >> 2 full with the ScaleShape cull
  raw >> 3 in [1, 239]); sprite z test = the original ScaleShape
  comparison (sprite rawh > column rawh). The DDA runs from the FOCAL
  POINT (the original's viewx/viewy) and never tests the focal cell
  itself (AsmRefresh starts at focaltx + xtilestep, reproduced as an
  unconditional first step: with our 0.25 collision radius < the 0.3398
  focal offset the focal point can sit in a wall cell — the original's
  PLAYERSIZE == MINDIST 0.34375 forbids it — and a ray there simply
  exits the cell; a wall behind the image plane occludes nothing).
  rec.t = t - kFocal (player-frame fog coordinate). The weapon stays
  screen-space (rawh = 0xFFFFFFFF, always passes the z test). Fog row
  table updated to the new geometry: D(row) = 109.375*S/|row-mid| -
  kFocal. New tests: test_camera_original pins the constants (72-deg
  edge, 36 fine units, height chain raw 650 at d=1+0.3398 — the
  stepbytwo follow-up below corrects its drawn height to 160 px,
  even-column ray identity); test_camera_dda pins the focal DDA in
  closed form on the synthetic map (center column dyadic-exact: t = 14.5, rawh 58;
  edge column tx = frac(focx + 8.5/tan36) ~ 0.8594 — the discriminator,
  since a player-origin DDA gives 0.1993; guard sprite raw chain + x0
  bias). Evidence: 29-shot deterministic matrix (E1M1 walk: spawn ->
  doorway -> long hall -> far door; 8 distances x S=1/S=4 + 4 window
  sizes): before/after at the same verified pose (bit-identical --pose
  across scales) — far door ~30% larger, side walls no longer wrap;
  S=4 = clean 4x of the S=1 geometry (no artifacts); window shot
  (850x588, nearest blit) undistorted; floor fog smooth with fog on.
  Adversarial consensus with the Claude CLI (2 rounds, scratch
  w3d_ref): round 1 found deviations (b) even-pixel quantization,
  (d) actor 0x4000 fudge / centerx 159 / z test, (f) focal ray origin
  — all fixed; round 2 re-verified the final implementation. NOTE: the
  N1X intermittent partial-frame readback on rapid consecutive runs
  produced one black-banded S=4 shot and a few 0xC0000005 exits in the
  matrix (re-runs clean — driver transient, matches the 2026-11-17
  note). All 7 suites green (6387 checks).
- BUGFIX (pre-WS7, 2026-12-07, fidelity follow-up to #3): four more
  divergences from the 1992 original, re-derived from the id source
  (WL_SCALE.C SetupScaling, the Hit*Wall/Hit*Door post semantics,
  TransformActor): (a) stepbytwo scaler sharing — SetupScaling builds
  a scaler for i = 1..79 then i = 80, 83, 86, ... and copies each to
  i+1, i+2, so at idx >= 80 three indices share one table entry
  (group leaders 80, 83, 86, ...); implemented as scaler_height_index()
  in the wall_half_height() and sprite-full (2 x shared index) paths —
  the d = 1+0.3398 case above is raw 650 -> idx 81 -> shared 80 ->
  160 px drawn (test_camera_original now pins raw 650 + half 80).
  (b) Wide-post height reuse — the original Hit*Wall/Hit*Door copies
  the post's first-column height (wallheight[pixx] = wallheight[pixx-1])
  when a column hits the same face (same side, same intercept cell,
  same tile) at the same 6-bit texel column ((intercept>>4)&0xfc0,
  mirrored when the ray crosses against that axis); doors omit the
  intercept cell. Without it, oblique walls shimmer in height whenever
  the 6-bit column changes. Implemented as per-column post state in
  build_columns, applied to both the drawn height and the sprite
  z-test rawh (pushwall hits and door pass-throughs break the post).
  (c) Open-door pass-through — the original Hit*Door continues the ray
  through the door tile when the door is open at the crossing
  (continuevert/continuehoriz); the JS reference's side-frame branch
  (texture 100/101) is a reference artifact and is removed — the frame
  around an open door comes from the door texture and the adjacent map
  walls (verified visually). (d) DDA pre-step on an exact boundary — a
  focal point on a cell boundary must not double-advance: the single
  unconditional pre-step consumes the zero step (the original's
  xpartial == 0 case); the old code advanced once there and once in
  the pre-step. The sprite projection is additionally corrected to the
  POST-tick (live) pose — the original ThreeDRefresh takes one view
  for the whole frame (the pre-tick sp_* snapshot was a reference
  artifact and is removed) — and things sort by fudged focal distance
  (0x4000 active / 0x2000 static, so a static at 5.0 sorts behind an
  actor at 5.1) with the active flag as tiebreak (the original
  vislist order), culling only on fudged focal distance < MINDIST (the
  reference's rx < radius early return is not 1992 and is dropped),
  with the thing full height on the stepbytwo shared index per (a).
  Evidence: 8-pose E1M1 walk matrix (the #3 script, S=1) before/after
  vs the #3-era build (archived in shots/prev_bugfix3): the door gap
  is see-through, the floating side-frame strips are gone, the guard
  is intact, no lensing; a fixed-pose re-capture is byte-identical
  (deterministic). All 7 suites green (6387 checks).
- P5.pre-WS7 (2026-12-07/08): 1992 movement model — the sim's
  continuous-radian movement was replaced with the original id integer-
  angle fixed-point mechanics, re-derived from the 1992 source + binary
  (constants in sim.hpp, all verified against WOLF3D.EXE): angles are
  integers in FINEANGLES (10/deg, 640/rev); per-tick turn is an integer
  idiv — 51 ticks of turn give 51*35/20 = 89.25 -> 89, so a 1/4-turn
  from 0 quantizes to 89 deg and NEVER lands on 90 (the +0.0014/tick
  eastward drift at 89 deg is real, not an artifact); speeds are 16.16
  fixed-point (kBaseMove 35 / kRunMove 70 movement scale, kMoveScale
  150, kBackMoveScale 100, kControlClamp 100, kMaxSpeed 0xAFFF): walk
  5249/tick, run 10499/tick, back 3499/tick; the trig tables are the
  original sintable (fixed_by_frac lookup, kAngleScale 20); player box
  kPlayerSize 0x5800, kMinActorDist 0x10000. Mechanics: Ctrl HELD = run
  (1992 bt_run doubles the movement scale — Ctrl no longer shoots; F /
  mouse button 1 do); q/d strafe suppresses turn while held (the 1992
  strafe-button semantics — no simultaneous turn + strafe); blocked
  moves run the original ClipMove axis retries (x-only then y-only):
  holding forward against a closed door's soft-solid SLIDES the box
  along the door boundary — this is 1992 behavior, and it is why the
  E1M1 walk choreography releases forward during door waits (a slide
  past the door's 1-cell-wide crossing window makes the door
  impassable). Evidence: golden family in tests/test_sim.cpp
  (1992_trig_tables, 1992_turn, 1992_speeds, 1992_soft_solids,
  1992_axis_slide); E1M1 full walk validated on the new model
  (choreography scratch mv_walk5.txt; all 7 boundary poses verified:
  T=258/330/380/426/444/512/600 — door 1 stop x~31.422, turn 89 deg,
  door 2 stop y~51.573, run stop at the far door y~39.555, strafe-
  recenter 3 ticks at 441..443 (the 89-deg drift puts the 0.6875-wide
  box at x~34.78 by T=426, outside the single-cell door row at y=38 —
  only cell x=34 fits), through the far door into the big hall by
  T=600); 2x run speed confirmed (mv_walk10 T=10 x=30.30 vs mv_run
  T=10 x=31.10). All 7 suites green.
- BUGFIX (pre-WS7, 2026-12-08, #5): S=3/S=4 internal resolution was
  rendering garbage in the right part of the frame — found while
  re-capturing the S=4 shot matrix after the movement rewrite: the
  S=4 corridor/hall shots showed the far door at 25% width (center of
  the LEFT HALF) and a huge near-wall brick close-up filling the right
  third. Root cause: the 12/7 camera rewrite (94b2a52) replaced the
  scale-correct WS3 per-column shift (kFov*((2i-W)/W), correct for
  every W) with the pixelangle-based ray_tangent(i, W); its S>1 branch
  indexed the 320-entry base table with tb[i >> 1] — the s == 2 index —
  for EVERY even column, reading past the end of the std::array for
  i >= 640 at s = 3/4 (UB). Effect: the left 640 columns rendered the
  whole 72 deg FOV at 2x density and the rest cast garbage rays. S=1
  (the s == 1 branch) and S=2 (i < 640) were unaffected — the S=1
  fidelity baseline and the pinned S=2 even-column identity stayed
  green, and the #3 evidence line "S=4 = clean 4x" (12/6) was made
  against the pre-94b2a52 ray code, so the regression shipped with the
  camera fix. Why no test caught it: the scale suite pinned ray
  geometry for S=2 only; columns_all_written checks h > 0, which any
  wall hit satisfies — even a garbage one. Fix (frame.hpp): s == 1 /
  s == 2 stay bit-identical (the pinned WS3 scheme); s in {3, 4}:
  column i sits at base-pixel position i/s — integer positions take the
  S=1 value exactly (the 1/s-th-column identity), fractional positions
  the tangent-space linear blend of the neighboring S=1 values (a
  pinhole image plane is linear in tan, so the 1/s sub-pixel steps are
  the exact sub-pixel ray angles; the blend reduces to the pinned s == 2
  midpoint scheme); the edge columns clamp as s == 2. New tests:
  ray_table_s3_s4 (1/s-th-column identity for all 320 at S=3 and S=4,
  midpoints within their neighbors, edge clamp, and the tangent table
  NON-DECREASING across the full width — an OOB garbage read breaks
  monotonicity immediately) + columns_s3_s4_identity (end-to-end:
  t/tx/tex bit-identical at every 1/s-th column, h the exact IEEE
  multiple; rawh follows the original per-column wide-post rule — own
  chain value or the previous column's — because the post chain runs at
  the frame's native density, so a copy can come from a column with no
  S=1 counterpart). w3d_scale_tests 5185 -> 11903 checks. Evidence:
  S=4 matrix re-captured (scratch shots_mvmov): corridor T=375 + hall
  T=545 clean — far-door center S4 x=654.5 vs 4x S1 654.0, door top
  S4 y=395 vs 4x 392, hall far-wall teal row height EXACTLY 4x
  (108 = 4*27 px, center y 395 vs 394); window shots (850x588,
  nearest blit) letterboxed correctly (bars 27/29) and crisp; poses
  bit-identical across scales. NOTE: the N1X transient partial-frame
  readback hit the T=375 S=4 capture repeatedly (black top bands of
  80/800/170/240 rows across attempts; the identical pose alternates
  clean/banded run-to-run — driver transient, matches the 2026-11-17
  note), so the evidence frames were re-captured with a programmatic
  band check until clean. All 7 suites green (13183 checks).
- BUGFIX (pre-WS7, 2026-12-09, #6): 1992 door panel model — the
  playtest build drew the panel where the ray crossed the door cell's
  CENTER line, a JS-reference artifact. Re-derived from the id source
  (WL_DR_A.ASM vertdoor/horizdoor + HitVertDoor/HitHorizDoor,
  WL_DRAW.C): the door tile is tested at the map-line crossing that
  ENTERS the door cell (the door plane, coplanar with the adjacent wall
  faces — rfx == 1 / rfy == 1 marks that crossing), and both the test
  and the draw use the ray's MIDPOINT — half a tile ahead of that
  crossing (the original sets the hit intercepts to (mid, tilecenter)
  and CalcHeight runs there). The along-door coordinate of the midpoint
  must (a) still lie inside the tile — the original's high-word compare
  (outside, the ray hit the door cell's side first -> continue tracing)
  — and (b) be past the panel's leading edge (mid >= doorposition; the
  panel spans [doorposition, 65536) of the tile, texture pinned to the
  leading edge, tx = mid - doorposition). The draw advances the DDA
  distance half an x tile (t += 0.5/dx). The shipped maps wall off every
  door cell along its door axis, so the cell is only ever entered
  through the door plane. Evidence: 4-scene E1M1 matrix (door 1 at
  (32,57): oblique + front x closed/open, scratch doorview) — the closed
  panel is the full framed door (handle, lock plate), the open doorway
  is see-through to the far room, the frame persists (see #7);
  deterministic --pose re-capture. All 7 suites green (13183 checks).
- BUGFIX (pre-WS7, 2026-12-09, #7): user playtest vs the original —
  opening a door left a bare wall gap; the original keeps the door
  edge/frame visible in the opening. Root cause: the 2026-12-07
  camera-fidelity change, item (c) above, removed the JS reference's
  side-frame branch as a "reference artifact", leaving the door cell's
  jamb faces as plain wall texture. The 1992 mechanism that actually
  draws the frame is in HitVertWall/HitHorizWall (WL_DRAW.C:521-527 /
  593-599): a wall face with the 0x40 "door wall" bit draws the static
  door frame/recess texture (DOORWALL+3 = 101 on NS jambs, DOORWALL+2 =
  100 on EW jambs) instead of the plain wall. The shipped maps leave the
  0x40 bit clear on jamb walls, so the renderer discriminates the jamb
  by map adjacency: a wall face is a jamb iff the tile on the far side
  of that face is a door cell (90-101) — verified over all 81 shipped
  maps: it selects exactly the jamb faces of every door cell (the door
  plane itself is an open crossing, not a wall face, so no false
  positives). Implemented in the build_columns wall branches (frame.cpp)
  with a map0() far-side lookup. Evidence: the same 4-scene matrix —
  closed door shows thin frame edges at the opening (edge-on jamb
  slivers); open door shows the frame texture (recess + bolts + black
  band + framed strip) receding along the tunnel sides with the far
  room visible through the opening (vision-verified, A-D). All 7 suites
  green (13183 checks).
- BUGFIX (pre-WS7, 2026-12-09, #8): user playtest vs the original —
  right turn and right strafe were swapped (E turned, D strafed). The
  original's mapping (the 1992 Q/E strafe pairing, letters turn): D =
  right turn, E = right strafe. Fix: the input.cpp default table, the
  --script harness key_mask (main.cpp), test_input_keymap pinning, and
  the README controls table. All 7 suites green (13183 checks).
- BUGFIX (WS7b, 2026-12-14, #9): VGAGRAPH pic decode read 4-bit bit-planes
  (`b0+16·b1+32·b2+64·b3` across four plane blocks); the true layout is
  four **byte** planes — plane = x&3, one full 8-bit DAC index per pixel
  (authority: Chocolate-Wolfenstein-3D's VL_MemToScreen; confirmed by
  decoding STATUSBARPIC/TITLEPIC/FACE1A to authentic art). Surfaced by
  the WS7b HUD: the bar decoded with scrambled colors and period-4
  stripes — the HUD was the first visual consumer, and the P5.1 FNV
  goldens were self-referential to the buggy decoder. Fix: vga.cpp
  deplane; goldens + anchors recomputed (base 0x056F39E3, SOD
  0x4C1B9371); docs/formats.md corrected. All 7 suites green.
- WS7a (2026-12-10/11): the 1992 combat core in the sim (authority:
  the 1992 id source in scratch w3d_ref/idsrc — WL_AGENT.C T_Attack/
  GetBonus/face, id_WL_ACT2.C starthitpoints/A_DeathScream,
  id_ID_US_A.ASM US_RndT; cross-checked against wolf4sdl): a verbatim
  port of the 1992 attack machine (attackinfo[4][4] — knife
  {6,0,1}{6,2,2}{6,0,3}{6,-1,4}, pistol {6,0,1}{6,1,2}{6,0,3}{6,-1,4},
  MG {6,0,1}{6,1,2}{6,3,3}{6,-1,4}, chaingun {6,0,1}{6,1,2}{6,4,3}{6,-1,4};
  MG/chaingun auto-fire while held, out of ammo forces the knife), the
  1992 target projection (TransformActor: closest killable on-screen
  target, shootdelta 32, ACTORSIZE 0x4000, MINDIST 0x5800; wall check
  against the center ray only, the knife has none at 0x18000),
  Chebyshev-tile distance damage (d<2: rnd/4, d<4: rnd/6, else miss
  when rnd/12<d else rnd/6), per-type HP by difficulty, kill points,
  item drops (appended to the level actors, capped at 256 — our frame
  buffer, not the 1992's MAXSTATS 400), death screams with the
  15-tick scream delay and the 5-frame death animation, the map
  9/18/19 scream easter egg, the 1992 face (109 + 3·hpf + faceframe,
  dead 130, GOTGATLING suppression cleared by the redraw), extra man
  (40000 steps, cap 9), GetBonus (1992 item table, sound routing,
  "item stays on the map" semantics), the wall hit HITWALLSND from
  ClipMove (previously mis-routed to HALTSND — the guard's
  first-sighting shout) plus PUSHWALLSND on secret pushwall
  activation, weapon view sprites 416 + 5·w + attackinfo frame
  (0 = ready; renderings verified in scratch w3d_ref), and US_RndT
  (fixed 256-entry table, post-increment index, deterministic).
  sndnames digimap: the DIE/EVA/GUTENTAG digi entries (18/19/8) were
  missing. Enemy data lands in actors.{hpp,cpp} (HP rows, kill
  points, drops, scream ticks, death sounds); the sim Actor gains
  hitpoints/bonus/scream_ticks. The app frame builder now takes
  (weapon, weaponframe) from the sim instead of a cooldown heuristic.
  Evidence: 12 new/rewritten sim tests with tick-level goldens
  (attack states, 1992_shoot_kills, weapon select/strafe,
  1992_get_bonus, face/extra-man, enemy data, digimap, wall hit); probes verified
  kill timing (two shots at d=3, 25-tick fire period), the exactly-
  two wall-hit events over the 40-tick axis slide, and the gun SFX
  ids. All 7 suites green (13 612 checks).
- NEXT: WS7b — HUD: face/counters/keys/level name/message line drawn
  on-frame (scaled by res_scale); sim event queue feeding messages.
  Enemy AI (chase/shoot/FirstSighting) is still owed — the sim's
  enemies are static stubs (true of the Phase 2 reference); the
  1992 combat side is done in WS7a, the enemy side next.
Decisions confirmed by user 2026-11-14: 1, 4, 5 as
recommended; 2 REVISED (configurable internal resolution 1x-4x instead of
320x200-strict); 3 REVISED (keyboard rebind UI in P5 + standard gamepad
mapping with Steam Deck support).

Scope in one line: everything between "rendered 3D frame" and "audible,
playable, configurable game" — HUD, messages, score/death/level-intro
screens, title/pause/options menus, persistent settings (incl. key
rebinds), audio output device, gamepad, internal resolution 1x-4x, modern
windowing.

## 1. Decisions (confirmed 2026-11-14)

1. UI style: HYBRID. In-game surfaces (HUD bar, message line, level-intro,
   score/death/episode-end screens) are authentic: original layout and
   decoded original font, drawn in the frame's internal resolution.
   Title/pause/options menus render full-resolution with a clean modern
   layout. All menus navigable by keyboard, mouse, and gamepad.
2. Resolution/windowing: internal render scale is a video setting: 1x
   (320x200, DEFAULT — the authentic look and the pixel-perfect acceptance
   baseline), 2x (640x400), 3x (960x600), 4x (1280x800). The raycaster is
   per-pixel compute, so internal upscaling costs ALU only, no algorithm
   change; HUD/2D art nearest-upscales with the frame so the pixel-art
   look is preserved at every scale. The texture atlas is already
   resolution-agnostic (mipmapped RGBA) — this is the enabler for future
   hi-res texture packs (packs themselves are P6). Window: freely
   resizable, 8:5 letterbox, selectable blit filter (nearest default —
   1:1 pixel-art scaling like the original; linear / integer optional;
   see the 2026-11-18 BUGFIX for why linear was demoted), F11 cycles
   windowed + borderless + fullscreen, HiDPI-aware (logical pixels).
3. Controller + rebinds: SDL3 Gamepad API with the built-in standard
   mapping — Steam Deck works out of the box (its controller is in SDL's
   gamepad database; Steam Input routes through it); rumble on
   fire/hit/damage/door/pickup. Keyboard rebind UI IN P5: unified action
   list with the built-in default keymap (the reference keymap),
   click-to-rebind with key capture. Gamepad stays on standard mapping in
   P5 (per-button gamepad rebinds only if cheap, else P6). Keyboard +
   mouse + gamepad coexist.
4. Settings persistence: versioned JSON config in
   %APPDATA%\Wolf3DRemake\config.json, written on change (and on exit),
   loaded at startup; missing/invalid file -> defaults + rewrite. P6 keeps
   save games; P5 owns settings.
5. Audio settings: master + music + SFX volumes (0-100), music on/off,
   output-device picker (miniaudio device enumeration). Device defaults to
   system default.

Out of scope (stays P6): save games, hi-res texture packs (P5's internal
upscaling is the enabler), widescreen-native rendering, per-button
gamepad rebinds, exclusive-fullscreen fallbacks beyond what works.

## 2. Technical baseline (main @ 657e239, post-Phase 4)

- Render: internal 320x200 Vulkan compute raycaster (walls/floors/sprites/
  fog, pixel-perfect vs reference JS engine), linear-upscaled into a
  640x400 resizable SDL3 window (src/render/). No fullscreen, no scale-mode
  option, no DPI handling, no letterbox logic (window is 8:5 today by
  coincidence only).
- Input: src/game/input.hpp LiveInput — keyboard (reference keymap: WASD +
  arrows, a/e turn, q/d strafe, f/Ctrl shoot, space activate) + relative
  mouse X turn, mouse button 1 fire while captured. No gamepad, no
  rebinds, no sensitivity setting.
- Audio: full software chain, NO output device yet (game is silent):
  src/w3d/opl2.cpp (YM3812, sample-exact vs uWolf), imf.cpp (700 Hz
  sequencer + FM effects), audio.cpp (AudioBank: 86 PCM + 87 FM + 27 music
  base / 80+81+24 SOD), src/audio/mixer.cpp (float32 stereo, cosine pan,
  distance attenuation, resampling any rate/width -> 48 kHz). miniaudio is
  the planned device layer (PLAN.md stack) and is not in .build/deps yet.
- Sim: src/game (sim/actors/level) — movement, doors, shooting, level exit;
  weapon sprite drawn at distance 0. No messages, scoring, or event
  output.
- Data: w3d::GameMaps, GamePalette, AudioBank load from
  C:\Program Files (x86)\Steam\steamapps\common\Wolfenstein 3D\base (+ m1
  for SOD). VGAGRAPH/VGAHEAD/VGADICT NOT decoded — the P5 format work.
  formats.md open item #1: VGAGRAPH = [u32 528][12 zero bytes][275770
  high-entropy payload]; VGAHEAD = 450 bytes = 75 x (u16,u16,u16), third
  field monotonically increasing (likely a tile index table).
- Tests: 659 checks green (173 format, 386 sim, 100 audio).
- Reference engine (scratch ref_engine.js) is RENDER-ONLY: no HUD/menu/
  score logic to borrow. HUD semantics/layout must come from the
  original's documented look (screenshots, public docs) — verified by eye
  via the --screenshot harness, not pixel-diffed against the reference.

## 3. UI inventory (original surfaces the play loop needs)

In-game (authentic, drawn in the internal-resolution frame; layout
authored in 320x200 space, HUD = bottom 50 rows; 3D view = rows 0..149):
- Player face: 10 faces x 10 health stages (100 tiles in VGAGRAPH),
  selected by current health; face blinks on damage.
- Counters: health %, ammo, gold, keys carried (silver/gold icons).
- Weapon in hand (already on screen as 3D sprite at dist 0 — keep).
- Level name (top-left corner).
- Message line (bottom band): pickups, locked door, out of ammo, level
  start/end notes. Timed display, new message replaces old.

Screens (authentic style, internal resolution):
- Per-level intro: "LEVEL N" + one story line (text lives in the original
  EXE, not in data files — transcribe from public screenshots/docs).
- Level-end score: time, gold, secrets, score.
- Death screen ("you are dead" + score).
- Episode-end screen (total score).
- High-score table: name entry + persisted list (original table size to
  confirm from public docs; assume 50).

Menus (modern full-res per Decision 1):
- Title: logo/name, "press any key", main menu.
- Main menu: new game (episode 1-4 select with episode names), high
  scores, options, quit.
- Pause (Esc, also on gamepad Start): resume, options, abort level.
- Options: sections Video / Audio / Controls / Gameplay (see config
  schema below).

## 4. Design by area

### 4.1 Windowing and resolution (Decision 2)
- Offscreen render target: (320*S, 200*S) where S = res_scale in
  {1,2,3,4}; compute dispatch matches. Changing S rebuilds the offscreen
  target — no window change.
- Blit pass: offscreen -> window with chosen filter: linear =
  VK_FILTER_LINEAR, nearest = VK_FILTER_NEAREST, integer = nearest at
  integer window scale. One blit pass (2D blit compute or small blit
  shader; no new dependencies).
- HUD/2D art: authored in 320x200 coordinates; the HUD layer multiplies
  by S (one constant). Tiles nearest-neighbor upscale by S — pixel-art
  look preserved at all scales.
- Window: borderless = SDL_SetWindowFullscreen(win, true) with a NULL
  stored fullscreen mode; exclusive = SDL_SetWindowFullscreenMode(win,
  mode) while already fullscreen (async; SyncWindow after). Note the
  SDL3 trap verified on this platform: SDL_SetWindowFullscreenMode(win,
  nullptr) alone is a silent no-op. Exclusive works on the N1X (verified);
  if a driver lacks it the cycle degrades to windowed + borderless (a
  latch, logged once — see workstream 3). Aspect always 8:5, centered,
  black bars. F11 cycles windowed -> borderless -> (exclusive) -> windowed.
- HiDPI: treat SDL window size as logical pixels.
- Performance: 4x internal = 16x the pixel count of 1x. Benchmarked at
  workstream 3: ~5x the time of 1x on the N1X (~323 fps), sublinear in
  pixel count — the option is kept, no cost caveat needed.

### 4.2 Audio device (Decision 5)
- Add miniaudio (single header) to .build/deps; new target w3d_audio_dev
  (or fold into w3d_audio): creates a 48 kHz float32 stereo device with a
  ring-buffer pull callback.
- Music: IMF sequencer advances on the 700 Hz tick; render OPL2 into the
  buffer in the pull thread (OPL2 is fast enough single-threaded at 48k —
  verify; else a small ring of pre-rendered OPL2 frames). Music loops.
- SFX: sim event queue -> Mixer voices (PCM or FM effects), positional
  pan from actor angle relative to player.
- Settings: master/music/sfx gain applied in the mixer; music on/off;
  device picker lists miniaudio devices (id + name), change = recreate
  device.
- Level->music-track mapping: original mapping lives in the EXE;
  transcribe from public docs (open item, verify a couple of levels by
  ear).

### 4.3 Gamepad (Decision 3)
SDL3 standard mapping (SDL_AddGamepad / SDL_EVENT_GAMEPAD_*,
SDL_GamePadGetAxisForType etc.), deadzone 0.15 fixed:
- Left stick: Y = forward/back, X = strafe (twin-stick modern layout).
- Right stick X: turn.
- D-pad: alt movement (up/down move, left/right turn) — for keyboard
  purists and low-stick-preference.
- A = fire, B = activate/use.
- Left bumper = menu previous/back, right bumper = next/forward (in
  menus); in-game bumpers = no action (no weapon switching in original).
- Start = open/close pause menu. Back = back in menus.
- Rumble: fire (small blip), enemy hit (small), player damage (strong),
  door open/close (small), key/item pickup (blip).
- Steam Deck: standard mapping covers it (Xbox-compatible controller, in
  SDL's gamepad DB; Steam Input passes through). Rumble via SDL. No
  Deck-specific code expected — verify on hardware if available. Touch
  controls: out of scope.
- Gamepad + keyboard + mouse coexist; menus navigate with any of the
  three. Joystick disconnect handled (fall back to kb/mouse; no
  crash, no stuck keys).
- Gamepad rebinds: NOT in P5 (standard mapping); keyboard rebinds are —
  see 4.4.

### 4.4 Settings, config, rebinds (Decisions 3+4)
File: %APPDATA%\Wolf3DRemake\config.json. Hand-rolled minimal JSON
writer + tolerant parser (no new dependency); version field; unknown keys
preserved on round-trip if trivially possible, else dropped (document).
Schema draft (v1):
  {
    "version": 1,
    "video":    { "res_scale": 1, "scale_filter": "nearest",
                  "fullscreen_mode": "windowed", "show_fps": false },
    "audio":    { "master": 80, "music": 80, "sfx": 80,
                  "music_on": true, "device_id": "default" },
    "controls": { "mouse_sensitivity": 1.0,
                  "bindings": {
                    "forward": "Up", "back": "Down",
                    "turn_left": "Left", "turn_right": "Right",
                    "strafe_left": "Q", "strafe_right": "D",
                    "fire": "F", "activate": "Space",
                    "pause": "Escape", "screenshot": "F12",
                    "fullscreen": "F11" } },
    "gameplay": { "difficulty": "normal", "fog": true }
  }
- res_scale: 1|2|3|4 (internal resolution multiplier; default 1 =
  authentic 320x200). Changing applies at the next frame (offscreen
  rebuild).
- scale_filter: nearest (default) | linear | integer (window blit;
  nearest keeps 1-px pixel-art edges crisp at any window size — the
  original's effective behavior).
- fullscreen_mode: windowed | borderless | exclusive
- difficulty: easy | normal | hard (original semantics: difficulty scales
  enemy damage; pin exact multipliers from public docs)
- bindings: optional section. Absent = built-in defaults (the reference
  keymap — the exact table in src/game/input.hpp). Written out in full
  (effective table) when the user changes anything.
- Written on change (debounced) + on clean exit. Corrupt file -> defaults,
  log warning, rewrite.
- Data dir for high scores: same folder (highscores.json, separate file).

Rebind UI (Controls section of options, full-res modern):
- Action list (the 11 actions above) showing current key; select an
  action -> "press a key" capture state -> next key-down binds it.
- Conflicts: two actions on one key -> reject with a notice (keep it
  simple); Escape always cancels capture / closes menus; modifier-only
  presses (Shift/Ctrl/Alt alone) rejected.
- "Reset to defaults" button restores the built-in table.
- Persisted to config immediately on bind.
- Default-table semantics: the built-in reference keymap has multiple
  keys per action (W and Up both move forward; A and Left both turn, etc).
  Rebinds layer ON TOP of the built-in table: a binding sets the action's
  primary key (overriding it), built-in secondary keys stay active unless
  the binding is cleared. Document the behavior in the UI as "default +
  overrides". Keep it simple; do not attempt a full multi-binding editor
  in P5.

### 4.5 Menus (Decision 1)
- Scene/state machine in a new src/app/ (matching PLAN.md repo layout):
    Title -> NewGame (episode select) -> LevelIntro -> Game <-> Pause
    Game -> LevelExit -> Score -> (next level | EpisodeEnd)
    Game -> Death -> DeathScore -> (retry | menu)
- Full-res menu rendering: 2D draw pass over the window (rects, text with
  a small built-in font — decision: embed a compact public-domain bitmap
  font for menus, e.g. 8x16, so no font dependency; do NOT use the
  VGAGRAPH font at window res since it is 320x200-scale pixel art).
  Menu background: dimmed last frame or flat dark; keep it simple.
- Keyboard (up/down/left/right + Enter/Esc), mouse (hover + click),
  gamepad (sticks/D-pad + A/B) all drive the same menu state.
- Options screen is one screen, sections as tabs (Video/Audio/Controls/
  Gameplay), live-apply on change (volume changes audible immediately,
  res_scale/scale filter apply immediately, device change recreates
  device, rebinds persist immediately).
- Show-FPS toggle (video section) + F12 = PNG screenshot to
  %APPDATA%\Wolf3DRemake\screenshots\ (SDL3 has no PNG exporter; use the
  stb_image_write single header — build-time only, acceptable under the
  dependency rule; flag at kickoff if read strictly).

### 4.6 HUD rendering (authentic, internal resolution)
- HUD assets decoded from VGAGRAPH: font glyphs (2 sizes if present),
  10x10 face grid, key icons, HUD frame/border art. Decode step must be
  verified against known original screenshots (this is the acceptance
  evidence for the format work).
- HUD draw = a 2D pass on the frame after the 3D passes (index into
  decoded tiles, blit with palette or pre-expanded RGBA tiles; original
  font is 4-bit? verify — if 4-bit, expand with the 16-color tile palette
  like walls).
- Layout coordinates pinned against screenshots (face box bottom-right,
  counters bottom-left, level name top-left, message line bottom band);
  authored in 320x200 space, scaled by res_scale (see 4.1).
- Message line: font render, timed (replace on new message; clear after a
  fixed display time in the original's behavior).

### 4.7 Sim events (new output of the sim)
- Sim emits a per-tick event list (owned by the app): enum/struct events:
  Sfx(name, x, z), Message(text), Rumble(strength, ms), LevelExited,
  PlayerDied, ScoreTick updates (time, gold, secrets counted by existing
  sim state).
- SFX name -> AudioBank index: PCM SFX are index-based in the data (names
  live in the original EXE); build the mapping table in code from the
  publicly documented SFX order and verify a handful by ear against the
  Phase 4 WAV dumps (evidence files exist in scratch/w3d_audio_out). FM
  effects carry inline names in the data.
- Score: time (original counts down/up? pin from docs), gold collected,
  secrets (secret sectors — sim may need a secret-sector flag; check
  plane values), score formula from public docs.

## 5. Workstreams (implementation order)

1. VGAGRAPH/VGAHEAD decode (format work, critical path): Python probes in
   scratch (pattern: 8x8/9x16 font bitmaps, 20x20 face tiles, icon
   bitmaps; VGAHEAD = 75 index triples cross-referenced to payload).
   Verify with tile-sheet PNG dumps against original screenshots. Update
   formats.md; golden tests in tests/test_formats.cpp.
   DONE fba657c (2026-11-15) — formats.md is authoritative; the face
   grid / icon tile-sheets for the WS7 HUD are decoded via the same
   decoder (VgaGraph::load), verify them against screenshots when the
   HUD lands.
2. Scene/state machine skeleton (src/app/): Title -> NewGame -> LevelIntro
   -> Game stub -> back; keyboard + mouse navigation; full-res menu
   render pass with embedded font.
   DONE 13d1bc5 + audit a93a1e2 (2026-11-15) — gamepad navigation still
   owed to WS6; Pause/LevelExit/Score/Death scenes owed to WS7/WS8.
3. Windowing + internal resolution: offscreen target at (320*S, 200*S),
   compute dispatch change, letterbox blit, blit filters, res_scale live
   rebuild, F11 fullscreen modes, resize-safe swapchain handling.
   BENCHMARK 4x on target hardware early (16x pixel count).
   DONE f508bdd (2026-11-16). Implementation summary:
   - frame.cpp/hpp: build_frame takes a scale (1..4, clamped; kMaxScale=4);
     W = 320*S columns, wall height 160*S, pixel space (320*S, 200*S).
     Even-column identity (S=2 col 2i == S=1 col i bit-exact) and sprite
     scaling invariants pinned by tests/test_scale.cpp (w3d_scale_tests,
     1314 checks) — this is why the S=1 pixel-diff baseline stays
     meaningful at every scale.
   - renderer.cpp/hpp: internal image sized (320*S, 200*S) RGBA8; GPU
     buffer layout is scale-INDEPENDENT (variable regions reserved at
     S=4 capacity at fixed 256-byte-aligned offsets — the ARM64 driver
     clamps unaligned UBO offsets down). Walls dispatch = S workgroups of
     320, split into two passes (shaders/walls1.comp + walls2.comp;
     walls.comp deleted) to keep shared memory bounded at 4x. Blit stage:
     8:5 letterbox (black bars via vkCmdClearAttachments + blit), centered,
     filter selectable (nearest default since the 2026-11-18 bugfix;
     linear / integer = integer window scale only). Resize recreates
     the swapchain + staging.
   - window.cpp/hpp: FullscreenMode {Windowed, Borderless, Exclusive};
     F11 = cycle_fullscreen(). VERIFIED SDL3 semantics on this platform
     (probe: scratch w3d_ref/probe_fs.cpp): SDL_SetWindowFullscreenMode
     (win, nullptr) is a silent no-op; the reliable paths are
     SDL_SetWindowFullscreen(win, true) [enters fullscreen with the
     stored mode; NULL = borderless] and SDL_SetWindowFullscreenMode(win,
     mode) called WHILE already fullscreen [switches to exclusive,
     async — SyncWindow after]. The stored mode persists after leaving
     fullscreen, so the cycle clears it before entering borderless. If a
     driver lacks exclusive the cycle latches (exclusive_unavailable_)
     and degrades to windowed<->borderless, logged once.
   - main.cpp: --res-scale S (clamped 1..4), --blit-filter
     linear|nearest|integer, F11 in both event loops (legacy + scene)
     with a console line on mode change.
   - Tests: w3d_window_tests (tests/test_window.cpp) drives
     cycle_fullscreen() against the real display; skips headless. On the
     N1X the full cycle passes: windowed -> borderless -> exclusive ->
     windowed -> borderless (7 checks).
   - Evidence (scratch/w3d_ref): ws3_s2_internal.bmp (640x400 frame),
     ws3_win_s2_linear.bmp / ws3_win_s2_nearest.bmp (800x400 window,
     80px side bars), ws3_win_s4_linear.bmp (960x640 window, 20px top/bot
     bars, 0.75x downscale). All verified by eye + programmatic bar
     measurement.
   - Bench (N1X, --sod level 1, scripted 4000 frames, last 1s window,
     640x400 window, unthrottled): S=1 ~1600 fps (64k px), S=2 ~735
     (256k), S=3 ~517 (576k), S=4 ~323 (1024k). 4x = 16x pixels but only
     ~5x the time of 1x (bandwidth/compute mix); every scale clears 60
     fps by a wide margin, so 4x is free to offer.
   - NOTE: injected keyboard input (SendInput / PostMessage WM_KEYDOWN)
     does NOT produce SDL key events on this box (WM_CLOSE via
     PostMessage does reach SDL — the pump works). F11 e2e verified by
     w3d_window_tests + the 3-line handler; manual keypress confirmed by
     the user 2026-11-16 (also exercises the live resize/swapchain
     rebuild, since borderless resizes the window).
4. Config: JSON writer/parser, load/save, live-apply hooks; options
   screen sections.
   DONE e4d981c (2026-11-16; all kickoff decisions as confirmed; see notes
   below).
   Implementation summary:
   - src/app/config.{hpp,cpp}: pure C++ (no SDL/Vulkan — headless
     testable). v1 schema (video/audio/controls/gameplay; key order
     fixed). Hand-rolled JSON: STRICT parser (RFC 8259 shape; malformed
     -> error + note, never a partial value) + TOLERANT mapping
     (missing key/wrong type -> field default; out-of-range -> clamped;
     enum by name (case-insensitive) or number; unknown keys dropped on
     round-trip). Deterministic writer (2-space indent). load_config /
     save_config take a CALLER-SUPPLIED path (save = <path>.tmp +
     rename, no torn files); default_config_path() =
     %APPDATA%\Wolf3DRemake\config.json. CliOverrides applies --res-scale
     / --blit-filter / --no-fog for the run only and never touches the
     file (harness determinism).
   - scene.{hpp,cpp}: Scene::Pause + Scene::Options. Title is now a
     3-item menu (NEW GAME / OPTIONS / QUIT; the original any-key is
     retired per Decision 1's modern menu). Game: Esc -> Pause. Pause:
     RESUME / OPTIONS / QUIT TO TITLE; Esc resumes. Options: 4 tabs
     (1-4 or tab keys; mouse hover highlights, click selects, click the
     selected row again to cycle), rows cycle with wrap; audio rows +
     difficulty carry "(PENDING)" (stored-only: device = WS5, difficulty
     = WS7). Esc returns to the scene that opened Options (the menu
     restarts at its top item). from_name("options:<tab>") harness hook
     for per-tab menu shots.
   - Live-apply (main.cpp scene loop): on take_config_dirty() diff
     against the applied state — res_scale, scale_filter,
     fullscreen_mode (window.set_fullscreen; driver degradation is
     written back so the screen follows reality), show_fps,
     mouse_sensitivity (LiveInput multiplier, clamped 0.1..10). Audio +
     difficulty apply nothing yet. F11 stays above the machine and
     syncs cfg without triggering a save.
   - window.{hpp,cpp}: public set_fullscreen() = the WS3 cycle logic as
     enter_borderless()/enter_exclusive() (latched exclusive
     degradation). input.{hpp,cpp}: LiveInput::set_sensitivity().
   - Save policy: interactive runs only (no --frames / --scene /
     --menu-shot / --script). Save on every user change + on clean exit
     (first boot rewrites the effective defaults). CLI flags override
     the loaded config for the run, never persisted.
   - Tests: w3d_config_tests (tests/test_config.cpp, 97 checks):
     parser (escapes, surrogates, malformed battery), round-trip,
     tolerant mapping (clamps, name/number enums, wrong types,
     unknown-key drop, version), file I/O (missing/empty/garbage/
     partial/overwrite), CLI precedence. w3d_scene_tests rewritten
     (201 checks): full Title/NewGame/LevelIntro/Game/Pause/Options
     flow, mouse against the shared layout, options value cycling /
     tabs / dirty flag / from_name hooks, MenuDraw counts + centering.
     All 7 suites green: 2464 checks, 0 failures, 0 warnings.
   - Evidence (scratch/w3d_ref): ws4_title.bmp, ws4_pause.bmp,
     ws4_opt0..3.bmp (each tab, by eye: correct values, PENDING on the
     stored-only rows, centering intact). First-boot interactive run:
     created %APPDATA%\Wolf3DRemake\config.json with the defaults on
     clean exit (verified by content). Harness runs (--menu-shot /
     --scene): no config dir created (verified).
   - Invariants held: scripted harness unchanged (legacy loop reads the
     loaded cfg; CLI overrides fold in; render path identical); S=1
     pixel-diff baseline untouched by this workstream; no new runtime
     dependencies; nothing written outside %APPDATA%\Wolf3DRemake.
   KICKOFF NOTES (WS4, superseded by the DONE summary above — kept for
   the decision record):
   - Current state: zero persistence — all video options are CLI flags
     (main.cpp Args: --res-scale, --blit-filter, --no-fog, --win, ...).
     Scene machine (src/app/scene.*) has Title/NewGame/LevelIntro/Game +
     the full-res menu pass (menu.comp; MenuDraw POD static_assert'd
     std430, element 80 B / frame 1320 B). Live-apply plumbing for video
     already exists: renderer.set_res_scale(), set_blit_filter(),
     window.cycle_fullscreen()/fullscreen_mode(). No Options scene, no
     config file, no %APPDATA% writes anywhere yet.
   - Change: new src/app/config.* — pure C++, no SDL (testable headless),
     minimal hand-rolled JSON writer + tolerant parser (no new
     dependency, per plan 4.4). File: %APPDATA%\Wolf3DRemake\config.json
     (env APPDATA; create dir on first write). version field = 1;
     missing/corrupt file -> defaults + one log line + rewrite; unknown
     keys dropped on round-trip (document). Save on change + on clean
     exit (explicit flush at quit, not atexit — console app). CLI flags
     override the config for the current run and NEVER write the file
     (the scripted harness must stay deterministic; bench flags included).
   - Schema v1 (plan 4.4): video {res_scale 1-4, scale_filter
     linear|nearest|integer, fullscreen_mode windowed|borderless|
     exclusive, show_fps bool}; audio {master/music/sfx 0-100, music_on,
     device_id} (STORED ONLY until the WS5 device lands); controls
     {mouse_sensitivity, bindings} (the bindings EDITOR is WS9);
     gameplay {difficulty — applies in WS7 with events/score; fog —
     live, reuses the --no-fog plumbing}.
   - Options scene: Scene::Options in the scene machine (reachable from
     Title + Pause), sections as tabs Video/Audio/Controls/Gameplay,
     live-apply on change: video -> renderer setters + window mode; fog
     -> renderer flag; everything else stored-only with a "pending"
     visual. MenuDraw POD grows — re-run the std430 static_assert and the
     scene centering test after any layout change (audit a93a1e2 trap:
     centered widths derive from strlen).
   - Tests: new w3d_config_tests suite: parse/serialize round-trip,
     corrupt/missing/malformed tolerance, unknown-key drop, default
     rewrite, version field, CLI-override precedence. All existing 2224
     checks stay green.
   - Invariants: scripted harness output unchanged (config must not
     alter the render path when CLI flags are given); S=1 stays 0/64000;
     no new runtime dependencies; nothing written outside
     %APPDATA%\Wolf3DRemake.
   - Traps to carry (skill): menu element len = stored char count;
     SDL3 key names CAPITALIZED; one-shot command buffer for
     constructor-time GPU work; keep the menu pass on SSBOs (UBO
     256-byte alignment if anything new touches a UBO).
   - WS4 kickoff decisions — CONFIRMED by the user 2026-11-16 (all as
     recommended): (a) audio + gameplay sections stored-only in WS4 (the
     device is WS5, difficulty applies WS7); (b) show_fps wired in WS4
     (the per-second fps line exists in both event loops; it now follows
     video.show_fps) and dropped from WS10 polish; (c) Controls tab in
     WS4 = mouse sensitivity only (LIVE, wired into LiveInput), bindings
     omitted until WS9 ships the editor.
5. Audio device: miniaudio in .build/deps; pull callback; music loop;
   SFX voices; volume/device settings wired.
   DONE 0e1a6f3 + 2d16db2 (2026-11-16) — miniaudio v0.11 header pinned
   in fetch_deps.py; app/audio_device.* (pull callback, device list,
   stats line at exit); sim per-tick events -> panned SFX voices;
   level music on level entry; volumes + music_on live-applied from
   options (device row stored-only). Verify-by-ear (2026-11-16):
   gunfire/doors/music confirmed correct; PCM SFX untested.
6. Gamepad: mapping table, deadzone, rumble, disconnect handling; menu
   navigation via gamepad (verify the Steam Deck path if hardware
   available).
   DONE 89082d4 (2026-11-16) — standard mapping (digitalized stick,
   deadzone 0.25; A/B/Start; D-pad + stick menu nav with repeat),
   damage-only rumble, no config keys. WS4 Esc->Pause routing gap
   fixed. See the status line at the top; hardware playtest pending.
   KICKOFF NOTES (WS6, superseded by the DONE summary above — kept
   for the decision record):
   - Baseline: ZERO gamepad code in the repo (recon 2026-11-16: no
     SDL_INIT_GAMEPAD, no gamepad events anywhere). LiveInput
     (src/game/input.*) aggregates keyboard+mouse into the per-tick
     SimInput (bool move/turn bits + one-shot activate/shoot); the
     scene machine consumes key strings + mouse in both event loops.
     SimInput is BOOL all the way down: kSpeed/kTurnSpeed are pinned
     per-tick constants, so there is no analog magnitude to carry.
   - Design: extend LiveInput with on_button(code, down) / on_axis(code,
     value). Left-stick X digitalized (deadzone 0.25) -> turn bits,
     left-stick Y (inverted: push up = forward) -> forward/back bits,
     OR'd into the same held_ mask as keyboard. A/B button EDGES -> the
     same one-shot shoot/activate pipeline as key-down events (press =
     one shot; holding does not re-fire — matches current keyboard and
     mouse behavior; there is no hold-fire in the engine today). Start
     handled app-level as the Esc equivalent (pause in game, back in
     menus). Menu navigation: stick/D-pad synthesize the same key
     events as arrows (up/down = item, left/right = tab) with repeat
     (delay ~16 ticks, period ~8); A = Enter, B = Esc-equivalent.
     Rumble: sim Event::Rumble -> SDL_RumbleGamepad (damage only).
     SDL wiring in BOTH main event loops: SDL_INIT_GAMEPAD +
     ADDED/REMOVED/AXIS_MOTION/BUTTON_DOWN/UP events; REMOVED = log +
     clear state (keyboard keeps working). No config schema change
     (standard mapping hardcoded; per-button gamepad rebinds stay P6
     per the phase decision).
   - Tests (headless, pure C++): deadzone math + stick-Y inversion,
     button edge detection (down/up/down; no re-fire on hold),
     gamepad+keyboard OR-merge, scene-menu navigation via synthetic
     gamepad key events (extend w3d_scene_tests / w3d_tests).
   - Steam Deck: standard mapping via SDL's gamepad DB; Deck layout is
     Xbox-style so A/B/X/Y fall out automatically. Verification on a
     Deck only if hardware is attached (it is not on this box); any
     pad works for the local test.
   - Decisions — CONFIRMED by user 2026-11-16 (all as recommended):
     (1) digitalized sticks, right stick unused; (2) A = shoot,
     B = activate, Start = Esc, A/B = menu select/back, D-pad + stick
     = menu nav; (3) damage-only rumble; (4) no config keys (standard
     mapping hardcoded; per-button rebinds stay P6).
7. HUD: face/counters/keys/level name/message line drawn on-frame (scaled
   by res_scale); sim event queue feeding messages + SFX.
   KICKOFF NOTES (WS7b, 2026-12-11 — recon against the 1992 id release
   source in scratch/w3d_ref/idsrc; see the DONE entries for evidence):
   - SCOPE (user decision PENDING on order; proceeding with the
     recommendation, HUD first, enemy AI directly after):
     (a) the authentic status bar (original 1992 layout), res_scale-scaled;
     (b) the message line (plan inventory item);
     (c) the 1992 enemy AI: state machine (stand/patrol/pain/shoot/chase/
         die), 8-direction tile movement (TryWalk + door wait), chase/
         dodge/path direction selection, sight (CheckSight/CheckLine/
         SightPlayer/FirstSighting), enemy T_Shoot/T_Bite, DamageActor
         (double damage on un-alerted, pain states), and the 1992 door
         model (areas + 300-tick hold-open) that the AI depends on.
   - STATUS BAR LAYOUT (idsrc WL_AGENT.C StatusDrawPic/DrawFace/
     LatchNumber/Draw*: x in 8x8 TILE units, y in PIXELS from the bar
     top; the bar = STATUSBARPIC (chunk 86) 320x40 at rows 160..199):
       level  LatchNumber(2,16,w2,mapon+1)   score  (6,16,w6)
       lives  (14,16,w1)                     health (21,16,w3)
       ammo   (27,16,w2)                     weapon (32,8, 91+weapon)
       gold key (30,4), silver key (30,20): 96/97 held else NOKEY 95
       face   (17,4): health>0 -> 109+3*((100-health)/16)+faceframe
                     (faceframe 0/1, 1992 UpdateFace); health==0 ->
                     FACE8APIC 130; chaingun pickup -> GOTGATLINGPIC 131.
       LatchNumber: right-justify in width with N_BLANKPIC (98) pads,
       digits N_0..N_9 = chunks 99..108, left-clip overflow.
     Chunk indices from idsrc GFXV_WL6.H (base VGAGRAPH, 132 pics —
     matches the P5.1 pictable golden). PLAN CORRECTIONS (fidelity):
     (1) the original draws the 2-digit LEVEL NUMBER, not a level name
         (in-game text names live on the intro screen, WS8);
     (2) the original has NO gold counter (score instead; the plan
         inventory's "gold" is subsumed by the score formula);
     (3) the 1992 BASE game has NO in-game text message line at all
         (no message code anywhere in the release source; locked door =
         NOWAYSND, pickups = sound only). The plan inventory (user-
         confirmed 2026-11-14) keeps the message line: implement it in
         the Spear-era style (white font, bottom of the 3D view, above
         the bar), fed by the sim's existing Message events, ~200-tick
         (2.9 s) display, new message replaces old; note it as a
         plan-approved base-game addition.
   - HUD IMPLEMENTATION: pure C++ compositor (src/render/hud.*),
     testable headless — composes the (320*S x 40*S) bar and the
     (320*S x 10*S) message strip into RGBA buffers from pre-expanded
     VGAGRAPH tiles (kVgaGamepal), nearest-upscaled by S (pixel (x,y) =
     tile pixel (x/S, y/S)); the renderer uploads the buffers into the
     internal image after the 3D pass (vkCmdCopyBufferToImage; internal
     image gains TRANSFER_DST usage) before the window blit. No new
     compute pass (avoids the ARM64 driver quirks; CPU cost is trivial).
     --no-hud CLI flag (run-only): the S=1 pixel-diff baseline vs the
     JS reference stays valid (the reference has no bar); default ON in
     the Game scene. HUD state = sim PlayerState + RunState + the
     app-side message (text, ticks remaining, decremented per sim tick).
   - ENEMY AI (1992, idsrc id_wl_state.c / id_WL_ACT2.C / id_WL_ACT1.C /
     WL_PLAY.C / WL_GAME.C — the derivation reference for the port):
     * dirtype order: EAST=0, northeast, north, northwest, west,
       southwest, south, southeast, nodir=8 (the 1992 enum is NOT
       N/E/S/W order); opposite[] and the diagonal[][] lookup table are
       in id_wl_state.c. Enemy map dir offsets: 0=E 1=N 2=W 3=S
       (dirtype = offset*2), matching our classify_actor (m1-band)%4.
     * State machine (DoActor, WL_PLAY.C): ticcount==0 states run
       think every tick (stand: T_Stand=SightPlayer); timed states
       decrement, on exit run state->action, advance to ->next (tictime
       0 = immediately think). Per class (id_WL_ACT2.C): stand
       (tictime 0), path1..4 (20/15/20/15 + 5-tick rests, T_Path),
       pain/pain1 (10 tics -> chase; picked by hitpoints parity),
       shoot1..3 (T_Shoot on frame 2; SS fires 3 shots in 9 frames),
       chase1..4 (10/8/10/8 + 3-tick rests, T_Chase or T_DogChase),
       die1..N (A_DeathScream at die1 exit — WS7a already carries the
       scream delay; merge the die frames into the state machine).
     * Spawn (WL_GAME.C dispatch + id_WL_ACT2.C): stand band (offsets
       0-3) vs patrol band (4-7); patrol spawns moved ONE tile in the
       facing direction; speed SPDPATROL=512 (dog SPDDOG=1500);
       difficulty-gated bands (hard-only 180+ / medium-only 144+ fall
       through); floor value 106 = AMBUSHTILE -> FL_AMBUSH (stands put,
       area taken from a neighbor). Bosses 160/178/179/196/197/214/215
       (base: chase+shoot states exist; specials like the death cam and
       Gift/Fat projectiles stay documented debt).
     * FirstSighting: per-class sight sound (HALTSND/SPIONSND/
       SCHUTZADSND/DOGBARKSND; mutant silent) + chase state + speed
       x3/x5/x4/x2/x3 + FL_ATTACKMODE|FL_FIRSTATTACK; SightPlayer:
       reaction delay guard 1+rnd/4, officer 2, mutant 1+rnd/6,
       SS 1+rnd/6, dog 1+rnd/8; area gate + madenoise (true while the
       player fired this tick) + ambush.
     * Movement: 8-dir tile walk; TryWalk checks the actorat grid
       (CHECKDIAG/CHECKSIDE; dogs check the diagonal cell only) and
       doors (opens the door, waits for dr_open, distance=-doornum-1);
       SelectChaseDir (toward player, no turnaround on first try),
       SelectDodgeDir (5 candidate dirs, randomize, turnaround last),
       SelectPathDir (MAPSPOT(x,y,1)-90 = arrow 0..7, i.e. the SECOND
       map plane holds the patrol arrows); MoveObj backs out of the
       player's MINACTORDIST box; speed*tics budget while-loop with
       tile-center snap at each goal.
     * Sight: CheckSight (MINSIGHT=0x18000 proximity = automatic; dir
       half-plane check; CheckLine = the 1992 tile DDA with
       doorposition leading-edge test — needs the 1992 door model).
     * Combat: T_Chase attacks with chance 300 at <=1 tile (or
       (tics<<4)/dist) when CheckLine; T_Shoot: dist=Chebyshev, SS
       dist*2/3, hitchance = 256-16*dist (visible) / 256-8*dist
       (hidden) walk, 160-... when the player runs (thrustspeed>=
       RUNSPEED=6000); damage rnd/4 (<2), rnd/8 (<4), rnd/16 (else);
       per-class fire sound; dog T_Bite (<=1.5-cell box, chance 180,
       rnd/16). FL_VISABLE approximated by the sim-side on-screen test
       (the 1992 flag is set by the renderer's draw pass — document).
     * DOOR MODEL (idsrc id_WL_ACT1.C — prerequisite for the AI):
       actions closed/opening/open/closing; doorposition 0..0xffff
       sliding tics<<10 (64 ticks to open, 64 to close); OPENTICS=300
       hold-open then CloseDoor (refuses while an actor box overlaps
       the door line; re-opens if something is inside while closing);
       areas: plane1 floor value - AREATILE(107) = area 0..36,
       doors increment/decrement areaconnect[37][37] at first-open /
       full-close, ConnectAreas BFS from the player's area recomputed
       on every transition; OPENDOORSND/CLOSEDOORSND only in connected
       areas. USER-VISIBLE CHANGE: doors now auto-close ~4.3 s after
       opening (the current model leaves them open) — the 1992
       behavior; door SFX timing and the renderer's door shift
       (DoorTimer.t -> doorposition/0xffff) follow the new model.
     * Player damage: TakeDamage (gd_baby points>>2; health 0 = death
       event + freeze — the death screen is WS8); face/health redraw
       via the HUD (app-side, event-driven).
     * Determinism: US_RndT draws in the 1992 call order (SightPlayer
       delay draws, T_Chase chance draw, T_Shoot hit/damage draws,
       SelectDodge/Chase randomize draws) — same fixed-seed table the
       sim already uses; tick order: player first (the 1992 actor list
       starts with the player), then actors in spawn order, doors
       before actors (MoveDoors precedes DoActor in PlayLoop — note:
       our current order is doors-then-player; reconcile and pin).
     * Acceptance: per-tick goldens (state transitions, direction
       selection with a fixed seed, sight/door/area cases, bite and
       shoot damage, door position/area timeline), a scripted E1M1
       matrix (guard sight/chase/door-open/shoot; dog bite) verified by
       eye on PNG conversions, all 7 suites green, README + skill
       updated in the same commits as any flag/keymap change.
   - WS7b AI SLICE 1 DONE (2026-12-15): guards only — spawn dispatch
     (stand vs patrol bands per WL_GAME.C fall-through; patrol = path1 +
     one-tile shift), the 1992 DoActor state machine (WL_PLAY.C), the
     walker state table (WL_ACT2.C: 20/15-tic path states + 5-tic rests,
     pains, shoot, chase, die), TryWalk/SelectPathDir/SelectChaseDir/
     SelectDodgeDir/MoveObj (WL_STATE.C), T_Path with door waits. Tick
     order pinned: move_doors, player, AI, Things (PlayLoop: the player is
     DoActor object 0). Sight (CheckSight/CheckLine/SightPlayer/
     FirstSighting), chase, combat and the dog/officer/SS/mutant tables
     land with slice 2 (ai_sight_player is a stub). Deviation 5: TryWalk
     commits the destination cell only on success (the 1992 code leaves
     tilex/tiley mutated on failure). Goldens: test_sim.cpp
     ai_guard_patrol_1992 (exact 16.16 position after 40 ticks, stand
     stillness, door wait + walk-through, blocked nodir stop); the scream
     golden in shoot_kills moved one tick earlier (the pinned order
     decrements the scream countdown on the kill tick).
   - WS7b DOOR MODEL DONE (2026-12-14): the sim Door state machine is
     ported from id_WL_ACT1.C: dr_closed/opening/open/closing with
     doorposition 0..0xffff sliding 1024/tic (64 ticks each way),
     OPENTICS 300 hold-open then auto-close, close refusal, and the
     area graph (areaconnect[37][37] seeded at the player's spawn area,
     ConnectAreas BFS recomputed on every transition, area_by_player
     query). Open/close SFX gated by areabyplayer; locked doors refuse
     via operate (NOWAYSND + message line). Level parsing carries the
     door spawn metadata (plane0 90..101: even = vertical,
     lock = (tile - base)/2 per WL_GAME.C). Tick order pinned:
     move_doors before actors (1992 PlayLoop). The renderer's door
     shift reads doorposition/0xffff. DEVIATION 4: the close refusal
     box is widened to kMinActorDist (1 cell/axis) to match the
     closed-door solid box in try_move — the literal 1992 0.5+MINDIST
     box lets the close start while the player still overlaps the
     solid box, pinning them against the closing door (found by the
     door_model_1992 golden, 2026-12-14). Goldens:
     tests/test_sim.cpp door_model_1992 (open timeline + area connect +
     gated sound, hold-open/auto-close, silent unconnected area, close
     refusal); walk_all_maps transcripts unchanged (byte-identical).
  - WS7b MATRIX RUN (2026-12-15): the scripted E1M1 matrix now runs end
    to end: walk east, open the door, push in, shots — a guard hears the
    madenoise through the opened area connection and arrives in a chase
    pose in view (window shot e1m1_c5: guard walk frame, opened door
    panels, dead-guard prop, HUD intact). FOUND + FIXED on the way: the
    script parser implemented the hold-fire form as "START shoot END"
    while the header (and every caller) documents "START END shoot" —
    the documented form fell through to the movement branch and was
    silently dropped (ammo never moved). main.cpp now accepts both.
  - WS7b AI SLICE 2 DONE (2026-12-14): full enemy AI for the five regular
    classes (guard/officer/SS/dog/mutant; bosses stay static, TODO with
    boss AI). Sight: CheckSight (area gate, MINSIGHT auto-sight, cardinal
    facing gate, CheckLine trace), CheckLine (x- then y-major 1/256 trace;
    the 1992 door-unit quirk replicated exactly), SightPlayer (per-class
    temp2 reaction delay, madenoise hearing, ambush requires CheckSight),
    FirstSighting (per-class shout + chase state + speed multiplier
    guard x3 / officer x5 / SS x4 / dog x2 / mutant x3 +
    FL_ATTACKMODE|FL_FIRSTATTACK). Chase: SelectChaseDir/SelectDodgeDir,
    T_Chase (shoot-chance roll into the shoot chain, else dodge-move).
    Combat: T_Shoot (hitchance by player speed/FL_VISABLE, damage by
    distance band), T_Bite (dog jump2 exit; MINACTORDIST box + 180/256
    roll), DamageActor (madenoise, non-combat double-damage fudge, pain
    state by hitpoint parity), TakeDamage (kRecruit quartering, health 0
    freezes the loop). The dog/officer/SS/mutant walker tables incl. the
    dog jump/bite chain. DEVIATION 6: the 1992 SpawnStand switch has no
    en_dog case (stand-dog tiles fall through and corrupt the previously
    spawned object); this port spawns a stand-state dog at SPDDOG. BUGFIX:
    CheckLine's pre-advance was ++xt2/++yt2 instead of xt2 += xstep /
    yt2 += ystep — leftward/upward traces ran the coordinate to -inf (the
    int wrap let them "finish" after billions of iterations: a ~3 s/tick
    stall on E1M2, found with the walk probe). Goldens: test_sim.cpp
    ai_sight_combat_1992 (sight -> temp2 -> FirstSighting -> chase; enemy
    T_Shoot damage; dog T_Bite), fixed-seed from the headless sim.
    shoot_kills re-pinned for slice 2: the guard is in combat after the
    first shot (FL_ATTACKMODE), so the second shot is not doubled (-31,
    not -61) and the live AI's madenoise draws shift the scream to index 1
    (22, not 76). ai_guard_patrol_1992's player start moved past MINSIGHT
    and behind each guard's facing (test 4 adds a closed door) so the
    patrol goldens stay isolated from the new sight. All 7 suites green.

8. Screens: level intro, score, death, episode end, high scores (persist).
   - WS8 SLICE 3 DONE (2026-12-15): episode-end screen (episode name +
     kills/treasures/secrets + TOTAL SCORE) after the episode's last
     level (the Score scene's boundary confirm now lands there instead of
     Title), then the persisted high-score table: highscores.json beside
     config.json (separate file per the plan), 50-entry table (size
     assumed until confirmed from public docs), lazy load with
     corrupt/missing -> defaults, name entry (8 chars, Enter confirms,
     empty -> PLAYER) when the run qualifies, view otherwise; the title
     menu gains a HIGH SCORES item (4 items; mouse + keyboard). Goldens:
     test_scene.cpp highscores_flow (title item, episode boundary ->
     EpisodeEnd -> EnterName -> insert -> save -> reload -> zero-score
     non-qualification) + re-pinned title/options/mouse/layout tests for
     the 4-item menu. Menu-shot evidence: ws8_ee/ws8_hs (by eye, clean).
     Deviation 7: the 1992 episode-end card is an internal-res graphic;
     per Decision 1 the screens are full-res modern text.
9. Rebind UI: action list, capture state, conflict rules, reset, persist.
10. Polish within scope: F12 screenshot (stb_image_write), difficulty
    semantics, episode select names. (show-FPS moved to WS4 per the
    2026-11-16 kickoff decision.)
    DONE: F12 PNG screenshot via a built-in zero-dep stored-deflate encoder
    (src/util/png.cpp, 5e9364c) rather than stb_image_write — same
    acceptance, no image dependency; difficulty semantics already apply via
    the WS7a per-type HP + player-damage tables; the four episode-select
    names are present (WS10 re-verifies them against the original).
11. Tests + acceptance (below). Keep all 659 existing checks green.

Suggested branch: phase-5-ui-hud (naming convention: no acronyms —
"ui-hud" matches the PLAN.md phase name).

## 6. Acceptance criteria (Phase 5)

- Full play loop: title -> new game (episode select) -> level intro ->
  play with correct HUD (face follows health, ammo/health/gold/keys
  correct, messages appear) -> shoot/doors/pickups audible with
  positional SFX and per-level music -> level exit -> score -> next
  level; death -> death screen -> restart works; episode-end screen.
- Menus navigable by keyboard, mouse, AND gamepad; pause menu via Esc
  and Start.
- Internal resolution 1x/2x/3x/4x selectable from options; 1x default and
  pixel-identical to the Phase 3 baseline (pixel-diff harness unchanged);
  2x-4x render cleanly (by eye, plus a screenshot at 2x as evidence).
- Rebind UI: change a binding, use it in-game, survives a restart; fresh
  config = built-in reference keymap; reset-to-defaults works.
- F11 cycles window modes; blit filter (linear/nearest/integer) applied
  from options; window resize keeps 8:5 letterbox.
- Settings survive a restart (config round-trip test); corrupt config ->
  defaults without crash; high scores persist.
- Audio settings audible: volumes, music on/off, device change.
- Tests: new unit suites (scene transitions, config round-trip, scale
  math, gamepad mapping, event queue, rebind conflict rules) + existing
  659 stay green.
- Visual evidence: tile-sheet PNG dumps of decoded VGAGRAPH art matching
  original screenshots; in-game HUD/screenshot comparison by eye (no
  reference engine exists for HUD).

## 7. Risks / open items

- VGAGRAPH layout unknown until probed (formats.md open item #1);
  VGADICT (open item #2) only if 4-bit tiles need the dictionary.
- Original text content (level names/intros, SFX index->name table,
  level->music mapping, score formula, difficulty multipliers, high-score
  table size) lives in the original EXE — transcribe from public
  screenshots/docs; every transcription is a verify-by-play item.
- 4x internal (1280x800) = 16x the pixel count of 1x on ARM64 — RESOLVED
  (WS3 bench): ~323 fps on the N1X, sublinear in pixel count; option
  kept, no cost caveat needed.
- Exclusive fullscreen on Windows ARM64 — RESOLVED (WS3): works on the
  N1X (verified by w3d_window_tests); the latched windowed<->borderless
  degradation covers drivers without it.
- miniaudio on ARM64 Windows: single header, expected to compile clean;
  OPL2 render cost per 48k pull callback — benchmark, add ring-buffer
  pre-render if >~5% CPU.
- Menu font choice: embedded public-domain bitmap font (keep dependency
  story clean); stb_image_write for F12 PNG (SDL3 has no PNG exporter —
  one build-time header; flag at kickoff if the dependency rule is read
  strictly).
- Rebind edge cases: OS-reserved keys, sticky modifiers — rule: any key
  SDL3 reports may bind; modifier-only rejected; document in UI.
- Steam Deck verification only if hardware is available; standard mapping
  is the documented path regardless.
- HiDPI verification only possible if a HiDPI display is attached.

## 8. References

- docs/PLAN.md (phase list, stack, repo layout, rules)
- docs/formats.md (VGAGRAPH/VGAHEAD/VGADICT entries, open items)
- docs/phase-3-status.md (pixel-perfect pipeline, screenshot harness)
- src/render/window.* (SDL3 + Vulkan surface), src/game/input.* (keymap,
  LiveInput — the built-in default binding table), src/audio/mixer.*
  (float32 stereo API), src/w3d/* (OPL2, IMF, AudioBank, maps, palette)
- tools/w3d_audio_dump.cpp + scratch WAV evidence (SFX verification by
  ear)
- Game data: C:\Program Files (x86)\Steam\steamapps\common\Wolfenstein
  3D\base\{VGAGRAPH,WL6;VGAHEAD,WL6;VGADICT,WL6;AUDIOT,WL6;AUDIOHED,WL6}
  (+ base/m1 for SOD)
- wolf3d-remake skill (build: cd .build && cmd /c build_arm64.bat;
  test suites; conventions)
- miniaudio: https://miniaud.io (single header, no deps)
- SDL3 Game API: SDL_AddGamepad / SDL_EVENT_GAMEPAD_* (SDL3 3.4.x);
  SDL's gamepad database includes the Steam Deck controller
