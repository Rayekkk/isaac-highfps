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
}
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


class FakeDll:
    """Mirrors PollSettings/ApplySettingsRequest/CapFor in dllmain.cpp."""
    def __init__(self, lua, stored=None, overlay_now=1, native=4):
        self.lua = lua
        self.stored = dict(MaxFps=0, Vrr=0, ShowFps=0, LuaOverlay=1)
        self.stored.update(stored or {})
        self.overlay_now = overlay_now
        self.cap = None
        g = lua.globals()
        g.HIGH_FPS_STATUS = 'active'
        g.HIGH_FPS_NATIVE = native
        g.HIGH_FPS_RATE = 277
        self.publish()

    def publish(self):
        s = self.stored
        self.lua.globals().HIGH_FPS_SETTINGS = (
            'MaxFps=%d;Vrr=%d;ShowFps=%d;LuaOverlay=%d;LuaOverlayNow=%d'
            % (s['MaxFps'], s['Vrr'], s['ShowFps'], s['LuaOverlay'], self.overlay_now))

    def poll(self):
        g = self.lua.globals()
        req = g.HIGH_FPS_SET
        if isinstance(req, str):
            for pair in req.split(';'):
                if '=' in pair:
                    k, v = pair.split('=', 1)
                    if k in self.stored:
                        self.stored[k] = int(v)
            g.HIGH_FPS_SET = None
            self.publish()
        limit = self.stored['MaxFps']
        if g.HIGH_FPS_MAXFPS is not None:
            limit = int(g.HIGH_FPS_MAXFPS)
        self.cap = 0 if limit <= 0 else (limit - 3 if self.stored['Vrr'] else limit)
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
limit, vrr, fps, gfx, status = (setting(lua, i) for i in range(1, 6))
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
check('status asks for a restart', setting(lua, 5).Display() == 'Restart the game to apply')
setting(lua, 4).OnChange(True); frame(lua, dll)
check('switched back: no restart needed', setting(lua, 5).Display() == 'High FPS is active')

# ---- status texts
lua = fresh()
st = setting(lua, 5)
check('status: not installed', st.Display() == 'High FPS DLL not installed')
lua.execute('HIGH_FPS_STATUS = "active"; HIGH_FPS_NATIVE = 3')
check('status: old DLL', st.Display() == 'High FPS DLL is too old for this menu')
lua.execute('HIGH_FPS_STATUS = "unsupported"')
check('status: unsupported', st.Display() == 'High FPS needs an update for this game')
lua.execute('HIGH_FPS_STATUS = "active"; HIGH_FPS_NATIVE = 3; HIGH_FPS_SETTINGS = "ShowFps=1"')
frame(lua)
check('old DLL: no counter drawn', len(lua.globals().TEXT) == 0)

# ---- MCM loading after this mod
lua = fresh(mcm_first=False)
lua.execute('ModConfigMenu = MakeMCM()')
frame(lua); frame(lua)
check('page added once after MCM loads', lua.eval('#ModConfigMenu.Settings') == 5)

# ---- menus open -> 60 (57 with VRR), closed -> back
lua = fresh(); dll = FakeDll(lua, stored={'MaxFps': 280, 'Vrr': 1}); frame(lua, dll)
check('closed: 277', dll.cap == 277)
lua.execute('ModConfigMenu.IsVisible = true'); frame(lua, dll)
check('MCM open + VRR: 57', dll.cap == 57)
setting(lua, 1).OnChange(4); frame(lua, dll)
check('changing the limit while open keeps 57', dll.cap == 57 and dll.stored['MaxFps'] == 120)
lua.execute('ModConfigMenu.IsVisible = false'); frame(lua, dll)
check('closed after change: 117', dll.cap == 117)
lua.execute('DeadSeaScrollsMenu = { OpenedMenu = nil }; function DeadSeaScrollsMenu.IsOpen() return DeadSeaScrollsMenu.OpenedMenu end')
lua.execute('DeadSeaScrollsMenu.OpenedMenu = { Name = "Menu" }'); frame(lua, dll)
check('DSS open: 57', dll.cap == 57)
lua.execute('DeadSeaScrollsMenu.OpenedMenu = nil'); frame(lua, dll)
check('DSS closed: 117', dll.cap == 117)
lua.execute('function DeadSeaScrollsMenu.IsOpen() error("boom") end'); frame(lua, dll)
check('DSS error ignored: 117', dll.cap == 117)

# ---- reload must not leave a menu cap behind
lua.execute('HIGH_FPS_MAXFPS = 60')
lua.execute(open(MAIN, encoding='utf-8').read())
check('reload clears HIGH_FPS_MAXFPS', lua.globals().HIGH_FPS_MAXFPS is None)

print('failures:', failures)
sys.exit(1 if failures else 0)
