"""Tests for workshop/main.lua against a mocked Isaac, Mod Config Menu and a fake
High FPS DLL that follows the DLL's settings protocol (PollSettings in dllmain.cpp).
Run: python -I workshop/tests/test_main.py <pylibs dir with lupa>"""
import os, sys

sys.path.insert(0, sys.argv[1])
from lupa import LuaRuntime  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
MAIN = os.path.join(HERE, "..", "main.lua")

MOCK = r'''
CALLBACKS = {}
TEXT = {}
ModCallbacks = { MC_POST_GAME_STARTED = 15, MC_POST_RENDER = 2 }
Isaac = {
    RenderText = function(s, x, y) table.insert(TEXT, s) end,
    GetScreenWidth = function() return 480 end,
    GetScreenHeight = function() return 270 end,
    GetTime = function() return NOW end,
}
NOW = 0
function RegisterMod(name, v)
    local m = { Name = name }
    function m:AddCallback(id, fn) CALLBACKS[id] = CALLBACKS[id] or {}; table.insert(CALLBACKS[id], fn) end
    return m
end
function Fire(id, ...) for _, fn in ipairs(CALLBACKS[id] or {}) do fn(nil, ...) end end
function MakeMCM()
    local MCM = { OptionType = { TEXT = 1, BOOLEAN = 4, NUMBER = 5 }, Settings = {}, Cats = {} }
    function MCM.GetCategoryIDByName(c) return MCM.Cats[c] end
    function MCM.RemoveCategory(c) MCM.Cats[c] = nil; MCM.Settings = {} end
    function MCM.AddSetting(c, s, t) MCM.Cats[c] = 1; table.insert(MCM.Settings, t) end
    function MCM.AddSpace() end
    function MCM.AddText(c, s, text) MCM.Cats[c] = 1; table.insert(MCM.Settings, { Type = 1, Display = text }) end
    return MCM
end
'''


def clamp(v):
    """ClampFps in dllmain.cpp: 0 = none, otherwise 60-1000."""
    return 0 if v <= 0 else max(60, min(1000, v))


class FakeDll:
    """Mirrors PollSettings/ApplySettingsRequest/CapFor in dllmain.cpp."""
    def __init__(self, lua, stored=None, overlay_now=1, native=4, build='1.1.0', keys=None):
        self.lua = lua
        self.stored = dict(MaxFps=0, Vrr=0, ShowFps=0, LuaOverlay=1, UpdateNotice=1)
        self.stored.update(stored or {})
        if keys is not None:   # an older DLL stores fewer settings
            self.stored = {k: v for k, v in self.stored.items() if k in keys}
        self.overlay_now = overlay_now
        self.cap = None
        g = lua.globals()
        g.HIGH_FPS_STATUS = 'active'
        g.HIGH_FPS_NATIVE = native
        g.HIGH_FPS_RATE = 277
        if build is not None:
            g.HIGH_FPS_BUILD = build
        self.publish()

    def publish(self):
        parts = ['%s=%d' % kv for kv in self.stored.items()]
        if 'LuaOverlay' in self.stored:
            parts.append('LuaOverlayNow=%d' % self.overlay_now)
        self.lua.globals().HIGH_FPS_SETTINGS = ';'.join(parts)

    def poll(self):
        g = self.lua.globals()
        req = g.HIGH_FPS_SET
        if isinstance(req, str):
            for pair in req.split(';'):
                if '=' in pair:
                    k, v = pair.split('=', 1)
                    if k in self.stored:
                        self.stored[k] = clamp(int(v)) if k == 'MaxFps' else int(v)
            g.HIGH_FPS_SET = None
            self.publish()
        limit = self.stored.get('MaxFps', 0)
        if g.HIGH_FPS_MAXFPS is not None:
            limit = clamp(int(g.HIGH_FPS_MAXFPS))
        self.cap = 0 if limit <= 0 else (max(60, limit - 3) if self.stored.get('Vrr') else limit)
        return self.cap


def fresh(mcm_first=True):
    lua = LuaRuntime(unpack_returned_tuples=True)
    lua.execute(MOCK)
    if mcm_first:
        lua.execute('ModConfigMenu = MakeMCM()')
    lua.execute(open(MAIN, encoding='utf-8').read())
    return lua


