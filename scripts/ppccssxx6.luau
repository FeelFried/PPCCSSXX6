--!strict
-- PPCCSSXX6: the hint at a TV. SPDX-License-Identifier: GPL-3.0-or-later
-- The words for the console on the TV. The console itself is mods\PPCCSSXX6.dll; it says here only what it is doing.
-- The line looks like one of the TV's own menu and stands above its first ("Exit"): the game's letters and button pictures come from the UI kit.
local Draw = require("ui_kit_draw")
local READY, STARTING, PLAYING, NOT_FOUND, FAILED, AT_MENU = 1, 2, 3, 4, 5, 6
local at: any = vise.storage.get("at")
local state, since, now = 0, 0, 0

-- Places in the kit's units (the screen is 1080 high), measured on the menu
local TEXT_RIGHT, ICON_MIDDLE, LINE = 79, 53, 761
local CAPITALS, ICON = 19, 29
local WHITE, INK = { 236, 236, 236, 1 }, { 0, 0, 0, 0.75 }

local function read(): number
    if type(at) ~= "string" then return 0 end
    local ok, b = pcall(vise.memory.read, at, 16)
    if not ok or b == nil or buffer.readu32(b, 0) ~= 0x54325350 then return 0 end
    return buffer.readu32(b, 8)
end

local function menu_line(words: string, buttons: { string })
    local w = Draw.width()
    local size = Draw.cap_size(CAPITALS, "heavy")
    local top = LINE - CAPITALS / 2
    local x = w - ICON_MIDDLE
    for i = #buttons, 1, -1 do
        local bw, bh = Draw.button_size(buttons[i], ICON)
        Draw.icon(buttons[i], x - bw / 2, LINE - bh / 2, bw, bh, { 255, 255, 255, 1 })
        x -= ICON + 8
    end
    local right = w - TEXT_RIGHT - math.max(0, #buttons - 1) * (ICON + 8)
    for _, d in { { -1.5, 0 }, { 1.5, 0 }, { 0, -1.5 }, { 0, 2 } } do -- the dark edge of the menu's letters
        Draw.text(words, right + d[1], top + d[2], { size = size, face = "heavy", color = INK, align = "right", capline = true })
    end
    Draw.text(words, right, top, { size = size, face = "heavy", color = WHITE, align = "right", capline = true })
end

vise.on_tick(function(dt: number)
    now += dt
    local s = read()
    if s ~= state then
        state, since = s, now
    end
    local words: string?, buttons = nil, {} :: { string }
    if state == AT_MENU or state == READY and now - since < 8 then -- (away from the menu only for a while)
        words, buttons = "PLAYSTATION 2", { "btn_l3" }
    elseif state == PLAYING and now - since < 6 then
        words, buttons = "PLAYSTATION 2 OFF", { "btn_l3", "btn_r3" }
    elseif state == STARTING then
        words = "PLAYSTATION 2 IS STARTING"
    elseif state == NOT_FOUND then
        words = "PCSX2 NOT FOUND, SET ITS PATH IN SETTINGS.TXT"
    elseif state == FAILED then
        words = "PCSX2 CANNOT BE SHOWN, SEE LOG.TXT"
    end
    if words ~= nil then
        Draw.begin_frame(dt)
        menu_line(words, buttons)
        Draw.end_frame()
    end
end)
