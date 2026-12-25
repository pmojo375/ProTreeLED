# ProTreeLED Effect Studio

Preview all 51 tree modes or write a new C++ effect on your computer. The player runs the firmware's renderer on a virtual 500 LED tree. You can work in silence, use the demo or compare shows against one recording. The ESP32 can stay powered off.

On a phone, download [Pocket Studio](mobile/download/ProTree-Pocket.html) and open it in a browser. The renderer is already compiled. See the [phone guide](mobile/README.md) for controls and file opening tips.

## Start

You need Python 3.9+, GNU Make, a C++17 compiler and a recent browser. On macOS the Xcode Command Line Tools provide Make and Clang. On Linux use your distribution's C++ build tools.

The standalone source download includes FastLED 3.10.10. In a Git checkout, run `pio pkg install -e um_pros3` once from the repository root if you haven't built the firmware yet. You can also set `FASTLED_DIR` to the absolute path of a FastLED 3.10.10 directory containing `src/`.

In Terminal, change to the folder containing `simulator/` and run

```sh
python3 simulator/run.py
```

Wait for the first compile, then open **http://127.0.0.1:8765**. Keep the terminal open while using the player. Press Ctrl+C to stop it. If the port is occupied, add `--port 8766` and use the address printed in the terminal. The server watches local C++ files by default. Add `--no-watch` to build only at startup.

Only the browser and the local Python process handle recordings. The server binds to IPv4 loopback, serves a fixed set of player assets, and pipes samples to a desktop executable. It doesn't save takes, contact a tree, change device settings, or require an internet connection after setup.

## Try an effect

1. Press **Play**. The player starts with Double Helix on a silent 12-second loop. The colored timeline shows the LEDs in wiring order, with high indices at the top. Click it to seek.
2. Choose any effect from the menu. Scroll to see its controls. Silent previews and short clips render automatically after you release a control. For audio longer than 40 seconds use **Render changes** after making adjustments.
3. Turn on **Compare A/B**. B starts with **Custom**. Drag either tree to rotate both. Each view has its own colors, settings and frame rate.
4. For a scanned tree, save `/xyz-file` from your controller on your LAN. Choose **Load tree map** to use it in both views. The player validates the 500 LED T3D1 file. **Map view** defaults to **Placed** for a partial scan. It shows measured and estimated positions and hides missing or incomplete LEDs. Choose **Measured only** to hide estimates or **All** to put missing LEDs on a regular spiral. The footer gives the counts. Both previews use the same view. The renderer and LED timeline keep all 500 wire indices. Spatial modes that require coordinates leave missing pixels dark. Without a scan, the simulator supplies a spiral for spatial effects and preserves the audio renderer's built-in fallback.

Open **Show Director** to build a sequence or preview the 2 minute 31 second Christmas demo. **Preview show** opens mode 49 with your sequence. Desktop Save and Load use browser storage. Export a JSON file to transfer the program to the tree. The preview is limited to ten minutes. See the [effects and installation guide](../docs/christmas-director.md).

Select modes 45–48 for Snow Globe, Ignition, Magic Wand and Frozen Christmas. Lightning Storm stays at 41. Blizzard is mode 50. Snow Globe and Wand use automatic movement in the simulator. Switch Auto demo off for a stationary input. For the audio overlay, choose a music track and enable Audio waves.

Select **44 · Show Off** in **Silent loop** for the full 60-second show. Use the scene buttons to jump to any cue. Both previews use the longer loop when comparing effects. **Flash level** controls the added bursts. At zero, moving colors and twinkles continue. On the tree, select **Show Off** and press **Apply**. Changing modes and returning restarts the show. The sequence runs independently of the microphone.

The cue sheet in [showOff.h](../src/showOff.h) sets start times, crossfades and scene names for both the device and the simulator. Keep starts in increasing order, beginning at zero. The patterns in [showOff.cpp](../src/showOff.cpp) use seconds since each cue began. Edit either file and save to audition the change in the player.

**Far-side brightness** below the tree controls how much light shows through from the back. Set it to 0% to hide rear LEDs, 15% for a faint glow or 100% for both sides. Drag to rotate. This updates both cameras immediately and leaves the LED output unchanged.

For **Music Reactor**, **Lab Gain** at zero mutes the entire show, including idle lights. Disabling all five layers or setting all five levels to zero also mutes it. In **Stage Show**, use **Ring Level** to set how strongly the base pulses and the lights fade between beats.

Hover over a **?** or Tab to it to see what the setting changes for the selected effect. Click, tap or press Space to keep the tip open. Press Escape or tap elsewhere to close it. Slider tips include the range and default from the renderer. For example, increasing **Lab Decay** makes beat pulses fade faster.

## Check for microphone hum

Open a mono, 32 kHz or 16 kHz, 24-bit WAV from the tree. Expand **Mic check** below the timeline. The player normalizes each file for listening. The light engine and mic check both use original sample levels, so a quiet noise can sound much louder on playback. Browser-decoded music files use a simulated mic level and do not have this panel.

1. Pause the music and keep the mic in place. Record 10–15 seconds with the LEDs off and the controller still powered. Choose **Use as reference**. The tab keeps only the measurements when you open another file.
2. Record the same room with a static color at normal brightness. Then try an animated effect at similar brightness. Repeat the first take to check that room noise stayed steady.
3. Compare **Overall** and the frequency rows. A repeatable rise with brightness suggests a load-related source. A change specific to animation suggests switching or update activity. A steady tone in every take can come from the room, the microphone or constantly powered electronics. These comparisons alone cannot distinguish electrical coupling from sound traveling through the air.