def frame(lua, dll=None):
    """One rendered frame: the DLL polls inside the dispatch, then the mod's callback runs."""
    if dll: dll.poll()
    lua.execute('TEXT = {}; Fire(ModCallbacks.MC_POST_RENDER)')
    if dll: dll.poll()


failures = 0


def check(name, cond):
    global failures
    print(('PASS ' if cond else 'FAIL ') + name)
    failures += 0 if cond else 1


def setting(lua, i):
    return lua.eval(f'ModConfigMenu.Settings[{i}]')


# ---- menu contents
lua = fresh()
dll = FakeDll(lua)
limit, vrr, fps, gfx, notice, status = (setting(lua, i) for i in range(1, 7))
labels = []
for i in range(1, limit.Maximum + 1):
    limit.OnChange(i)
    labels.append(limit.Display())
check('limit choices exactly as specified', labels == [
    'FPS limit: no limit', 'FPS limit: 60', 'FPS limit: 90', 'FPS limit: 120',
    'FPS limit: 144', 'FPS limit: 240', 'FPS limit: 280'])
check('requests queue up until the DLL takes them',
      lua.globals().HIGH_FPS_SET.count('MaxFps=') == 7)
frame(lua, dll)
check('DLL took them: stored 280, request cleared', dll.stored['MaxFps'] == 280
      and lua.globals().HIGH_FPS_SET is None and dll.cap == 280)
check('menu shows the stored value', limit.Display() == 'FPS limit: 280' and limit.CurrentSetting() == 7)

check('switches default as specified', vrr.CurrentSetting() is False and fps.CurrentSetting() is False
      and gfx.CurrentSetting() is True)
check('switch labels', vrr.Display() == 'G-Sync / FreeSync / VRR: disabled'
      and fps.Display() == 'FPS counter: off' and gfx.Display() == 'Mod graphics: smooth')

# ---- VRR lowers the cap silently
vrr.OnChange(True); frame(lua, dll)
check('VRR: 280 shown, 277 applied', limit.Display() == 'FPS limit: 280' and dll.cap == 277
      and vrr.Display() == 'G-Sync / FreeSync / VRR: enabled')
limit.OnChange(1); frame(lua, dll)
check('VRR + no limit -> 0', dll.cap == 0)

# ---- shown before the DLL confirms
limit.OnChange(4)
check('pending change shows at once', limit.Display() == 'FPS limit: 120')
frame(lua, dll)
check('...and sticks once stored', limit.Display() == 'FPS limit: 120' and dll.stored['MaxFps'] == 120)

# ---- a value the menu does not list (e.g. MaxFps=277 from an old ini)
lua = fresh(); dll = FakeDll(lua, stored={'MaxFps': 277}); frame(lua, dll)
check('unlisted stored value is shown as is', setting(lua, 1).Display() == 'FPS limit: 277'
      and setting(lua, 1).CurrentSetting() == 1)

# ---- fps counter
lua = fresh(); dll = FakeDll(lua); frame(lua, dll)
check('counter off by default', len(lua.globals().TEXT) == 0)
setting(lua, 3).OnChange(True); frame(lua, dll)
check('counter on: draws the rate', list(lua.globals().TEXT.values()) == ['277 fps'])

# ---- mod graphics needs a restart
setting(lua, 4).OnChange(False); frame(lua, dll)
check('graphics switch stored', dll.stored['LuaOverlay'] == 0
      and setting(lua, 4).Display() == 'Mod graphics: compatible')
check('status asks for a restart', setting(lua, 6).Display() == 'Restart the game to apply')
setting(lua, 4).OnChange(True); frame(lua, dll)
check('switched back: no restart needed', setting(lua, 6).Display() == 'High FPS is active')

# ---- status texts
lua = fresh()
st = setting(lua, 6)
check('status: not installed', st.Display() == 'High FPS DLL not installed')
lua.execute('HIGH_FPS_STATUS = "active"; HIGH_FPS_NATIVE = 3')
check('status: old DLL', st.Display() == 'High FPS DLL is too old for this menu')
lua.execute('HIGH_FPS_STATUS = "unsupported"')
check('status: unsupported', st.Display() == 'High FPS needs an update for this game')
lua.execute('HIGH_FPS_STATUS = "active"; HIGH_FPS_NATIVE = 3; HIGH_FPS_SETTINGS = "ShowFps=1"')
frame(lua)
check('DLL that stores ShowFps but not the rest: counter still drawn',
      list(lua.globals().TEXT.values()) == ['0 fps'])

