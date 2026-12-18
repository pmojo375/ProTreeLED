# Lua Studio (experimental)

A single Lua file defines an animation and its controls. Start with [Rotating Segments](../data/rotating-segments.lua) or [Audio Amplitude](../data/audio-amplitude.lua). The original C++ versions remain available as modes 33 and 18.

## Try it offline

Follow the [Effect Studio setup](../simulator/README.md), then run this from the repository root.

```sh
python3 simulator/run.py --lua
```

Open the printed address and choose **Lua · Rotating Segments**. Change **Segment pairs**, toggle **Reverse rotation**, or choose a new color. Try **Lua · Audio Amplitude** with **Demo track** or a tree WAV. A/B works with Lua and native modes. Position data comes from a scan or the simulator's virtual spiral.

Save a new file in `data/` with a short name such as `my-fade.lua`. The watcher reloads scripts without compiling C++. Syntax errors appear above the preview. A failed reload keeps the previous working catalog. While editing, the player keeps slider values by key, so use **Defaults** to try a changed default. The regular command without `--lua` still runs the C++ simulator alone.

The firmware and Lua simulator builds fetch [Lua 5.4.8](https://www.lua.org/ftp/) once and verify its SHA-256. Offline builds can use the same archive at `.pio/lua-5.4.8.tar.gz`. Both builds use 32-bit integers and single-precision math. See the [Lua license](lua-license.txt).

## Install on an existing tree

1. Back up the current tree map from `/xyz-file` and any custom files. Flash the **firmware** on this branch once using the usual PlatformIO workflow and your own Wi-Fi configuration.
2. To keep existing LittleFS files, open `/upload` and upload **data/lua.html** and **data/index.html** separately under their original names. Replacing the entire filesystem with `uploadfs` can erase a saved map and user scripts. A fresh installation can use the full LittleFS image, which includes both examples.
3. Open **Lua Studio** on the controller or go to `/lua`. Use **Upload .lua** to install each example or your own script. Only this page accepts Lua uploads. Use **Download script** to keep a local copy.
4. Select a file and tap **Run script**. This reads the file, renders its first frame and displays the controls it declares. Uploading a replacement leaves the active copy running until you restart it. Controls are live and reset on restart. Script files survive reboots. The tree starts in its ordinary native mode after a reboot.
5. **Stop** returns to the previous native effect. Selecting another mode in the main controller also stops Lua. Master brightness, frame rate, mapping and the mic settings stay under firmware control.

Use trusted scripts and a private network. The controller has no login or transport encryption. Anyone with LAN access can control it. Script errors, a missing required map, or a Lua resource limit stop the effect and show a message. Check the displayed VM memory and frame time on the device, and compare `/performance` before and after enabling Lua. The displayed Lua time excludes LED transmission. Hardware timing differs from desktop timing.

## Write an effect

Save this as `my-fade.lua`. The local variable keeps its value between calls.

```lua
local phase = 0

return {
    name = "Back and Forth",
    controls = {
        { key="period", label="Cycle time (seconds)", min=1, max=20, default=4,
          hint="Time for a complete fade out and back." },
        { key="from", label="First color", type="color", default=0x0088ff },
        { key="to", label="Second color", type="color", default=0xff2266 }
    },
    update = function(dt, p, audio)
        phase = (phase + dt / p.period) % 1
        local t = 0.5 - 0.5 * math.cos(phase * 2 * math.pi)
        tree.fill(tree.blend(p.from, p.to, t))
    end
}
```

A script returns one table. Required fields are `name` (up to 48 bytes) and `update(dt, params, audio)`. Set `needsMap=true` for effects that require mapped points, and `audio=true` to request audio analysis. The engine clears the frame before every call. Time is in seconds. Treat the parameter and audio tables as read-only snapshots reused on each frame.

**Controls** are an ordered list of up to 12 entries. Each needs a unique `key` (up to 24 bytes) and `label` (48 bytes). Optional `hint` text can use up to 120 bytes. Use UTF-8.

| Type | Fields | Value in Lua |
| --- | --- | --- |
| `slider` (default) | Integer `min`, `max`, `step` default to 0, 100, 1. Default and maximum must align with the step. | Integer |
| `color` | `default=0xRRGGBB` | Packed integer |
| `toggle` | `default=0` or `default=1` | Boolean |

Omitting `default` selects the minimum. The engine validates values again on the tree. Existing control types work without HTML changes. A new widget type or native drawing primitive requires engine work.

**Drawing** uses packed RGB values from `0x000000` through `0xffffff`.

| Function | Purpose |
| --- | --- |
| `tree.count` | LED count. Loop from 1 through this value. |
| `tree.pixel(i, color)`, `tree.fill(color)` | Set one LED or every LED. Unwritten LEDs remain black. |
| `tree.angle(i)` | Mapped angle in turns from 0 up to 1. Returns nil for an unmapped pixel. |
| `tree.height(i)` | Height from 0 through 1. Falls back to wire position for unmapped LEDs. |
| `tree.scale(color, fraction)`, `tree.blend(a,b,fraction)` | Scale or interpolate using a fraction from 0 through 1. |
| `tree.add(a,b)` | Add colors with saturation. |
| `tree.pulse(distance,width)` | Smooth peak centered at zero, fading to zero at the specified width. |

**Audio** exposes `rms`, `level`, `peakLevel`, `bass`, `mid`, `treble`, `bands[1..16]`, `bpm`, `beatPhase`, `beatConfidence`, `clockActive`, `silent`, `beat`, `kick`, `snare`, `hihat` and `spectralRise`. Use `level` for normalized amplitude and `rms` for raw mic units.

**Limits** include 12 KiB of source, 96 KiB of Lua allocations and a budget of 120,000 VM instructions for initialization and each frame. Bulk fills also consume budget. This bounds common mistakes such as endless loops, without guaranteeing a specific frame rate. Filenames accept 1–44 ASCII letters, digits, underscores or hyphens followed by `.lua`. Only Lua syntax, the math library and the tree API are available. No standard base functions, imports, bytecode loading, filesystem or networking are exposed.

## Checks

```sh
sh test/check-lua.sh
make -C simulator -j4 build/replay-lua
python3 simulator/lua_test.py
```

On hardware, start and stop both scripts, try controls during playback, and check free heap, LED stack headroom and missed frames under normal Wi-Fi load. Verify that stopping returns to a native effect and a broken script displays an error without rebooting.
