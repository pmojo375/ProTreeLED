-- Mode 33. Angles are in turns, measured around the mapped tree.
local phase = nil

local function update(dt, p, audio)
    local speed = p.reverse and -p.speed or p.speed
    if phase == nil or speed == 0 then
        phase = 0
    else
        phase = (phase + speed * math.min(dt, 0.2)) % 360
    end

    local offset = (p.base + phase) / 360
    local wash = tree.scale(p.first, p.wash / 255)
    local first = tree.add(wash, tree.scale(p.first, p.intensity / 255))
    local second = tree.add(wash, tree.scale(p.second, p.intensity / 255))
    for i = 1, tree.count do
        local angle = tree.angle(i)
        if angle then
            local turn = (angle - offset) % 1
            local slice = math.floor(turn * (2 * p.pairs))
            tree.pixel(i, slice % 2 == 0 and first or second)
        end
    end
end

return {
    name = "Rotating Segments",
    needsMap = true,
    controls = {
        {key="pairs", label="Segment pairs", min=1, max=8, default=2,
         hint="Each pair adds one wedge of each color."},
        {key="speed", label="Degrees per second", max=180, default=35,
         hint="Zero holds the pattern at its starting angle."},
        {key="reverse", label="Reverse rotation", type="toggle"},
        {key="base", label="Starting angle (°)", min=-180, max=180, default=0},
        {key="first", label="First color", type="color", default=0x006400},
        {key="second", label="Second color", type="color", default=0xff0000},
        {key="intensity", label="Intensity", max=255, default=255},
        {key="wash", label="Background wash", max=255, default=0,
         hint="Add a little of the first color to every mapped LED."}
    },
    update = update
}
