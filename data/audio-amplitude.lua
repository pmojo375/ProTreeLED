-- Mode 18. The firmware computes the envelope and falling peak for us.
local function update(dt, p, audio)
    local gain = p.response / 50
    local level = math.min(1, audio.level * gain)
    local peak = math.max(level, math.min(1, audio.peakLevel * gain))
    local pulse = 0.85 + 0.15 * math.min(1, audio.bass * gain)
    local intensity = p.intensity / 255
    local background = tree.scale(p.low, p.wash / 255)

    for i = 1, tree.count do
        local y = tree.height(i)
        local out = background
        if level > 0.001 and y < level + 0.025 then
            local fill = math.min(1, (level - y + 0.025) / 0.05)
            local bar = tree.blend(p.low, p.high, y)
            local crest = tree.pulse(y - level, 0.032)
            if crest > 0 then
                bar = tree.blend(bar, p.tip, crest * 210 / 255)
            end
            out = tree.add(out, tree.scale(bar, intensity * fill * pulse))
        end
        if p.showPeak and peak > 0.02 then
            local cap = tree.pulse(y - peak, 0.028)
            if cap > 0 then
                out = tree.add(out, tree.scale(p.tip, intensity * cap))
            end
        end
        tree.pixel(i, out)
    end
end

return {
    name = "Audio Amplitude",
    audio = true,
    controls = {
        {key="response", label="Music response", max=100, default=50,
         hint="50 follows the mic level. Higher values fill the tree sooner."},
        {key="showPeak", label="Show falling peak", type="toggle", default=1},
        {key="low", label="Base color", type="color", default=0x006400},
        {key="high", label="Top color", type="color", default=0xff0000},
        {key="tip", label="Crest and peak", type="color", default=0x0000ff},
        {key="intensity", label="Intensity", max=255, default=255},
        {key="wash", label="Background wash", max=255, default=0}
    },
    update = update
}
