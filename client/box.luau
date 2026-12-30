local RED, DARK, WHITE = "d01c10", "040607", "ffffff"
local CHAR, WIDE, ROW, STEP, TOP, FIT = 11.2, 900, 84, 94, 236, 7
local ART = "/Game/UI/Shared/Materials/"
local STAIN = ART .. "ZombieHover/MI_UI_Background_ZombieHover"
local LINE = "/Game/UI/Game/ToastNotifications/Materials/MI_UI_DividerLine"
local LABEL = "/Game/UI/Bootflow/Textures/M_UI_ActionPrompt_Inst"
local CATEGORY = "/Game/UI/Icons/LoadoutCategories/T_UI_LoadoutCategory_"
local KINDS = { "Meds", "Throwable", "Melee", "Firearm", "Gear", "Ammo" }
local s, tab

local shown, new, fresh = {}, {}, false
local function Put(name, text, x, y, size, color)
    local key = string.format("%s|%.4f|%.4f|%.2f|%s", text, x, y, size, color)
    if shown[name] ~= key then
        fresh = fresh or not shown[name]
        SetHudText(name, text, x, y, size, color)
    end
    new[name] = key
end
local function Box(name, x, y, w, h, color, opacity, art)
    Put(name, string.format("\1%.1f %.1f %.2f %s", w, h, opacity or 1, art or ""), (x + w / 2) / s.wide, (y + h / 2) / 1080, 1, color)