# ---- MCM loading after this mod
lua = fresh(mcm_first=False)
lua.execute('ModConfigMenu = MakeMCM()')
frame(lua); frame(lua)
check('page added once after MCM loads', lua.eval('#ModConfigMenu.Settings') == 8)

# ---- menus open -> 60 (VRR never goes under 60), closed -> back
lua = fresh(); dll = FakeDll(lua, stored={'MaxFps': 280, 'Vrr': 1}); frame(lua, dll)
check('closed: 277', dll.cap == 277)
lua.execute('ModConfigMenu.IsVisible = true'); frame(lua, dll)
check('MCM open + VRR: 60', dll.cap == 60)
setting(lua, 1).OnChange(4); frame(lua, dll)
check('changing the limit while open keeps 60', dll.cap == 60 and dll.stored['MaxFps'] == 120)
lua.execute('ModConfigMenu.IsVisible = false'); frame(lua, dll)
check('closed after change: 117', dll.cap == 117)
lua.execute('DeadSeaScrollsMenu = { OpenedMenu = nil }; function DeadSeaScrollsMenu.IsOpen() return DeadSeaScrollsMenu.OpenedMenu end')
lua.execute('DeadSeaScrollsMenu.OpenedMenu = { Name = "Menu" }'); frame(lua, dll)
check('DSS open: 60', dll.cap == 60)
lua.execute('DeadSeaScrollsMenu.OpenedMenu = nil'); frame(lua, dll)
check('DSS closed: 117', dll.cap == 117)
lua.execute('function DeadSeaScrollsMenu.IsOpen() error("boom") end'); frame(lua, dll)
check('DSS error ignored: 117', dll.cap == 117)

# ---- reload must not leave a menu cap behind
lua.execute('HIGH_FPS_MAXFPS = 60; HIGH_FPS_MENU_CAP = { saved = nil }')
lua.execute(open(MAIN, encoding='utf-8').read())
check('reload while our menu cap is held clears it', lua.globals().HIGH_FPS_MAXFPS is None
      and lua.globals().HIGH_FPS_MENU_CAP is None)

# ---- another mod's cap survives this page
lua = fresh(); dll = FakeDll(lua, stored={'MaxFps': 240}); frame(lua, dll)
lua.execute('HIGH_FPS_MAXFPS = 120'); frame(lua, dll)
check("other mod's cap applies", dll.cap == 120)
lua.execute('ModConfigMenu.IsVisible = true'); frame(lua, dll)
check('menu open: 60', dll.cap == 60)
lua.execute('ModConfigMenu.IsVisible = false'); frame(lua, dll)
check("menu closed: the other mod's 120 is back", lua.globals().HIGH_FPS_MAXFPS == 120 and dll.cap == 120)
# luamod drops the old callbacks before running main.lua again
lua.execute('CALLBACKS = {}'); lua.execute(open(MAIN, encoding='utf-8').read())
check("reload keeps another mod's cap", lua.globals().HIGH_FPS_MAXFPS == 120)
lua.execute('ModConfigMenu.IsVisible = true'); frame(lua, dll)
lua.execute('CALLBACKS = {}'); lua.execute(open(MAIN, encoding='utf-8').read())
check("reload with the menu open puts the other mod's cap back", lua.globals().HIGH_FPS_MAXFPS == 120)

# ---- an option the DLL does not store cannot be switched on
lua = fresh()
lua.execute('HIGH_FPS_STATUS = "active"; HIGH_FPS_NATIVE = 3; HIGH_FPS_RATE = 200')
setting(lua, 3).OnChange(True); frame(lua)
check('FPS counter unavailable: switching it does nothing', len(lua.globals().TEXT) == 0
      and setting(lua, 3).Display() == 'FPS counter: unavailable')

# ---- update notice
def lines(lua):
    return setting(lua, 7).Display(), setting(lua, 8).Display()

