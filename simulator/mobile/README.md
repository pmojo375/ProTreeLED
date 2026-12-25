# Pocket Studio

Download [ProTree-Pocket.html](download/ProTree-Pocket.html) using **Download raw file** on GitHub. Open the saved file in a current browser with JavaScript and WebAssembly enabled. The single file contains the C++ renderer, controls and virtual tree. No compiler, ESP32, microphone or internet connection is needed to run it.

If your phone shows a static preview, as iOS Files can, open the file with an HTML viewer that runs JavaScript and WebAssembly. Another option on a trusted home Wi-Fi network is to serve just the download folder from a computer. From the repository root run

```sh
python3 -m http.server 8766 --directory simulator/mobile/download
```

Visit `http://YOUR-COMPUTER-LAN-IP:8766/ProTree-Pocket.html` on the phone. Replace the placeholder with the computer's local IP. Other devices on that network can also retrieve the app while the server runs. Stop it with Ctrl+C after loading. Keep the tab open. Files you choose in the app stay on your phone.

## Try it

- Open **Blizzard** and tap **Flurry**, **Whiteout** or **Reverse**. Drag to rotate the view. Use the sliders button to adjust wind, snow, colors, overlays, transitions or rear LED brightness.
- Tap the effect name for all 51 modes. **Globe** and **Liquid Slosh** support dragging, manual controls and optional phone motion. Some browsers require HTTPS and permission for motion. **Wand** responds to taps, holds, drags and flicks.
- Use the folder to load a 500-LED T3D1 map from the tree's `/xyz-file`, a Show Director JSON export or the built-in Christmas demo. Unplaced LEDs stay hidden.
- Use the music note to open a local recording or browser-supported track up to 10 minutes long. Start with a short clip and low speaker volume. Listening volume is normalized, while the analyzer receives original levels for tree WAVs. Slow devices may skip analysis blocks to keep up.
- Flashing effects include Lightning Storm, Ignition and Show Off. Reload to reset settings. This preview does not control the tree. Use [desktop Effect Studio](../README.md) to edit shows, compare recordings or compile custom C++.

## Rebuild after changing the renderer

From the repository root, use the desktop build prerequisites, FastLED 3.10.10, Zig 0.13.0 and Node.js 20+. Set `ZIG` to the executable path if it is outside PATH.

```sh
make -C simulator -f mobile/phone.mk -j4 check-phone
cp simulator/build/phone/ProTree-Pocket.html simulator/mobile/download/
```

The build gets the settings schema from native replay, compiles shared sources for single-threaded WASI and packages the page. The check runs every mode and compares Blizzard RGB frames with native replay. When changing toolchain or FastLED version, use a fresh build directory. The phone app is separate from the controller's LittleFS image.
