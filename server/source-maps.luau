-- does to players, zombies and items what the map asks for. mod.dll calls it
-- only what the game really hands out. the paks are full of cut guns that still spawn, leave those alone
local items = {
    fa_1911 = "Handgun_M1911", fa_m92fs = "Handgun_M9A1", fa_glock17 = "Handgun_M9A1", fa_mkiii = "Handgun_GruberMkVII",
    fa_sw686 = "Handgun_Model13", fa_870 = "Shotgun_590A1", fa_500a = "Shotgun_590A1", fa_superx3 = "Shotgun_RX12",
    fa_sv10 = "Shotgun_DT11", fa_1022 = "Rifle_Gruber922", fa_ruger1022 = "Rifle_Gruber922", fa_1022_25mag = "Rifle_Gruber922", fa_sks = "Rifle_M14",
    fa_sks_nobayo = "Rifle_M14", fa_cz858 = "Rifle_M14", fa_m16a4 = "Rifle_MC15", fa_m16a4_carryhandle = "Rifle_MC15",
    fa_fnfal = "Rifle_M14", fa_mp5a3 = "SMG_MP5", fa_mac10 = "SMG_PD45", fa_sako85 = "Rifle_Hunter85",
    fa_sako85_ironsights = "Rifle_Hunter85", fa_jae700 = "Rifle_Hunter85", fa_winchester1892 = "Rifle_Winchester_1873",
    bow_deerhunter = "Rifle_Hunter85",
    me_bat_metal = "Melee_BaseballBat", me_crowbar = "Melee_Crowbar", me_hatchet = "Melee_HatchetWoodsman",
    me_axe_fire = "Melee_FireAxe", me_machete = "Melee_Machete", me_sledge = "Melee_Sledge", me_shovel = "Melee_Shovel",
    me_pickaxe = "Melee_Mallet", me_wrench = "Melee_WrenchLarge", me_pipe_lead = "Melee_Pipe",
    me_kitknife = "Melee_KnifeSmall", me_cleaver = "Melee_Cleaver", me_etool = "Melee_Shovel", me_fubar = "Melee_ClawHammer",
    me_chainsaw = "Melee_TreeTrimmer", me_abrasivesaw = "Melee_FireAxe",
    item_bandages = "Med_Bandages", item_first_aid = "Med_Medkit", item_pills = "Med_Pills",
    item_gene_therapy = "Med_GeneTherapy", item_maglite = "Gear_Battery", tool_barricade = "Melee_ClawHammer",
    exp_molotov = "Throwable_Molotov", exp_grenade = "Grenade_M67", exp_tnt = "Throwable_Pipebomb",
    ammobox_arrow = "AmmoBox_308", ammobox_board = "LargePlank",
}
local ammo = {
    ammobox_9mm = "AmmoBox_9mm", ammobox_45acp = "AmmoBox_45ACP", ammobox_357 = "AmmoBox_357",
    ammobox_12gauge = "AmmoBox_Shotgun_12G", ammobox_12g = "AmmoBox_Shotgun_12G", ammobox_22lr = "AmmoBox_22LR", ammobox_308 = "AmmoBox_308",
    ammobox_556 = "AmmoBox_556mm", ammobox_762 = "AmmoBox_308", ammobox_762mm = "AmmoBox_308",
}

local laid, zeds, wanted, cams, soon = {}, {}, {}, {}, {}

local function name(class, full)
    class = string.gsub(class, "#%d+$", "")
    if ammo[class] then return ammo[class] .. (full > 0.66 and "_Large" or full > 0.33 and "_Medium" or "_Small") end
    return items[class]
end

local function who(id)
    for _, p in GetPlayers() do
        if tostring(p.id) == id or (id == "1" and p.host) then return p end
    end
end

local function gone(ent)
    local z = zeds[ent]
    zeds[ent] = nil
    if z and z ~= true and z:IsValid() then z:Remove() end
end

local ground

local function hatch(kind)  -- the game only makes zombies on its own ground
    if not ground then return end
    for _ = 1, 12 do
        local p = GetRandomPoint(ground, 9000)
        if p and SpawnZombie(kind, p) then return true end
    end
end

