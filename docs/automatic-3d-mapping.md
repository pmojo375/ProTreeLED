# Automatic 3D Mapping

Open **Automatic 3D Mapping** in the controller footer. The phone captures and processes frames locally. The controller receives LED selection commands and a compact coordinate file when you press **Save map to tree**.

## Install and open the camera

Build firmware for the existing `um_pros3` environment, with your usual `include/wifi_config.h`. Install the firmware and the updated web assets. For an existing tree, upload `mapping.html`, `mapping.mjs`, `spatial-core.mjs`, and then `index.html` individually through `/upload`. This preserves existing LittleFS files. A full PlatformIO filesystem image includes compressed wizard modules. **Export your saved XYZ map before a full filesystem upload** because that operation replaces LittleFS. Firmware OTA uses its own application slot. Ring and half-ring measurements use their original NVS keys.

Camera access requires a secure browser context. On Android Chrome builds that expose the developer flag, open `chrome://flags/#unsafely-treat-insecure-origin-as-secure`, enter the controller's **exact origin** (for example `http://192.168.0.130`), enable the flag, and relaunch. Open the same address in a top-level tab and allow camera access. Remove the exception after calibration. Flag availability varies by browser/build. A trusted HTTPS origin serving the wizard and controller endpoints together also works. Plain LAN HTTP on a phone without this override or HTTPS can still inspect, import, or edit maps. Camera references: [Chromium development guidance](https://www.chromium.org/Home/chromium-security/deprecating-powerful-features-on-insecure-origins/) and [MDN getUserMedia](https://developer.mozilla.org/en-US/docs/Web/API/MediaDevices/getUserMedia).

## First scan on a real tree

1. Start at the same front used for the half-ring wizard. Choose the ordinary rear 1× lens. Brace the phone and keep the entire tree visible. Leave zoom and room lighting fixed. Settle the camera before scanning. Manual exposure, focus and white balance are attempted when current values and manual controls are available.
2. Tap **top**, **bottom center**, **left base edge**, **right base edge**. Use the same physical top and base center at every station. The base edges set a horizontal detection window. Tree height supplies one scale for both horizontal and vertical distances.
3. Choose a clearly visible index and press **Test detection**. The green dot should land on the bulb. Cover that light and repeat. A miss should increase the obstructed count. Try a reflective ornament nearby. Lower brightness if it blooms, raise the change threshold if background motion registers, or increase the settle delay for a slow camera.
4. Scan the front. Pause and resume once. Keep the phone stationary until completion. The default settle delay is 220 ms plus controller, camera and network overhead. At 300 ms per index, 500 LEDs take about 2½ minutes per station. Stay in the foreground and keep the phone awake.
5. Move to the tree's right, then back, then left. Select each new view and mark fresh references. Circle at roughly the same height and distance. Keep the optical axis level. Use **Mark references again** after moving the phone at the same station. Each completed view checkpoints locally. Canceling or interrupting a repeat keeps the previous completed view. An abandoned lamp command expires after eight seconds.
6. Inspect the cloud from the front, side and top. Select several known physical indices and illuminate them. Confirm that front/right LEDs appear on the expected sides and that the tree retains its proportions. Unresolved indices are selectable even when they have no drawable XYZ. Use a supplemental known heading or **Scan unresolved LEDs** for gaps. Orange points and manual edits count as estimates. The displayed confidence and disagreement help prioritize repeats.
7. Explicitly save, reload the saved map, power-cycle, and verify a few points again. Export a copy and try importing into a phone draft. Test a damaged file and a file for another count. Neither should replace the saved map. Clear removes only the saved XYZ map. Starting a new draft removes the phone's observations and corrections.

## Geometry and uncertainty

Horizontal image displacement satisfies `u = X cos(angle) − Z sin(angle)`. Image-up supplies Y. Front gives +X, right gives −Z, back gives −X, left gives +Z. Rotation of the top-to-base vector corrects moderate camera roll. One tree height equals one unit on every axis. A confidence-weighted two-variable least-squares fit accommodates the four cardinal views and optional known headings. Nearly parallel rays leave an axis unknown. Weighted RMS disagreement reduces confidence; highly inconsistent projections are retained as partial for another scan. A single pair of independent horizontal observations offers little redundancy for detecting an incorrect horizontal centroid.

A measured ring supplies a rough height when Y is missing. Only short gaps bracketed by nearby mapped LEDs in the same measured ring or half are interpolated. Half-ring parity constrains estimated X when the front agrees with the original half-ring calibration. A ring-only height is partial, with zero measured confidence. Complete measured and complete estimated points can drive animations. Manual corrections remain estimates; partial and unmapped points stay dark in spatial modes.

The algorithm assumes a stationary tree, stable light, approximate right angles and limited perspective. Close wide-angle footage, branches swaying, exposure adaptation, reflections, and hand placement can shift centroids. “Obstructed” counts every rejected observation, including noise and weak light. Detection uses positive brightness changes, a weighted connected-component centroid, size and ambiguity limits, and an all-off reference refreshed every 40 indices and on resume. Camera images stay on the phone. Drafts contain observations, corrections and reconstructed points. The portable export contains the final coordinates, status and confidence.