def start_run(lua, dll=None, at=0):
    lua.execute('NOW = %d' % at)
    lua.execute('Fire(ModCallbacks.MC_POST_GAME_STARTED)')
    frame(lua, dll)
    return [t for t in lua.globals().TEXT.values()]

UPDATE = 'DLL update available: 1.1.0'
SITE = 'github.com/Rayekkk/isaac-highfps'

lua = fresh(); dll = FakeDll(lua); frame(lua, dll)
check('current DLL: no update lines', lines(lua) == ('', ''))
check('current DLL: no notice at run start', start_run(lua, dll) == [])
check('notice switch defaults to on', setting(lua, 5).Display() == 'Update notices: on')

# 1.0.0: no HIGH_FPS_BUILD and no UpdateNotice key, everything else works
lua = fresh(); dll = FakeDll(lua, build=None, keys=['MaxFps', 'Vrr', 'ShowFps', 'LuaOverlay']); frame(lua, dll)
check('1.0.0: update lines in the menu', lines(lua) == (UPDATE, SITE))
shown = start_run(lua, dll, at=1000)
check('1.0.0: notice at run start', shown == ['High FPS: ' + UPDATE, SITE])
lua.execute('NOW = 5000'); frame(lua, dll)
check('1.0.0: still shown after 4 s', len(lua.globals().TEXT) == 2)
lua.execute('NOW = 9001'); frame(lua, dll)
check('1.0.0: gone after 8 s', len(lua.globals().TEXT) == 0)
check('1.0.0: once per launch', start_run(lua, dll, at=10000) == [])
setting(lua, 1).OnChange(6); frame(lua, dll)
check('1.0.0: the other settings still work', dll.stored['MaxFps'] == 240
      and setting(lua, 1).Display() == 'FPS limit: 240')
setting(lua, 5).OnChange(False); frame(lua, dll)
check('1.0.0: notices off for the session, nothing sent to the DLL, page still says it',
      lines(lua) == (UPDATE, SITE) and 'UpdateNotice' not in dll.stored
      and setting(lua, 5).Display() == 'Update notices: off')

# a known version with a number
lua = fresh(); dll = FakeDll(lua, build='1.0.0'); frame(lua, dll)
check('known older build is named', lines(lua) == (UPDATE + ' (you have 1.0.0)', SITE))

# notices off, stored in the DLL: no lines, no notice
lua = fresh(); dll = FakeDll(lua, build='1.0.0', stored={'UpdateNotice': 0}); frame(lua, dll)
check('stored off: the page still has the update lines', lines(lua) == (UPDATE + ' (you have 1.0.0)', SITE))
check('stored off: no notice', start_run(lua, dll) == [])
setting(lua, 5).OnChange(True); frame(lua, dll)
check('switched on: stored in the DLL', dll.stored['UpdateNotice'] == 1)

# turned off while the notice is on screen
lua = fresh(); dll = FakeDll(lua, build='1.0.0'); frame(lua, dll)
start_run(lua, dll)
setting(lua, 5).OnChange(False); frame(lua, dll)
check('switched off mid-notice: notice gone', len(lua.globals().TEXT) == 0)

# a newer DLL than this item knows, with a setting it does not know
lua = fresh(); dll = FakeDll(lua, build='1.1.10', stored={'Future': 1}); frame(lua, dll)
check('newer DLL: no notice', lines(lua) == ('', '') and start_run(lua, dll) == [])
setting(lua, 2).OnChange(True); frame(lua, dll)
check('newer DLL: settings still work', dll.stored['Vrr'] == 1 and dll.stored['Future'] == 1)
lua = fresh(); dll = FakeDll(lua, build='1.0.0.1'); frame(lua, dll)
check('version compare is numeric: 1.0.0.1 < 1.1.0', lines(lua)[0].startswith(UPDATE))

# no DLL: no notice, options say so
lua = fresh()
check('no DLL: no update lines', lines(lua) == ('', ''))
check('no DLL: no notice', start_run(lua) == [])
check('no DLL: options unavailable', setting(lua, 1).Display() == 'FPS limit: unavailable'
      and setting(lua, 4).Display() == 'Mod graphics: unavailable')

print('failures:', failures)
sys.exit(1 if failures else 0)
