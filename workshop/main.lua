-- Settings page and fps counter for the High FPS DLL.
--
-- The DLL owns the settings: it stores them next to itself, so they are the same in every
-- save slot and already apply while the game starts. This mod only shows them and asks for
-- changes, through three globals (see the DLL's README):
--   HIGH_FPS_SETTINGS  what the DLL has stored, "MaxFps=280;Vrr=1;..."
--   HIGH_FPS_SET       our change requests, "Key=Value;" - the DLL applies them and clears it
--   HIGH_FPS_MAXFPS    a temporary cap, set here while a mod menu is open
local mod = RegisterMod("High FPS - Settings", 1)

local CATEGORY = "High FPS"
local API = 4                                     -- HIGH_FPS_NATIVE that understands this
local LIMITS = { 0, 60, 90, 120, 144, 240, 280 }  -- 0 = no limit

-- Mod menus count held keys in rendered frames, so above 60 FPS one tap scrolls several
-- entries. While Mod Config Menu or a Dead Sea Scrolls menu (Reworked Foes and others) is
-- open, the cap drops to 60.
local MENU_FPS = 60

local function Supported()
    return rawget(_G, "HIGH_FPS_STATUS") == "active"
        and (tonumber(rawget(_G, "HIGH_FPS_NATIVE")) or 0) >= API
end

-- Changes we asked for that the DLL has not taken yet, so the menu shows them at once.
local pending = {}

local function Get(key)
    if pending[key] ~= nil then return pending[key] end
    local s = rawget(_G, "HIGH_FPS_SETTINGS")
    local v = type(s) == "string" and s:match("%f[%w]" .. key .. "=(%-?%d+)")
    return tonumber(v) or 0
end

local function Set(key, value)
    pending[key] = value
    local req = rawget(_G, "HIGH_FPS_SET")
    rawset(_G, "HIGH_FPS_SET", (type(req) == "string" and req or "") .. key .. "=" .. value .. ";")
end

local function OnOff(b) return b and 1 or 0 end

local function MenuOpen()
    local mcm = rawget(_G, "ModConfigMenu")
    if type(mcm) == "table" and mcm.IsVisible == true then return true end
    local dss = rawget(_G, "DeadSeaScrollsMenu")
    if type(dss) == "table" and type(dss.IsOpen) == "function" then
        local ok, open = pcall(dss.IsOpen)
        return ok and open and true or false
    end
    return false
end

local function Status()
    local status = rawget(_G, "HIGH_FPS_STATUS")
    if status == "active" then
        if not Supported() then return "High FPS DLL is too old for this menu" end
        if Get("LuaOverlay") ~= Get("LuaOverlayNow") then return "Restart the game to apply" end
        return "High FPS is active"
    elseif status == "unsupported" then
        return "High FPS needs an update for this game"
    elseif status == "starting" then
        return "High FPS is starting..."
    end
    return "High FPS DLL not installed"
end

local function IndexOf(v)
    for i, c in ipairs(LIMITS) do
        if c == v then return i end
    end
    return nil
end

local menuReady = false

local function SetupMenu()
    if menuReady or ModConfigMenu == nil then return end
    menuReady = true
    local MCM = ModConfigMenu
    if MCM.GetCategoryIDByName(CATEGORY) ~= nil then
        MCM.RemoveCategory(CATEGORY)
    end
    MCM.AddSetting(CATEGORY, "Settings", {
        Type = MCM.OptionType.NUMBER,
        CurrentSetting = function() return IndexOf(Get("MaxFps")) or 1 end,
        Minimum = 1,
        Maximum = #LIMITS,
        Display = function()
            local limit = Get("MaxFps")
            return "FPS limit: " .. (limit == 0 and "no limit" or tostring(limit))
        end,
        OnChange = function(n) Set("MaxFps", LIMITS[n] or 0) end,
        Info = { "Frame cap while playing.", "Menus and pauses stay at 60." },
    })
    MCM.AddSetting(CATEGORY, "Settings", {
        Type = MCM.OptionType.BOOLEAN,
        CurrentSetting = function() return Get("Vrr") == 1 end,
        Display = function()
            return "G-Sync / FreeSync / VRR: " .. (Get("Vrr") == 1 and "enabled" or "disabled")
        end,
        OnChange = function(b) Set("Vrr", OnOff(b)) end,
        Info = { "Enable if your monitor uses", "G-Sync, FreeSync or VRR." },
    })
    MCM.AddSetting(CATEGORY, "Settings", {
        Type = MCM.OptionType.BOOLEAN,
        CurrentSetting = function() return Get("ShowFps") == 1 end,
        Display = function()
            return "FPS counter: " .. (Get("ShowFps") == 1 and "on" or "off")
        end,
        OnChange = function(b) Set("ShowFps", OnOff(b)) end,
        Info = { "Shows the frame rate at the", "top of the screen." },
    })
    MCM.AddSetting(CATEGORY, "Settings", {
        Type = MCM.OptionType.BOOLEAN,
        CurrentSetting = function() return Get("LuaOverlay") == 1 end,
        Display = function()
            return "Mod graphics: " .. (Get("LuaOverlay") == 1 and "smooth" or "compatible")
        end,
        OnChange = function(b) Set("LuaOverlay", OnOff(b)) end,
        Info = { "Compatible only if mod HUDs flicker", "or crash. Applies after restart." },
    })
    MCM.AddSpace(CATEGORY, "Settings")
    MCM.AddText(CATEGORY, "Settings", Status)
end

SetupMenu()
-- A reload (luamod) must not leave a menu cap behind from before.
rawset(_G, "HIGH_FPS_MAXFPS", nil)

local wasOpen = false
mod:AddCallback(ModCallbacks.MC_POST_RENDER, function()
    -- Mod Config Menu may load after this mod; add the page once it exists.
    if not menuReady then SetupMenu() end
    -- The DLL took our requests and published what it stored.
    if rawget(_G, "HIGH_FPS_SET") == nil then pending = {} end

    local open = MenuOpen()
    if open ~= wasOpen then
        wasOpen = open
        rawset(_G, "HIGH_FPS_MAXFPS", open and MENU_FPS or nil)
    end

    if Get("ShowFps") == 1 and Supported() then
        local s = tostring(rawget(_G, "HIGH_FPS_RATE") or 0) .. " fps"
        Isaac.RenderText(s, (Isaac.GetScreenWidth() - #s * 6) * 0.5, 3, 1, 1, 1, 0.7)
    end
end)