## File and renderer

`T3D1` is little-endian: four magic/version bytes, uint16 LED count, uint16 stride (8), uint32 FNV-1a payload checksum. Each LED has three int16 coordinates in 1/10,000 tree-height units, uint8 status (0 unmapped, 1 partial, 2 mapped, 3 estimated) and uint8 confidence. −32768 denotes a missing axis; accepted coordinates range from −2 to +2 tree heights. A different `NUM_LEDS`, invalid record, version, size or checksum invalidates the file. Set the strip count in the existing header or supply a build definition.

LittleFS holds `/xyz.t3d`. Explicit saves stream to a separate staging file and validate in 16-record blocks before atomic rename. A disconnected upload or reset before rename leaves the old map in place. Boot ignores orphaned staging data. `spatialPoint(index, out)` copies an entry and reports its rendering validity. The cache includes angle and radius, calculated once on load. The five spatial modes use fixed particle arrays and no per-frame heap allocations. Existing modes retain IDs 0–24.

## Global front offset and per-mode rotation

If the 3D scan was captured with `0°` rotated away from the room's true front (for example, 45° off), adjust **Global front offset** (`−180°` to `+180°`) from **Mapping alignment** on the main controller page or from **Inspect map** in `/mapping`. The raw coordinates in `/xyz.t3d` remain untouched; the controller rebuilds the active user-frame point cache (`x' = x cos θ − z sin θ`, `z' = x sin θ + z cos θ`) from the raw map whenever the offset changes and persists the offset in NVS (`tree-spatial`). Setting **Rotating Plane** (mode 26) to `0°/s` draws a vertical plane through the user-frame front (`0°`), which makes dialing in the global front offset easy on a live tree.

Direction-aware modes (Candy Cane, Aurora Borealis, Spiral Rings, Gradient Rings, Wave Rings, FFT Equalizer, Audio Color Spectrum, Side Swap, Zipper Chase, Double Helix, and Rotating Plane) expose per-mode **Base rotation** (`−180°` to `+180°` in the user frame) and **Rotation speed** (`−180°/s` to `+180°/s`, with `0°/s` holding the pattern statically at the chosen base rotation). Per-mode base rotation and speed are saved independently in NVS and can be restored to defaults with **Reset mode**.

## Measurements and verification

The ProS3 board definition in espressif32 6.12.0 selects Arduino's `default_16MB.csv`. It has two 6,553,600-byte OTA slots and a 3,538,944-byte filesystem partition. This feature uses the existing partition table. A 500-LED map needs **4,012 bytes**; allow **8,024 bytes** plus filesystem metadata during replacement. The XYZ/cylindrical cache takes **6,000 bytes** at 500 LEDs, and the decoder's record buffer takes 128 bytes.

Both release builds used the same placeholder Wi-Fi settings, resolved dependencies and 500-LED configuration. The baseline was `1907a96`. Filesystem free space was measured by mounting each generated LittleFS image before saving a map.

| Measurement | Baseline | With wizard | Change |
| --- | ---: | ---: | ---: |
| Firmware binary, bytes | 1,007,744 | 1,020,256 | +12,512 |
| Static RAM reported by linker, bytes | 77,776 | 84,432 | +6,656 |
| Free bytes in fresh filesystem image | 3,477,504 | 3,452,928 | −24,576 |

The feature binary leaves 5,533,344 bytes in its OTA slot. A separate 37-LED ProS3 firmware build also passed. Live free heap and real 500-LED frame rates require a board.

Run `sh test/check-spatial.sh` for synthetic views, heading errors, scale, perspective, occlusion, disagreement, detection rejection, phone-to-firmware format interoperability, and the five render kernels. A 1,000-frame x86-64 host run with 500 synthetic LEDs measured approximately 28, 3, 19, 14 and 6 microseconds per frame for modes 25–29 respectively. These are geometry-only measurements. The optional development smoke test `node test/spatial-browser.cjs` uses Playwright and Chromium, a generated camera stream and a simulated controller. It exercises reference selection, a single-LED probe, pause/cancel, four scans, saving, draft restore and verification commands. Set `CHROMIUM_BIN` to an installed browser if needed. Playwright is only a test dependency.

For hardware measurements, select each spatial mode with a saved 500-LED map, set FPS variability to zero, and run `python scripts/measure_spatial.py http://YOUR-ESP --seconds 30`. It reports observed FPS, sampled render-plus-show time, free and minimum heap, firmware size, OTA slot size, and actual filesystem free bytes. Repeat during Wi-Fi activity and play a bass-heavy track for Audio Shockwave. Measure camera delay and scan coverage on the actual tree. Verify the original ring, half-ring and audio modes with the XYZ map cleared, and perform a normal firmware OTA with the map saved. These checks need the physical ProS3, installed strip and phone.