On("zombie_spawn", function(e)
    local w = table.remove(wanted, 1)
    if not w then return end
    local z = e.zombie
    if not zeds[w.ent] then z:Remove() return end
    zeds[w.ent] = z
    z:SetOrigin(w.at)
    z:SetMind(false)
    z:Face(w.yaw)
    -- they walk by animation, which the game stops for all but a few behind your back
    local mesh = z:GetComponent("SkeletalMeshComponentBudgeted")
    if mesh then
        mesh:Set("bAutoCalculateSignificance", false)
        mesh:Set("VisibilityBasedAnimTickOption", 0)
    end
end)

local function hush(z)  -- a shriek roots them for ten seconds, and the rest pile up behind
    local mesh = z:GetComponent("SkeletalMeshComponentBudgeted")
    local anim = mesh and mesh:Get("AnimScriptInstance")
    local m = anim and anim:Call("GetCurrentActiveMontage")
    if m and string.find(m:GetName(), "Shriek") then anim:Call("Montage_Stop", 0.3, m) end
end

local verbs = {}

function verbs.herd(_, text)
    local out = {}
    for _, p in GetPlayers() do
        table.insert(out, `P {p.host and 1 or p.id} {p:IsAlive() and p:GetHealth() or 0}`)
    end
    local n = 0
    while soon[1] and n < 2 do
        local w = table.remove(soon, 1)
        if zeds[w.ent] then
            n += 1
            table.insert(wanted, w)
            if not hatch(w.kind) then
                table.remove(wanted)
                w.tries += 1
                if w.tries < 20 then table.insert(soon, w) else zeds[w.ent] = nil end
            end
        end
    end
    for ent, x, y, yaw in string.gmatch(text, "\n(%d+)\t(%S+)\t(%S+)\t(%S+)") do
        local z = zeds[ent]
        if not z or (z ~= true and not (z:IsValid() and z:IsAlive())) then
            zeds[ent] = nil
            table.insert(out, `Z {ent} 0`)
        elseif z ~= true then
            z:Walk(Vector(tonumber(x), tonumber(y), 0))
            z:Face(tonumber(yaw))
            if (x ~= "0.00" or y ~= "0.00") and z:GetVelocity():Length() < 5 then hush(z) end
            local at = z:GetOrigin()
            table.insert(out, string.format("Z %s %.0f %.1f %.1f %.1f", ent, math.max(1, z:GetHealth()), at.x, at.y, at.z))
        end
    end
    return table.concat(out, "\n")
end

function verbs.npc(a)
    zeds[a[1]] = true
    table.insert(soon, { ent = a[1], at = Vector(tonumber(a[2]), tonumber(a[3]), tonumber(a[4])), yaw = tonumber(a[5]),
        kind = a[6], tries = 0 })
end

function verbs.gone(a) gone(a[1]) end

function verbs.move(a)
    local z = zeds[a[1]]
    if z and z ~= true then z:SetOrigin(Vector(tonumber(a[2]), tonumber(a[3]), tonumber(a[4]))) end
end

local function each(list, fn)
    for verb, act in list do
        verbs[verb] = function(a)
            local c = fn(a[1])
            if c then act(c, tonumber(a[2]) or 0) end
        end
    end
end

each({
    zhurt = function(z, n) z:Hurt(n) end,
    zheal = function(z, n) z:Heal(n) end,
    zhealth = function(z, n) z:SetHealth(math.max(1, n)) end,
}, function(ent) return zeds[ent] ~= true and zeds[ent] or nil end)

each({
    hurt = function(p, n) p:Hurt(n) end,
    heal = function(p, n) p:Heal(n) end,
    health = function(p, n) if n > 0 then p:SetHealth(n) else p:Kill() end end,
    strip = function(p) p:ClearItems() end,
    freeze = function(p, n) p:SetFrozen(n > 0) end,
    infect = function(p) p:Infect() end,
    eyes = function(p)
        p:SetView(nil, 0)
        if cams[p.id] then cams[p.id]:Remove() cams[p.id] = nil end
    end,
}, who)

local held = {}  -- how their hands were

local function hand(slot, to)
    local was = slot:Get("SlotState")
    if was == to then return end
    slot:Set("SlotState", to)
    slot:Call("OnRep_SlotState", was)
end

