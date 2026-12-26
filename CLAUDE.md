# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

A fork of DICE (Discrete Integrated Circuit Emulator), which simulates CPU-less arcade games at the chip/gate level from their schematics. This fork adds Sega's *Monaco GP* (1979, `monacogp`, still in progress), ports the app to x64 Visual Studio and SDL3, and replaces the old phoenix GUI with Dear ImGui, including a signal trace debugger.

## Build and run

C++20. Windows (x64, Visual Studio 2026, toolset v145) is the main platform, Linux also works (see below). Build `dice.sln` in Visual Studio, or from PowerShell:

```powershell
$msbuild = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -find 'MSBuild\**\Bin\MSBuild.exe'
& $msbuild dice.sln /m /v:m /nologo /p:Configuration=Debug /p:Platform=x64
```

```powershell
.\build\dice.x64_Debug\dice.exe monacogp -window -debug
```

- Output goes to `build\dice.x64_{Debug,Release}\`.
- The first argument is a game's `command_line` name from `game_list.h`. `-debug` enables the debugger, which **starts paused** (press Run or Step). The pause menu can also restart the game with or without it. F9 hides and shows its windows. Without a game name, the list of games opens. With one, it starts in fullscreen unless there is `-window`.
- The Win32/x86 configurations are not set up, don't use them.
- There are no tests or linter. Verify a change by building, running a game headless (see below), and checking the log for `WARNING:`/`ERROR:` lines. `log_print` (`log.h`, `std::format` syntax) writes to the debugger's Console window and to `OutputDebugString`, not stdout.
- ROMs are zips in `roms/`, looked up next to the exe and then in `../../roms/`. ROMs match by CRC first, then by name. A missing ROM reads as `0xff`. `RomDesc::check` finds them before a game starts, the menu shows them and the log has an `ERROR:`.
- New source files must be added to `dice.vcxproj` and `dice.vcxproj.filters` by hand. The `Makefile` finds them on its own.

### Linux

The `Makefile` is for Linux, with g++ 13 or newer and SDL 3 from the system. The user has an Ubuntu 26.04 in WSL2 with everything installed. Keep the object files out of `/mnt/c`, it is slow:

```bash
wsl -d Ubuntu-26.04 -e bash -c 'cd /mnt/c/code/dice && make -j24 BUILD=$HOME/dice'
```

- `$HOME/dice` has a link to `roms`. The settings are in `~/.config/dice`.
- Check there after larger changes: MSVC accepts missing includes and other things that g++ doesn't.
- All games have the same sound as on Windows and the same picture (at most 1 of 255 different). Only in `monacogp`, edges of colors are sometimes one pixel beside those on Windows, with any driver of Mesa. The simulated signals are the same. Probably `finish_rgb_frame`: its texture is stretched with `GL_NEAREST`, and drivers round differently when a pixel is exactly between two lines.
- Mesa uses software rendering (llvmpipe) in WSL unless it is told to use the GPU: `GALLIUM_DRIVER=d3d12`, for the NVIDIA card also `MESA_D3D12_DEFAULT_ADAPTER_NAME=NVIDIA`. Measure only with it. The golden game then takes 4.8 ms per frame, on Windows 5.0 (9950X, 4 threads), and 5.9 with llvmpipe. Binding the process to 8 cores with `taskset` is slower.
- macOS is built by GitHub (`.github/workflows/macos.yml`), for Intel and Apple Silicon. It also runs all games without a window, only `monacogp` and `steeplechase` have their ROMs there. The artifacts have pictures (also of the menu), sounds and logs. Sounds are identical to those of Windows, pictures differ a bit at edges. On a Mac, the window must not be resized while it is hidden, otherwise its picture is garbled. No Mac is available for other tests. Vector instructions are in `simd.h`, for SSE2 and NEON. Keep the files for it: `ui/Info.plist`, `ui/icon.icns` (`make osx`), `chips/video_cgl.h` and those in `extern/manymouse`.

### Headless runs (`headless.cpp`)

Runs a game without UI, as fast as possible, and writes what it produced:

```powershell
.\build\dice.x64_Release\dice.exe monacogp -window -headless 600 -screenshot out.bmp -log out.txt -vcd out.vcd -probe B78.IC88,8
```

- `-headless <ms>` is emulated time. Use Release builds; `monacogp` runs faster than real time there.
- `-interval <ms>` also writes `out_<ms>.bmp` along the way. One run with it is cheaper than several runs.
- `-vcd` writes all `TRACE`s plus any `-probe` (a `chip,pin` with its board prefix, or a net name). It gets large: about 450 MB for 600 ms of `monacogp`.
- `-key <from>-<to>:<name>` holds a keyboard key down between two times in ms, can be repeated: `-key 7000-7200:5 -key 8000-12000:Up`. Names are those of `SDL_GetScancodeFromName`. What a key does depends on the user's `settings.cfg`, not only on the defaults in `settings.cpp`, so check `input.coin1.button` etc. there (SDL scancodes).
- `-frames <file.csv>` writes the emulated time of each frame, how long it took, and the values of the `-probe`s at its end. Probes cost time, so measure without them.
- `-connect <chip,pin>=<chip,pin|net|VCC|GND>` connects an input to something else than in the netlist, e.g. `B77.IC14,13=VCC`.
- `-wav <file.wav>` writes the sound. For a spectrum, ffmpeg is installed (`showspectrumpic`), but the axis of its logarithmic scale is wrong.
- `-threads <n>` limits the number of threads (see Threads below), 1 turns them off.
- `-scores <file.txt>` loads and saves the high scores of `monacogp` there. Without it, headless runs start without scores and save nothing.
- `-defaults` ignores the configuration files of the user.
- In Git Bash, names like `/SLIP` are changed to Windows paths, set `MSYS2_ARG_CONV_EXCL="*"`.
- Set `SDL_AUDIO_DRIVER=dummy` to avoid sound output.

## Working in this repo

- Commit directly on `main`, don't create extra branches. Still only commit when asked.
- Before asking whether to commit, run a code review (the `code-review` skill) on the pending changes. The user decides what to fix.
- Keep notes and preferences for Claude in this file, not in Claude's private memory folder.

## Architecture

### Descriptions → Circuit → event simulation

1. **Chips** (`chips/*.cpp`, macros in `chip_desc.h`): a `CHIP_DESC(name)` is an array of sub-chips, each with exactly **one output pin**, its inputs and a propagation delay. Sub-chips connect to each other by shared pin number; purely internal pins use `i1`..`i24` (25-48). Each sub-chip becomes one runtime `Chip`.
   - `CHIP_LOGIC` functions are evaluated only at construction, over every input combination, to fill a lookup table. They must be pure functions of `pin`/`prev_pin`/`event_pin`, and table size doubles with each input.
   - Edge-triggered logic needs the clock in `EVENT_PINS` (for `POS_EDGE_PIN`/`NEG_EDGE_PIN`). State needs `PREV_OUTPUT_PIN`.
   - `CUSTOM_LOGIC` chips (video, audio, input, 555s, loggers) instead run a callback on each input change and must do `chip->inputs ^= mask` themselves.
2. **Games** (`games/*.cpp`, macros in `circuit_desc.h`): `CIRCUIT_LAYOUT(name)` is a static netlist of `CHIP`, `CONNECTION`, `NET`, `TRACE`, `SUB_CIRCUIT`, `VIDEO`, `INPUT`, etc.
3. **`CircuitBuilder`** (`circuit.cpp`) turns the netlist into linked `Chip`s. It removes non-custom chips whose outputs are unused and ties unconnected inputs to **GND**, logging both. Real TTL inputs float **high**, so inputs left open in a schematic (7474 set/reset, unused NAND inputs) must be connected to `VCC` explicitly. One output can drive at most 64 chips.
4. **Simulation**: `Circuit::run` pops a time-ordered event queue, in picoseconds (`Circuit::timescale`). `chip.cpp` also detects repeating signal patterns and puts chips to sleep, replaying their cycles. This is the subtle, performance-critical part. If a chip misbehaves or runs slowly because of it, use `OPTIMIZATION_HINT` or `DISABLE_OPTIMIZATION` in the game's netlist.
   - The search for patterns dominates the run time when it keeps failing, drawing is negligible. `LAZY_EVALUATION(chip)` (see `Chip::set_lazy`) skips it for one combinational chip and also unplugs inputs that can't matter, e.g. of a disabled multiplexer. Lazy chips with identical inputs, like the bits of a PROM, are looked up together (`LazyGroup`). If a PROM is always enabled and its output is only gated later, mark that gate with `LAZY_EVALUATION_ENABLE(chip, pin)`, so that everything before it can sleep. The pin may also make only some of the other inputs irrelevant, like black in the priority encoder IC2 or the select input of a multiplexer. Reconnected inputs have their new value at once, so edges can move by a few ns. Parts of a chip that aren't combinational stay as they are, so it also works for the trigger of a 74123. Never make a chip lazy if one of its gates is part of a feedback loop, like the reload of a counter: the loop is then never recognized as repeating and runs at full cost (IC44 in `monacogp`). If only another gate of the chip is in a loop, use `LAZY_EVALUATION_ENABLE_GATE(chip, output, pin)` for the one that isn't (IC80 on `B77`). If the output of a lazy chip only goes to another lazy chip that will simply follow, and so on, the whole chain takes a single event (`Chip::push_lazy`). It is split as soon as something else happens to one of them. A `-probe` or `TRACE` in between ends the chain there. `OPTIMIZATION_BACKOFF` makes the whole circuit search less often. Both are big wins for `monacogp`, but backoff makes e.g. `pinpong` and `cleansweep` several times slower, so measure. The queue size of `OPTIMIZATION_HINT` must be a power of two, or the emulator hangs.
   - `LAZY_EVALUATION_SELECT(chip, pins)` is for multiplexers whose data inputs are often all the same: the select inputs are unplugged then, and the counter that drives them can sleep.
   - `LAZY_EVALUATION_CLOCK(chip, pin)` is for a gate with a clock that never stops, like IC14 with the 7 MHz dots. It learns the period, disconnects the clock and calculates the edges on its own (`Chip::follow_clock`), so there are no events while the gate is closed. Other inputs can change just before an edge, and the real gate swallows such a short pulse: getting that wrong showed up as too many dots on the rough road.
   - Tried without success for `monacogp`: a ring of time slots instead of the sorted event queue (25% slower), inserting into the queue with AVX2 (15% slower, reads right after smaller or larger writes are expensive), `/arch:AVX2`, PGO, batching the OpenGL quads, disconnecting irrelevant inputs of simple gates. The event queue only moves 2.5 entries per event. Cancelled events stay in the queue until their time, a 74123 that is retriggered all the time leaves thousands, so `Circuit::queue_cleanup` removes them when the queue is full. What's left is the number of events, up to 0.8 million per frame in the busiest scenes.
   - After changing `chip.cpp`, compare headless screenshots of all games with a build from before: they are deterministic and should be pixel-identical. To find errors of the pattern detection itself, compare every frame (`-interval 17`) with a reference build that has `optimization_disabled = true` for all chips that are neither lazy nor custom (set at the end of the constructor of `Circuit`). It is about 5 times slower.

5. **Threads** (`pipeline.h`): chips marked with `PIPELINE_STAGE` are simulated on other threads. Each stage has its own event queue (a small `Circuit`), signals go to later stages through ring buffers with their exact time, and a stage never runs ahead of the ones before it, so the result is reproducible (`-threads <n>` for tests, 1 turns it off). Signals can't go back: gates that an earlier stage needs are moved there automatically (the log says how many). Signals that change all the time, like clocks and counters, shouldn't cross, have a `PIPELINE_COPY` of their chip in the later stage instead. A later stage can't unplug chips of an earlier one, so keep gates that switch something off in the same stage as what they switch off. If both the game and the picture need a signal, but the game only in a few places (like the bridge, under the car), have a `PIPELINE_COPY` of its chips for the picture, and make sure that the original can sleep: a single forgotten listener in stage 0 keeps it running. The slowest stage decides.
   - The threads must run on cores with a common cache, not on both chiplets of a Ryzen and not two on one core (`processors.cpp`), otherwise most of the gain is lost.
   - All threads meet at the end of each `Circuit::run`, so use long steps. With the debugger (also `-vcd` and `-probe`), everything runs on one thread. `VIDEO` and the LEDs are in the last stage, which runs on the main thread because of OpenGL.
   - Custom chips must not share data between stages. Chips also change the state of the chips they are connected to (`deactivate_outputs`), so no link may lead to another stage, not even an unused one. `Pipeline` checks that at the start and logs an `ERROR`.
   - After changing something here, compare frames of two runs with the same number of threads (must be identical), and with `-threads 1` (almost identical). Do this **before** measuring, a race once made a wrong picture look much faster. With 4 threads, a few pixels at the edges of dots differ from 1 thread (up to 46 of 1280x800).
   - Tried without success for `monacogp`: a fifth stage that only draws (gains 1% on the rough road), copies of IC119, IC120 and IC72 for the picture in stage 1 (normal road 20% slower), IC15, IC58, IC60 and IC34 in stage 1 (25% slower), IC2 and IC7 in stage 2 (rough road 60% slower), a fifth stage with its own copies of the counters (IC118, IC103) for IC119/IC120 (4.3 ms instead of 3.7), moving the pictures of the cars to stage 1 (the counters on `B77` then run all the time), turning off the search for patterns in the copied counters (3 to 8 times slower).

To add a chip: create `chips/X.cpp` with its `CHIP_DESC`, and declare it in `chip_list.h` (use `CHIP_ALIAS` for pin-compatible parts). To add a game: add it to both lists in `game_list.h`.

### Nets and sub-circuits

- `NET("NAME", chip, pin)` names a chip output. Using a name **without a pin** in `CONNECTION` or `TRACE` means a net lookup.
- Net names are global, and a net's chip must be written with its full board prefix, even inside a sub-circuit. Plain chip names inside a sub-circuit get the prefix added automatically.
- `TRACE` entries only work in the top-level layout, not in sub-circuits. Bus traces list the most significant bit first.

### Monaco GP (`games/monacogp.cpp`)

- The boards are sub-circuits: `board77` (macro `B77`, prefix `"B77."`), `board78` (`B78`), `board97` (`B97`, score, chips are named by their place on the board like `"12C"`), `board98` (`B98`, sound) and the small steering wheel board `board99` (`B99`, sheet L). The top-level `monacogp` layout holds video output and debug traces.
- `icN` macros are chip names. Signal macros start with `_`, with a trailing `n` for active-low, and are grouped by schematic page (A, B, C, ...). They expand either to a net name or to a `chip,pin` pair. Signals that aren't implemented yet are stubbed to `VCC`/`GND` with `// TODO`.
- Schematics are the PDFs in `doc/`. In `monaco gp.pdf`, sheets B-E and M are pages 35-39, A, F, G and H are 31-34. Transcribed connections are marked green and signals orange (A, F, G, M and most of H are not marked yet). `B78` (sheets B-E, M), `B77` (A, F-H) and `B99` (L) are complete. `B97` (I, K, J: pages 28-30) and the sound board `B98` (D-1 to D-7: pages 21-27, in the Gremlin manual D-2 is page 16) are complete too. `monaco gp (gremlin).pdf` has the same sheets (A, F, G and H are pages 25-28) and is good for a second opinion, sheet L (steering wheel) is only there, on page 14.
- After power on, the real game ignores coins for 6 seconds (IC38 with C19). C19 is 100 times smaller here, so it only takes 60 ms. The emulator starts with VCC already up, so the `POWER` chip provides the rising edge for IC38.
- The sound board is mostly analog. Its digital chips are in `board98`, the rest is a netlist in `games/monacogp_sound.h`, simulated by `ANALOG_BOARD` (`chips/analog.h` describes the format and how it works).
   - Node names are global in that netlist. Using one twice by accident (it happened with `n50` and `r28` of different sheets) connects them without any warning and just sounds a bit wrong. So check new ones.
   - It was transcribed from the tables and SPICE netlists of the MiSTer core (see below), only a few values were compared with the scans. Values that are tuned there (R10, R190, VR1-VR7, C106, limit of IC14/IC28) are listed at the top of the file.
   - Op-amps as comparators need their reaction time (`get_delay`), it determines the pitch of the siren. For the siren (IC40a) it is set in the netlist, 26 us, fitted to two real machines: 488/544 Hz (recording) and 495/528 Hz (https://www.youtube.com/watch?v=AMya-xF6RHA at 4:26). The part values are right, they were checked on photos of a board, so don't tune those. The other LM324 keep the calculated 18 us on purpose: with 26 us everywhere, the engines would only be up to 1.2% lower and the rest the same, and there is no recording to compare them with. Latches of two op-amps need different ones, otherwise they oscillate forever.
   - The sound has its own stage (3) and takes about as long as the normal road. Generators that can't be heard at the moment are skipped (`find_needed`). 96 kHz instead of 48 kHz sounds the same, because the times of all switching events are exact anyway.
   - With only four cores, the sound shares the thread of the video output. The normal road is as fast as before, extended play takes about 9 ms instead of 7. Everything else is worse: the sound in stage 1 (bridge 9.9 ms) or stage 2 (rough road 9.7 ms), or on the second thread of a core with SMT (10.2 ms).
   - `analog.cpp` spends its time on small matrices times vectors, about 100 cycles per block and step before the last changes. Parsing the netlist happens only once and doesn't matter, neither does solving the equations (each combination of states once) or finding the solution for new states (below 1%). What helped, together 41% fewer cycles with a bit-identical `-wav`: only calculate voltages that are read outside of the equations (`find_exported`, 18%), `run` as a template on the number of columns with 4 rows at once in SSE2 registers (`pack`, `apply`), no loops over timers and `G` elements of blocks that have none, and all voltages in one array.
   - If an element reads the voltage of a node directly and not through the equations, `find_exported` must know it, otherwise it stays 0.
   - Tried without success there: column by column for the vectorizer (15% slower), SSE2 with pairs of columns (4% slower, the values are written one by one before). The sums have to stay in registers, and the vector has to be read one value at a time.
   - To check a change of `analog.cpp`, play the golden game (`ARGS` in `perf/golden.py`) with `-wav` before and after it: the files must be identical, also with `-threads 1`. The game has all sounds, perhaps apart from the one for extended play.
   - A stage that nobody waits for falls behind unnoticed in long headless runs, and the last frame before a key change then takes very long. Compare the total time, not only the frames.
   - At power on, the high score melody plays once, muted until the first coin. Only tests with a very early coin hear it.
- The tachometer (`Tachometer` in `monacogp.cpp`) is only on the cockpit cabinet, the gear lamps are on none. It is wired between pads H and 7 of the sound board (sheet D-3, "TACHO METER" on page 10 of the Gremlin manual), so the needle is at 0 without the engine sound. It calculates the voltage of node `cv` in `monacogp_sound.h` on its own, because the picture must not wait for the sound (differs by less than 0.15 V). If that part of the netlist changes, change both. The dial is from https://www.youtube.com/watch?v=AMya-xF6RHA, the full scale from the 15K and 750 uA on sheet D-3: about 7500 rpm at top speed. No video shows the needle of a real machine while driving. The VAC and OIL gauges beside it are not connected to the boards.
- High scores (`ScoreMemory`) are kept in `monacogp_scores.txt` beside the settings, unless `savescores = 0` in `monacogpsettings.cfg`. The real machine forgets them. The board fills the RAM with 0 during the reset after power on (60 ms), so they are loaded right after it. `Circuit::on_close` saves them, also before a rebuild of the circuit.
- Extended play is the slowest scene, on average 7-8 ms per frame on a 9950X with 4 threads (normal road 4 ms, single-threaded about twice as long): the 7 MHz dot pattern from IC14 goes through IC20, IC19, IC3, IC2 and IC7 and toggles 125000 times per frame. Merging IC20, IC19 and IC3 into one event per dot would only save 3 ms. Cycle detection on these chips makes it worse, apart from IC14 and the enable pins of IC20 and IC2.
- The small capacitors (470 pF etc.) on counter clears, clocks and comparator outputs are needed, they swallow glitches. `CAPACITOR` is slower than the real ones though (54 ns for 470 pF), so two in a row can be too much for a 7 MHz period (C41 and C42). Without C23, the car jumps down the screen at full speed.
- The rough road is the slowest zone. A picture test must include it and the rest of extended play (`perf/golden.py` gets there after 77 s), 14 s of normal road are not enough.
- To test a whole game headless, use `-connect B77.IC14,13=VCC` (no accidents with other cars) and a faster timer, see `perf/golden.py`. With the gas pressed from 1500 ms and Left from 1500 to 2150, the car then stays on the road until the bridge at 2590 points. The score is on `B97.7F` and `B97.8F`.
- The "golden game" is the reference for speed: a game that is always the same, with all zones, accidents, game over and the search for the best scores. `python perf/golden.py measure "<name>"` plays it 1 + 3 times (5 minutes, run it in the background and nothing else meanwhile), checks that the game is still the same, and adds the time of each frame to `perf/golden/`. `perf/golden.html` (not in git, `python perf/golden.py page`) shows all builds in an interactive graph. Measure after each optimization, with a Release build. Runs differ by only 0.1%.
- Videos of real machines: https://www.youtube.com/watch?v=16GdNOyMvAI (title text `PRESS GAS` instead of `START`, so it has a different PR-133).
- The first one is also in `build/video/` (4K, 60 fps, not in git), with two full games: gas at 46 s and 198 s, extended play at 122 s and 286 s. Colors are not reliable. Read from it, ours does the same:
  - Points at top speed: 30 per second, 59 in slippery zones and tunnels. None beside the road, where the car can drive over plants and houses. The time counts down about once per second.
  - Zones by hundreds of the score: slippery 3-4, tunnel 8-9 (both repeat each 1000), only in extended play also a rough road at 1 and a bridge at 6. They begin and end when the code `_S_100_A-D` leaves a value at x80 (its D is high unless the tens are 4-7) and the current screen is finished (slippery from about 290 to 490, tunnel 790 to 990). Rough road and bridge end sooner, at about x50-x80.
  - Top speed of the road is 3/4 of a bush tile per frame, same as ours.
- IC201-206 on `B78` are not in any of the manuals, only on the KiCad board. They seem to generate road events in attract mode.
- https://github.com/stonedDiscord/MonacoGP has photos of all boards (`Pictures`, good for part types and places) and KiCad projects (not of the score board) with the same IC numbers (`Video` = 96578 = `B78`, `Main` = 96577 = `B77`). Pad nets in the `.kicad_pcb` files are good for cross-checking. It has no license, so use it as a reference only.
- https://github.com/pippazzu/MonacoGP_MiSTer is an FPGA core of the same game (GPL v3, compatible with DICE, credit it if something is copied). `docs/trace/SHEET_*_TRACE.md` are pin tables of every sheet, including A-M, the score board (I-K) and the sound (`SOUND_D*`), `docs/SHEET_*_LOGIC.md` explain what each circuit does, and `docs/CONNECTED.md` describes how the real machine behaves and how the connectors map. Written with AI, but reviewed against the scans and compared with real machines. Where a table has a `[Review ...]` note, the note is right. Our sheets F, D, E and M agree with it.
- Short false pulses in the picture: `VIDEO_MIN_PULSE_NS(60)` hides what a monitor can't show (27-58 ns, from PROMs that are slower than the multiplexer behind them, and from the mixer). The 7 MHz dots of extended play have only 62 ns, so it can't be longer. `PLAYER_WINDOW` hides the dots of the player's car that appear again when the ripple counter IC52 goes from 159 to 160. It must not be lazy: a lazy chain takes a single event, so the picture then depends on the number of threads. C28 and C43 have 225 pF instead of 470, because `CAPACITOR` is too slow and the other cars got a line below them.
- These are **not** errors, the real machine has them, too (see the video): the white, purple or dashed line between the scenery and the green belt, the solid black shadow at the lower right of the cars (it is in the PROMs), and the end of the exhausts of other cars that is a bit too long.
- Colors come from the priority encoder IC2 through inverters: A is red, B is **blue**, C is **green**. `VIDEO` pin 4 is half intensity (only for `VIDEO_MONITOR_TYPE(RGB)`).
- Emulated flip-flops react to pulses of any length, so decoder glitches that real parts ignore can clock them. `PULSE_FILTER` is for that.

### App and debugger (`main.cpp`)

- `main.cpp` holds the SDL3/OpenGL setup, main loop and the ImGui windows: Debugger (traces), Schematic (its contents are in `schematic.cpp`) and Console. The old phoenix UI is only in the git history (`main_old.cpp` and `ui/*_window.h` in 4e87213). The phoenix library with nall, which it needed, was removed later. What was still used of it is now in `config.cpp` (settings files) and `unzip.cpp` (ROMs).
- `Video` renders to an FBO texture, which the main loop draws as the background behind the ImGui windows.
- `LED_DISPLAY` (`chips/led_display.cpp`) is a matrix of 7-segment digits, like the score panel of `monacogp`. It measures how long each segment is lit, and `Video` draws it for each frame in the free space beside the picture, so it is also in headless screenshots. The game's `LedDisplay` describes the layout, also of the `gauges` and `lamps`.
- For `VIDEO_MONITOR_TYPE(RGB)`, `Video` doesn't draw each color change with OpenGL. It adds up the brightness of each output pixel in software (`RgbBeam`) and uploads the finished frame.
- Frame pacing (`Display` and `run_until_refresh` in `main.cpp`): the main loop waits for the compositor (`DwmFlush`), not for vsync, and emulates exactly one frame per refresh if the rates are within 1.5%. There is no buffering, so a frame must not take longer than a refresh. An FPS counter does not show dropped or repeated frames, so check on the screen after changing this. The game then runs up to 1.5% faster or slower than the original, `Audio::set_speed` plays the sound at the same speed and keeps the delay constant.
- With the debugger on, each `TRACE` adds a hidden `_TRACE_n` chip that records events into `Circuit::debug_traces`. The set of traces is fixed at construction, so the "+" button, which adds the signals feeding a chip, **rebuilds the circuit and re-simulates** to the current time. It does this through `run_queue`, so the circuit isn't deleted while the UI is iterating over it.
- The Schematic window (`SchematicView`) shows one chip with the chips it is connected to and the wires between their pins. Clicking a neighbor moves it to the center. There is one `Node` per chip, which eases to the place that `layout` gives it, so any animation can be interrupted, and the chip we came from stays on its side. Wires are routed relative to the two chips. Connections that don't fit are only in the pin labels (`+N`). It copies what it needs in `set_circuit`, which `start_game` calls after each rebuild. Chips without a pinout are drawn as a box with inputs left and outputs right.
- Pinouts exist only for chips that define a `CHIP_DEBUG` block and end with `CHIP_DESC_END_DEBUG`. All real ICs have one, the pseudo chips (inputs, clocks, capacitors, ...) don't. Templates are in a comment in `chip_desc.h`. Parts with the same pinout in one file share the block; use `CHIP_DEBUG_NAMED` for a second pinout (see `9602.cpp`).
- `VCD_LOG` chips are the older alternative for tracing: they write `.vcd` files for GTKWave (`gtkwave.cmd`).
- Settings are stored in `settings.cfg` in a `dice` folder under the user's config directory, with per-game DIP switch and potentiometer settings beside it (`<game>settings.cfg`, e.g. `plays` and `playtime` of `monacogp`). The menu edits both, the position of the debugger windows is in `imgui.ini` there.
- `Menu` (`ui/menu.cpp`) is everything outside of the debugger: list of games, pause menu (Esc), ROM errors and settings. The game is paused while it is open. Its actions that replace the circuit are done at the start of the next frame (`pending` in `main.cpp`). The controls of a game come from its `INPUT_DESC`, new kinds of input chips must be added to `find_control`.
- `start_game` is for all new circuits, also after another game. `Video::reset` is needed there, because the time starts at 0 again.
- The mouse only belongs to the game in fullscreen or after a click into the picture. Don't use the relative mouse mode of SDL for that, it takes the raw input away from ManyMouse.
- In fullscreen, the window is one pixel higher than the screen. Otherwise the driver bypasses the compositor, and the frame pacing depends on it. Screenshots of the screen are then frozen, too, that's how to notice it.
