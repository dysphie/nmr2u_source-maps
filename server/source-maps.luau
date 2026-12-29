-- does to players, zombies and items what the map asks for. mod.dll calls it
local items = {
    fa_1911 = "Handgun_M1911", fa_m92fs = "Handgun_M9A1", fa_glock17 = "Handgun_Eder17", fa_mkiii = "Handgun_GruberMkVII",
    fa_sw686 = "Handgun_SE686", fa_870 = "Shotgun_870", fa_500a = "Shotgun_590A1", fa_superx3 = "Shotgun_M1014",
    fa_sv10 = "Shotgun_DT11", fa_1022 = "Rifle_Gruber922", fa_1022_25mag = "Rifle_Gruber922", fa_sks = "Rifle_SKS",
    fa_sks_nobayo = "Rifle_SKS", fa_cz858 = "Rifle_AKM", fa_m16a4 = "Rifle_M16A4", fa_m16a4_carryhandle = "Rifle_M16A4",
    fa_fnfal = "Rifle_FAL", fa_mp5a3 = "SMG_MP5", fa_mac10 = "SMG_UMP", fa_sako85 = "Rifle_Hunter85",
    fa_sako85_ironsights = "Rifle_Hunter85", fa_jae700 = "Rifle_BauerPrecision", fa_winchester1892 = "Rifle_Winchester_1873",
    bow_deerhunter = "Rifle_LeeEnfield",
    me_bat_metal = "Melee_BaseballBat", me_crowbar = "Melee_Crowbar", me_hatchet = "Melee_HatchetWoodsman",
    me_axe_fire = "Melee_FireAxe", me_machete = "Melee_Machete", me_sledge = "Melee_Sledge", me_shovel = "Melee_Shovel",
    me_pickaxe = "Melee_Mallet", me_wrench = "Melee_WrenchLarge", me_pipe_lead = "Melee_Pipe",
    me_kitknife = "Melee_KitchenKnife", me_cleaver = "Melee_Cleaver", me_etool = "Melee_ETool", me_fubar = "Melee_ClawHammer",
    me_chainsaw = "PowerTool_Chainsaw", me_abrasivesaw = "PowerTool_Chainsaw",
    item_bandages = "Med_Bandages", item_first_aid = "Med_Medkit", item_pills = "Med_Pills",
    item_gene_therapy = "Med_GeneTherapy", item_maglite = "Gear_Maglite", item_glowstick = "Gear_Glowstick",
    tool_welder = "Melee_Welder", tool_barricade = "Melee_ClawHammer", tool_extinguisher = "Melee_Extinguisher",
    tool_flare_gun = "Handgun_Flaregun",
    exp_molotov = "Throwable_Molotov", exp_grenade = "Grenade_M67", exp_tnt = "Throwable_Dynamite",
    ammobox_fuel = "AmmoBox_Gasoline", ammobox_arrow = "AmmoBox_308", ammobox_board = "LargePlank",
}
local ammo = {
    ammobox_9mm = "AmmoBox_9mm", ammobox_45acp = "AmmoBox_45ACP", ammobox_357 = "AmmoBox_357",
    ammobox_12gauge = "AmmoBox_Shotgun_12G", ammobox_22lr = "AmmoBox_22LR", ammobox_308 = "AmmoBox_308",
    ammobox_556 = "AmmoBox_556mm", ammobox_762 = "AmmoBox_308", ammobox_762mm = "AmmoBox_308",
}

local laid, zeds, wanted, cams, soon = {}, {}, {}, {}, {}

local function name(class, full)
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
    if w.scale ~= 1 then z:SetScale(w.scale) end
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
        kind = a[6], scale = tonumber(a[7]), tries = 0 })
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

function verbs.item(a)
    local n = name(a[6], tonumber(a[5]))
    if not n then return end
    local i = SpawnItem(n, Vector(tonumber(a[1]), tonumber(a[2]), tonumber(a[3])))
    if i then table.insert(laid, i) end
end

function verbs.give(a)
    local p, n = who(a[1]), name(a[2], 1)
    return p and n and p:Give(n) and "1" or nil
end

function verbs.ground(a) ground = Vector(tonumber(a[1]), tonumber(a[2]), tonumber(a[3])) end

function verbs.clear()
    for ent in table.clone(zeds) do gone(ent) end
    for _, i in laid do if i:IsValid() then i:Remove() end end
    for id, c in cams do
        local p = GetPlayer(id)
        if p then p:SetView(nil, 0) end
        c:Remove()
    end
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
