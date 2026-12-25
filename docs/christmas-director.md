# Christmas effects and Show Director

## Install on ProS3

Keep a copy of the tree map from `/xyz-file` before updating LittleFS. A full filesystem upload replaces files on the board. Use the Wi-Fi settings for your own tree in `include/wifi_config.h` and build the firmware and web image together.

```sh
pio run -e um_pros3
pio run -e um_pros3 -t buildfs
```

Flash the firmware using the normal OTA or USB workflow. To keep the existing map and other files, use the tree's `/upload` page to update these five individual files from `data/` at the filesystem root.

- `index.html`
- `slosh.html`
- `director.html`
- `stage.css`
- `stage.mjs`

Reload the home page. Start at a modest master brightness. The storm, ignition, shatter and Show Off finale contain bright flashes. The master brightness and existing automatic brightness controls still apply after compositing.

## Try the effects

| ID | Effect | How to use it |
|---|---|---|
| 41 | Lightning Storm | Open **Effects & overlays** for storm, lightning, cloud and rain controls. Set strike frequency to zero for clouds alone. The original width, speed, persistence, turbulence, density and rotation settings still affect live playback. |
| 45 | Interactive Snow Globe | Open **Snow Globe motion** at `/slosh#snow`. Activate the globe, then enable motion or drag on the glass. Try **Shake snow**, **Swirl Vortex**, **Flip Upside Down** and **Settle Level**. Auto demo supplies motion while the controller is idle. The two colors set the underlying lights. |
| 46 | Christmas Tree Ignition | **Ignite tree** starts or restarts a 14-second sequence. **Startup settings** lets you change its length, colors, intensity and destination. Choose **Save startup** to remember those settings and the optional boot checkbox. Boot ignition is off by default. The default destination is Show Off. |
| 47 | Interactive Magic Wand | Visit `/wand`, press **Activate wand**, then tap, drag, hold, flick upward or bring two fingers together. The pad follows the visible side of the tree. Use **View angle** to face another side after setting the global mapping rotation. There are five touch slots. Idle animation resumes after four seconds if Auto demo is on. |
| 48 | Frozen Christmas | Try two origins first. More origins start independent fronts. Spread speed and branching control the growth. Frozen hold starts after the final LED freezes. Shatter intensity controls the flash and falling fragments. |
| 49 | Show Director | Visit `/director` and press **Christmas demo** then **Play on tree** for the 2 minute 31 second show. It includes Double Helix and Orbital Energy, which need a map on the device. |
| 50 | Blizzard | Color 1 sets the flakes and Color 2 sets the sky. Negative wind reverses the sweep. Turn up gusts and snow trails for streaks or reduce density and fall speed for a soft flurry. |

The new scenes use measured and estimated LEDs from the current rotated XYZ map. With no map they use a virtual taper. Gaps in a partial scan stay dark in these scenes. The phone touchpad has a schematic outline. The renderer uses the scanned radius at each height and 3D distance to the actual LEDs. Phone motion permission can be unavailable on plain HTTP. All touch and button controls work without motion permission.

## Build a show

Select a step on the ribbon or list. Use the arrows, duplicate, remove or add controls. The sequence can have 1 to 20 steps of 1 to 600 seconds each. Step brightness is a percentage of the normal output. Speed scales the effect clock independently of step duration. The effect's native palette, geometry, audio and calibration rules still apply. Some older modes use fixed colors or a palette instead of the two color swatches.

Transition settings belong to the incoming step. Choose instant, crossfade, bottom-up wipe, rotating wipe, dissolve, expanding sphere or spiral reveal. The default is an 800 ms crossfade. Ignition always starts with its own fade to black. During a show, the next step supplies the destination. Match the ignition step length to sequence duration at 100% speed, or extend it to hold the lit tree.

Combine golden sparkles, snow, stars, embers, bubbles and audio shockwaves. The selected layers share opacity, density, speed, tint and intensity. Audio shockwaves require sound. The **Live effects** page applies transitions and layers across live modes. **Apply settings** changes them in place and **Start effect** also activates the selected effect. Regular live adjustments are temporary.

**Play on tree** transfers a validated copy to the ESP32. You can close the browser or disconnect the phone. Editing does not affect the running copy until the next Play. Pause, resume, skip, restart and stop are on the device page. Stop selects Normal. With loop off the last frame holds. Shuffle changes playback order each cycle. **Save** stores one sequence on the ESP32 across reboots and **Load** retrieves it. Export and import JSON for additional shows or to transfer a desktop sequence.

## Verify offline

Run `python3 simulator/run.py` and open the address it prints. Choose **Show Director** to edit and preview a show with the same native renderers. Desktop Save and Load use browser storage. Silent show previews cover up to ten minutes. Preview uses the simulator clock and recorded audio, with automatic motion for the interactive demos. Live sensor input and the multitouch pad run on the tree. Load your scan in Effect Studio for the closest geometry.

The device renders a clean base frame and saves it before applying layers, brightness and the transition from the previous displayed frame. Snow, gestures, trails, bolts and shows have fixed storage. At map changes the render task converts XYZ from ten-thousandths of tree height, indexes lights by height and computes the eight closest mapped neighbors by Euclidean distance. The map and simulation state stay on the render task. Only control snapshots and bounded input events cross tasks.

Run the native tests from the project root.

```sh
sh test/check-spatial.sh
make -C simulator -j4 build/replay build/stage-test
simulator/build/stage-test
node --test simulator/replay.test.mjs
```

On hardware, check frame timing at your usual FPS with the saved map, start a show and disconnect the phone, then reconnect and try the transport controls. Check the front of the wand against your viewing position and confirm the boot destination after a power cycle. The desktop preview cannot measure the LED wire time, on-board memory pressure or phone sensor orientation.