Mic check reports the original AC RMS in 24-bit units. The live meters and CSV report the light engine’s RMS after the same 40 Hz high-pass filter used on the tree. dBFS compares signal level to digital full scale. The tone check needs about seven seconds of audio. It takes the median power per frequency bin across up to 24 evenly spaced 2.048-second Hann windows. Each row sums three bins around the listed frequency. **Above nearby** compares that power to a local background estimated from bins about 2.4–8.8 Hz away. The strongest tone is the loudest local peak at least 8 dB above that background. Musical notes can also qualify. This is a diagnostic display and leaves the recording and the light show unchanged.

## Develop a new effect

Select **Custom** and open [custom.cpp](custom.cpp) in your editor. Try changing `p.height() * 1.4f` to `p.height() * 3.f` to add turns to the spiral. Save the file. The watcher rebuilds changed C++ files, relinks and replays the current input. Your map, settings, loop and playback position stay in the browser. The last good preview stays available if compilation fails. Save a correction to try again.

The player calls `renderCustom` once per frame. Write colors to `leds[i]` and return. The host controls the clock and output, so omit `show()`, delays and infinite loops. Use `elapsedMs` for motion, `entering` to reset state and `points[i].valid()` when using measured coordinates. The `AudioFrame` carries the same bands and hits as the firmware when a track is loaded.

For a simple moving gradient, replace the function body with this code.

```cpp
static uint32_t timeMs;
if (entering) timeMs = 0;
timeMs += elapsedMs;
for (int i = 0; i < NUM_LEDS; ++i) {
  const float y = points[i].valid() ? points[i].height() : float(i) / (NUM_LEDS - 1);
  leds[i] = CHSV(uint8_t(int(y * 180) + timeMs / 12), 255, 190);
}
```

The Custom slot exists only on desktop. To ship an effect, move its logic into a shared source file under `src/`, add that file to the simulator Makefile, and register the mode in the firmware's `effectModes.h` and `effectRenderer.cpp`. Existing modes already share those C++ renderers. Only compile code you trust. Browser controls send numeric settings and data, never C++ source.

## Compare music settings

1. Choose **Music Reactor** and **Demo track**. The 32-second, 120 BPM demo has a break at 16 seconds. Listen for the drums returning at 20.
2. Choose **Compare A/B** and **Copy A → B**. Change **Show Lead ms** on B from 50 to 0, and let it render. Both runs use the same recording and begin with fresh detector state. Lead applies when the show follows a trusted beat clock.
3. Click the waveform at the beginning and end of a passage, choosing **Set in** and **Set out** respectively. **Loop** zooms into that selection and repeats it without resetting the detectors. Turn Loop off to return to the whole take.
4. Use Space to play or pause, and the arrow keys to step by A's frame interval. Drag either tree to rotate both. When playing audio, the clock marks tracker ticks. The A and B marks show when choreography actually issued beat cues. A cue can happen before a tick or while the clock is still seeking. In Music Reactor, without a trusted grid or with **BPM Sync** below 45, a rise across bass, midrange or treble bands can start a cue. The detector can report more kicks than the show uses.
5. The meters and clock lane follow A. **Export CSV** saves per-frame values for both shows including RMS, noise floor, kicks, snares, confidence, clock ticks and show cues. CSV timestamps are relative to the beginning of the track.

## Your recordings

- Use **Open audio** to load up to ten minutes. The tree's mono 32 kHz, 24-bit PCM WAV restores the original signed I2S words, including quiet room sound. Older 16 kHz recordings are interpolated to 32 kHz, keeping each original sample and the original duration. Interpolation cannot restore missing treble. Playback volume and peak normalization affect listening only. Other browser-supported audio is downmixed, resampled and scaled to a simulated microphone level. Use a real take for tuning the noise gate.
- Select 15, 30 or 60 FPS. Each render starts from the beginning even if you are listening halfway through a track. Reloading the tab resets settings.

## What matches the tree

The desktop executable uses the firmware’s `Stage::frame` and `renderEffect` for modes 0–50. The simulator uses the default wrap and group configurations. Liquid Slosh has a simulated tilt control in place of live motion readings. The silent loop skips microphone processing. For audio playback the host build uses `src/mic.cpp`, FastLED's audio processor, the firmware's auto gain, spectrum and tempo tracking, choreography, palettes and audio renderer. It simulates I2S input in 1,024-sample blocks on a virtual clock. Only completed blocks contribute to each frame. The last partial block is audible but never passed to the detectors.

The browser draws the RGB frames before hardware brightness and color correction. The player starts from firmware defaults and has no access to saved board preferences. It cannot reproduce ESP32 scheduling, Wi-Fi stalls, LED transmission time, room acoustics absent from the recording, or physical brightness. Browser audio and display latency can affect perceived timing. Use clock and cue timestamps for timing comparisons.

## Developer checks

With Node.js 20+ installed, run from the repository root

```sh
make -C simulator -j4 build/replay build/stage-test
simulator/build/stage-test
node --test simulator/replay.test.mjs
```

The tests cover signed WAV conversion, repeatable native renders, recovery after a break, capture scheduling, all firmware modes, custom rendering, setting validation and T3D1 loading. The host headers in `simulator/host` only replace the device interfaces for this build. The firmware build and LittleFS image exclude the desktop files.
