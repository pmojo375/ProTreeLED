# ProTreeLED Replay Studio

Replay the same music through the tree's C++ audio engine and 500 LED renderer. The simulator runs on your computer. You can use it without powering on the tree or recording a take.

## Start

You need Python 3.9+, GNU Make, a C++17 compiler and a recent browser. On macOS the Xcode Command Line Tools provide Make and Clang. On Linux use your distribution's C++ build tools.

The standalone source download includes FastLED 3.10.10. In a Git checkout, run `pio pkg install -e um_pros3` once from the repository root if you haven't built the firmware yet. You can also set `FASTLED_DIR` to the absolute path of a FastLED 3.10.10 directory containing `src/`.

In Terminal, change to the folder containing `simulator/` and run

```sh
python3 simulator/run.py
```

Wait for the first compile, then open **http://127.0.0.1:8765**. Keep the terminal open while using the player. Press Ctrl+C to stop it. If the port is occupied, add `--port 8766` and use the address printed in the terminal. After editing C++, restart the command to rebuild.

Only the browser and the local Python process handle recordings. The server binds to IPv4 loopback, serves a fixed set of player assets, and pipes samples to a desktop executable. It doesn't save takes, contact a tree, change device settings, or require an internet connection after setup.

## First comparison

1. Press **Play**. The initial view starts eight seconds into a 32-second, 120 BPM demo. Jump back to hear the cold start. Listen for the break at 16 seconds and the drums returning at 20.
2. Choose **Compare A/B** and **Copy A → B**. Change **Show Lead ms** on B from 50 to 0, then **Render changes**. Both runs use the same recording and begin with fresh detector state. Lead applies when the show follows a trusted beat clock.
3. Click the waveform at the beginning and end of a passage, choosing **Set in** and **Set out** respectively. **Loop** zooms into that selection and repeats it without resetting the detectors. Turn Loop off to return to the whole take.
4. Use Space to play or pause, and the arrow keys to step by A's frame interval. Drag either tree to rotate both. The clock marks tracker ticks. The A and B marks show when choreography actually issued beat cues. A cue can happen before a tick or while the clock is still seeking.
5. The meters and clock lane follow A. **Export CSV** saves per-frame values for both shows including RMS, noise floor, kicks, snares, confidence, clock ticks and show cues. CSV timestamps are relative to the beginning of the track.

## Your recordings

- Use **Open audio** to load up to ten minutes. The tree's mono 16 kHz, 24-bit PCM WAV restores the original signed I2S words, including quiet room sound. Playback volume and peak normalization affect listening only. Other browser-supported audio is downmixed, resampled and scaled to a simulated microphone level. Use a real take for tuning the noise gate.
- For your physical layout, download `/xyz-file` from the tree on your LAN, then choose **Load tree map**. The simulator checks the 500 LED T3D1 map with the firmware decoder. Missing coordinates use the renderer's default spiral.
- Test Music Reactor, Audio Playground or Spectrum Aurora at 15, 30 or 60 FPS. Scroll the settings panel for additional controls. A new render starts from the beginning even if you are listening halfway through a track. Reloading the tab resets settings.

## What matches the tree

The host build uses `src/mic.cpp`, FastLED's audio processor, the firmware's auto gain, spectrum and tempo tracking, choreography, palettes and audio renderer. It simulates I2S input in 512-sample blocks on a virtual clock. Only completed blocks contribute to each frame. The last partial block is audible but never passed to the detectors.

The browser draws the RGB frames before hardware brightness and color correction. The player starts from firmware defaults and has no access to saved board preferences. It cannot reproduce ESP32 scheduling, Wi-Fi stalls, LED transmission time, room acoustics absent from the recording, or physical brightness. Browser audio and display latency can affect perceived timing. Use clock and cue timestamps for timing comparisons.

## Developer checks

With Node.js 20+ installed, run from the repository root

```sh
make -C simulator -j4
node --test simulator/replay.test.mjs
```

The tests cover signed WAV conversion, repeatable native renders, recovery after a break, capture scheduling, different show styles and T3D1 loading. The host headers in `simulator/host` only replace the device interfaces for this build. The firmware build and LittleFS image exclude the desktop files.
