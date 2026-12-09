-- Settings page, fps counter and update notice for the High FPS DLL.
--
-- The DLL owns the settings: it stores them next to itself, so they are the same in every
-- save slot and already apply while the game starts. This mod only shows them and asks for
-- changes, through these globals (see the DLL's README):
--   HIGH_FPS_SETTINGS  what the DLL has stored, "MaxFps=280;Vrr=1;..." - one key for each
--                      setting it knows, so an older DLL simply lacks the newer ones
--   HIGH_FPS_SET       our change requests, "Key=Value;" - the DLL applies them and clears it
--   HIGH_FPS_MAXFPS    a temporary cap, set here while a mod menu is open
--   HIGH_FPS_BUILD     the DLL's release, absent before 1.1.0
--
-- This item updates itself through the Workshop and the DLL does not, so the two can be
-- of different ages. Nothing here depends on a version number: each option works if the
-- DLL stores its key, and the rest of the page keeps working either way.
local mod = RegisterMod("High FPS - Settings", 1)

local CATEGORY = "High FPS"
local LIMITS = { 0, 60, 90, 120, 144, 240, 280 }  -- 0 = no limit

-- The newest DLL release. Bump it in the same change that releases a DLL, and upload this
-- item only after the release is on GitHub, or the notice points at nothing.
local LATEST_DLL = "1.2.0"
local RELEASES = "github.com/Rayekkk/isaac-highfps"
local NOTICE_MS = 8000

-- Mod menus count held keys in rendered frames, so above 60 FPS one tap scrolls several
-- entries. While Mod Config Menu or a Dead Sea Scrolls menu (Reworked Foes and others) is
-- open, the cap drops to 60.
local MENU_FPS = 60

-- What a setting is while the DLL does not store it.
local DEFAULTS = { UpdateNotice = 1 }

-- Changes we asked for that the DLL has not taken yet, so the menu shows them at once.
local pending = {}
-- Changes to settings this DLL does not store but this mod can honour itself (only the
-- ones in DEFAULTS), kept until the game closes.
local session = {}

local function Stored(key)
    local s = rawget(_G, "HIGH_FPS_SETTINGS")
    local v = type(s) == "string" and s:match("%f[%w]" .. key .. "=(%-?%d+)")
    return tonumber(v)
end

local function Known(key) return Stored(key) ~= nil end

local function Get(key)
    if pending[key] ~= nil then return pending[key] end
    local v = Stored(key)
    if v ~= nil then return v end
    if session[key] ~= nil then return session[key] end
    return DEFAULTS[key] or 0
end

local function Set(key, value)
    if not Known(key) then
        if DEFAULTS[key] ~= nil then session[key] = value end
        return
    end
    pending[key] = value
    local req = rawget(_G, "HIGH_FPS_SET")
    rawset(_G, "HIGH_FPS_SET", (type(req) == "string" and req or "") .. key .. "=" .. value .. ";")
end

local function OnOff(b) return b and 1 or 0 end

-- "1.0.10" > "1.0.9": compared number by number.
local function Older(a, b)
    local x, y = {}, {}
    for n in a:gmatch("%d+") do x[#x + 1] = tonumber(n) end
    for n in b:gmatch("%d+") do y[#y + 1] = tonumber(n) end
    for i = 1, math.max(#x, #y) do
        local p, q = x[i] or 0, y[i] or 0
        if p ~= q then return p < q end
    end
    return false
end

-- The installed DLL's release, "" if it predates HIGH_FPS_BUILD, nil if there is no DLL.
local function DllBuild()
    if rawget(_G, "HIGH_FPS_STATUS") == nil then return nil end
    local b = rawget(_G, "HIGH_FPS_BUILD")
    return type(b) == "string" and b or ""
end

-- Always shown on the settings page; UpdateNotice only decides the note at the run start.
local function UpdateAvailable()
    local b = DllBuild()
    return b ~= nil and Older(b, LATEST_DLL)
end

local function NoticeWanted() return Get("UpdateNotice") == 1 and UpdateAvailable() end

local function UpdateLines()
    local b = DllBuild()
    return "DLL update available: " .. LATEST_DLL .. (b ~= "" and " (you have " .. b .. ")" or ""),
           RELEASES
end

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
        if rawget(_G, "HIGH_FPS_SETTINGS") == nil then return "High FPS DLL is too old for this menu" end
        if Get("LuaOverlay") ~= Get("LuaOverlayNow") then return "Restart the game to apply" end
        return "High FPS is active"
    elseif status == "unsupported" then
        return "High FPS needs an update for this game"
    elseif status == "starting" then
        return "High FPS is starting..."
    end
    return "High FPS DLL not installed"
end

-- An option the installed DLL does not store says so instead of pretending to work.
local function Label(key, name, value)
    return name .. ": " .. (Known(key) and value or "unavailable")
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
            return Label("MaxFps", "FPS limit", limit == 0 and "no limit" or tostring(limit))
        end,
        OnChange = function(n) Set("MaxFps", LIMITS[n] or 0) end,
        Info = { "Frame cap while playing.", "Menus and pauses stay at 60." },
    })
    MCM.AddSetting(CATEGORY, "Settings", {
        Type = MCM.OptionType.BOOLEAN,
        CurrentSetting = function() return Get("Vrr") == 1 end,
        Display = function()
            return Label("Vrr", "G-Sync / FreeSync / VRR", Get("Vrr") == 1 and "enabled" or "disabled")
        end,
        OnChange = function(b) Set("Vrr", OnOff(b)) end,
        Info = { "Enable if your monitor uses", "G-Sync, FreeSync or VRR." },
    })
    MCM.AddSetting(CATEGORY, "Settings", {
        Type = MCM.OptionType.BOOLEAN,
        CurrentSetting = function() return Get("ShowFps") == 1 end,
        Display = function()
            return Label("ShowFps", "FPS counter", Get("ShowFps") == 1 and "on" or "off")
        end,
        OnChange = function(b) Set("ShowFps", OnOff(b)) end,
        Info = { "Shows the frame rate at the", "top of the screen." },
    })
    MCM.AddSetting(CATEGORY, "Settings", {
        Type = MCM.OptionType.BOOLEAN,
        CurrentSetting = function() return Get("LuaOverlay") == 1 end,
        Display = function()
            return Label("LuaOverlay", "Mod graphics", Get("LuaOverlay") == 1 and "smooth" or "compatible")
        end,
        OnChange = function(b) Set("LuaOverlay", OnOff(b)) end,
        Info = { "Compatible only if mod HUDs flicker", "or crash. Applies after restart." },
    })
    -- Works with any DLL: one that does not store it keeps the choice until the game closes.
    MCM.AddSetting(CATEGORY, "Settings", {
        Type = MCM.OptionType.BOOLEAN,
        CurrentSetting = function() return Get("UpdateNotice") == 1 end,
        Display = function()
            return "Update notices: " .. (Get("UpdateNotice") == 1 and "on" or "off")
        end,
        OnChange = function(b) Set("UpdateNotice", OnOff(b)) end,
        Info = { "A short note at the first run when", "a newer DLL is out. Always on this page." },
    })
    MCM.AddSpace(CATEGORY, "Settings")
    MCM.AddText(CATEGORY, "Settings", Status)
    MCM.AddText(CATEGORY, "Settings", function()
        return UpdateAvailable() and (UpdateLines()) or ""
    end)
    MCM.AddText(CATEGORY, "Settings", function()
        return UpdateAvailable() and select(2, UpdateLines()) or ""
    end)
end

SetupMenu()

-- The menu cap borrows HIGH_FPS_MAXFPS, which other mods may use too: whatever was there
-- goes back when the menu closes. HIGH_FPS_MENU_CAP marks that we hold it, so a reload
-- (luamod) while a menu was open puts the old value back instead of leaving 60 behind.
local held = rawget(_G, "HIGH_FPS_MENU_CAP")
if type(held) == "table" then
    rawset(_G, "HIGH_FPS_MAXFPS", held.saved)
    rawset(_G, "HIGH_FPS_MENU_CAP", nil)
end

local function HoldMenuCap(open)
    if open then
        rawset(_G, "HIGH_FPS_MENU_CAP", { saved = rawget(_G, "HIGH_FPS_MAXFPS") })
        rawset(_G, "HIGH_FPS_MAXFPS", MENU_FPS)
    else
        local h = rawget(_G, "HIGH_FPS_MENU_CAP")
        rawset(_G, "HIGH_FPS_MAXFPS", type(h) == "table" and h.saved or nil)
        rawset(_G, "HIGH_FPS_MENU_CAP", nil)
    end
end

-- Shown once per game launch, at the first run started, for a few seconds.
local noticeShown, noticeUntil = false, nil
mod:AddCallback(ModCallbacks.MC_POST_GAME_STARTED, function()
    if noticeShown then return end
    noticeShown = true
    if NoticeWanted() then noticeUntil = Isaac.GetTime() + NOTICE_MS end
end)

local function RenderNotice()
    if not noticeUntil then return end
    local left = noticeUntil - Isaac.GetTime()
    if left <= 0 or not NoticeWanted() then noticeUntil = nil; return end
    local alpha = math.min(1, left / 1000) * 0.9          -- fades out over the last second
    local y = Isaac.GetScreenHeight() - 40
    for i, s in ipairs({ "High FPS: " .. (UpdateLines()), select(2, UpdateLines()) }) do
        Isaac.RenderText(s, (Isaac.GetScreenWidth() - #s * 6) * 0.5, y + (i - 1) * 12, 1, 1, 1, alpha)
    end
end

local wasOpen = false
mod:AddCallback(ModCallbacks.MC_POST_RENDER, function()
    -- Mod Config Menu may load after this mod; add the page once it exists.
    if not menuReady then SetupMenu() end
    -- The DLL took our requests and published what it stored.
    if rawget(_G, "HIGH_FPS_SET") == nil then pending = {} end

    local open = MenuOpen()
    if open ~= wasOpen then
        wasOpen = open
        HoldMenuCap(open)
    end

    if Get("ShowFps") == 1 and rawget(_G, "HIGH_FPS_STATUS") == "active" then
        local s = tostring(rawget(_G, "HIGH_FPS_RATE") or 0) .. " fps"
        Isaac.RenderText(s, (Isaac.GetScreenWidth() - #s * 6) * 0.5, 3, 1, 1, 1, 0.7)
    end
    RenderNotice()
end)