function verbs.carry(a)
    local p = who(a[1])
    if not p then return end
    local on = a[2] == "1"
    p[if on then "AddTag" else "RemoveTag"](p, "Status.Block.Sprinting")
    for slot, was in held[p.id] or {} do
        if slot:IsValid() then hand(slot, was) end
    end
    held[p.id] = nil
    local eq = on and p:GetComponent("KCharacterEquipmentComponent")
    if not eq then return end
    held[p.id] = {}
    for _, k in { "MainHand", "OffHand" } do
        local slot = eq:Call("GetSlot", k)
        if slot then
            held[p.id][slot] = slot:Get("SlotState")
            hand(slot, "Disabled")
        end
    end
end

function verbs.fade(a)
    local p = who(a[1])
    if not p then return end
    p:Fade(a[2], tonumber(a[3]), tonumber(a[4]), tonumber(a[5]))
    local hold = tonumber(a[6])
    if hold >= 0 and tonumber(a[4]) > 0 then
        After(tonumber(a[5]) + hold, function() if p:IsConnected() then p:Fade(a[2], 0, 0, 0.1) end end)
    end
end

function verbs.feel(a)
    local p = who(a[1])
    if not p then return end
    p:SetSpeedScale(tonumber(a[2]))
    p:SetGravityScale(tonumber(a[3]))
    p:SetGod(a[4] == "1")
end

function verbs.camera(a)
    local p = who(a[1])
    if not p then return end
    local at, c = Vector(tonumber(a[2]), tonumber(a[3]), tonumber(a[4])), cams[p.id]
    if not c or not c:IsValid() then
        c = CreateBox(at, Vector(1, 1, 1), "plain")
        if not c then return end
        c:SetSolid(false)
        cams[p.id] = c
        p:SetView(c, 0.2)
    end
    c:SetOrigin(at)
    c:SetAngles(tonumber(a[5]), tonumber(a[6]), tonumber(a[7]))
end

function verbs.boom(a)
    CreateEffect("/Game/FX/Smoke/NS_GrenadeExplosion", Vector(tonumber(a[1]), tonumber(a[2]), tonumber(a[3])), tonumber(a[4]), 0)
end

local up = Vector(0, 0, 1)

local function part(v, k) return if k == 1 then v.x elseif k == 2 then v.y else v.z end

local function axes(r)
    local p, y, o = math.rad(r.x), math.rad(r.y), math.rad(r.z)
    local x = Vector(math.cos(p) * math.cos(y), math.cos(p) * math.sin(y), math.sin(p))
    local right = Vector(-math.sin(y), math.cos(y), 0)
    local top = x:Cross(right)
    return { x, right * math.cos(o) - top * math.sin(o), top * math.cos(o) + right * math.sin(o) }
end

local function angles(m)
    local x, y, z = m[1], m[2], m[3]
    if math.abs(x.z) > 0.9999 then return 90 * math.sign(x.z), math.deg(math.atan2(-y.x, y.y)), 0 end
    return math.deg(math.asin(x.z)), math.deg(math.atan2(x.y, x.x)), math.deg(math.atan2(-y.z, z.z))
end

function verbs.aimed(a)  -- something of the game to pick up right where they look
    local p = who(a[1])
    local eyes = p and p:GetEyes()
    if not eyes then return end
    local d = axes(eyes.angles)[1]
    for _, i in GetItemsNear(eyes.at, 220) do
        local v = i:GetOrigin() - eyes.at
        local far = v:Dot(d)
        if far > 0 and (v - d * far):Length() < 25 then return "1" end
    end
end