end
local function Text(name, text, x, y, size, color, side)
    Put(name, text, (x + #text * CHAR * size * (side or 0.5)) / s.wide, y / 1080, size, color)
end
local function Sweep()
    for name in shown do
        if not new[name] then RemoveHud(name) end
    end
    shown, new, fresh = new, {}, false
end
local function Over(x, y, w, h) return s.x >= x and s.x < x + w and s.y >= y and s.y < y + h end

local function Input(on)
    local p = GetLocalPlayer()
    if p then pcall(p.Call, p, on and "EnableInput" or "DisableInput", p:GetController()) end
end

local function Close()
    if not s then return end
    s = nil
    Sweep()
    Input(true)
    Share("source-maps.box", nil)
end

local function Open(text)
    local lines = string.split(text, "\n")
    local rows, by, tabs = {}, {}, {}
    for k = 3, #lines do
        local a = string.split(lines[k], "\t")
        if #a == 6 then
            local r = by[a[2]]
            if not r then
                r = { class = a[1], title = string.upper(a[3]), icon = a[4], wide = tonumber(a[5]), kind = a[6], n = 0 }
                by[a[2]] = r
                table.insert(rows, r)
            end
            r.n += 1
        end
    end
    if #rows == 0 then return Close() end
    if lines[2] ~= "1" then
        for _, k in KINDS do
            for _, r in rows do
                if r.kind == k then table.insert(tabs, k) break end
            end
        end
    end
    if not s then
        local screen = GetScreenSize()
        s = { wide = if screen.y > 0 then 1080 * screen.x / screen.y else 1920, y = 540, from = 0, flip = "y",
            held = true, key = true, born = GetTime() }
        s.x = s.wide / 2
        Input(false)
        Share("source-maps.box", "1")
    end
    s.rows, s.tabs = rows, tabs
    if not table.find(tabs, tab) then tab = tabs[1] end
end

local function Pointer()
    if fresh then s.flip = if s.flip == "y" then "z" else "y" end  -- newest is on top
    for i = 1, 9 do
        Box(s.flip .. "a" .. i, s.x + 2, s.y + i * 2 + 1, i * 1.5 + 2, 3, "000000", 0.8)
        Box(s.flip .. "b" .. i, s.x, s.y + i * 2 - 2, i * 1.5, 2, WHITE)
    end
end

local function Keys(x)
    for i, k in { { "LMB", "TAKE" }, { "E", "CLOSE" } } do
        local a = #k[1] * CHAR * 0.85 + 18
        Box("1key" .. i, x, 1000, a, 28, WHITE, 1, LABEL)
        Text("4key" .. i, k[1], x + 9, 1014, 0.85, "000000")
        Text("4what" .. i, k[2], x + a + 9, 1014, 0.85, WHITE)
        x += a + #k[2] * CHAR * 0.85 + 40
    end
end

local function Draw(press, wheel)
    local x = (s.wide - WIDE) / 2
    Box("0back", 0, 0, s.wide, 1080, DARK, 0.8)
    local list = {}
    for _, r in s.rows do
        if #s.tabs == 0 or r.kind == tab then table.insert(list, r) end
    end
    local tx = s.wide / 2 - (#s.tabs * 96 - 16) / 2
    for _, k in s.tabs do
        local over = Over(tx, 60, 80, 80)
        if over and press then
            tab, s.from = k, 0
            press = false
        end
        Box("1tab" .. k, tx, 60, 80, 80, "5a0805", if k == tab or over then 1 else 0.5)
        if k == tab then Box("2tab", tx, 138, 80, 3, RED) end
        Box("3tab" .. k, tx + 8, 68, 64, 64, WHITE, if k == tab or over then 1 else 0.6,
            if k == "Ammo" then "/Game/UI/Icons/Crates/T_UI_Crate_AmmoCrate_Textured_Icn" else CATEGORY .. k .. "_Textured_Icn")
        tx += 96
    end
    local head = if #s.tabs > 0 then string.upper(tab) else "SUPPLIES"
    Text("4head", head, s.wide / 2, 182, 1.2, RED, 0)
    Box("1line", x, 208, WIDE, 4, RED, 0.9, LINE)
    s.from = math.clamp(s.from - wheel, 0, math.max(0, #list - FIT))
    local pick
    for i = 1, math.min(FIT, #list) do
        local r, y = list[i + s.from], TOP + (i - 1) * STEP
        local over = Over(x, y, WIDE, ROW)
        if over and press then pick = r end
        Box("1row" .. i, x, y, WIDE, ROW, if over then "3a0806" else "160504", 0.85)
        if over then Box("2row", x, y, WIDE, ROW, WHITE, 0.55, STAIN) end
        Box("2art" .. i, x + 8, y + 6, 180, ROW - 12, "5a0805", 0.9)
        if r.icon ~= "" then
            local w = math.min(160, 60 * r.wide)
            Box("3art" .. i, x + 98 - w / 2, y + ROW / 2 - w / r.wide / 2, w, w / r.wide, WHITE, 1, r.icon)
        end
        Text("4name" .. i, r.title, x + 212, y + ROW / 2, 1.1, WHITE)
        if r.n > 1 then Text("4count" .. i, "x" .. r.n, x + WIDE - 24, y + ROW / 2, 1.1, WHITE, -0.5) end
    end
    if #list > FIT then
        local tall = FIT * STEP - 10
        Box("2bar", x + WIDE + 12, TOP + tall * s.from / #list, 4, tall * FIT / #list, RED)
    end
    Keys(x)
    Pointer()
    return pick
end

On("message", function(e)
    if string.sub(e.text, 1, 4) == "box\n" then Open(e.text) end
end)

On("frame", function()
    if not s then return end
    local p = GetLocalPlayer()
    if not p or not p:IsAlive() then return Close() end
    local key = IsKeyDown("E") or GetTime() - s.born < 0.3
    if key and not s.key then
        SendToServer("pick")
        return Close()
    end
    s.key = key
    local pc = p:GetController()
    local m, speed = pc:Call("GetInputMouseDelta"), GetSetting("MouseSpeed") or 1
    s.x = math.clamp(s.x + m.DeltaX / 0.07 * speed, 0, s.wide - 4)
    s.y = math.clamp(s.y - m.DeltaY / 0.07 * speed, 0, 1076)
    local held = IsKeyDown("LeftMouseButton")
    local press = held and not s.held
    s.held = held
    local function wheel(k) return if pc:Call("WasInputKeyJustPressed", { KeyName = k }) then 1 else 0 end
    local pick = Draw(press, wheel("MouseScrollUp") - wheel("MouseScrollDown"))
    Sweep()
    if pick then SendToServer("pick " .. pick.class) end
end)

if GetShared("source-maps.box") then  -- reloaded with it open
    Share("source-maps.box", nil)
    Input(true)
end