-- box around what you see of it. the game's own is padded by a mile
local shapes = {}
local function shape(i, n)
    if shapes[n] then return shapes[n] end
    i:SetAngles(0, 0, 0)
    local o, lo, hi = i:GetOrigin(), { 1e9, 1e9, 1e9 }, { -1e9, -1e9, -1e9 }
    for _, c in i:GetComponents("MeshComponent") do
        local still = c:IsA("StaticMeshComponent")
        local mesh = c:Call("IsVisible") and c:Get(still and "StaticMesh" or "SkeletalMesh")
        local b = mesh and mesh:Call(still and "GetBoundingBox" or "GetBounds")
        if b then
            local mid = if still then (b.min + b.max) / 2 else b.Origin
            local half = if still then (b.max - b.min) / 2 else b.BoxExtent
            if half:Length() > 1 then
                local m, at = axes(c:Call("K2_GetComponentRotation")), c:Call("K2_GetComponentLocation") - o
                for k = 1, 3 do
                    local c0 = part(at, k) + part(m[1], k) * mid.x + part(m[2], k) * mid.y + part(m[3], k) * mid.z
                    local r = math.abs(part(m[1], k)) * half.x + math.abs(part(m[2], k)) * half.y + math.abs(part(m[3], k)) * half.z
                    lo[k], hi[k] = math.min(lo[k], c0 - r), math.max(hi[k], c0 + r)
                end
            end
        end
    end
    if lo[1] > hi[1] then return end
    shapes[n] = { lo = lo, hi = hi }
    return shapes[n]
end

-- how far it reaches along d
local function reach(s, m, d)
    local far = 0
    for k = 1, 3 do
        local c = m[k]:Dot(d)
        far += math.max(c * s.lo[k], c * s.hi[k])
    end
    return far
end

local function under(at, deep) return TraceEntity(at + up * 5, at - up * deep) end

local function wall(at)
    for k = 0, 7 do
        local d = Vector(math.cos(k * math.pi / 4), math.sin(k * math.pi / 4), 0)
        if TraceEntity(at, at + d * 30).hit then return true end
    end
end

-- nmrih nails some down and drops the rest. dropped things end up flat unless they lean on something
local function rest(l)
    local s, m = l.shape, { nil, nil, nil }
    local long, thin = 1, 2
    if l.melee then
        local size = { s.hi[1] - s.lo[1], s.hi[2] - s.lo[2], s.hi[3] - s.lo[3] }
        for k = 1, 3 do
            if size[k] > size[long] then long = k end
            if size[k] < size[thin] then thin = k end
        end
    end
    local function turn(h, t)
        m[long], m[thin] = h, t
        local k = 6 - long - thin
        m[k] = m[k % 3 + 1]:Cross(m[(k + 1) % 3 + 1])
    end
    local h, t = l.long, l.thin
    turn(h, t)
    local at, floor = l.at, nil
    if not l.nailed then
        local mid = at + h * ((s.lo[long] + s.hi[long]) / 2)
        local top = at + h * (if h.z > 0 then s.hi[long] else s.lo[long])
        floor = under(mid, 2000)
        if not floor.hit then floor = under(at, 2000) end
        local lean = l.weapon and math.abs(h.z) > 0.35 and wall(top - up * 5)
        if floor.hit and not lean then
            local n = if floor.normal.z > 0.7 then floor.normal else up
            if l.weapon then
                local a, b = under(mid + (top - mid) * 0.7, 2000), under(mid - (top - mid) * 0.7, 2000)
                local peg = math.max(a.hit and a.at.z or -1e9, b.hit and b.at.z or -1e9)
                if peg > floor.at.z + 12 and math.abs(h.z) < 0.35 then return m, at end  -- hangs on something
                t = if t:Dot(n) < 0 then n * -1 else n
            end
            local flat = h - n * h:Dot(n)
            if flat:Length() < 0.2 then flat = l.thin - n * l.thin:Dot(n) end
            flat = flat:Normalize()
            if l.weapon then turn(flat, t) else m = { flat, n:Cross(flat), n } end
            at = Vector(at.x, at.y, floor.at.z - ((at.x - floor.at.x) * n.x + (at.y - floor.at.y) * n.y) / n.z)
            return m, at + n * (reach(s, m, n * -1) + 0.3), floor.at
        end
    end
    if floor and floor.hit then
        local low = at.z - reach(s, m, up * -1)
        if math.abs(low - floor.at.z) < 40 then at += up * (floor.at.z - low + 0.3) end
    end
    return m, at, floor and floor.hit and floor.at
end

local function lay(l)
    local m, at, floor = rest(l)
    l.floor, l.here = floor, at
    l.item:SetPhysics(false)
    l.item:SetOrigin(at)
    l.item:SetAngles(angles(m))
end

function verbs.item(a)
    local class = a[12]
    local n = name(class, tonumber(a[11]))
    if not n then return end
    local v = {}
    for k = 1, 9 do v[k] = tonumber(a[k]) end
    local at, x, z = Vector(v[1], v[2], v[3]), Vector(v[4], v[5], v[6]), Vector(v[7], v[8], v[9])
    local i = SpawnItem(n, at + up * 12)
    if not i then return end
    local melee = string.sub(class, 1, 3) == "me_" or class == "tool_barricade" or class == "exp_tnt"
    local l = { item = i, at = at, nailed = a[10] == "1", melee = melee,
        weapon = melee or string.find(class, "^[fmb][aeo]w?_") ~= nil,
        long = if melee and class ~= "exp_tnt" then z else x, thin = z:Cross(x) }
    table.insert(laid, l)
    l.shape = shape(i, n)
    -- the game lets go of it a moment later
    After(0.5, function() if l.shape and i:IsValid() then lay(l) end end)
end

local turn = 0
Every(0.25, function()  -- whatever it lay on may be gone by now
    for _ = 1, math.min(20, #laid) do
        turn = turn % #laid + 1
        local l = laid[turn]
        if l.floor and l.item:IsValid() then
            local at = l.item:GetOrigin()
            if (at - l.here):Length() > 5 then
                l.floor = nil
            elseif not TraceEntity(l.floor + up * 3, l.floor - up * 5).hit then
                l.at = at
                lay(l)
            end
        end
    end
end)

function verbs.give(a)
    local p, n = who(a[1]), name(a[2], 1)
    return p and n and p:Give(n) and "1" or nil
end

-- like give, but it stays in the box if there's no room
function verbs.take(a)
    local p, n = who(a[1]), name(a[2], 1)
    local i = p and n and SpawnItem(n, p:GetOrigin())
    if not i then return end
    if i:Fits(p) then return i:GiveTo(p) and "1" or nil end
    i:Remove()
    p:Print("No room for that")
end

local function kind(class)
    if string.find(class, "^item") then return 2 end
    return if string.find(class, "^ammo") then 3 else 1
end

function verbs.box(a)  -- player, 1 for no categories, classes
    local p = who(a[1])
    if not p then return end
    local all = { items = {}, slots = 18, title = "" }
    local sorted = {
        { title = "Weapons", items = {}, slots = 8 }, { title = "Gear", items = {}, slots = 4 },
        { title = "Ammo", items = {}, slots = 8 },
    }
    local from = {}
    for k = 3, #a do
        local n = name(a[k], 1)
        if n then
            local g = if a[2] == "1" then all else sorted[kind(a[k])]
            from[g] = from[g] or {}
            table.insert(g.items, n)
            table.insert(from[g], a[k])
        end
    end
    if not next(from) then return p:CloseGrid() end
    local groups = if a[2] == "1" then { all } else sorted
    p:ShowGrid(groups, function(group, index)
        local g = groups[group]
        CallNative("source-maps.pick", `{a[1]} {g and from[g] and from[g][index] or ""}`)
    end)
    return "1"
end

function verbs.ground(a) ground = Vector(tonumber(a[1]), tonumber(a[2]), tonumber(a[3])) end

function verbs.clear()
    for ent in table.clone(zeds) do gone(ent) end
    for _, l in laid do if l.item:IsValid() then l.item:Remove() end end
    for id, c in cams do
        local p = GetPlayer(id)
        if p then p:SetView(nil, 0) end
        c:Remove()
    end
    for _, p in GetPlayers() do p:CloseGrid() end
    laid, zeds, cams, soon = {}, {}, {}, {}
end

AddNative("source-maps.do", function(text)
    local verb = string.match(text, "^%a+")
    local a = string.split(string.sub(text, #verb + 2), "\t")
    return verbs[verb](a, text)
end)

AddNative("source-maps.mail", function(text)
    local id, rest = string.match(text, "^(%d+)\n(.*)$")
    local p = id and GetPlayer(tonumber(id))
    if p then p:Send("source-maps\n" .. rest) end
end)

for _, key in { "W", "A", "S", "D", "E", "SpaceBar", "LeftMouseButton", "RightMouseButton" } do
    OnKey(key, function(p, down)
        if not p.host then CallNative("source-maps.key", `{p.id} {key} {down and 1 or 0}`) end
    end)
end
