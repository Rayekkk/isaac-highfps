// High FPS for The Binding of Isaac: Repentance+.
//
// Vanilla: main() paces itself to exactly 1/60 s and calls the update wrapper once per
// iteration. The wrapper drives a phase machine that alternates logic tick / render
// preview, so the frame counter advances 2 per 1/30 s tick.
//
// Here we remove the pacing so the loop runs at the display rate (or the player's cap),
// gate the update wrapper back to its vanilla 60 Hz cadence so gameplay speed is
// unchanged, and give the frames in between interpolated positions, a 60 Hz Lua cadence
// and the mod layer composited from the last real frame. docs/HOW-IT-WORKS.md has the tour.
#include <windows.h>
#include <tlhelp32.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "offsets.h"
#include "version.h"

namespace {

FILE* g_log = nullptr;

void Log(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    _lock_file(g_log);   // one line at a time: the Init and sampler threads log too
    vfprintf(g_log, fmt, ap);
    fputc('\n', g_log);
    fflush(g_log);
    _unlock_file(g_log);
    va_end(ap);
}

uintptr_t g_base = 0;
HMODULE g_self = nullptr;

// ---------------------------------------------------------------- config
struct Config {
    bool enabled = true;
    bool interpolate = true;
    int  maxFps = 0;        // cap in force right now: limit or a mod's override, VRR applied
    int  limit = 0;         // the player's FPS limit (menu / MaxFps key), 0 = none
    bool vrr = false;       // G-Sync/FreeSync/VRR: stay a few frames under the limit
    bool log = true;
    bool profile = false;   // sampling profiler; costs real time, for diagnosis only
    bool diag = false;      // per-frame render-state dump; costs log I/O, for diagnosis only
    bool cacheFileProbes = true;
    bool luaVanillaCadence = true;   // pin mod callbacks to the vanilla 60 Hz
    bool luaOverlay = true;          // and composite what they draw onto every frame
    bool savedLuaOverlay = true;     // LuaOverlay as stored; the menu's change applies next start
    bool startLuaOverlay = true;     // LuaOverlay as this session started with it
    bool subpixelSprites = true;     // neutralise the renderer's RT-pixel snapping
    bool inputEdgeGate = true;       // report an input edge once per poll, not once per frame
    bool rayCadence = true;          // keep the stage light rays' glimmer at its 60 Hz pace
    bool sceneMotion = true;         // smooth the room-transition slide and the menu camera too
    bool showFps = false;
    bool updateNotice = true;        // the Workshop item may say a newer DLL is out
    bool pretendUnsupported = false;
    bool useSignatures = false;
} g_cfg;

// Player settings live in isaac-highfps.ini next to the DLL. The in-game menu (the Workshop
// item) changes them and the DLL writes the file, so nobody has to edit it. Only MaxFps,
// Vrr, ShowFps, LuaOverlay and UpdateNotice are player settings; every other key is a
// developer switch.
// Wide: the game may sit in a folder whose name the ANSI code page cannot spell, and the
// ANSI calls would then read defaults and fail every save.
wchar_t g_cfgPath[MAX_PATH * 2] = L"";

// The engine runs at most one 60 Hz update per loop pass, so a cap under 60 slows the game
// itself down. 60 is the floor, VRR margin or not.
constexpr int kMinFps = 60, kMaxFps = 1000, kVrrMargin = 3;

int ClampFps(long v) {
    if (v <= 0) return 0;
    return v < kMinFps ? kMinFps : v > kMaxFps ? kMaxFps : int(v);
}

// The cap the limiter enforces for a limit. With VRR it sits a few frames under the limit,
// so frame-time jitter never pushes the game past the monitor's variable refresh range.
int CapFor(int limit) {
    if (limit <= 0) return 0;
    if (!g_cfg.vrr) return limit;
    return limit - kVrrMargin < kMinFps ? kMinFps : limit - kVrrMargin;
}

// Keys are plain ASCII names.
void WideKey(const char* key, wchar_t (&out)[32]) {
    size_t i = 0;
    for (; key[i] && i < 31; ++i) out[i] = wchar_t(key[i]);
    out[i] = 0;
}

void SaveSetting(const char* key, int value) {
    if (!g_cfgPath[0]) return;
    wchar_t k[32], v[16];
    WideKey(key, k);
    _snwprintf(v, 16, L"%d", value);
    v[15] = 0;
    if (!WritePrivateProfileStringW(L"highfps", k, v, g_cfgPath))
        Log("[warn] could not save %s to %ls (error %lu)", key, g_cfgPath, GetLastError());
}

int IniInt(const char* key, int def) {
    wchar_t k[32];
    WideKey(key, k);
    return int(GetPrivateProfileIntW(L"highfps", k, def, g_cfgPath));
}

void LoadConfig() {
    static const wchar_t kName[] = L"isaac-highfps.ini";
    wchar_t path[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH * 2);
    if (!n || n >= MAX_PATH * 2) return;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return;
    slash[1] = 0;
    if (size_t(slash + 1 - path) + _countof(kName) > _countof(path)) return;
    wcscat(path, kName);
    wcscpy(g_cfgPath, path);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return;   // defaults are fine

    g_cfg.enabled     = IniInt("Enabled", 1) != 0;
    g_cfg.interpolate = IniInt("Interpolate", 1) != 0;
    g_cfg.limit       = ClampFps(IniInt("MaxFps", 0));
    g_cfg.vrr         = IniInt("Vrr", 0) != 0;
    g_cfg.log         = IniInt("Log", 1) != 0;
    g_cfg.profile     = IniInt("Profile", 0) != 0;
    g_cfg.diag        = IniInt("Diag", 0) != 0;
    g_cfg.cacheFileProbes = IniInt("CacheFileProbes", 1) != 0;
    g_cfg.luaVanillaCadence = IniInt("LuaVanillaCadence", 1) != 0;
    g_cfg.luaOverlay        = IniInt("LuaOverlay", 1) != 0;
    g_cfg.savedLuaOverlay   = g_cfg.luaOverlay;
    g_cfg.startLuaOverlay   = g_cfg.luaOverlay;
    g_cfg.subpixelSprites   = IniInt("SubpixelSprites", 1) != 0;
    g_cfg.inputEdgeGate     = IniInt("InputEdgeGate", 1) != 0;
    g_cfg.rayCadence        = IniInt("RayCadence", 1) != 0;
    g_cfg.sceneMotion       = IniInt("SceneMotion", 1) != 0;
    g_cfg.showFps           = IniInt("ShowFps", 0) != 0;
    g_cfg.updateNotice      = IniInt("UpdateNotice", 1) != 0;
    g_cfg.pretendUnsupported = IniInt("PretendUnsupported", 0) != 0;
    g_cfg.useSignatures     = IniInt("UseSignatures", 0) != 0;
    g_cfg.maxFps = CapFor(g_cfg.limit);
}

inline uint8_t* Addr(uintptr_t staticVa) {
    return reinterpret_cast<uint8_t*>(g_base + (staticVa - isaac::kImageBase));
}

// True if [p, p+n) is committed, non-guard, readable memory right now.
//
// Every build-specific address is checked through this before its first dereference. The
// byte comparisons below only protect a WRITE; the read that feeds them can already fault
// when the address falls outside the image, and the two builds we know lay their data out
// 0x8CC80 bytes apart. An unhandled fault on this thread takes the whole process down -
// and under the REPENTOGON launcher that happens while the launcher's remote thread is
// still inside the suspended game, so the user never sees a crash, only "Error encountered
// while injecting Repentogon" followed by "Unable to kill Isaac process: 5"
// (TerminateProcess on a process that has already died returns ERROR_ACCESS_DENIED).
bool Readable(const void* p, size_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    const uint8_t* end = b + n;
    while (b < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(b, &mbi, sizeof mbi)) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if ((mbi.Protect & 0xFF) == PAGE_NOACCESS || (mbi.Protect & PAGE_GUARD)) return false;
        b = static_cast<const uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
    }
    return true;
}

// Refuse to patch anything we do not recognise. The offsets are pinned to the two builds
// in offsets.h; on any other build these checks are the only thing between us and a
// crash in someone else's save file.
bool Expect(uintptr_t va, const uint8_t* want, size_t n, const char* what) {
    uint8_t* p = Addr(va);
    if (!Readable(p, n)) {
        Log("[FATAL] %s @ 0x%08X: address is not mapped - wrong game build?", what, va);
        return false;
    }
    if (memcmp(p, want, n) == 0) return true;
    char got[128] = {0};
    for (size_t i = 0; i < n && i < 16; ++i)
        sprintf(got + strlen(got), "%02X ", p[i]);
    Log("[FATAL] %s @ 0x%08X: unexpected bytes (%s) - wrong game build?", what, va, got);
    return false;
}

// Freeze every other thread in the process for the duration of a code write.
//
// Without this, Poke overwrites several bytes of a function the game thread is running
// right now (the update wrapper, the limiter jumps - both in the hot loop). If the CPU is
// decoding at that address while our memcpy is halfway through, it executes a torn
// instruction, computes a garbage jump target and lands in unpaged memory. That is a
// c0000005 in module "unknown" at offset 0, and because it depends on hitting a
// sub-microsecond window it shows up as "crashes on maybe one launch in ten" on a fast
// machine and never at all on a slower one. The exact report that led here.
constexpr int kMaxFrozen = 128;
HANDLE g_frozen[kMaxFrozen];
int    g_frozenCount = 0;

void FreezeOtherThreads(const uint8_t* lo, size_t n) {
    g_frozenCount = 0;
    const DWORD me  = GetCurrentThreadId();
    const DWORD pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te = { sizeof te };
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
            HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, te.th32ThreadID);
            if (!th) continue;
            bool frozen = false;
            for (int attempt = 0; attempt < 50; ++attempt) {
                if (SuspendThread(th) == (DWORD)-1) break;
                // SuspendThread is asynchronous; a register read forces it to have actually
                // stopped before we touch the code it might be sitting in.
                CONTEXT ctx; ctx.ContextFlags = CONTEXT_CONTROL;
                const bool read = GetThreadContext(th, &ctx) != 0;
                // Stopped part-way into the bytes we are about to rewrite, it would resume in
                // the middle of the new instruction. Let it run past them and stop it again.
                const bool inside = read && ctx.Eip > uintptr_t(lo) && ctx.Eip < uintptr_t(lo) + n;
                if (!inside || attempt == 49) { frozen = true; break; }
                ResumeThread(th);
                Sleep(0);
            }
            if (!frozen) { CloseHandle(th); continue; }
            if (g_frozenCount < kMaxFrozen) g_frozen[g_frozenCount++] = th;
            else { ResumeThread(th); CloseHandle(th); }
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
}

void ThawOtherThreads() {
    for (int i = 0; i < g_frozenCount; ++i) {
        ResumeThread(g_frozen[i]);
        CloseHandle(g_frozen[i]);
    }
    g_frozenCount = 0;
}

bool Poke(uintptr_t va, const uint8_t* bytes, size_t n) {
    uint8_t* p = Addr(va);
    DWORD old = 0;
    // Page protection is changed BEFORE the freeze on purpose. VirtualProtect can block on
    // the process VM lock, and if a frozen thread were holding it we would deadlock. The
    // freeze wraps only the raw write and the icache flush, neither of which needs a lock
    // a suspended thread could be holding.
    if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    FreezeOtherThreads(p, n);
    memcpy(p, bytes, n);
    FlushInstructionCache(GetCurrentProcess(), p, n);
    ThawOtherThreads();
    VirtualProtect(p, n, old, &old);
    return true;
}

void WriteRel32Jmp(uint8_t* at, const void* target) {
    at[0] = 0xE9;
    *reinterpret_cast<int32_t*>(at + 1) =
        static_cast<int32_t>(reinterpret_cast<uintptr_t>(target) - (reinterpret_cast<uintptr_t>(at) + 5));
}

// ---------------------------------------------------------------- pacing
double g_qpcToSeconds = 0.0;
int64_t g_qpcStart = 0;

double Now() {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart - g_qpcStart) * g_qpcToSeconds;
}

// Vanilla drives the wrapper 60 times a second. We reproduce exactly that, so the
// frame counter still advances 2 per 1/30 s tick and every one of the ~52 parity
// consumers keeps seeing what it always saw.
constexpr double kWrapperPeriod = 1.0 / 60.0;
constexpr double kTickPeriod    = 1.0 / 30.0;

inline float Clamp01(double a) { return float(a < 0.0 ? 0.0 : (a > 1.0 ? 1.0 : a)); }

double g_nextWrapper = 0.0;
double g_lastWrapperTime = 0.0, g_lastTickTime = 0.0;
bool g_previewEnabled = false;
uint64_t g_loopFrames = 0, g_wrapperCalls = 0;
double g_statWindow = 0.0;

bool g_worldAdvancing = false;
uint32_t g_lastGameFrame = 0;
double g_frozenSince = 0.0;   // when the gameplay clock last stopped, 0 while running

// True while the render that follows this loop iteration shows an intermediate frame,
// i.e. one the vanilla engine would never have drawn. The Lua gate reads it.
volatile LONG g_luaFrameIntermediate = 0;
volatile LONG g_luaSuppressed = 0;
volatile LONG g_probeHits = 0, g_probeMisses = 0;

// Overlay state, declared here because the frame loop and the statistics line below both
// touch it; everything that acts on it lives further down under "lua overlay".
volatile LONG g_inRenderPhase = 0;
volatile LONG g_inModRenderPass = 0;   // set while LuaEngine::PostRender is on the stack
volatile LONG g_pushRate = 0;          // last measured fps, handed to Lua for the companion
void RearmLuaGateIfRepointed();        // defined with the gate below, checked per second
LONG g_overlayScopes = 0, g_overlayBlits = 0;
bool g_overlayFailed = false;
void PrepareOverlay();
volatile LONG g_dirShortcuts = 0;   // probes answered by the missing-directory shortcut
volatile LONG g_listShortcuts = 0;  // probes answered from a cached directory listing
volatile LONG g_dirListings = 0;    // folders the cache listed: its own kernel calls
volatile LONG g_probesLogged = 0;   // the first few kernel probes of a session are logged

uint32_t FrameCounter() {
    uintptr_t mgr = *reinterpret_cast<uintptr_t*>(Addr(isaac::kGManagerPtr));
    return mgr >= 0x10000 ? *reinterpret_cast<uint32_t*>(mgr + isaac::kMgrFrameCount) : 0;
}

using WrapperFn = int(__cdecl*)();
WrapperFn g_wrapperTrampoline = nullptr;

// ------------------------------------------------- intermediate frames
// The engine draws a state between two logic ticks by stashing Position, advancing it by
// 0.5 * TimeScale * Friction * Velocity and marking the entity so the next logic tick can
// roll it back. We reuse that storage and that marker, but compute the step ourselves for
// an arbitrary fraction of the tick.
uintptr_t GameObj() { return *reinterpret_cast<uintptr_t*>(Addr(isaac::kGameObjPtr)); }

// The gameplay clock, distinct from the render frame counter: it only advances inside
// the full 30 Hz logic pass, so it stands still on the pause menu, during room
// transitions and in cutscenes.
uint32_t GameFrame() {
    uintptr_t game = GameObj();
    return game >= 0x10000 ? *reinterpret_cast<uint32_t*>(game + isaac::kGameTick) : 0;
}

// Game+0x18300 -> the active entity list; +0x125C is Entity*[], +0x1264 the count.
uintptr_t EntityList() {
    uintptr_t game = GameObj();
    if (game < 0x10000) return 0;
    return *reinterpret_cast<uintptr_t*>(game + 0x18300);
}

template <typename F>
void ForEachEntity(F&& fn) {
    uintptr_t list = EntityList();
    if (list < 0x10000) return;
    uint32_t count = *reinterpret_cast<uint32_t*>(list + 0x1264);
    auto** arr = *reinterpret_cast<uintptr_t***>(list + 0x125C);
    if (!arr || count > 8192) return;   // the engine's own cap is far below this
    for (uint32_t i = 0; i < count; ++i) {
        auto* e = reinterpret_cast<uintptr_t*>(arr[i]);
        if (reinterpret_cast<uintptr_t>(e) >= 0x10000) fn(reinterpret_cast<uintptr_t>(e));
    }
}

// Where each entity stood at the previous authoritative tick.
//
// Extrapolating (predicting position + alpha*Velocity) is what the engine itself does for
// its single half-step, and it is fine over 1/60 s. Stretched across a whole tick at 180 Hz
// it is not: Isaac's AI changes direction constantly, so the prediction is wrong and the
// position snaps back when the real tick lands. That snap is the stutter.
//
// Interpolating between the previous and the current authoritative position cannot be wrong,
// because both ends are real. It costs one tick of latency, which is unnoticeable on things
// you do not control - so the player keeps extrapolation and everyone else gets this.
// Isaac pools entities: a dying enemy's memory is handed straight to the gore effects it
// spawns. Keying on the pointer alone therefore hands a brand-new effect the dead enemy's
// history, and it gets drawn streaking across the room for one frame. The type/variant
// fingerprint plus the tick stamp is what tells a continuing entity from a recycled slot.
struct Track {
    uintptr_t entity;
    uint32_t fingerprint;   // Type and Variant packed together
    float prev[2];
    float cur[2];
    uint32_t stamp;
    // Where a mod last put the entity during a render, and in which tick (0 = never).
    float put[2];
    uint32_t putStamp;
};

uint32_t Fingerprint(uintptr_t e) {
    const uint32_t type    = *reinterpret_cast<uint32_t*>(e + isaac::kEntType);
    const uint32_t variant = *reinterpret_cast<uint32_t*>(e + isaac::kEntType + 4);
    return (type * 2654435761u) ^ variant;
}

// One tick of movement is small. Anything larger is a teleport, a room change or a slot
// that was recycled behind our back - none of which may be smeared across the screen.
constexpr float kMaxInterpDistanceSq = 150.0f * 150.0f;

constexpr uint32_t kTrackSlots = 4096;   // rooms hold well under a hundred entities
Track g_track[kTrackSlots] = {};
uint32_t g_trackStamp = 0;

// A stale slot does not end the search: the entity may sit further along, placed there
// while the stale one was still alive. Only a never-used slot does.
Track* FindTrack(uintptr_t e, bool create) {
    uint32_t i = uint32_t((e >> 4) * 2654435761u) & (kTrackSlots - 1);
    Track* freeSlot = nullptr;
    for (uint32_t probe = 0; probe < 32; ++probe, i = (i + 1) & (kTrackSlots - 1)) {
        Track& t = g_track[i];
        if (t.entity == e) return &t;
        const bool unused = t.entity == 0;
        if (!freeSlot && (unused || g_trackStamp - t.stamp > 4)) freeSlot = &t;
        if (unused) break;
    }
    if (!create || !freeSlot) return nullptr;   // none free: skip rather than stall
    freeSlot->entity = e;
    freeSlot->stamp = g_trackStamp;
    freeSlot->putStamp = 0;
    return freeSlot;
}

// ------------------------------------------------------------- room scroll
// The render translation is NOT the camera object. Camera+0x60 is only the camera's own
// focus state; once per 60 Hz frame Camera::DoUpdate maps it through the same 0.65
// world->screen transform the sprites use, clamps it to the room, and stores the result
// in Room+0x1204/+0x1208 - and THAT field is what every sprite draw adds (proven live:
// it steps at exactly 60 Hz no matter what we write into the camera). So this preview
// operates on the scroll field itself: sampled authoritative once per real frame,
// advanced by us on every rendered frame, rolled back before every tick.
//
// The advance is the player screen-lock: while the offset is scrolling on an axis it
// moves one-for-one with the player, so we move it with the player's own sub-frame
// extrapolation - and in the exact quantisation the renderer applies. Every sprite's
// position term is snapped to the render-target pixel grid BEFORE this offset is added
// (see kSnapScaleA), so the offset must carry the SNAPPED player movement: staircase and
// ramp then step in the same instant and the drawn player holds one RT pixel exactly.
// sTarget is the drawn screen position we hold him at; it follows only the unsnapped
// legitimate drift (camera easing, room clamps) sampled at real frames.
struct CamTrack {
    float prev[2];   // authoritative scroll offset two real frames ago
    float cur[2];    // authoritative scroll offset at the last real frame
    bool  applied;   // a preview currently sits in the live field
    bool  valid;     // prev/cur hold two consecutive real samples
    bool  locked[2]; // per-axis: player currently screen-locked on this axis
    float sTarget[2];// per-axis: drawn player screen position we hold (snap-anchored)
    float fb[2];     // per-axis: f(player authoritative pos) at the last real frame
    float drift[2];  // per-axis: how far sTarget moved at the last real frame while locked
} g_cam = {};

// The player's sub-frame movement this frame (rendered position minus authoritative), captured
// while PreviewPass predicts the player. Diagnostic only: DiagDump logs it as pd=. The scroll
// lock itself works from the player's position (see SampleCamera / PreviewCamera).
float g_playerRenderDelta[2] = {0.0f, 0.0f};

float* CamField() {
    uintptr_t game = GameObj();
    if (game < 0x10000) return nullptr;
    uintptr_t room = *reinterpret_cast<uintptr_t*>(game + isaac::kRoomInGame);
    if (room < 0x10000) return nullptr;
    return reinterpret_cast<float*>(room + isaac::kRoomScrollOfs);
}

// The player entity, stashed by PreviewPass on every pass (zero when there is none).
// Both the sample and the preview below need his position, because the lock is defined
// by where the RENDERER will draw him, not by where the camera is.
uintptr_t g_playerEnt = 0;

inline bool PlayerValid(uintptr_t e) {
    return e >= 0x10000 && *reinterpret_cast<uint32_t*>(e + isaac::kEntType) == 1;
}

// world -> pre-snap screen units, exactly the renderer's mapping (axis 0 = x, 1 = y):
// every sprite draw computes floor(MapToScreen(pos) * s + 0.5) / s + scrollOffset.
inline float MapToScreen(int axis, float world) {
    const float ortho = *reinterpret_cast<float*>(
        Addr(axis ? isaac::kOrthoHeight : isaac::kOrthoWidth));
    return (world - (axis ? 140.0f : 60.0f)) * 0.65f
         + (ortho - (axis ? 182.0f : 338.0f)) * 0.5f;
}

// True once the renderer's snapping has been patched out (see InstallSubpixel): the
// drawn position then IS the smooth position, and everything modelling the snap has to
// switch off with it or it would reintroduce the very sawtooth it used to cancel.
bool g_subpixelActive = false;

// RT pixels per screen unit, or 0 while the graphics are not up / values are implausible.
// Also 0 when the snapping is patched out - callers use s == 0 as "do not model a snap".
inline float SnapScale() {
    if (g_subpixelActive) return 0.0f;
    const float s = *reinterpret_cast<float*>(Addr(isaac::kSnapScaleA))
                  * *reinterpret_cast<float*>(Addr(isaac::kSnapScaleB));
    if (s > 0.01f && s < 1024.0f) return s;
    static bool told = false;
    if (!told && s != 0.0f) {   // 0: the graphics are not up yet
        told = true;
        Log("[camera] snap scale %g is implausible; the player may shiver by one pixel in big "
            "rooms with SubpixelSprites=0", s);
    }
    return 0.0f;
}

// A camera step larger than this is a room change or a hard snap, not a scroll, and must not
// be smeared across. Normal fast scrolling is a few units per 60 Hz frame; a room change is
// hundreds - so this is deliberately far above the entity threshold, which is tuned for a
// single tick of entity movement, not for how fast the whole view can travel.
constexpr float kCamMaxStepSq = 120.0f * 120.0f;

// Restore the authoritative scroll offset before the engine runs. Its 60 Hz refresh would
// overwrite our preview anyway, but game logic reads the offset during the update too
// (visibility checks, spawn positions), and that logic must see engine state, not ours.
void RollbackCamera() {
    if (!g_cam.applied) return;
    if (float* c = CamField()) { c[0] = g_cam.cur[0]; c[1] = g_cam.cur[1]; }
    g_cam.applied = false;
}

// Sample the authoritative scroll offset once per real (60 Hz) frame, right after the
// engine tick - the engine refreshes it from the camera exactly there. The player is
// authoritative at the same moment, so this is also where the held screen position
// follows the legitimate drift: whatever the offset moved beyond mirroring the player's
// own step (camera easing, room-edge clamps). Both terms unsnapped, both smooth - the
// sawtooth lives only in the snapped term, and that one is handled by PreviewCamera.
void SampleCamera() {
    float* c = CamField();
    if (!c) { g_cam.valid = false; g_cam.applied = false; return; }
    bool fresh = !g_cam.valid;
    if (!fresh) {
        const float dx = c[0] - g_cam.cur[0], dy = c[1] - g_cam.cur[1];
        if (dx * dx + dy * dy > kCamMaxStepSq) fresh = true;   // room change / snap
    }
    const uintptr_t e = g_playerEnt;
    const bool player = PlayerValid(e);
    for (int a = 0; a < 2; ++a) {
        g_cam.drift[a] = 0.0f;
        if (fresh || !player) { g_cam.locked[a] = false; continue; }
        const float fbNew =
            MapToScreen(a, reinterpret_cast<float*>(e + isaac::kEntPosition)[a]);
        if (g_cam.locked[a]) {
            g_cam.drift[a] = (c[a] - g_cam.cur[a]) + (fbNew - g_cam.fb[a]);
            g_cam.sTarget[a] += g_cam.drift[a];
        }
        g_cam.fb[a] = fbNew;
    }
    g_cam.prev[0] = fresh ? c[0] : g_cam.cur[0];
    g_cam.prev[1] = fresh ? c[1] : g_cam.cur[1];
    g_cam.cur[0] = c[0];
    g_cam.cur[1] = c[1];
    g_cam.valid = true;
    g_cam.applied = false;   // authoritative now; nothing to roll back
}

// Lock the player to the screen: on any axis the offset is actually scrolling on, it moves
// one-for-one with the player, so we advance it with the player's own sub-frame
// extrapolation. On an axis in the dead zone (offset not scrolling this frame) hold still,
// so a player moving inside the dead zone slides across the screen as it should. cur is the
// authoritative value the engine's next 60 Hz refresh supersedes, restored by RollbackCamera.
//
// The advance is NOT the raw sub-frame delta. The renderer quantises the position term of
// every sprite to the render-target pixel grid BEFORE adding this offset (see kSnapScaleA in
// offsets.h). Advancing by the raw delta would hold the player's TRUE screen position while
// his DRAWN position keeps stepping whole RT pixels every time his world position crosses a
// grid line: a one-pixel sawtooth against a smoothly scrolling background, on him alone -
// everything not locked reads the same quantisation as ordinary motion. So the offset is set
// to (held screen position - SNAPPED player term): staircase and ramp step in the same
// instant, the sum is exact, and the background inherits a scroll in whole RT pixels - the
// finest motion the snapped world can show anyway.
//
// The drift sTarget took at the last real frame (camera easing in or out behind him, a room
// edge clamp) is carried on across the frame by alpha, the player's own 60 Hz fraction, so it
// arrives smoothly instead of as one step. A clamp that starts mid-frame still overshoots
// for part of that one frame: nothing here knows the room's limits in advance.
void PreviewCamera(float alpha) {
    if (!g_cam.valid) return;
    float* c = CamField();
    if (!c) return;
    g_cam.applied = true;

    const float s = SnapScale();
    const uintptr_t e = g_playerEnt;
    const bool player = PlayerValid(e);
    constexpr float kScrollEpsSq = 0.05f * 0.05f;
    for (int a = 0; a < 2; ++a) {
        const float d = g_cam.cur[a] - g_cam.prev[a];
        const bool scrolling = player && d * d > kScrollEpsSq;
        if (scrolling) {
            const float fp =
                MapToScreen(a, reinterpret_cast<float*>(e + isaac::kEntPosition)[a]);
            const float snapFp = s != 0.0f ? floorf(fp * s + 0.5f) / s : fp;
            if (!g_cam.locked[a])   // engage where he is drawn right now: no jump
                g_cam.sTarget[a] = g_cam.cur[a]
                                 + (s != 0.0f ? floorf(g_cam.fb[a] * s + 0.5f) / s
                                              : g_cam.fb[a]);
            c[a] = g_cam.sTarget[a] + alpha * g_cam.drift[a] - snapFp;
        } else if (!player && d * d > kScrollEpsSq) {
            // Nobody to lock to (several players): carry the camera's own last 60 Hz step.
            c[a] = g_cam.cur[a] + alpha * d;
        } else {
            c[a] = g_cam.cur[a];
        }
        g_cam.locked[a] = scrolling;
    }
}

// ------------------------------------------------------------ scene motion
// Outside the room, two more things move continuously and are read by the renderer straight
// out of engine state that only advances on a fixed cadence:
//
//   - the room-transition slide: RoomTransition::_progress, stepped once per 30 Hz tick by
//     Game::Update and eased by RoomTransition::Render into the offset both rooms are drawn
//     at. Vanilla draws each step twice; we would draw it five or six times.
//   - the main menu's camera: MenuManager::_ViewPosition, eased toward the selected page
//     once per 60 Hz wrapper call and added to everything MenuManager::Render draws.
//
// Both get the room-scroll treatment: sample the authoritative value at real frames, write
// an interpolated one before every render, put the authoritative one back before the engine
// runs again (Update eases from the current value, so it must never see ours). Interpolation
// between the last two samples rather than extrapolation: one frame of latency on a slide is
// invisible, an overshoot on its last step is not, and the slide's ease-out makes the step
// we lag behind by negligible anyway. A jump (a page switch, the progress reset between
// transition phases) is detected and not smeared across.
//
// These also decide whether the loop may rest at 60: the gameplay clock stands still during
// both, so without them the pacing would see a frozen world and cap exactly the frames that
// would have made the motion smooth.
struct SceneTrack {
    float prev[2], cur[2];
    bool  valid;      // prev/cur hold two consecutive samples of the same motion
    bool  applied;    // a preview currently sits in the live field
    bool  moving;     // last two samples differ
    int   key;        // identity of the motion (transition mode); a change means "fresh"
};
SceneTrack g_trans = {}, g_menu = {};
bool g_sceneMoving = false;   // read by the pacing: continuous motion while the world is frozen
// Only meaningful while previews run: a fault turns them off and leaves the flag at its last value.
bool SceneMoving() { return g_previewEnabled && g_sceneMoving; }

uint8_t* RoomTransitionObj() {
    const uintptr_t game = GameObj();
    return game >= 0x10000 ? reinterpret_cast<uint8_t*>(game + isaac::kRoomTransitionInGame) : nullptr;
}

// Game::Render only hands the frame to RoomTransition::Render in modes 2 and 3; in every
// other mode _progress is not what is on screen, so there is nothing to preview.
inline bool TransitionDrawn(const uint8_t* rt) {
    const int mode = *reinterpret_cast<const int*>(rt + isaac::kRtMode);
    return mode == 2 || mode == 3;
}

// The menu camera exists only while the Manager is in its menu state; in the game the same
// bytes belong to a menu nobody draws, and writing them would be pointless but harmless.
float* MenuView() {
    const uintptr_t mgr = *reinterpret_cast<uintptr_t*>(Addr(isaac::kGManagerPtr));
    if (mgr < 0x10000 || *reinterpret_cast<int*>(mgr + isaac::kMgrState) != 1) return nullptr;
    const uintptr_t mm = *reinterpret_cast<uintptr_t*>(Addr(isaac::kGMenuManager));
    return mm >= 0x10000 ? reinterpret_cast<float*>(mm + isaac::kMenuViewPosition) : nullptr;
}

void SceneSample(SceneTrack& t, const float* live, int n, int key, float jumpSq) {
    bool fresh = !t.valid || key != t.key;
    if (!fresh) {
        float d2 = 0.0f;
        for (int i = 0; i < n; ++i) { const float d = live[i] - t.cur[i]; d2 += d * d; }
        if (d2 > jumpSq) fresh = true;   // a cut, not a motion: show it as one
    }
    t.moving = false;
    for (int i = 0; i < n; ++i) {
        t.prev[i] = fresh ? live[i] : t.cur[i];
        t.cur[i]  = live[i];
        if (t.prev[i] != t.cur[i]) t.moving = true;
    }
    t.key = key; t.valid = true; t.applied = false;
}

// The transition's own clock: the counter value behind the current sample and when the
// engine stepped it. The slide is timed from here, not from g_lastTickTime.
int    g_transCounter = 0;
double g_transStepAt  = 0.0;

// Once per real (60 Hz) frame, right after the engine ran. Deliberately NOT gated on our
// logicPhase: that flag is set on the frame *after* the engine's logic (Manager::Update
// runs Game::Update when the counter is even on entry, `test byte[mgr+fc],1 / jnz preview`,
// on both builds). A tick-gated sample therefore always landed one frame late - after our
// own preview had already overwritten the freshly stepped _progress - and the rollback then
// fed that stale value back as "authoritative". The slide froze at its first step for each
// half and snapped at the end: the shift.
//
// So progress is never read back from the float we write. It is recomputed from _counter
// and _duration, exactly as RoomTransition::Update does at its end (0x8272C7), from two
// ints only the engine touches; a step is a change in (mode, counter), timed when we see it.
void SampleTransition() {
    uint8_t* rt = RoomTransitionObj();
    const int duration = rt ? *reinterpret_cast<int*>(rt + isaac::kRtDuration) : 0;
    if (!rt || !TransitionDrawn(rt) || duration <= 0) {
        g_trans.valid = g_trans.applied = g_trans.moving = false;
        return;
    }
    const int mode    = *reinterpret_cast<int*>(rt + isaac::kRtMode);
    const int counter = *reinterpret_cast<int*>(rt + isaac::kRtCounter);
    if (g_trans.valid && mode == g_trans.key && counter == g_transCounter) {
        // No step this frame. Two ticks without one means the slide is holding still.
        g_trans.applied = false;
        if (Now() - g_transStepAt > 2.0 * kTickPeriod) g_trans.moving = false;
        return;
    }
    const float p = float(counter) / float(duration);
    // Mode 2 -> 3 resets the counter (and the mode key catches it); 0.5 of the whole slide
    // in one tick is a reset, never a step.
    SceneSample(g_trans, &p, 1, mode, 0.5f * 0.5f);
    g_transCounter = counter;
    g_transStepAt  = Now();
}

// Once per real (60 Hz) frame, right after MenuManager::Update eased the camera.
void SampleMenu() {
    const float* v = MenuView();
    if (!v) { g_menu.valid = g_menu.applied = g_menu.moving = false; return; }
    // Pages sit hundreds of units apart and the ease never covers more than a fraction of
    // that in one frame; anything larger is a hard cut to another page.
    SceneSample(g_menu, v, 2, 0, 400.0f * 400.0f);
}

void PreviewTransition() {
    if (!g_trans.valid) return;
    uint8_t* rt = RoomTransitionObj();
    if (!rt || !TransitionDrawn(rt)) return;
    const float tickAlpha = Clamp01((Now() - g_transStepAt) / kTickPeriod);
    *reinterpret_cast<float*>(rt + isaac::kRtProgress) =
        g_trans.prev[0] + tickAlpha * (g_trans.cur[0] - g_trans.prev[0]);
    g_trans.applied = true;
}

void PreviewMenu(float frameAlpha) {
    if (!g_menu.valid) return;
    float* v = MenuView();
    if (!v) return;
    for (int i = 0; i < 2; ++i) v[i] = g_menu.prev[i] + frameAlpha * (g_menu.cur[i] - g_menu.prev[i]);
    g_menu.applied = true;
}

// Before the engine runs: the authoritative value back in, exactly as the camera does it.
void RollbackScene() {
    if (g_trans.applied) {
        if (uint8_t* rt = RoomTransitionObj())
            *reinterpret_cast<float*>(rt + isaac::kRtProgress) = g_trans.cur[0];
        g_trans.applied = false;
    }
    if (g_menu.applied) {
        if (float* v = MenuView()) { v[0] = g_menu.cur[0]; v[1] = g_menu.cur[1]; }
        g_menu.applied = false;
    }
}

// ------------------------------------------------------------- diagnosis
// Per-frame dump of exactly the state the following render pass will read. The external
// RPM probe cannot answer "what does the render see": it races our own write sequence and
// mostly catches the sub-millisecond windows between two of our writes. This runs at the
// single moment that matters - the wrapper is about to return into Manager::Render - so
// every line IS one rendered frame. Diag=1 in the ini; off, it costs one branch.
uint32_t g_diagLines = 0;

void DiagDump(bool realFrame, float a30, float a60) {
    if (!g_cfg.diag || !g_worldAdvancing || g_diagLines > 4000) return;
    uintptr_t e = g_playerEnt;
    if (e < 0x10000) return;
    float* c = CamField();
    if (!c) return;
    const auto* pos    = reinterpret_cast<float*>(e + isaac::kEntPosition);
    const auto* backup = reinterpret_cast<float*>(e + isaac::kEntPosBackup);
    ++g_diagLines;
    Log("[d] t=%.3f k=%u %s p=(%.3f,%.3f) b=(%.3f,%.3f) c=(%.3f,%.3f) cc=(%.3f,%.3f) "
        "cp=(%.3f,%.3f) pd=(%.3f,%.3f) a30=%.3f a60=%.3f",
        Now() * 1000.0, FrameCounter(), realFrame ? "R" : "i",
        pos[0], pos[1], backup[0], backup[1], c[0], c[1],
        g_cam.cur[0], g_cam.cur[1], g_cam.prev[0], g_cam.prev[1],
        g_playerRenderDelta[0], g_playerRenderDelta[1], a30, a60);
}

// Mods move entities from render callbacks too: Detailed Lemegeton Sprites puts each item
// icon (an effect) on its wisp from the wisp's render callback. Vanilla keeps such a write,
// since its real frames are drawn without a preview. Ours never are, so the rollback threw
// every such move away and the icon stayed where it spawned - at the door it came in by.
// To tell a foreign write from our own preview, remember what each preview left in Position;
// whatever moved it since then was put there by someone else. Such an entity is shown where it
// was last put rather than slid between samples (see Track::put), and the move made in the
// frame after a logic tick becomes its authoritative position, as written: vanilla draws that
// frame without a preview and keeps what a render writes there, and drops the rest. Only for an
// entity the engine does not move itself: there a mod pinning it to a position it stored at
// the update would be carried ahead each time, and the entity would creep. The cost: a mod
// that nudges a still entity a little from every render moves it once per rendered frame.
struct Shown {
    uintptr_t entity;
    uint32_t fingerprint;
    uint32_t epoch;         // valid only in the preview window it was written in
    float pos[2];
};
constexpr uint32_t kShownSlots = 4096;
Shown g_shown[kShownSlots] = {};
uint32_t g_shownEpoch = 1;   // bumped by every rollback, which empties the table at once
bool g_keepRenderMoves = false;   // the last render was the frame after a logic tick

// The table is only ever filled within one epoch, so a probe chain has no holes: the first
// slot of an older epoch ends the search.
Shown* FindShown(uintptr_t e, bool create) {
    uint32_t i = uint32_t((e >> 4) * 2654435761u) & (kShownSlots - 1);
    for (uint32_t probe = 0; probe < 32; ++probe, i = (i + 1) & (kShownSlots - 1)) {
        Shown& s = g_shown[i];
        if (s.epoch != g_shownEpoch) {
            if (!create) return nullptr;
            s.entity = e;
            s.epoch = g_shownEpoch;
            return &s;
        }
        if (s.entity == e) return &s;
    }
    return nullptr;
}

// Position moved since our last preview of this same entity: the displacement, else false.
bool ForeignMove(const Shown* s, uintptr_t e, float d[2]) {
    if (!s || s->fingerprint != Fingerprint(e)) return false;
    const auto* vel = reinterpret_cast<const float*>(e + isaac::kEntVelocity);
    if (vel[0] != 0.0f || vel[1] != 0.0f) return false;
    const auto* pos = reinterpret_cast<const uint32_t*>(e + isaac::kEntPosition);
    const auto* was = reinterpret_cast<const uint32_t*>(s->pos);
    if (pos[0] == was[0] && pos[1] == was[1]) return false;
    const auto* p = reinterpret_cast<const float*>(pos);
    d[0] = p[0] - s->pos[0];
    d[1] = p[1] - s->pos[1];
    return true;
}

// What the engine does at 0x9551F0 before an authoritative tick, plus keeping moves made
// during the render (see Shown).
void RollbackPreviews() {
    ForEachEntity([](uintptr_t e) {
        if (*reinterpret_cast<uint8_t*>(e + isaac::kEntPreviewFlag)) {
            auto* pos = reinterpret_cast<float*>(e + isaac::kEntPosition);
            const auto* backup = reinterpret_cast<const float*>(e + isaac::kEntPosBackup);
            float d[2] = {0.0f, 0.0f};
            const bool moved = ForeignMove(FindShown(e, false), e, d);
            Track* t = FindTrack(e, false);
            if (t && (t->stamp != g_trackStamp || t->fingerprint != Fingerprint(e))) t = nullptr;
            if (moved && t) {   // where it is shown from now on (see PreviewPass)
                t->put[0] = pos[0]; t->put[1] = pos[1];
                t->putStamp = g_trackStamp;
            }
            if (moved && g_keepRenderMoves) {
                // Kept as written, as vanilla keeps it (pos already holds it). The track
                // moves with it, as in PreviewPass, or the next preview would draw the entity
                // at its old place and slide it across over a tick.
                d[0] = pos[0] - backup[0];
                d[1] = pos[1] - backup[1];
                if (t) {
                    t->prev[0] += d[0]; t->prev[1] += d[1];
                    t->cur[0]  += d[0]; t->cur[1]  += d[1];
                }
            } else {
                *reinterpret_cast<uint32_t*>(e + isaac::kEntPosition) =
                    *reinterpret_cast<const uint32_t*>(e + isaac::kEntPosBackup);
                *reinterpret_cast<uint32_t*>(e + isaac::kEntPosition + 4) =
                    *reinterpret_cast<const uint32_t*>(e + isaac::kEntPosBackup + 4);
            }
            *reinterpret_cast<uint8_t*>(e + isaac::kEntPreviewFlag) = 0;
        }
    });
    ++g_shownEpoch;
    RollbackCamera();
    RollbackScene();
}

// We do NOT call the engine's Interpolate for these frames. Its per-type overrides are
// not pure: Entity_Tear::Interpolate (sub_679400) is 2678 bytes, rewrites Velocity at
// 0x67966B/0x679679, forces the height field 0x350, and calls 27 external functions.
// Running that several times per tick corrupts real state — which is exactly what made
// projectiles misbehave. The position maths itself is trivial and documented by
// Entity::Update (sub_6AE820), so we just do it ourselves and stay side-effect free.
//
// Velocity means different things per type: players are integrated twice per tick, so
// theirs is a per-1/60 displacement, while everything else is per-1/30. Each therefore
// gets its own share of its own interval.
void PreviewPass(float worldAlpha, float playerAlpha) {
    g_playerRenderDelta[0] = g_playerRenderDelta[1] = 0.0f;   // no player found -> camera holds
    g_playerEnt = 0;                                          // re-stashed below if he exists

    // Players this pass, with the sub-frame move each was given, for what is welded to them.
    struct Shift { uintptr_t e; float d[2]; float tick[2]; bool tracked; };
    Shift players[8];
    int playerCount = 0;

    auto preview = [&](uintptr_t e, bool playerPass) {
        if (*reinterpret_cast<uint64_t*>(e + isaac::kEntFlags) & isaac::kFlagNoInterpolate)
            return;
        const uint32_t type = *reinterpret_cast<uint32_t*>(e + isaac::kEntType);
        if ((type == 1) != playerPass) return;

        auto* pos     = reinterpret_cast<float*>(e + isaac::kEntPosition);
        auto* backup  = reinterpret_cast<float*>(e + isaac::kEntPosBackup);
        auto* applied = reinterpret_cast<uint8_t*>(e + isaac::kEntPreviewFlag);

        // Only an entry we wrote in this window says what we showed. The engine's own
        // interpolation phase also leaves a preview applied, with nothing of ours to compare.
        Shown* shown = FindShown(e, false);
        const Shown* ours = shown;
        if (!shown) shown = FindShown(e, true);
        Track* t = FindTrack(e, false);
        // Only a history from the most recent tick, belonging to this very entity, may be
        // used. Anything else means the entity is new or the slot was recycled, and the
        // right answer is to leave it exactly where the engine put it.
        if (t && (t->stamp != g_trackStamp || t->fingerprint != Fingerprint(e))) t = nullptr;

        bool placed = false;   // a mod put it somewhere during the last render
        // First preview since the last authoritative tick owns the backup.
        if (!*applied) {
            backup[0] = pos[0]; backup[1] = pos[1]; *applied = 1;
        } else {
            // Something moved it during the last render (see Shown). That move is kept as
            // vanilla keeps one; either way it is where the entity is shown from now on.
            float d[2];
            if (ForeignMove(ours, e, d)) {
                placed = true;
                if (t) {
                    t->put[0] = pos[0]; t->put[1] = pos[1];
                    t->putStamp = g_trackStamp;
                }
                if (g_keepRenderMoves) {
                    // Kept as written: vanilla's frame after the tick shows the authoritative
                    // position and keeps what the mod writes there. We may have shown where
                    // the mod last put it instead, so a delta from what we showed would drift.
                    d[0] = pos[0] - backup[0]; d[1] = pos[1] - backup[1];
                    backup[0] = pos[0]; backup[1] = pos[1];
                    if (t) {
                        t->prev[0] += d[0]; t->prev[1] += d[1];
                        t->cur[0]  += d[0]; t->cur[1]  += d[1];
                    }
                }
            }
        }

        // A laser or knife attached to a player that moved with him over the last tick (a
        // Brimstone beam, a held knife or club) gets his sub-frame move, not the slide a tick
        // behind him. Parent is only compared with this pass's players, never followed.
        const Shift* welded = nullptr;
        if ((type == 7 || type == 8) && t && !placed) {
            const uintptr_t parent = *reinterpret_cast<uintptr_t*>(e + isaac::kEntParent);
            for (int i = 0; i < playerCount; ++i) {
                if (players[i].e != parent || !players[i].tracked) continue;
                const float ex = (t->cur[0] - t->prev[0]) - players[i].tick[0];
                const float ey = (t->cur[1] - t->prev[1]) - players[i].tick[1];
                if (ex * ex + ey * ey < 0.01f) welded = &players[i];
                break;
            }
        }

        if (type == 1) {
            g_playerEnt = e;
            // The player: predict, so that input stays immediate. His own second
            // integrator pass means the window here is 1/60 s, not a whole tick.
            const float step = playerAlpha
                             * *reinterpret_cast<float*>(e + isaac::kEntTimeScale)
                             * *reinterpret_cast<float*>(e + isaac::kEntFriction);
            const auto* vel = reinterpret_cast<float*>(e + isaac::kEntVelocity);
            pos[0] = backup[0] + step * vel[0];
            pos[1] = backup[1] + step * vel[1];
            // For the Diag dump.
            g_playerRenderDelta[0] = pos[0] - backup[0];
            g_playerRenderDelta[1] = pos[1] - backup[1];
            if (playerCount < 8) {
                Shift& p = players[playerCount++];
                p.e = e;
                p.d[0] = pos[0] - backup[0]; p.d[1] = pos[1] - backup[1];
                p.tracked = t != nullptr;
                p.tick[0] = t ? t->cur[0] - t->prev[0] : 0.0f;
                p.tick[1] = t ? t->cur[1] - t->prev[1] : 0.0f;
            }
        } else if (placed) {
            // Leave it where the mod put it.
        } else if (t && t->putStamp && g_trackStamp - t->putStamp <= 1) {
            // A mod places this one from a render callback (Detailed Lemegeton Sprites puts its
            // item icons on their wisps). Its samples only follow those moves once per tick, so
            // a slide between them lags and steps whenever the game draws the entity before the
            // callback moves it. Where the mod last put it is at most one frame old.
            pos[0] = t->put[0]; pos[1] = t->put[1];
        } else if (welded) {
            pos[0] = backup[0] + welded->d[0];
            pos[1] = backup[1] + welded->d[1];
        } else if (t) {
            // Everyone else: slide between two positions that both actually happened.
            pos[0] = t->prev[0] + worldAlpha * (t->cur[0] - t->prev[0]);
            pos[1] = t->prev[1] + worldAlpha * (t->cur[1] - t->prev[1]);
        } else {
            // No history: show the authoritative position, including a move kept above.
            pos[0] = backup[0]; pos[1] = backup[1];
        }

        if (shown) {
            shown->fingerprint = Fingerprint(e);
            shown->pos[0] = pos[0];
            shown->pos[1] = pos[1];
        }
    };
    ForEachEntity([&](uintptr_t e) { preview(e, true); });
    ForEachEntity([&](uintptr_t e) { preview(e, false); });

    // More than one player (co-op, Jacob and Esau, Tainted Forgotten): the engine camera follows
    // a point between them, not any one of them, so the scroll follows the camera itself (see
    // PreviewCamera). Judging whether they move alike flips with a player pushing into a wall,
    // whose velocity is not his movement, and every flip tore the picture.
    if (playerCount > 1) g_playerEnt = 0;

    // The scroll offset rides the player's timeline (extrapolated), so it is advanced on
    // real frames too: the drawn frame has to follow the same rule as the intermediate
    // ones, or the locked player would step once per 60 Hz refresh.
    PreviewCamera(playerAlpha);

    // The slide follows its own step clock, the menu camera the 60 Hz frame. The frame alpha
    // is computed here rather than taken from playerAlpha, which is deliberately zero while
    // the world stands still - and the world always stands still during both of these.
    if (g_cfg.sceneMotion) {
        PreviewTransition();
        const double f = (Now() - g_lastWrapperTime) / kWrapperPeriod;
        PreviewMenu(float(f < 0.0 ? 0.0 : (f > 1.0 ? 1.0 : f)));
    }
}

// Called once per tick, on the call after the logic pass (see the hook for what that holds
// with the engine's own Interpolation option on). Today's position becomes the far end of the next interval; yesterday's becomes
// the near end.
void SampleTracks() {
    ++g_trackStamp;
    ForEachEntity([](uintptr_t e) {
        Track* t = FindTrack(e, true);
        if (!t) return;
        const auto* pos = reinterpret_cast<float*>(e + isaac::kEntPosition);
        const uint32_t fp = Fingerprint(e);

        // Continuous only if this exact entity was here last tick.
        bool fresh = (t->stamp != g_trackStamp - 1) || (t->fingerprint != fp);
        if (!fresh) {
            const float dx = pos[0] - t->cur[0], dy = pos[1] - t->cur[1];
            if (dx * dx + dy * dy > kMaxInterpDistanceSq) fresh = true;
        }

        t->prev[0] = fresh ? pos[0] : t->cur[0];
        t->prev[1] = fresh ? pos[1] : t->cur[1];
        t->cur[0] = pos[0];
        t->cur[1] = pos[1];
        t->fingerprint = fp;
        t->stamp = g_trackStamp;
    });
}

double g_nextPresent = 0.0;

// ------------------------------------------------------------- profiling
// Our hook runs once per loop iteration, which is enough to attribute all of it:
// the gap between two entries is the whole iteration, the time inside the trampoline is
// the engine's update, our own passes we time directly, and whatever is left is the
// render. No second hook needed - and Manager::Render is a bad detour target anyway,
// since it takes arguments in ecx AND ebp and rewrites the caller's stack frame.
struct Profile {
    double iterSum = 0, iterMax = 0;
    double updSum  = 0, updMax  = 0;
    double ourSum  = 0, ourMax  = 0;
    uint32_t iters = 0, updates = 0, longFrames = 0;
    uint32_t entPeak = 0;
} g_prof;

double g_prevEntry = 0.0;
int g_hitchLines = 0;   // [hitch] lines in the current stat window
double g_lastUpd = 0.0;   // the engine update that ran last, for the hitch line
constexpr double kLongFrame = 0.020;   // 20 ms: a visible hitch at any refresh rate

// ------------------------------------------------- sampling profiler
// The measurements say every hitch is engine time inside one update call - up to 265 ms
// for a floor generation. To find out *which* code that is, a second thread parks the game
// thread for a moment, reads its instruction pointer and counts it. A few hundred samples
// over one long update is plenty to see where the time goes.
//
// Addresses are recorded as RVAs so they survive ASLR and can be resolved against a
// disassembly afterwards. Off unless Profile=1 in the ini: suspending a thread thousands
// of times a second is not something to inflict on players.
volatile LONG g_inUpdate = 0;
DWORD g_gameThreadId = 0;

constexpr uint32_t kSampleSlots = 8192;
struct Sample { uint32_t addr; uint32_t count; };
Sample g_samples[kSampleSlots] = {};

// Full addresses, not RVAs into the exe. A stall on a machine that is barely working is
// most likely spent *waiting* - file reads, heap growth, a lock - and all of that lives in
// ntdll or kernel32. Recording exe-relative addresses only would have hidden precisely the
// answer we are looking for.
void RecordSample(uint32_t addr) {
    uint32_t i = (addr * 2654435761u) & (kSampleSlots - 1);
    for (uint32_t probe = 0; probe < 24; ++probe, i = (i + 1) & (kSampleSlots - 1)) {
        if (g_samples[i].count == 0) { g_samples[i].addr = addr; g_samples[i].count = 1; return; }
        if (g_samples[i].addr == addr) { ++g_samples[i].count; return; }
    }
}

// "ntdll.dll+0x1234" — and for the game itself, the static VA so it can be looked up in a
// disassembly directly.
void DescribeAddress(uint32_t addr, char* out, size_t n) {
    HMODULE mod = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(addr), &mod) && mod) {
        char file[MAX_PATH] = {0};
        GetModuleFileNameA(mod, file, MAX_PATH);
        const char* base = strrchr(file, '\\');
        base = base ? base + 1 : file;
        if (reinterpret_cast<uintptr_t>(mod) == g_base)
            _snprintf(out, n, "isaac-ng.exe  static VA 0x%08X",
                      unsigned(addr - g_base + isaac::kImageBase));
        else
            _snprintf(out, n, "%s+0x%X", base, unsigned(addr - reinterpret_cast<uintptr_t>(mod)));
    } else {
        _snprintf(out, n, "0x%08X (no module - JIT or stack?)", addr);
    }
    out[n - 1] = 0;
}

DWORD WINAPI SamplerThread(LPVOID) {
    HANDLE th = nullptr;
    for (;;) {
        if (!InterlockedCompareExchange(&g_inUpdate, 0, 0)) { Sleep(1); continue; }
        if (!th) {
            if (!g_gameThreadId) { Sleep(1); continue; }
            th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, g_gameThreadId);
            if (!th) { Sleep(50); continue; }
        }
        if (SuspendThread(th) != (DWORD)-1) {
            CONTEXT ctx = {};
            ctx.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(th, &ctx) && ctx.Eip) RecordSample(uint32_t(ctx.Eip));
            ResumeThread(th);
        }
        Sleep(1);
    }
}

// Dump the hottest addresses and start over. Called after a hitch.
void DumpSamples(double updateMs) {
    struct Top { uint32_t addr, count; } top[20] = {};
    // Per-module totals answer the first question on their own: is the game computing,
    // or is it waiting on the operating system?
    struct ModTotal { HMODULE mod; uint32_t count; } mods[16] = {};
    uint32_t total = 0;

    for (uint32_t i = 0; i < kSampleSlots; ++i) {
        if (!g_samples[i].count) continue;
        total += g_samples[i].count;

        HMODULE m = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(g_samples[i].addr), &m);
        for (int k = 0; k < 16; ++k) {
            if (mods[k].count == 0 || mods[k].mod == m) {
                mods[k].mod = m;
                mods[k].count += g_samples[i].count;
                break;
            }
        }
        for (int k = 0; k < 20; ++k) {
            if (g_samples[i].count > top[k].count) {
                for (int m2 = 19; m2 > k; --m2) top[m2] = top[m2 - 1];
                top[k] = {g_samples[i].addr, g_samples[i].count};
                break;
            }
        }
    }
    if (!total) return;

    Log("[profile] %.1f ms update, %u samples", updateMs, total);
    Log("  -- by module --");
    for (int k = 0; k < 16 && mods[k].count; ++k) {
        char file[MAX_PATH] = "(unknown)";
        if (mods[k].mod) {
            GetModuleFileNameA(mods[k].mod, file, MAX_PATH);
            const char* b = strrchr(file, '\\');
            if (b) memmove(file, b + 1, strlen(b));
        }
        Log("     %-28s %5u  %5.1f%%", file, mods[k].count, 100.0 * mods[k].count / total);
    }
    Log("  -- hottest addresses --");
    char desc[160];
    for (int k = 0; k < 20 && top[k].count; ++k) {
        DescribeAddress(top[k].addr, desc, sizeof desc);
        Log("     %5u  %5.1f%%  %s", top[k].count, 100.0 * top[k].count / total, desc);
    }
}

uint32_t EntityCount() {
    uintptr_t list = EntityList();
    return list >= 0x10000 ? *reinterpret_cast<uint32_t*>(list + 0x1264) : 0;
}

int __cdecl HookedUpdateWrapper() {
    if (!g_gameThreadId) g_gameThreadId = GetCurrentThreadId();

    // Closes the render window from the other side. If the composite hook never fires —
    // a present path we did not anticipate — this keeps update-phase Lua from being
    // redirected into a layer that nothing would ever draw to the screen.
    g_inRenderPhase = 0;

    // Pacing. Normally we want the display's full rate — that is the whole point — but
    // there are two reasons to hold back.
    //
    // The configured cap is one. The other is measured: room generation costs the engine
    // over 30 ms, and drawing 180 frames per second of an unchanging screen steals CPU
    // and GPU from exactly that work. Once the gameplay clock has stood still for a while
    // (a load, a menu, a long cutscene) there is nothing new to show anyway, so we drop
    // to 60. The delay before it kicks in keeps short room-slide transitions at full rate.
    //
    // "Nothing new to show" has to mean exactly that. The gameplay clock also stands still
    // during a room transition and in the main menu, and both have continuous motion of
    // their own that we preview (see scene motion). While either is moving the loop keeps
    // its full rate; a frozen clock alone no longer decides.
    int targetFps = g_cfg.maxFps;
    if (!g_worldAdvancing && !SceneMoving() && g_frozenSince > 0.0 && Now() - g_frozenSince > 0.25)
        if (targetFps == 0 || targetFps > 60) targetFps = 60;

    if (targetFps > 0) {
        const double period = 1.0 / targetFps;
        double now = Now();
        if (g_nextPresent == 0.0) g_nextPresent = now;
        while (now < g_nextPresent) {
            const double left = g_nextPresent - now;
            if (left > 0.002) Sleep(DWORD(left * 1000.0) - 1);
            now = Now();
        }
        g_nextPresent += period;
        if (now - g_nextPresent > 0.25) g_nextPresent = now + period;
    }

    const double now = Now();
    ++g_loopFrames;

    if (g_prevEntry > 0.0) {
        const double iter = now - g_prevEntry;
        g_prof.iterSum += iter;
        if (iter > g_prof.iterMax) g_prof.iterMax = iter;
        if (iter > kLongFrame) {
            ++g_prof.longFrames;
            // A hitch is worth naming individually - this is what room entry looks like. Only
            // one well above the usual frame, though, and a few per second: at a 30-45 FPS
            // limit (Steam Deck) every frame is over 20 ms and would flood the log.
            const double usual = g_prof.iters ? g_prof.iterSum / g_prof.iters : 0.0;
            if (iter > 2.0 * usual && g_hitchLines < 5) {
                ++g_hitchLines;
                Log("[hitch] %.1f ms  (last engine update %.1f ms, our passes up to %.2f ms this "
                    "second, %u entities)",
                    iter * 1000.0, g_lastUpd * 1000.0, g_prof.ourMax * 1000.0, EntityCount());
            }
        }
        ++g_prof.iters;
    }
    g_prevEntry = now;

    if (now >= g_statWindow + 1.0) {
        const double iterAvg = g_prof.iters   ? g_prof.iterSum / g_prof.iters   : 0.0;
        const double updAvg  = g_prof.updates ? g_prof.updSum  / g_prof.updates : 0.0;
        const double ourAvg  = g_prof.iters   ? g_prof.ourSum  / g_prof.iters   : 0.0;
        // Whatever the iteration cost that was neither the engine's update nor ours is
        // the render pass, which runs every iteration.
        const double renderAvg = iterAvg - ourAvg - (updAvg * g_prof.updates) / (g_prof.iters ? g_prof.iters : 1);

        const LONG hits = InterlockedExchange(&g_probeHits, 0);
        const LONG misses = InterlockedExchange(&g_probeMisses, 0);
        if (hits || misses)
            Log("[files] %ld answered without a syscall (%ld missing dir, %ld from listing), "
                "%ld went to the kernel (%.0f%% saved), %ld folders listed",
                hits, InterlockedExchange(&g_dirShortcuts, 0),
                InterlockedExchange(&g_listShortcuts, 0), misses,
                100.0 * hits / (hits + misses), InterlockedExchange(&g_dirListings, 0));

        const LONG luaSup = InterlockedExchange(&g_luaSuppressed, 0);
        const LONG ovScopes = InterlockedExchange(&g_overlayScopes, 0);
        const LONG ovBlits  = InterlockedExchange(&g_overlayBlits, 0);
        if (luaSup || ovScopes)
            Log("[lua] %ld dispatches suppressed on intermediate frames, %ld drawn into the "
                "overlay, %ld composites%s", luaSup, ovScopes, ovBlits,
                g_overlayFailed ? "  [overlay DISABLED]" : "");

        // vsync is in here because it is the one thing that silently undoes the whole mod:
        // we remove the engine's limiter but never touch the GL swap interval, so with vsync
        // on the loop is pinned to the refresh rate no matter what we patched. When it is on,
        // loop/s IS the refresh rate, which is the other half of the same diagnosis.
        const bool vsync = (*reinterpret_cast<uint32_t*>(Addr(isaac::kGWindowFlags)) & 0x200) != 0;

        Log("[stat] loop=%llu/s wrapper=%llu/s world=%s vsync=%s | iter avg %.2f max %.1f ms |"
            " engine-upd avg %.2f max %.1f | render~%.2f | ours avg %.3f max %.2f |"
            " ents<=%u | hitches %u",
            (unsigned long long)g_loopFrames, (unsigned long long)g_wrapperCalls,
            g_worldAdvancing ? "moving" : (SceneMoving() ? "frozen+scene" : "frozen"), vsync ? "ON" : "off",
            iterAvg * 1000.0, g_prof.iterMax * 1000.0,
            updAvg * 1000.0, g_prof.updMax * 1000.0,
            renderAvg * 1000.0,
            ourAvg * 1000.0, g_prof.ourMax * 1000.0,
            g_prof.entPeak, g_prof.longFrames);

        // Hand the measured rate to Lua. Mods cannot count frames for themselves any more,
        // because the callback they would count is exactly the one we pin to 60.
        g_pushRate = LONG(g_loopFrames);

        // Somebody else may have re-pointed the Lua import slots since we hooked them -
        // REPENTOGON's Lua 5.4 redirect rewrites exactly the entries we hold.
        RearmLuaGateIfRepointed();

        g_loopFrames = g_wrapperCalls = 0;
        g_prof = Profile{};
        g_statWindow = now;
        g_hitchLines = 0;
    }

    if (now < g_nextWrapper) {
        // The render following this return shows a frame vanilla never drew, so the
        // Lua gate swallows every engine->Lua dispatch in it.
        g_luaFrameIntermediate = 1;
        // Intermediate frame: no logic runs, but we can still show a state the engine
        // never draws — provided the world is actually moving.
        if (g_previewEnabled) {
            // Never extrapolate past the tick we are waiting for (Clamp01): a late tick would
            // otherwise send everything shooting ahead of where it is about to be.
            // No rollback needed here: the preview recomputes from the backup, which
            // still holds the authoritative position.
            // Interpolation is safe even when nothing is moving: with prev == cur the
            // lerp simply yields a constant, so a paused game cannot shudder. Only the
            // player is predicted from velocity, and a frozen world keeps stale velocity
            // around — so his prediction, and only his, is switched off there.
            __try {
                PreviewPass(Clamp01((now - g_lastTickTime) / kTickPeriod),
                            g_worldAdvancing ? Clamp01((now - g_lastWrapperTime) / kWrapperPeriod)
                                             : 0.0f);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                g_previewEnabled = false;
                Log("[warn] preview pass faulted - intermediate frames disabled, "
                    "game continues at the vanilla cadence");
            }
            const double ours = Now() - now;
            g_prof.ourSum += ours;
            if (ours > g_prof.ourMax) g_prof.ourMax = ours;
        }
        g_keepRenderMoves = false;   // the render below has a preview applied, as in vanilla
        if (g_cfg.diag)
            DiagDump(false, Clamp01((now - g_lastTickTime) / kTickPeriod),
                     Clamp01((now - g_lastWrapperTime) / kWrapperPeriod));
        // The render that follows shows the mod layer from the last real frame. Nothing
        // to clear and nothing for Lua to add, so the flag only matters to the compositor.
        g_inRenderPhase = 1;
        return 0;
    }

    // Real frame from here on: the engine update below fires the logic callbacks and
    // the render that follows fires the render callbacks — both exactly on the vanilla
    // 60 Hz cadence, so Lua must run.
    g_luaFrameIntermediate = 0;

    g_nextWrapper += kWrapperPeriod;
    // After a stall (a room load, alt-tab) do not replay the missed ticks: vanilla slows
    // down under load rather than fast-forwarding, and a burst of back-to-back updates made
    // the hitch after a room load look longer. One late tick is still caught up.
    if (now - g_nextWrapper > 2.0 * kWrapperPeriod) g_nextWrapper = now + kWrapperPeriod;

    // Hand the engine authoritative positions, always. It only rolls previews back on
    // the logic phase (0x9551D8); on the interpolation phase it goes straight to the
    // half-step. So if our preview were still applied here, two things would break:
    // the engine's own preview would overwrite the backup with an already-displaced
    // position (drift baked in every tick - enemies run away), and the player's real
    // second integrator pass would be built on top of a preview and then undone by the
    // next rollback (his actual movement thrown away - he crawls).
    if (g_previewEnabled) {
        __try {
            RollbackPreviews();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_previewEnabled = false;
            Log("[warn] rollback faulted - intermediate frames disabled");
        }
    }

    g_lastWrapperTime = now;

    // An authoritative tick is every second wrapper call. Whether the world actually moved
    // is asked once per pair, since the gameplay clock ticks once per logic pass.
    const uint32_t counter = FrameCounter();
    // Manager::Update runs Game::Update when the counter is even on entry and the engine's
    // half-step preview when it is odd. This flag marks the odd call: the one after the
    // logic, when the tick's positions (and the player's second pass) are complete.
    const bool logicPhase = (counter & 1) != 0;
    // Vanilla draws the frame after Game::Update without a preview and keeps what a render
    // moves there; the frame after the half-step is previewed and its moves rolled back.
    g_keepRenderMoves = !logicPhase;
    if (logicPhase) {
        g_lastTickTime = now;
        const uint32_t gameFrame = GameFrame();
        g_worldAdvancing = (gameFrame != g_lastGameFrame);
        g_lastGameFrame = gameFrame;
        if (g_worldAdvancing) g_frozenSince = 0.0;
        else if (g_frozenSince == 0.0) g_frozenSince = now;
    }

    ++g_wrapperCalls;
    const uint32_t ents = EntityCount();
    if (ents > g_prof.entPeak && ents < 8192) g_prof.entPeak = ents;

    const double updStart = Now();
    // Samples belong to one update: a dump after a hitch must show that update alone.
    if (g_cfg.profile) { memset(g_samples, 0, sizeof g_samples); InterlockedExchange(&g_inUpdate, 1); }
    const int result = g_wrapperTrampoline();
    if (g_cfg.profile) InterlockedExchange(&g_inUpdate, 0);
    const double upd = Now() - updStart;
    g_lastUpd = upd;
    if (g_cfg.profile && upd > kLongFrame) DumpSamples(upd * 1000.0);
    g_prof.updSum += upd;
    ++g_prof.updates;
    if (upd > g_prof.updMax) g_prof.updMax = upd;

    const double oursStart = Now();

    if (g_previewEnabled) {
        __try {
            // Sampled once per tick, on the call after the logic pass. With the game's own
            // Interpolation option on, that call has just applied the engine's half-step
            // preview, so the samples run half a step ahead of the authoritative positions
            // (the same offset vanilla draws on that frame). Sampled unconditionally — during a cutscene
            // or transition the gameplay clock stands still while sprites and entities
            // may well keep moving, and skipping the sample would freeze them solid.
            if (logicPhase) SampleTracks();
            // The engine refreshes the scroll offset on every real frame (60 Hz), not only
            // the logic phase, so it is sampled here unconditionally - a 30 Hz sample would
            // miss half its motion.
            SampleCamera();
            // Both scene motions are sampled every real frame: the menu camera moves on each
            // one, and the transition detects its own steps (see SampleTransition).
            if (g_cfg.sceneMotion) {
                SampleTransition();
                SampleMenu();
                g_sceneMoving = g_trans.moving || g_menu.moving;
            }

            // This frame gets rendered too, so it has to follow the same rule as the
            // intermediate ones. Left alone it would show the engine's own half-step
            // extrapolation - one frame in three drawn by a different rule, which reads
            // as a hitch twice per tick.
            PreviewPass(Clamp01((now - g_lastTickTime) / kTickPeriod), 0.0f);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_previewEnabled = false;
            Log("[warn] track sampling faulted - intermediate frames disabled");
        }
        const double ours = Now() - oursStart;
        g_prof.ourSum += ours;
        if (ours > g_prof.ourMax) g_prof.ourMax = ours;
    }

    if (g_cfg.diag) DiagDump(true, Clamp01((now - g_lastTickTime) / kTickPeriod), 0.0f);

    // A real frame: the render that follows is the one Lua is allowed to draw in, so the
    // layer it draws into has to exist by the time we get there.
    PrepareOverlay();
    g_inRenderPhase = 1;
    return result;
}

// --- 1.9.7.17: the update wrapper is its own function, called once by main; a clean
// 5-byte push prologue makes it a straightforward prologue detour. ---
bool InstallWrapperHook17() {
    // The prologue is `68 10 C5 C5 00` = push offset off_C5C510. That operand is an
    // absolute address, so the loader rebases it: comparing against the on-disk bytes
    // fails by exactly the ASLR delta. Check the opcode and the *relocated* operand.
    uint8_t* site = Addr(isaac::kManagerUpdateWrp);
    if (!Readable(site, 5)) {
        Log("[FATAL] update wrapper @ 0x%08X is not mapped - wrong game build?",
            isaac::kManagerUpdateWrp);
        return false;
    }
    const uint32_t wantOperand =
        static_cast<uint32_t>(isaac::kWrapperPushOperand + (g_base - isaac::kImageBase));
    if (site[0] != 0x68 || *reinterpret_cast<uint32_t*>(site + 1) != wantOperand) {
        Log("[FATAL] update wrapper prologue @ 0x%08X: got %02X %08X, expected 68 %08X"
            " - wrong game build?",
            isaac::kManagerUpdateWrp, site[0], *reinterpret_cast<uint32_t*>(site + 1), wantOperand);
        return false;
    }

    uint8_t* tramp = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return false;

    // Copy the live (already relocated) bytes, not the on-disk ones.
    constexpr size_t kPrologueLen = 5;
    memcpy(tramp, site, kPrologueLen);
    WriteRel32Jmp(tramp + kPrologueLen, site + kPrologueLen);
    g_wrapperTrampoline = reinterpret_cast<WrapperFn>(tramp);

    // The displacement is relative to the patch site, not to our staging buffer.
    uint8_t patch[5] = {0xE9};
    *reinterpret_cast<int32_t*>(patch + 1) = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(&HookedUpdateWrapper) - (reinterpret_cast<uintptr_t>(site) + 5));
    return Poke(isaac::kManagerUpdateWrp, patch, sizeof patch);
}

// --- 1.9.7.12 (REPENTOGON): there is NO separate wrapper. main inlines the two calls the
// 17 wrapper made - the pre-step and the phase machine - as one block:
//   0x90AEFF  32 C9              xor cl,cl
//   0x90AF01  E8 <rel>           call pre-step   (0xA2AC40, SEH-framed, reads cl)
//   0x90AF06  6A 01              push 1
//   0x90AF08  E8 <rel>           call Manager::Update  (0x92E3E0, the phase machine)
//   0x90AF0D  E8 <rel>           call Manager::Render  (stays)
// So the equivalent hook is a call-block patch: replace the 14-byte pre-step+update block
// with a single call into HookedUpdateWrapper, whose trampoline replays exactly those 14
// bytes (with the two relative calls relocated) and returns. Same semantics as the 17
// wrapper trampoline - one call = pre-step + one phase-machine tick - so HookedUpdateWrapper
// itself is unchanged. The block already zeroes cl itself, so no calling-convention shim.
bool InstallWrapperHook12() {
    constexpr uintptr_t kBlock = 0x0090AEFF;
    constexpr size_t    kBlockLen = 14;
    uint8_t* site = Addr(kBlock);
    if (!Readable(site, kBlockLen)) {
        Log("[FATAL] 12 update block @ 0x%08X is not mapped - wrong game build?", (unsigned)kBlock);
        return false;
    }

    // Shape guard: the two rel32 operands vary with ASLR, so verify the fixed bytes and
    // that both relocated call targets are where we expect.
    const uintptr_t preStep = reinterpret_cast<uintptr_t>(site + 2) + 5
                            + *reinterpret_cast<int32_t*>(site + 3);
    const uintptr_t phase   = reinterpret_cast<uintptr_t>(site + 9) + 5
                            + *reinterpret_cast<int32_t*>(site + 10);
    const uintptr_t wantPre   = reinterpret_cast<uintptr_t>(Addr(0x00A2AC40));
    const uintptr_t wantPhase = reinterpret_cast<uintptr_t>(Addr(0x0092E3E0));
    if (site[0] != 0x32 || site[1] != 0xC9 || site[2] != 0xE8 ||
        site[7] != 0x6A || site[8] != 0x01 || site[9] != 0xE8 ||
        preStep != wantPre || phase != wantPhase) {
        Log("[FATAL] 12 update block @ 0x%08X: %02X %02X %02X..%02X %02X %02X, pre=0x%08X"
            " phase=0x%08X - wrong game build?", (unsigned)kBlock,
            site[0], site[1], site[2], site[7], site[8], site[9],
            (unsigned)preStep, (unsigned)phase);
        return false;
    }

    uint8_t* tramp = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return false;

    // Copy the live (relocated) block, re-base its two E8 displacements to the trampoline,
    // then append a ret so it behaves as a callable subroutine.
    memcpy(tramp, site, kBlockLen);
    *reinterpret_cast<int32_t*>(tramp + 3) =
        static_cast<int32_t>(preStep - (reinterpret_cast<uintptr_t>(tramp + 2) + 5));
    *reinterpret_cast<int32_t*>(tramp + 10) =
        static_cast<int32_t>(phase - (reinterpret_cast<uintptr_t>(tramp + 9) + 5));
    tramp[kBlockLen] = 0xC3;
    g_wrapperTrampoline = reinterpret_cast<WrapperFn>(tramp);

    // Patch: E8 call HookedUpdateWrapper (returns into main, which continues with Render),
    // then NOP out the rest of the block.
    uint8_t patch[kBlockLen];
    patch[0] = 0xE8;
    *reinterpret_cast<int32_t*>(patch + 1) = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(&HookedUpdateWrapper) - (reinterpret_cast<uintptr_t>(site) + 5));
    memset(patch + 5, 0x90, kBlockLen - 5);
    return Poke(kBlock, patch, sizeof patch);
}

bool InstallWrapperHook() {
    return isaac::g_isRepentogon ? InstallWrapperHook12() : InstallWrapperHook17();
}

// ------------------------------------------------------------- limiter
// 0x93134D  84 DB              test bl,bl          ; forceLimiterFlag
// 0x93134F  75 10              jnz  0x931361       ; -> Sleep + spin
// 0x931351  F7 05 .. 00 02 00 00   test vsyncFlags,200h
// 0x93135B  0F 85 D0 FE FF FF  jnz  0x931231       ; vsync on -> straight to loop head
//
// Neutralising the flag test and making the second jump unconditional takes the
// "no pacing" path every iteration. The window-should-close check sits *before*
// this block, so the game still exits cleanly.
bool RemoveFrameLimiter17() {
    static const uint8_t kFlagTest[] = {0x84, 0xDB, 0x75, 0x10};
    static const uint8_t kVsyncJnz[] = {0x0F, 0x85};
    if (!Expect(isaac::kLimiterFlagTest, kFlagTest, sizeof kFlagTest, "limiter flag test")) return false;
    if (!Expect(isaac::kLimiterVsyncJnz, kVsyncJnz, sizeof kVsyncJnz, "limiter vsync branch")) return false;

    // The branch goes back to the loop head; its distance (-0x130 on 17/20) is read rather
    // than assumed, so a build whose loop body changed size still patches by signature.
    int32_t rel = 0;
    memcpy(&rel, Addr(isaac::kLimiterVsyncJnz) + 2, sizeof rel);
    if (rel >= 0 || rel < -0x4000) {
        Log("[warn] limiter vsync branch does not jump back to a loop head (rel %d)", rel);
        return false;
    }

    static const uint8_t kNops[] = {0x90, 0x90, 0x90, 0x90};
    if (!Poke(isaac::kLimiterFlagTest, kNops, sizeof kNops)) return false;

    // jmp to the same target: the jmp is one byte shorter than the jnz, so rel32 grows by one.
    uint8_t jmp[6] = {0xE9, 0, 0, 0, 0, 0x90};
    const int32_t jrel = rel + 1;
    memcpy(jmp + 1, &jrel, sizeof jrel);
    return Poke(isaac::kLimiterVsyncJnz, jmp, sizeof jmp);
}

// 1.9.7.12 pacing is a different shape - no vsync flag test in main. After the render the
// loop computes a sleep count (ms until the next 1/60 boundary), sleeps it, then busy-spins
// until enough time has passed:
//   0x90AF88  33 C9              xor ecx,ecx
//   0x90AF8A  85 C0              test eax,eax
//   0x90AF8C  0F 4F C8          cmovg ecx,eax      ; ecx = max(0, sleepTicks)
//   ...       push ecx / call Sleep               ; skipped when ecx==0
//   0x90B015  66 0F 2F C8        comisd xmm1,xmm0
//   0x90B019  77 E5             ja 0x90B000        ; spin back until 1/60 elapsed
//   0x90B01B  E9 ..             jmp loop head
// Free-running = never sleep, never spin. NOP the cmovg so the clamped sleep count stays 0
// (the je below then skips the Sleep block), and NOP the spin's back-branch so control
// falls straight through to the loop head. All timing bookkeeping is left intact.
bool RemoveFrameLimiter12() {
    static const uint8_t kCmovg[] = {0x0F, 0x4F, 0xC8};   // cmovg ecx,eax
    static const uint8_t kSpinJa[] = {0x77, 0xE5};        // ja 0x90B000
    if (!Expect(0x0090AF8C, kCmovg, sizeof kCmovg, "12 limiter sleep-clamp")) return false;
    if (!Expect(0x0090B019, kSpinJa, sizeof kSpinJa, "12 limiter spin branch")) return false;

    static const uint8_t kNop3[] = {0x90, 0x90, 0x90};
    static const uint8_t kNop2[] = {0x90, 0x90};
    if (!Poke(0x0090AF8C, kNop3, sizeof kNop3)) return false;
    return Poke(0x0090B019, kNop2, sizeof kNop2);
}

bool RemoveFrameLimiter() {
    return isaac::g_isRepentogon ? RemoveFrameLimiter12() : RemoveFrameLimiter17();
}

// ------------------------------------------------------- subpixel sprites
// The renderer rounds every sprite's position term to the render-target pixel grid
// before the scroll offset is added:  floor(screen * s + 0.5) / s  with s = the render
// scale. On a 60 Hz cadence that quantisation is invisible - everything steps together.
// Against OUR smoothly scrolling background it is not: any moving entity steps whole RT
// pixels while the world glides past it, which reads as the same shiver the player had.
// The player could be cured by phase-locking the scroll to HIS staircase, but there is
// one scroll and many staircases - for everyone else the rounding itself has to go.
//
// Every rounding site compiles to the same idiom: addss with the shared 0.5 constant,
// a float->double spill (fld/fstp), then a direct call to the CRT floor. The sites are
// found at runtime by that shape - a call to floor preceded by `fstp [esp]`, with the
// 0.5-addss AND a render-scale constant in the preceding bytes. The context matters:
// plain round-to-nearest floor(x+0.5) exists in gameplay code too and must keep
// flooring. Each found call is retargeted to a thunk returning x - 0.5, which together
// with the addss already executed is the exact identity: the quad lands at its true
// sub-pixel position and the GPU rasterises it there. Sprite texel seams already sit at
// non-integer positions in vanilla (the world-to-screen scale is 0.65), so fractional
// placement adds no artifact class that vanilla does not have.
static const double g_snapHalf = 0.5;

constexpr int kMaxSnapSites = 512;   // the scan finds ~193; headroom, never trust exact
uintptr_t g_snapSites[kMaxSnapSites];

__declspec(naked) void SnapIdentityFloor() {
    __asm {
        fld   qword ptr [esp + 4]
        fsub  qword ptr [g_snapHalf]
        ret
    }
}

int InstallSubpixel() {
    const uintptr_t floorVa = reinterpret_cast<uintptr_t>(Addr(isaac::kCrtFloor));
    const uint32_t halfC  = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Addr(isaac::kConstHalfShared)));
    const uint32_t p65C   = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Addr(isaac::kConst065)));
    const uint32_t scaleA = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Addr(isaac::kSnapScaleA)));
    const uint32_t scaleB = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(Addr(isaac::kSnapScaleB)));

    // Sanity before trusting the shape scan at all: both constants must hold their
    // documented values in this build, or the idiom we scan for is not the idiom.
    if (*reinterpret_cast<float*>(Addr(isaac::kConstHalfShared)) != 0.5f ||
        *reinterpret_cast<float*>(Addr(isaac::kConst065)) < 0.649f ||
        *reinterpret_cast<float*>(Addr(isaac::kConst065)) > 0.651f) {
        Log("[subpixel] shared constants do not match - wrong build? not patching");
        return 0;
    }

    // The scan window is .text as the section table describes it, not a constant: the two
    // builds end their code some 0x60000 apart, and a fixed 1.9.7.17 window run over the
    // 1.9.7.12 image spills into .rdata, where an accidental match would mean patching data.
    uintptr_t textBegin = 0, textEnd = 0;
    {
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(g_base);
        auto* nt  = reinterpret_cast<IMAGE_NT_HEADERS32*>(g_base + dos->e_lfanew);
        auto* sec = IMAGE_FIRST_SECTION(nt);
        for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
            if (memcmp(sec->Name, ".text\0\0\0", 8) != 0) continue;
            textBegin = g_base + sec->VirtualAddress;
            textEnd   = textBegin + sec->Misc.VirtualSize;
            break;
        }
    }
    if (!textBegin || textEnd <= textBegin + 0x100 || !Readable(reinterpret_cast<void*>(textBegin), textEnd - textBegin)) {
        Log("[subpixel] no readable .text section in the host image - not patching");
        return 0;
    }
    const uint8_t* text = reinterpret_cast<const uint8_t*>(textBegin);
    const size_t len = textEnd - textBegin;
    int patched = 0;

    for (size_t i = 0x50; i + 5 <= len; ++i) {
        if (text[i] != 0xE8) continue;
        const uintptr_t site = reinterpret_cast<uintptr_t>(text) + i;
        if (site + 5 + *reinterpret_cast<const int32_t*>(text + i + 1) != floorVa) continue;
        // fstp qword [esp] - the float->double argument push every site ends with
        if (memcmp(text + i - 3, "\xDD\x1C\x24", 3) != 0) continue;

        const uint8_t* w = text + i - 0x50;
        bool hasHalf = false, hasRender = false;
        for (int j = 0; j + 8 <= 0x50 && !hasHalf; ++j)   // addss xmm?, [0.5]
            if (w[j] == 0xF3 && w[j + 1] == 0x0F && w[j + 2] == 0x58 &&
                (w[j + 3] & 0xC7) == 0x05 &&
                *reinterpret_cast<const uint32_t*>(w + j + 4) == halfC) hasHalf = true;
        for (int j = 0; j + 4 <= 0x50 && !hasRender; ++j) {
            const uint32_t v = *reinterpret_cast<const uint32_t*>(w + j);
            if (v == p65C || v == scaleA || v == scaleB) hasRender = true;
        }
        if (!hasHalf || !hasRender) continue;
        if (patched < kMaxSnapSites) g_snapSites[patched++] = site;
    }
    if (!patched) return 0;

    // One freeze for all of them, not one per site: Poke's per-call freeze costs
    // milliseconds each, and two hundred of those is a visible startup stall. Same
    // ordering rule as Poke - protection changes strictly outside the freeze.
    DWORD old = 0;
    uint8_t* base = reinterpret_cast<uint8_t*>(textBegin);
    if (!VirtualProtect(base, len, PAGE_EXECUTE_READWRITE, &old)) return 0;
    // Only call operands change here; no thread can be stopped inside one, so no range.
    FreezeOtherThreads(nullptr, 0);
    for (int k = 0; k < patched; ++k) {
        *reinterpret_cast<int32_t*>(g_snapSites[k] + 1) = static_cast<int32_t>(
            reinterpret_cast<uintptr_t>(&SnapIdentityFloor) - (g_snapSites[k] + 5));
    }
    FlushInstructionCache(GetCurrentProcess(), base, len);
    ThawOtherThreads();
    VirtualProtect(base, len, old, &old);
    return patched;
}

// ------------------------------------------------------ stage light rays
// Not everything the engine animates lives in the update. FXLayers::Render, the per-stage
// overlay behind Cathedral's light shafts and the rays some Basement rooms roll, steps
// each ray's phase by its speed on every call, and it is called once per rendered frame.
// Vanilla renders 60 times a second, so that was a 60 Hz glimmer; free-running, it is a
// display-rate one - 2.75x too fast at 165 Hz, which is issue #9. The brightness is
// (sin(phase) + 1) / 2 a few lines earlier in the same loop.
//
// The advance is three self-contained instructions (no rel32, no abs32), the flags are
// clobbered immediately after by the loop's own `add esi,14h`, and xmm0 is dead after the
// store. So they lift cleanly into a stub: on a real frame run them as they were, on an
// intermediate frame skip them. The rays then advance exactly as often as vanilla did.
// The 18 bytes are copied from the live site rather than hardcoded, since the two builds
// differ only in how the SIB byte orders base and index.
bool InstallRayPhaseGate() {
    constexpr size_t kLen = 18;
    uint8_t* site = Addr(isaac::kRayPhaseAdvance);
    if (!Readable(site, kLen + 3)) {
        Log("[FATAL] ray phase advance @ 0x%08X is not mapped - wrong game build?",
            (unsigned)isaac::kRayPhaseAdvance);
        return false;
    }
    // Shape guard: movss xmm0,[b+i+4] / addss xmm0,[b+i+8] / movss [b+i+8],xmm0 with one
    // and the same SIB byte in all three, followed by add esi,14h.
    const uint8_t sib = site[4];
    const bool shape =
        site[0] == 0xF3 && site[1] == 0x0F && site[2] == 0x10 && site[3] == 0x44 && site[5] == 0x04 &&
        site[6] == 0xF3 && site[7] == 0x0F && site[8] == 0x58 && site[9] == 0x44 && site[10] == sib && site[11] == 0x08 &&
        site[12] == 0xF3 && site[13] == 0x0F && site[14] == 0x11 && site[15] == 0x44 && site[16] == sib && site[17] == 0x08 &&
        site[18] == 0x83 && site[19] == 0xC6 && site[20] == 0x14;
    if (!shape) {
        char got[80] = {0};
        for (size_t i = 0; i < kLen + 3; ++i) sprintf(got + strlen(got), "%02X ", site[i]);
        Log("[FATAL] ray phase advance @ 0x%08X: unexpected shape (%s) - wrong game build?",
            (unsigned)isaac::kRayPhaseAdvance, got);
        return false;
    }

    uint8_t* stub = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!stub) return false;
    uint8_t* w = stub;
    // cmp dword ptr [g_luaFrameIntermediate], 0   (83 3D disp32 00)
    *w++ = 0x83; *w++ = 0x3D;
    *reinterpret_cast<uint32_t*>(w) = static_cast<uint32_t>(
        reinterpret_cast<uintptr_t>(&g_luaFrameIntermediate));
    w += 4; *w++ = 0x00;
    // jne skip   (over the 18 bytes of the original advance)
    *w++ = 0x75; *w++ = static_cast<uint8_t>(kLen);
    memcpy(w, site, kLen); w += kLen;
    // skip: jmp back to the add esi,14h
    WriteRel32Jmp(w, site + kLen);

    uint8_t patch[kLen];
    patch[0] = 0xE9;
    *reinterpret_cast<int32_t*>(patch + 1) = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(stub) - (reinterpret_cast<uintptr_t>(site) + 5));
    memset(patch + 5, 0x90, kLen - 5);
    return Poke(isaac::kRayPhaseAdvance, patch, kLen);
}

// ------------------------------------------------ file probe cache
// Profiling a room load shows a steady stream of NtQueryFullAttributesFile - the game
// asking "does this file exist?". With a stack of mods installed it walks every mod's
// folder for every single resource, and almost all of those answers are "no". Each one is
// a full kernel round trip.
//
// We cache the negative answers. Only the negatives, and only for paths under the game's
// own resource and mod folders: save data lives elsewhere and must never be cached, or a
// freshly written save would look missing.
//
// The hook goes in through the import table, so not one byte of game code is modified.
using GetFileAttrExW_t = BOOL(WINAPI*)(LPCWSTR, GET_FILEEX_INFO_LEVELS, LPVOID);
GetFileAttrExW_t g_realGetFileAttrExW = nullptr;

// --- directory cache: the one thing the measurement actually supports ---
//
// Logging the paths showed what is really happening: for every single resource the game
// asks all 14 installed mods whether they override it, under both resources/ and
// resources-dlc3/. That is ~28 probes per resource and virtually every answer is "missing".
//
// Every path is distinct, so caching *files* cannot help - and that is exactly why two
// attempts at it returned 0%. But the directories repeat endlessly: if
// mods/<X>/resources/sfx/ does not exist, then no file beneath it can, and most mods have
// no sfx/ and no resources-dlc3/ at all. One directory probe therefore answers thousands
// of file probes.
// Every table below is unbounded and sits behind one lock. The first version used fixed
// tables that silently dropped entries once full, and a folder that could not be remembered
// was then probed - or listed - again on every file probe beneath it: more kernel calls than
// no cache at all, with a large mod list. GetFileAttributesExW is hooked in every module, so
// any thread can arrive here.
SRWLOCK g_fileLock = SRWLOCK_INIT;
enum DirState : uint8_t { kDirUnknown = 0, kDirMissing = 1, kDirListed = 2, kDirUnlisted = 3 };
std::unordered_map<uint64_t, uint8_t> g_dirs;      // parent folder -> DirState
std::unordered_set<uint64_t> g_knownFiles;         // every name seen in a listed folder

constexpr uint64_t kFnvBasis = 14695981039346656037ull;

// 64-bit FNV-1a, case-folded, '/' read as '\'. 64 bits so that a collision - which would
// report an existing file as missing, a silently absent sprite - is out of reach. Letters
// beyond ASCII are folded too (to upper case, as NTFS compares), or a Cyrillic or accented
// name differing only in case would be missing, where Windows and Wine both find it.
uint64_t HashMoreW(uint64_t h, const wchar_t* s, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        wchar_t c = s[i];
        if (c >= L'A' && c <= L'Z') c += 32;
        else if (c >= 0x80) {
            wchar_t up = c;   // kernel32 only: this DLL loads too early to pull in user32
            if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, &c, 1, &up, 1, nullptr, nullptr, 0) == 1)
                c = up;
        }
        if (c == L'/') c = L'\\';
        h = (h ^ uint64_t(c)) * 1099511628211ull;
    }
    return h;
}

// Length of the parent folder part of a path, 0 if there is none.
size_t ParentLen(const wchar_t* path) {
    const wchar_t* lastSep = nullptr;
    for (const wchar_t* p = path; *p; ++p)
        if (*p == L'\\' || *p == L'/') lastSep = p;
    return lastSep ? size_t(lastSep - path) : 0;
}

uint8_t LookupDir(uint64_t dh) {
    AcquireSRWLockShared(&g_fileLock);
    const auto it = g_dirs.find(dh);
    const uint8_t st = it == g_dirs.end() ? kDirUnknown : it->second;
    ReleaseSRWLockShared(&g_fileLock);
    return st;
}

// One kernel call per folder for the whole session: listing it answers both "does the folder
// exist" and "is this file in it". Resources do not appear while the game runs.
uint8_t LearnDir(const wchar_t* path, size_t len, uint64_t dh) {
    uint8_t st = kDirUnlisted;
    std::vector<uint64_t> names;
    if (len + 3 < MAX_PATH) {
        wchar_t pattern[MAX_PATH];
        memcpy(pattern, path, len * sizeof(wchar_t));
        pattern[len] = L'\\'; pattern[len + 1] = L'*'; pattern[len + 2] = 0;

        InterlockedIncrement(&g_dirListings);
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileExW(pattern, FindExInfoBasic, &fd, FindExSearchNameMatch,
                                    nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (f == INVALID_HANDLE_VALUE) {
            // Either error means nothing can be found under this folder.
            const DWORD e = GetLastError();
            if (e == ERROR_PATH_NOT_FOUND || e == ERROR_FILE_NOT_FOUND) st = kDirMissing;
        } else {
            const uint64_t base = HashMoreW(dh, L"\\", 1);
            st = kDirListed;
            do {
                const wchar_t* n = fd.cFileName;
                if (n[0] == L'.' && (n[1] == 0 || (n[1] == L'.' && n[2] == 0))) continue;
                names.push_back(HashMoreW(base, n, wcslen(n)));
                // Implausibly large: keep asking the kernel, but remember that we gave up.
                if (names.size() > 8192) { st = kDirUnlisted; names.clear(); break; }
            } while (FindNextFileW(f, &fd));
            FindClose(f);
        }
    }
    AcquireSRWLockExclusive(&g_fileLock);
    g_dirs[dh] = st;
    for (uint64_t n : names) g_knownFiles.insert(n);
    ReleaseSRWLockExclusive(&g_fileLock);
    return st;
}

using AccessFn = int(__cdecl*)(const char*, int);
AccessFn g_realAccess = nullptr;

// The game's CRT is a different instance from ours, so assigning our own errno would be
// invisible to it. Poke the one the caller actually reads.
int* (__cdecl* g_gameErrno)() = nullptr;

void SetGameErrnoNoEnt() {
    if (g_gameErrno) {
        if (int* e = g_gameErrno()) *e = ENOENT;
    }
}

bool CacheableW(const wchar_t* p);
BOOL WINAPI HookedGetFileAttrExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID out);

// _access is answered by the same cache as GetFileAttributesExW below. It used to keep a
// table of its own, which by its own measurement never hit: every path is asked once, and
// only the folder cache can answer that. Write-access checks still go to the kernel.
int __cdecl HookedAccess(const char* path, int mode) {
    if (!path || (mode & 2)) return g_realAccess(path, mode);
    wchar_t wide[MAX_PATH];
    if (!MultiByteToWideChar(CP_ACP, 0, path, -1, wide, MAX_PATH) || !CacheableW(wide))
        return g_realAccess(path, mode);
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (HookedGetFileAttrExW(wide, GetFileExInfoStandard, &d)) return 0;
    SetGameErrnoNoEnt();
    return -1;
}

// Calls f(slot) for every import of funcName in the module at base, from dllName only, or
// from any DLL when dllName is null. Every import-table walk in this file goes through here.
template <typename F>
void ForEachImport(uintptr_t base, const char* dllName, const char* funcName, F f) {
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return;
    for (auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
         desc->Name; ++desc) {
        if (dllName && _stricmp(reinterpret_cast<const char*>(base + desc->Name), dllName) != 0)
            continue;
        auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA32*>(
            base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* iat = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + desc->FirstThunk);
        for (; thunk->u1.AddressOfData; ++thunk, ++iat) {
            if (thunk->u1.Ordinal & IMAGE_ORDINAL_FLAG32) continue;
            auto* byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + thunk->u1.AddressOfData);
            if (strcmp(byName->Name, funcName) == 0) f(iat);
        }
    }
}

IMAGE_THUNK_DATA32* FirstImport(uintptr_t base, const char* dllName, const char* funcName) {
    IMAGE_THUNK_DATA32* found = nullptr;
    ForEachImport(base, dllName, funcName, [&](IMAGE_THUNK_DATA32* iat) { if (!found) found = iat; });
    return found;
}

bool WriteImport(IMAGE_THUNK_DATA32* iat, void* replacement) {
    DWORD old = 0;
    if (!VirtualProtect(iat, sizeof *iat, PAGE_READWRITE, &old)) return false;
    iat->u1.Function = reinterpret_cast<DWORD>(replacement);
    VirtualProtect(iat, sizeof *iat, old, &old);
    return true;
}

// Read the current value of one import slot without touching it. What sits in the slot
// is the only truth about where a call through it goes: REPENTOGON, for one, rewrites
// the game's whole Lua import table to point at its own Lua 5.4, and resolving the
// "real" function from the original DLL's export table would then hand us a function
// of the wrong Lua runtime.
void* ReadImport(const char* dllName, const char* funcName) {
    IMAGE_THUNK_DATA32* iat = FirstImport(g_base, dllName, funcName);
    return iat ? reinterpret_cast<void*>(iat->u1.Function) : nullptr;
}

// Swap one entry in the game's import table. Returns the original.
void* HookImport(const char* dllName, const char* funcName, void* replacement) {
    IMAGE_THUNK_DATA32* iat = FirstImport(g_base, dllName, funcName);
    if (!iat) return nullptr;
    void* original = reinterpret_cast<void*>(iat->u1.Function);
    return WriteImport(iat, replacement) ? original : nullptr;
}

// The measurement said _access was the wrong door: 76k calls, zero repeats, while
// NtQueryFullAttributesFile sat at 15% of a 290 ms stall. That syscall belongs to
// GetFileAttributesExW, which the C++ standard library uses for "does this path exist" -
// and MSVCP140 imports it, not the exe. So the hook has to go into *every* loaded
// module's import table, not just the game's.

struct AttrEntry {
    BOOL ok;
    WIN32_FILE_ATTRIBUTE_DATA data;
};
std::unordered_map<uint64_t, AttrEntry> g_attrs;   // under g_fileLock

// Resource lookups only: a path with a folder named resources or resources-<something>
// (resources-dlc3) in it, the game's or a mod's. Not the rest of a mod's folder: disable.it
// there is written while the game runs, from the Mods menu. The match is a whole folder
// name below the game folder, so neither a mod called "better resources" nor a library at
// D:\Resources\... drags whole mod folders in. A path ending in a separator names a folder,
// which no listing holds as a file.
wchar_t g_gameDirW[MAX_PATH] = L"";   // with its trailing separator; set by InstallFileCache
size_t g_gameDirLen = 0;

bool IsSepW(wchar_t c) { return c == L'\\' || c == L'/'; }

bool CacheableW(const wchar_t* p) {
    const size_t n = wcslen(p);
    if (n == 0 || IsSepW(p[n - 1])) return false;
    size_t i = 0;
    if (g_gameDirLen && n > g_gameDirLen && _wcsnicmp(p, g_gameDirW, g_gameDirLen) == 0) i = g_gameDirLen;
    for (; i + 9 < n; ++i)
        if ((i == 0 || IsSepW(p[i - 1])) && _wcsnicmp(p + i, L"resources", 9) == 0
            && (IsSepW(p[i + 9]) || p[i + 9] == L'-'))
            return true;
    return false;
}

BOOL WINAPI HookedGetFileAttrExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID out) {
    if (!path || level != GetFileExInfoStandard || !CacheableW(path))
        return g_realGetFileAttrExW(path, level, out);

    const uint64_t h = HashMoreW(kFnvBasis, path, wcslen(path));

    // Folder first: if it does not exist, or was listed without this name, the file is
    // missing and the kernel is never asked.
    if (const size_t plen = ParentLen(path)) {
        const uint64_t dh = HashMoreW(kFnvBasis, path, plen);
        uint8_t st = LookupDir(dh);
        if (st == kDirUnknown) st = LearnDir(path, plen, dh);
        if (st == kDirMissing) {
            InterlockedIncrement(&g_dirShortcuts);
            InterlockedIncrement(&g_probeHits);
            SetLastError(ERROR_PATH_NOT_FOUND);
            return FALSE;
        }
        if (st == kDirListed) {
            AcquireSRWLockShared(&g_fileLock);
            const bool listed = g_knownFiles.count(h) != 0;
            ReleaseSRWLockShared(&g_fileLock);
            if (!listed) {
                InterlockedIncrement(&g_listShortcuts);
                InterlockedIncrement(&g_probeHits);
                SetLastError(ERROR_FILE_NOT_FOUND);
                return FALSE;
            }
        }
    }

    AcquireSRWLockShared(&g_fileLock);
    const auto it = g_attrs.find(h);
    const bool cached = it != g_attrs.end();
    const AttrEntry e = cached ? it->second : AttrEntry{};
    ReleaseSRWLockShared(&g_fileLock);
    if (cached) {
        InterlockedIncrement(&g_probeHits);
        if (!e.ok) { SetLastError(ERROR_FILE_NOT_FOUND); return FALSE; }
        *static_cast<WIN32_FILE_ATTRIBUTE_DATA*>(out) = e.data;
        return TRUE;
    }

    const BOOL ok = g_realGetFileAttrExW(path, level, out);
    InterlockedIncrement(&g_probeMisses);
    const LONG n = InterlockedIncrement(&g_probesLogged);
    if (n <= 12)
        Log("[probe#%ld] GetFileAttributesExW \"%S\" -> %s", n, path, ok ? "exists" : "missing");
    // Game resources do not change while the game runs, so both answers are safe to keep.
    AttrEntry fresh = {ok, {}};
    if (ok) fresh.data = *static_cast<WIN32_FILE_ATTRIBUTE_DATA*>(out);
    AcquireSRWLockExclusive(&g_fileLock);
    g_attrs.emplace(h, fresh);
    ReleaseSRWLockExclusive(&g_fileLock);
    return ok;
}

// Patch one import across every module currently loaded in the process.
int HookImportEverywhere(const char* funcName, void* replacement, void** originalOut) {
    int patched = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return 0;
    MODULEENTRY32W me = {sizeof me};
    for (BOOL more = Module32FirstW(snap, &me); more; more = Module32NextW(snap, &me)) {
        auto modBase = reinterpret_cast<uintptr_t>(me.modBaseAddr);
        if (modBase == reinterpret_cast<uintptr_t>(g_self)) continue;   // never ourselves
        __try {
            auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(modBase);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE) continue;
            auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(modBase + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE) continue;
            ForEachImport(modBase, nullptr, funcName, [&](IMAGE_THUNK_DATA32* iat) {
                if (reinterpret_cast<void*>(iat->u1.Function) == replacement) return;
                if (originalOut && !*originalOut)
                    *originalOut = reinterpret_cast<void*>(iat->u1.Function);
                if (WriteImport(iat, replacement)) ++patched;
            });
        } __except (EXCEPTION_EXECUTE_HANDLER) { /* skip malformed module */ }
    }
    CloseHandle(snap);
    return patched;
}

bool InstallFileCache() {
    {
        const DWORD n = GetModuleFileNameW(nullptr, g_gameDirW, MAX_PATH);
        wchar_t* slash = (n && n < MAX_PATH) ? wcsrchr(g_gameDirW, L'\\') : nullptr;
        if (slash) { slash[1] = 0; g_gameDirLen = size_t(slash + 1 - g_gameDirW); }
        else g_gameDirW[0] = 0;
    }
    // Our CRT is a separate instance from the game's, so setting our own errno would be
    // invisible to the caller. Resolve theirs. Every _access caller we know of checks the
    // return value, so this is belt-and-braces rather than load-bearing.
    if (HMODULE crt = GetModuleHandleA("api-ms-win-crt-runtime-l1-1-0.dll"))
        g_gameErrno = reinterpret_cast<int*(__cdecl*)()>(GetProcAddress(crt, "_errno"));
    if (!g_gameErrno)
        if (HMODULE crt = GetModuleHandleA("ucrtbase.dll"))
            g_gameErrno = reinterpret_cast<int*(__cdecl*)()>(GetProcAddress(crt, "_errno"));

    // Resolve the real targets BEFORE redirecting a single import slot. Both hooks call
    // through their g_real* pointer on their very first line, and HookImportEverywhere below
    // walks every loaded module - so the instant its first slot is swapped, any
    // GetFileAttributesExW call anywhere in the process is already entering our hook. Setting
    // the pointer only after that walk left a window the width of the whole module list in
    // which those calls dispatched through a null pointer: an intermittent c0000005 at
    // startup, a jump to address 0, "one launch in ten". (hyaroz's crash, confirmed from a
    // full dump - never the torn instruction the thread-freeze was built for.)
    //
    // Resolve GetFileAttributesExW from KERNELBASE, not kernel32. kernel32's export is a thin
    // stub that jumps through kernel32's OWN import slot for the function, and
    // HookImportEverywhere patches that slot too. Pointing g_real at the kernel32 stub - or at
    // any module's IAT "original", which can equally be that stub - makes our hook call itself
    // forever: ~1 MB of native recursion, a stack-overflow crash the moment a call comes in.
    // KERNELBASE holds the actual implementation; it reaches ntdll directly and never
    // re-enters us. Confirmed from a full dump: g_real was kernel32!GetFileAttributesExW and
    // winmm+0x23b9 appeared ~95x on the faulting stack.
    g_realGetFileAttrExW = reinterpret_cast<GetFileAttrExW_t>(
        GetProcAddress(GetModuleHandleA("kernelbase.dll"), "GetFileAttributesExW"));
    if (!g_realGetFileAttrExW)   // pre-Win8 has the real implementation in kernel32
        g_realGetFileAttrExW = reinterpret_cast<GetFileAttrExW_t>(
            GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetFileAttributesExW"));
    if (HMODULE crt = GetModuleHandleA("ucrtbase.dll"))
        g_realAccess = reinterpret_cast<AccessFn>(GetProcAddress(crt, "_access"));

    // _access from ucrtbase is the real implementation (HookImport only swaps the exe's one
    // slot, never ucrtbase's internals), so its IAT original is safe to keep.
    void* const a = HookImport("api-ms-win-crt-filesystem-l1-1-0.dll", "_access",
                               reinterpret_cast<void*>(&HookedAccess));
    if (a) g_realAccess = reinterpret_cast<AccessFn>(a);

    // Patch every module's slot. We deliberately do NOT adopt its "original" as g_real: that
    // original can be the kernel32 stub above, which routes straight back into this hook.
    const int n = HookImportEverywhere("GetFileAttributesExW",
                                       reinterpret_cast<void*>(&HookedGetFileAttrExW), nullptr);

    Log("file cache: GetFileAttributesExW patched in %d import slots, _access %s", n,
        a ? "hooked" : "not imported by the game");
    return g_realGetFileAttrExW != nullptr;
}

// ----------------------------------------------------------- lua overlay
// Suppressing Lua on intermediate frames keeps mod code at the vanilla cadence, but it
// also means everything mods DRAW exists on one frame in three. At 180 Hz that reads as
// flicker across every mod HUD in the game.
//
// The fix is to stop treating mod graphics as part of the frame and give them a surface
// of their own. On a real frame each Lua dispatch is bracketed: flush whatever the engine
// has queued, bind our own render target, let Lua draw into it, flush again, unbind. At
// the end of every frame — real or intermediate — that surface is composited over the
// finished image. Mod graphics are therefore present on all 180 frames while their Lua
// still runs exactly 60 times a second.
//
// None of this is our own rendering. It is the engine's own post-processing recipe,
// copied from the "Colormod Surface" path in sub_6FBC10, pointed at one more surface.
struct KColor   { float r, g, b, a; int32_t unk; };                       // 0x14
struct SrcQuad  { float tl[2], tr[2], bl[2], br[2]; int32_t space; };     // 0x24
struct DestQuad { float p[8]; KColor c[4]; };                             // 0x70
struct SmartImage { void* image; void* counter; };

using PushRtFn   = void(__cdecl*)();
using PopRtFn    = void(__cdecl*)();
using SetRtFn    = void(__fastcall*)(void* mgr, void* edx, void* target, int screenSized);
using ClearFn    = void(__fastcall*)(void* mgr, void* edx);
using FlushFn    = void(__fastcall*)(void* mgr, void* edx, int one);
using SelShaderFn= void(__stdcall*)(int);
using CreateRtFn = SmartImage*(__stdcall*)(SmartImage*, uint32_t, uint32_t, const char*, KColor*);
using ImgRenderFn= void(__fastcall*)(void* img, void* edx, SrcQuad*, DestQuad*, KColor*);
using ImgFilterFn= void(__fastcall*)(void* img, void* edx, int minF, int magF);

PushRtFn    g_pushRt   = nullptr;
PopRtFn     g_popRt    = nullptr;
SetRtFn     g_setRt    = nullptr;
ClearFn     g_clearRt  = nullptr;
FlushFn     g_flushRt  = nullptr;
CreateRtFn  g_createRt = nullptr;

void*     g_overlay = nullptr;     // the ImageBase* we draw mod output into
SmartImage g_overlayRef = {};      // held for the process lifetime, deliberately never released
uint32_t  g_overlayW = 0, g_overlayH = 0;

inline void* Mgr() { return Addr(isaac::kGraphicsManager); }

// A fault in here is a wrong address or a wrong assumption about engine state, and the
// only useful thing to know is which of the two and where. Naming the faulting
// instruction as a static VA makes it a lookup in the disassembly rather than a guess.
int OverlayFault(const char* where, EXCEPTION_POINTERS* ep) {
    char desc[160] = "(no context)";
    DWORD code = 0;
    if (ep && ep->ExceptionRecord) {
        code = ep->ExceptionRecord->ExceptionCode;
        DescribeAddress(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(
            ep->ExceptionRecord->ExceptionAddress)), desc, sizeof desc);
    }
    Log("[overlay] fault in %s: code 0x%08X at %s - overlay disabled for this session",
        where, code, desc);
    g_overlayFailed = true;
    return EXCEPTION_EXECUTE_HANDLER;
}

// Clear() resets the manager's blend state and picks its own shader. The engine does that
// at every target switch of its own, but we switch in the middle of someone else's frame,
// so we put back exactly what we found.
struct GraphicsState {
    uint32_t blend[5];
    uint32_t shader;
    void Save() {
        memcpy(blend, Addr(isaac::kGraphicsManager + isaac::kMgrBlendState), sizeof blend);
        shader = *reinterpret_cast<uint32_t*>(Addr(isaac::kCurrentShader));
    }
    void Restore() const {
        memcpy(Addr(isaac::kGraphicsManager + isaac::kMgrBlendState), blend, sizeof blend);
        *reinterpret_cast<uint32_t*>(Addr(isaac::kCurrentShader)) = shader;
    }
};

// GPU resources may only be created on the thread that owns the GL context, so every
// caller of this sits on the game thread. Called again after a resolution change, which
// is why it compares against the size it last built for.
bool EnsureOverlay() {
    if (g_overlayFailed || !g_createRt) return false;
    const uint32_t w = *reinterpret_cast<uint32_t*>(Addr(isaac::kScreenWidth));
    const uint32_t h = *reinterpret_cast<uint32_t*>(Addr(isaac::kScreenHeight));
    if (w == 0 || h == 0 || w > 16384 || h > 16384) return false;   // graphics not up yet
    if (g_overlay && w == g_overlayW && h == g_overlayH) return true;
    // Each surface we create stays allocated: the engine holds its reference and we have no
    // way to drop it. A window being dragged passes through hundreds of sizes, so rebuild
    // only once the size has held for half a second; until then the old layer is stretched.
    if (g_overlay) {
        static uint32_t pendW = 0, pendH = 0;
        static double pendSince = 0.0;
        if (w != pendW || h != pendH) { pendW = w; pendH = h; pendSince = Now(); return true; }
        if (Now() - pendSince < 0.5) return true;
    }

    KColor transparent = {0, 0, 0, 0, 0};
    SmartImage created = {};
    g_createRt(&created, w, h, "isaac-highfps Lua overlay", &transparent);
    if (!created.image) {
        Log("[overlay] render target creation failed at %ux%u", w, h);
        return false;
    }
    g_overlayRef = created;
    g_overlay = created.image;

    auto** vt = *reinterpret_cast<void***>(g_overlay);
    reinterpret_cast<ImgFilterFn>(vt[isaac::kVtImageSetFilter])(g_overlay, nullptr, 1, 1);
    *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(g_overlay) + isaac::kImgFilterCacheMin) = 1;
    *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(g_overlay) + isaac::kImgFilterCacheMag) = 1;

    g_overlayW = w; g_overlayH = h;
    Log("[overlay] surface ready: %ux%u at 0x%08X", w, h, (unsigned)(uintptr_t)g_overlay);
    return true;
}

// Binds the overlay for the duration of the mod render pass. The flush on the way in
// matters as much as the one on the way out: batches the engine queued for ITS target must
// be drained before we rebind, or they would land in ours.
//
// Exactly one of these per frame. The first version wrapped every single Lua dispatch,
// which cost the frame rate the whole point of this mod and made the game's own UI
// flicker — a flush forces the engine to emit its queued geometry early, so doing it
// dozens of times a frame both destroys batching and reorders the draws.
class OverlayScope {
public:
    OverlayScope() {
        if (!g_cfg.luaOverlay || g_overlayFailed || !g_inRenderPhase) return;
        if (g_luaFrameIntermediate) return;   // the gate holds Lua back, nothing will draw
        if (GetCurrentThreadId() != g_gameThreadId) return;   // only the GL-owning thread
        __try {
            if (!EnsureOverlay()) return;
            m_state.Save();
            // The one flush that is genuinely required: a batch is drawn into whatever
            // target is bound when it is FLUSHED, not when it was queued, so anything the
            // engine still has pending has to be emitted before we rebind.
            g_flushRt(Mgr(), nullptr, 1);
            g_pushRt();
            g_setRt(Mgr(), nullptr, g_overlay, 1);
            // Wipe last frame's mod output while we are already bound, rather than paying
            // for a second push/bind/pop earlier in the frame just to do this.
            g_clearRt(Mgr(), nullptr);
            // Clear() left its own blend state and shader behind. Mods draw next, and text
            // does not set a blend of its own, so without this it replaced the menu
            // background under each glyph instead of blending onto it (see-through text).
            m_state.Restore();
            m_active = true;
            InterlockedIncrement(&g_overlayScopes);
        } __except (OverlayFault("bind", GetExceptionInformation())) {}
    }
    ~OverlayScope() {
        if (!m_active) return;
        __try {
            g_flushRt(Mgr(), nullptr, 1);
            g_popRt();
            m_state.Restore();
        } __except (OverlayFault("unbind", GetExceptionInformation())) {}
    }
    OverlayScope(const OverlayScope&) = delete;
    OverlayScope& operator=(const OverlayScope&) = delete;
private:
    GraphicsState m_state = {};
    bool m_active = false;
};

// The surface has to exist before the gate is allowed to hold Lua back, and creating it
// is only legal on the thread that owns the GL context. Doing it here, once per real
// frame from the game thread, keeps that guarantee without any work in the steady state.
void PrepareOverlay() {
    if (!g_cfg.luaOverlay || g_overlayFailed || g_overlay) return;
    __try {
        EnsureOverlay();
    } __except (OverlayFault("create", GetExceptionInformation())) {}
}

// Composite the mod layer onto whatever the engine currently has bound. Same call the
// engine uses to put its own Colormod surface on the screen: a 0..1 source quad, a
// full-screen destination, and the blend state it uses for its own composites.
void BlitOverlay() {
    if (!g_overlay) return;
    const float w = *reinterpret_cast<float*>(Addr(isaac::kOrthoWidth));
    const float h = *reinterpret_cast<float*>(Addr(isaac::kOrthoHeight));
    if (!(w > 0.0f) || !(h > 0.0f)) return;

    SrcQuad src = {{0, 0}, {1, 0}, {0, 1}, {1, 1}, 0};
    KColor white = {1, 1, 1, 1, 0};
    DestQuad dst = {};
    dst.p[0] = 0; dst.p[1] = 0;   // top left
    dst.p[2] = w; dst.p[3] = 0;   // top right
    dst.p[4] = 0; dst.p[5] = h;   // bottom left
    dst.p[6] = w; dst.p[7] = h;   // bottom right
    for (int i = 0; i < 4; ++i) dst.c[i] = white;

    // No flush around this one. A state change does not reach back into batches that are
    // already queued — the engine starts a new batch when the state differs — so our quad
    // simply joins the stream and goes out with everything else at the engine's own flush,
    // while the target it belongs to is still bound.
    GraphicsState st; st.Save();
    auto* blend = reinterpret_cast<uint32_t*>(Addr(isaac::kGraphicsManager + isaac::kMgrBlendState));
    blend[0] = 0;
    blend[1] = (*reinterpret_cast<uint32_t*>(Addr(isaac::kGWindowFlags)) & 4) ? 1u : 6u;
    blend[2] = 7;
    blend[3] = 1;
    blend[4] = 7;

    // Once, so the geometry is on record rather than assumed: if the quad we draw is not
    // the size of the target it lands in, the mod layer is scaled or clipped and no amount
    // of staring at the composite logic will show it.
    static bool logged = false;
    if (!logged) {
        logged = true;
        Log("[overlay] first composite: layer %ux%u, quad %.0fx%.0f, target 0x%08X",
            g_overlayW, g_overlayH, w, h,
            *reinterpret_cast<uint32_t*>(Addr(isaac::kGraphicsManager + isaac::kMgrCurRenderTgt)));
    }

    auto** vt = *reinterpret_cast<void***>(g_overlay);
    reinterpret_cast<ImgRenderFn>(vt[isaac::kVtImageRender])(g_overlay, nullptr, &src, &dst, &white);
    st.Restore();
    InterlockedIncrement(&g_overlayBlits);
}

// The composite point.
//
// The first attempt did this at SwapBuffers and faulted on the very first frame: by then
// the engine has finished with the frame's render batches, so a fresh draw has nothing to
// attach to. LuaEngine::PostRender is the opposite — it is the moment the engine hands the
// finished world to mods precisely so they can draw on it. Drawing here cannot be
// ill-timed, and it inherits the z-order mod graphics have always had, colormod included.
//
// On a real frame the Lua inside draws into our layer (the gate is open, so OverlayScope
// redirects it); on an intermediate frame the gate swallows it and the layer still holds
// what the last real frame produced. Either way the same composite follows, so mod
// graphics are on all 180 frames while their Lua ran 60 times.
using LuaPostRenderFn = int(__cdecl*)();
LuaPostRenderFn g_luaPostRenderTramp = nullptr;

void CompositeOverlay() {
    if (!g_cfg.luaOverlay || g_overlayFailed || !g_overlay) return;
    __try {
        BlitOverlay();
    } __except (OverlayFault("composite", GetExceptionInformation())) {}
}

int __cdecl HookedLuaPostRender() {
    int result;
    {
        OverlayScope draws;                 // inactive on intermediate frames
        g_inModRenderPass = 1;              // the gate only bites inside this pass
        result = g_luaPostRenderTramp();
        g_inModRenderPass = 0;
    }
    CompositeOverlay();
    return result;
}

bool InstallOverlay() {
    // We call these rather than patch them, but calling the wrong address is worse than
    // patching it, so each one has to identify itself first. Only the leading bytes are
    // compared: anything further in tends to be an absolute address the loader rebases.
    const bool b19 = isaac::g_build == isaac::kBuild_1_9_7_19 ||
                     isaac::g_build == isaac::kBuild_1_9_7_20 ||
                     isaac::g_build == isaac::kBuild_1_9_7_22 ||
                     isaac::g_build == isaac::kBuild_Signature;

    static const uint8_t kPush17[]  = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08};
    static const uint8_t kPush19[]  = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC, 0x08};
    static const uint8_t kPop[]     = {0x51, 0x83, 0x3D};
    static const uint8_t kSetRt17[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x56};
    static const uint8_t kSetRt19[] = {0x55, 0x8B, 0xEC, 0x56, 0x8B, 0xF1, 0x57,
                                       0x8B, 0x7D, 0x08, 0x89, 0x7E, 0x68};
    // `cmp dword [esi+68h], 0` — also proves currentRenderTarget still sits at +0x68.
    static const uint8_t kClear17[] = {0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x68, 0x00, 0x74};
    static const uint8_t kClear19[] = {0x56, 0x8B, 0xF1, 0x51, 0xC7, 0x46, 0x20, 0x00};
    static const uint8_t kFlush[]   = {0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08, 0x83, 0xE4};
    static const uint8_t kCreate[]  = {0x55, 0x8B, 0xEC, 0x6A, 0xFF};

    const uint8_t* push  = b19 ? kPush19  : kPush17;
    const uint8_t* setRt = b19 ? kSetRt19 : kSetRt17;
    const uint8_t* clear = b19 ? kClear19 : kClear17;
    const size_t pushLen  = b19 ? sizeof kPush19  : sizeof kPush17;
    const size_t setRtLen = b19 ? sizeof kSetRt19 : sizeof kSetRt17;
    const size_t clearLen = b19 ? sizeof kClear19 : sizeof kClear17;

    if (!Expect(isaac::kPushRenderTarget, push,   pushLen,       "PushRenderTarget")  ||
        !Expect(isaac::kPopRenderTarget,  kPop,   sizeof kPop,   "PopRenderTarget")   ||
        !Expect(isaac::kSetRenderTarget,  setRt,  setRtLen,      "SetRenderTarget")   ||
        !Expect(isaac::kClearTarget,      clear,  clearLen,      "ClearRenderTarget") ||
        !Expect(isaac::kFlushBatches,     kFlush, sizeof kFlush, "FlushRenderBatches")||
        !Expect(isaac::kCreateRenderTgt,  kCreate,sizeof kCreate,"CreateRenderTarget"))
        return false;

    g_pushRt   = reinterpret_cast<PushRtFn  >(Addr(isaac::kPushRenderTarget));
    g_popRt    = reinterpret_cast<PopRtFn   >(Addr(isaac::kPopRenderTarget));
    g_setRt    = reinterpret_cast<SetRtFn   >(Addr(isaac::kSetRenderTarget));
    g_clearRt  = reinterpret_cast<ClearFn   >(Addr(isaac::kClearTarget));
    g_flushRt  = reinterpret_cast<FlushFn   >(Addr(isaac::kFlushBatches));
    g_createRt = reinterpret_cast<CreateRtFn>(Addr(isaac::kCreateRenderTgt));

    // Detour LuaEngine::PostRender for the composite. Its prologue is push ebp / mov ebp,
    // esp / push -1, which is exactly five bytes and ends on an instruction boundary.
    static const uint8_t kPostRender[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF};
    if (!Expect(isaac::kLuaPostRender, kPostRender, sizeof kPostRender, "LuaEngine::PostRender"))
        return false;

    uint8_t* site = Addr(isaac::kLuaPostRender);
    auto* tramp = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return false;
    memcpy(tramp, site, sizeof kPostRender);
    WriteRel32Jmp(tramp + sizeof kPostRender, site + sizeof kPostRender);
    g_luaPostRenderTramp = reinterpret_cast<LuaPostRenderFn>(tramp);

    uint8_t patch[5] = {0xE9};
    *reinterpret_cast<int32_t*>(patch + 1) = static_cast<int32_t>(
        reinterpret_cast<uintptr_t>(&HookedLuaPostRender) - (reinterpret_cast<uintptr_t>(site) + 5));
    return Poke(isaac::kLuaPostRender, patch, sizeof patch);
}

// -------------------------------------------------------------- lua gate
// Vanilla fires every Lua render callback once per 60 Hz frame. Our free-running loop
// renders three times as often, which without this gate fires MC_POST_RENDER and friends
// three times as often too — tripling every installed mod's Lua render cost, and silently
// breaking mods that keep frame counters or game logic inside render callbacks (a common
// workaround, since render callbacks were long the only per-frame hook available).
//
// Every engine->Lua dispatch — all 51 call sites of the callback surface — funnels
// through two imports: lua_pcallk and lua_callk. On intermediate frames we emulate the
// call instead of making it: drop the callee and its arguments from the Lua stack, push
// the requested number of nils, report LUA_OK. To the caller that is indistinguishable
// from "no mod registered anything", a case every call site already handles. Real frames
// pass through untouched. Mod Lua therefore runs exactly 60 times per second, in vanilla
// order, against vanilla game state — the invariant is restored, not worked around.
//
// What mods DRAW inside those callbacks exists only on real frames; the overlay layer (see
// EnsureOverlay) keeps it on screen in between. LuaVanillaCadence=0 runs Lua on every
// frame instead: triple Lua cost, and render-callback logic runs fast again.
//
// Not covered: lua_resume (coroutines). The engine's callback dispatch does not use it.
using LuaGettopFn  = int (__cdecl*)(void*);
using LuaSettopFn  = void(__cdecl*)(void*, int);
using LuaPushnilFn = void(__cdecl*)(void*);
using LuaPushIntFn = void(__cdecl*)(void*, long long);
using LuaPushStrFn = const char*(__cdecl*)(void*, const char*);
using LuaSetGlobalFn = void(__cdecl*)(void*, const char*);
using LuaPushBoolFn = void(__cdecl*)(void*, int);
using LuaToBoolFn   = int (__cdecl*)(void*, int);
using LuaLoadStrFn  = int (__cdecl*)(void*, const char*);   // luaL_loadstring
using LuaToLStringFn = const char*(__cdecl*)(void*, int, size_t*);
using LuaGetGlobalFn = int (__cdecl*)(void*, const char*);
using LuaPcallkFn  = int (__cdecl*)(void*, int, int, int, intptr_t, void*);
using LuaCallkFn   = void(__cdecl*)(void*, int, int, intptr_t, void*);

LuaGettopFn  g_luaGettop  = nullptr;
LuaSettopFn  g_luaSettop  = nullptr;
LuaPushnilFn g_luaPushnil = nullptr;
LuaPushIntFn g_luaPushInt = nullptr;
LuaPushStrFn g_luaPushStr = nullptr;
LuaSetGlobalFn g_luaSetGlobal = nullptr;
LuaPushBoolFn g_luaPushBool = nullptr;
LuaToBoolFn   g_luaToBool   = nullptr;
LuaLoadStrFn  g_luaLoadStr  = nullptr;
LuaToLStringFn g_luaToLString = nullptr;
LuaGetGlobalFn g_luaGetGlobal = nullptr;
using LuaRawGetIFn   = int (__cdecl*)(void*, int, long long);
using LuaRawGetFn    = int (__cdecl*)(void*, int);
using LuaRawSetFn    = void(__cdecl*)(void*, int);
using LuaPushValueFn = void(__cdecl*)(void*, int);
LuaRawGetIFn   g_luaRawGetI   = nullptr;
LuaRawGetFn    g_luaRawGet    = nullptr;
LuaRawSetFn    g_luaRawSet    = nullptr;
LuaPushValueFn g_luaPushValue = nullptr;
LuaPcallkFn  g_realPcallk = nullptr;
LuaCallkFn   g_realCallk  = nullptr;

// Our globals are read and written raw, past any metatable on _G. A mod that makes _G
// "strict" (an error for unknown globals) would otherwise raise from inside our hook,
// outside any pcall: a Lua panic. LUA_REGISTRYINDEX and LUA_RIDX_GLOBALS are the same in
// the game's 5.3 and REPENTOGON's 5.4. Without the raw functions we fall back to the plain
// ones, as before.
constexpr int kLuaRegistryIndex = -1001000;
constexpr long long kLuaRidxGlobals = 2;

// REPENTOGON 2.x ("Project Babylon") swaps the game's Lua for LuaJIT, built under the same
// file name, with the Lua 5.1 stack ABI: no registry slot for the globals (they live at the
// pseudo-index LUA_GLOBALSINDEX) and lua_rawget returns nothing. Using the 5.3 slot there
// would read a bogus "globals table" and fault, so that runtime gets its own path.
// shortcut: detected by the luaJIT_setmode export; checked against Babylon CI build f095e3b.
using LuaTypeFn = int(__cdecl*)(void*, int);
LuaTypeFn g_luaType = nullptr;
bool g_luaJit = false;
// REPENTOGON's LuaJIT fork renumbers the pseudo-indices to match what the game was built
// against (REGISTRYINDEX -1001000), so GLOBALSINDEX is -1002001, not stock LuaJIT's -10002.
constexpr int kLuaGlobalsIndex51 = -1002001;

// Diagnostic for the LuaJIT path: on an access violation, log where it happened and which
// modules the words on the stack point into, so the faulting call chain can be read from the log.
static void LogAddr(const char* tag, DWORD_PTR a) {
    HMODULE m = nullptr;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m) && m) {
        GetModuleFileNameA(m, name, MAX_PATH);
        const char* b = strrchr(name, '\\');
        Log("[crash] %s %s+0x%X", tag, b ? b + 1 : name, (unsigned)(a - (DWORD_PTR)m));
    }
}
static LONG CALLBACK CrashProbe(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    Log("[crash] access violation at %p, address touched %p", e->ExceptionRecord->ExceptionAddress,
        (void*)e->ExceptionRecord->ExceptionInformation[1]);
    LogAddr("eip", (DWORD_PTR)e->ExceptionRecord->ExceptionAddress);
    const DWORD_PTR* sp = reinterpret_cast<const DWORD_PTR*>(e->ContextRecord->Esp);
    for (int i = 0, shown = 0; i < 96 && shown < 14; ++i) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(sp + i, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) break;
        MEMORY_BASIC_INFORMATION cm;
        if (VirtualQuery((void*)sp[i], &cm, sizeof cm) && cm.State == MEM_COMMIT &&
            (cm.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) {
            LogAddr("stack", sp[i]); ++shown;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

bool RawGlobals() {
    if (g_luaJit) return g_luaType && g_luaRawGet && g_luaRawSet && g_luaPushValue && g_luaPushStr;
    return g_luaRawGetI && g_luaRawGet && g_luaRawSet && g_luaPushValue && g_luaPushStr;
}

// Pushes the global's value (in raw mode with the globals table under it) and returns its
// type. Callers restore the stack top afterwards, as they always did.
int GetGlobal(void* L, const char* name) {
    if (!RawGlobals()) return g_luaGetGlobal ? g_luaGetGlobal(L, name) : 0;   // 0: nil
    if (g_luaJit) {
        g_luaPushStr(L, name);
        g_luaRawGet(L, kLuaGlobalsIndex51);
        return g_luaType(L, -1);
    }
    g_luaRawGetI(L, kLuaRegistryIndex, kLuaRidxGlobals);
    g_luaPushStr(L, name);
    return g_luaRawGet(L, -2);
}

// Pops the value on top of the stack into the global, like lua_setglobal.
void SetGlobal(void* L, const char* name) {
    if (!RawGlobals()) {
        if (g_luaSetGlobal) g_luaSetGlobal(L, name); else g_luaSettop(L, -2);
        return;
    }
    if (g_luaJit) {
        g_luaPushStr(L, name);                                  // v k
        g_luaPushValue(L, -2);                                  // v k v
        g_luaRawSet(L, kLuaGlobalsIndex51);                     // v
        g_luaSettop(L, -2);                                     // -
        return;
    }
    g_luaRawGetI(L, kLuaRegistryIndex, kLuaRidxGlobals);   // v G
    g_luaPushStr(L, name);                                  // v G k
    g_luaPushValue(L, -3);                                  // v G k v
    g_luaRawSet(L, -3);                                     // v G
    g_luaSettop(L, -3);                                     // -
}

// Lua runs on the game thread only; anything else calling in (there should be nothing)
// passes through untouched rather than getting its stack rearranged mid-flight.
//
// Only the mod render pass is held back, not every callback in the frame. That pass is
// where the expensive HUD work lives (item descriptions, stat trackers) and where mods
// have historically parked logic for want of a better hook, so it is the one that has to
// keep the vanilla 60 Hz — and it is the one whose output we can composite.
//
// The per-entity render callbacks are deliberately left alone. They are cheap, they draw
// relative to an entity whose position we are already interpolating, and letting them run
// per frame means they track that movement instead of being pinned to 60 Hz. Bracketing
// them was the first attempt and it cost more than it bought: they are interleaved with
// the engine's own geometry, so redirecting them means flushing the batch queue dozens of
// times a frame, which took the frame rate down with it.
// Holding the pass back is only ever correct while the layer that carries its output is
// actually live. If the overlay is off or has faulted, letting Lua run on every frame
// costs performance but shows the right picture, and that is the better failure.
bool SuppressLuaNow() {
    return g_cfg.luaVanillaCadence && g_luaFrameIntermediate && g_inModRenderPass &&
           g_cfg.luaOverlay && !g_overlayFailed && g_overlay != nullptr &&
           GetCurrentThreadId() == g_gameThreadId;
}

// Balance the stack exactly like a successful call that returned nothing: the callee
// and its nargs arguments come off, nresults nils go on. LUA_MULTRET (-1) callers
// accept zero results as-is, so the loop simply does not run for them.
void EmulateLuaCall(void* L, int nargs, int nresults) {
    g_luaSettop(L, g_luaGettop(L) - nargs - 1);
    for (int i = 0; i < nresults; ++i) g_luaPushnil(L);
    InterlockedIncrement(&g_luaSuppressed);
}

// Announce ourselves inside the Lua VM.
//
// The Workshop companion used to detect us by counting MC_POST_RENDER: more than 60 a
// second meant the native part was live. The gate above deliberately ends that — the
// callback is pinned to 60 now — so counting frames would report "not installed" on a
// perfectly working install. Two globals replace it, and they also let the companion show
// the real frame rate, which it can no longer measure for the same reason.
//
// Both are set from inside a dispatch, where a valid lua_State is in hand. Each push is
// balanced by the setglobal that pops it, so the stack the engine is mid-call on is
// untouched. Keyed on the state pointer, so a reloaded VM gets them again.
// 3: HIGH_FPS_INTERMEDIATE + the input edge gate
// 4: player settings through HIGH_FPS_SET / HIGH_FPS_SETTINGS; the fps counter is the menu's
constexpr long long kNativeApiVersion = 4;

enum : LONG { kStatusStarting = 0, kStatusActive = 1, kStatusUnsupported = 2 };
volatile LONG g_status = kStatusStarting;
LONG g_publishedStatus = -1;

const char* StatusText(LONG s) {
    return s == kStatusActive ? "active" : s == kStatusUnsupported ? "unsupported" : "starting";
}

void* g_lastLuaState = nullptr;
double g_presenceCheckedAt = 0.0;
LONG g_publishedRate = 0;
LONG g_publishedIntermediate = -1;

// ---- settings bridge ----------------------------------------------------------------
// The in-game menu (the Workshop item) talks to the DLL through these globals:
//   HIGH_FPS_SETTINGS  ours: "MaxFps=280;Vrr=1;ShowFps=0;LuaOverlay=1;LuaOverlayNow=1;
//                      UpdateNotice=1": the stored player settings, one key for each one
//                      this DLL knows, and LuaOverlayNow: the LuaOverlay setting this
//                      session started with, so the menu can tell a pending change
//                      (REPENTOGON or a fault may still keep the overlay off)
//   HIGH_FPS_SET       the menu's: "Key=Value;" pairs. Applied, saved, set back to nil.
//   HIGH_FPS_MAXFPS    any mod's temporary cap (the menu sets 60 while a menu is open).
//                      Not saved; nil = the player's limit. VRR applies on top.
//   HIGH_FPS_MAXFPS_APPLIED  ours: the cap in force.
// Polled about once per 60 Hz frame, so a menu that drops the cap has it before the first
// key press there. A handful of table lookups, so cheap. The stack is restored as found.
constexpr int LUA_TNIL_ = 0, LUA_TNUMBER_ = 3, LUA_TSTRING_ = 4;
constexpr double kSettingsPollSeconds = 1.0 / 60.0;
double g_settingsCheckedAt = 0.0;
LONG g_publishedMaxFps = -1;
bool g_settingsDirty = true;

// Unknown keys and values that are not numbers are ignored.
void ApplySettingsRequest(const char* req) {
    for (const char* p = req; *p;) {
        const char* end = strchr(p, ';');
        if (!end) end = p + strlen(p);
        const char* eq = static_cast<const char*>(memchr(p, '=', size_t(end - p)));
        char key[32];
        const size_t kl = eq ? size_t(eq - p) : 0;
        if (kl > 0 && kl < sizeof key) {
            memcpy(key, p, kl);
            key[kl] = 0;
            char* numEnd = nullptr;
            const long v = strtol(eq + 1, &numEnd, 10);
            if (numEnd == eq + 1) {
                Log("[lua] HIGH_FPS_SET: %s has no number, ignored", key);
            } else if (!strcmp(key, "MaxFps")) {
                g_cfg.limit = ClampFps(v);
                SaveSetting("MaxFps", g_cfg.limit);
            } else if (!strcmp(key, "Vrr")) {
                g_cfg.vrr = v != 0;
                SaveSetting("Vrr", g_cfg.vrr);
            } else if (!strcmp(key, "ShowFps")) {
                g_cfg.showFps = v != 0;
                SaveSetting("ShowFps", g_cfg.showFps);
            } else if (!strcmp(key, "UpdateNotice")) {
                g_cfg.updateNotice = v != 0;
                SaveSetting("UpdateNotice", g_cfg.updateNotice);
            } else if (!strcmp(key, "LuaOverlay")) {
                g_cfg.savedLuaOverlay = v != 0;
                SaveSetting("LuaOverlay", g_cfg.savedLuaOverlay);
            } else {
                Log("[lua] HIGH_FPS_SET: unknown setting %s, ignored", key);
            }
        }
        p = *end ? end + 1 : end;
    }
    Log("[lua] settings changed in the menu: %s", req);
    g_settingsDirty = true;
}

void PollSettings(void* L) {
    if (!g_luaToLString || !g_luaGettop || !g_luaSettop || !g_luaPushnil) return;
    if (!RawGlobals() && !g_luaGetGlobal) return;
    const double now = Now();
    if (now - g_settingsCheckedAt < kSettingsPollSeconds && g_publishedMaxFps >= 0) return;
    g_settingsCheckedAt = now;

    const int top = g_luaGettop(L);
    if (GetGlobal(L, "HIGH_FPS_SET") == LUA_TSTRING_) {
        char req[256] = "";
        if (const char* s = g_luaToLString(L, -1, nullptr)) strncpy(req, s, sizeof req - 1);
        g_luaSettop(L, top);
        ApplySettingsRequest(req);
        g_luaPushnil(L);
        SetGlobal(L, "HIGH_FPS_SET");
    }
    g_luaSettop(L, top);

    int limit = g_cfg.limit;
    bool overridden = false;
    const int type = GetGlobal(L, "HIGH_FPS_MAXFPS");
    if (type == LUA_TNUMBER_ || type == LUA_TSTRING_) {
        // lua_tolstring converts the pushed copy only; the global itself is untouched.
        if (const char* s = g_luaToLString(L, -1, nullptr)) {
            char* end = nullptr;
            const double d = strtod(s, &end);
            if (end != s && d == d) {   // d == d: not NaN
                limit = d >= kMaxFps ? kMaxFps : ClampFps(d <= 0 ? 0 : long(d));
                overridden = true;
            }
        }
    }
    g_luaSettop(L, top);

    const int cap = CapFor(limit);
    if (cap != g_cfg.maxFps) {
        Log("[lua] frame cap %d -> %d (%s)", g_cfg.maxFps, cap,
            overridden ? "HIGH_FPS_MAXFPS" : "player setting");
        g_cfg.maxFps = cap;
    }
    if (cap != g_publishedMaxFps) {
        g_publishedMaxFps = cap;
        g_luaPushInt(L, static_cast<long long>(cap));
        SetGlobal(L, "HIGH_FPS_MAXFPS_APPLIED");
    }
    if (g_settingsDirty && g_luaPushStr) {
        g_settingsDirty = false;
        char text[128];
        _snprintf(text, sizeof text,
                  "MaxFps=%d;Vrr=%d;ShowFps=%d;LuaOverlay=%d;LuaOverlayNow=%d;UpdateNotice=%d",
                  g_cfg.limit, int(g_cfg.vrr), int(g_cfg.showFps), int(g_cfg.savedLuaOverlay),
                  int(g_cfg.startLuaOverlay), int(g_cfg.updateNotice));
        text[sizeof text - 1] = 0;
        g_luaPushStr(L, text);
        SetGlobal(L, "HIGH_FPS_SETTINGS");
    }
}

// ---- input edge gate ----------------------------------------------------------------
// The engine polls input once per 60 Hz frame, in the pre-step our wrapper hook replays
// on real frames only. "Triggered" is an edge in that poll: true from the poll that saw
// the key go down until the next poll. Vanilla renders exactly once per poll, so a mod
// asking Input.IsActionTriggered from a render callback sees each press exactly once.
// Our intermediate frames render two or three more times per poll with the edge still
// standing, so the same press is reported two or three times - which is precisely Mod
// Config Menu's cursor skipping several entries per key press (issue #10). MCM, like a
// great many mods, navigates from MC_POST_RENDER.
//
// On 1.9.7.17 the cadence gate hides this for the mod render pass by not running it on
// intermediate frames at all. It does not hide it for the per-entity render callbacks,
// which run every frame by design, and on the 1.9.7.12 build the gate is idle because the
// overlay it depends on is not ported, so there MC_POST_RENDER itself sees the repeats.
//
// The fix restores the vanilla semantic directly: on an intermediate frame no poll has
// happened since the edge was already reported, so the edge is not reported again. The
// two edge functions are wrapped inside the VM, from the same dispatch that publishes
// the presence globals, and consult a per-frame global we keep current. Held state
// (IsActionPressed / IsButtonPressed) is left exactly as it is: "is the key down right
// now" is as true on an intermediate frame as on a real one, and hold-to-show mods draw
// from it on every frame. The one thing this does not restore is the pace of hold-repeat
// counters that count render frames (MCM's auto-scroll after 20 frames held), which on
// 1.9.7.12 still run at the display rate until the overlay is ported there.
//
// Wrapping in Lua rather than detouring InputManager::IsActionTriggered keeps it build-
// independent and lets REPENTOGON keep whatever it does to the Input table: a wrapper
// installed into the table works however the underlying function is implemented. A mod
// that cached Input.IsActionTriggered into a local before our first dispatch bypasses the
// wrapper and simply keeps today's behaviour.
const char kInputEdgeGateChunk[] =
    "local I = rawget(_G, 'Input')\n"
    "if type(I) ~= 'table' then return false end\n"
    "if rawget(I, '__HIGHFPS_EDGE_GATE') then return true end\n"
    "local at, bt = rawget(I, 'IsActionTriggered'), rawget(I, 'IsButtonTriggered')\n"
    "if type(at) ~= 'function' or type(bt) ~= 'function' then return false end\n"
    "rawset(I, '__HIGHFPS_EDGE_GATE', true)\n"
    "rawset(I, 'IsActionTriggered', function(...)\n"
    "  if HIGH_FPS_INTERMEDIATE then return false end\n"
    "  return at(...)\n"
    "end)\n"
    "rawset(I, 'IsButtonTriggered', function(...)\n"
    "  if HIGH_FPS_INTERMEDIATE then return false end\n"
    "  return bt(...)\n"
    "end)\n"
    "return true\n";

struct LuaSetup {
    const char* what;
    const char* chunk;
    bool installed = false;
    bool errorLogged = false;
    int  tries = 0;
    void Reset() { installed = false; errorLogged = false; tries = 0; }
};
constexpr int kLuaSetupMaxTries = 2000;

LuaSetup g_inputGate  = {"input edge gate", kInputEdgeGateChunk};

// Runs the chunk above in the state. The stack is restored to exactly what the engine
// left on it, whatever happens: the engine is mid-call, with its callee and arguments
// already pushed, and anything we leave behind would be taken for one of them.
bool RunLuaSetup(void* L, LuaSetup& s) {
    ++s.tries;
    const int top = g_luaGettop(L);
    bool ok = false;
    if (g_luaLoadStr(L, s.chunk) == 0 &&                         // chunk compiled
        g_realPcallk(L, 0, 1, 0, 0, nullptr) == 0)               // ...and ran
        ok = g_luaToBool(L, -1) != 0;                            // Input existed, wrapped
    else if (!s.errorLogged) {
        s.errorLogged = true;
        const char* why = g_luaToLString ? g_luaToLString(L, -1, nullptr) : nullptr;
        Log("[note] %s chunk could not run yet (%s) - retrying on later dispatches",
            s.what, why ? why : "no error text");
    }
    g_luaSettop(L, top);
    s.installed = ok;
    return ok;
}

void InstallInputEdgeGate(void* L) {
    if (RunLuaSetup(L, g_inputGate))
        Log("[lua] input edge gate installed - IsActionTriggered/IsButtonTriggered report an "
            "edge once per input poll, as in vanilla");
    else if (g_inputGate.tries == kLuaSetupMaxTries)
        Log("[warn] Input table never appeared in the Lua state - input edge gate not installed");
}

void PublishPresence(void* L) {
    if (!g_luaPushInt || !g_luaSetGlobal || !L) return;

    if (L == g_lastLuaState && g_luaGetGlobal && g_luaPushStr && g_luaGettop && g_luaSettop) {
        const double now = Now();
        if (now - g_presenceCheckedAt >= 0.5) {
            g_presenceCheckedAt = now;
            const int top = g_luaGettop(L);
            const bool gone = GetGlobal(L, "HIGH_FPS_STATUS") == 0;
            g_luaSettop(L, top);
            if (gone) {
                Log("[lua] announcement missing from state 0x%08X although it was published "
                    "there - the VM was rebuilt at the same address, publishing again",
                    (unsigned)reinterpret_cast<uintptr_t>(L));
                g_lastLuaState = nullptr;
            }
        }
    }

    const LONG status = g_status;
    if (L != g_lastLuaState || status != g_publishedStatus) {
        Log("[lua] announcing in state 0x%08X: HIGH_FPS_STATUS = %s, HIGH_FPS_VERSION = %s",
            (unsigned)reinterpret_cast<uintptr_t>(L), StatusText(status), HIGHFPS_UPSTREAM_VERSION);
        g_lastLuaState = L;
        g_publishedStatus = status;
        g_publishedRate = -1;               // force the rate out again for the new VM
        g_publishedIntermediate = -1;
        g_publishedMaxFps = -1;             // re-publish the applied cap into the new VM
        g_settingsDirty = true;             // ...and the settings
        g_inputGate.Reset();                // a new VM has a fresh Input table
        // The upstream release this build is based on (see version.h), so the original
        // Workshop companion keeps recognising the DLL. Absent before upstream 0.13.0.
        if (g_luaPushStr) {
            g_luaPushStr(L, HIGHFPS_UPSTREAM_VERSION);
            SetGlobal(L, "HIGH_FPS_VERSION");
            // This fork's own release, for the Workshop item's update notice. Absent before 1.1.0.
            g_luaPushStr(L, HIGHFPS_VERSION);
            SetGlobal(L, "HIGH_FPS_BUILD");
            g_luaPushStr(L, StatusText(status));
            SetGlobal(L, "HIGH_FPS_STATUS");
        }
        if (status == kStatusActive) {
            g_luaPushInt(L, kNativeApiVersion);
            SetGlobal(L, "HIGH_FPS_NATIVE");
        }
    }
    if (status != kStatusActive) return;

    PollSettings(L);

    const LONG rate = g_pushRate;
    if (rate != g_publishedRate) {
        g_publishedRate = rate;
        g_luaPushInt(L, static_cast<long long>(rate));
        SetGlobal(L, "HIGH_FPS_RATE");
    }
    // Is the frame this dispatch belongs to one vanilla would never have drawn? Published
    // for the edge gate below and for any mod that wants to skip per-frame work on such
    // frames. Changes at most twice per frame, so this is one setglobal per transition.
    if (g_luaPushBool) {
        const LONG inter = g_luaFrameIntermediate ? 1 : 0;
        if (inter != g_publishedIntermediate) {
            g_publishedIntermediate = inter;
            g_luaPushBool(L, int(inter));
            SetGlobal(L, "HIGH_FPS_INTERMEDIATE");
        }
        const bool canRunLua = g_luaLoadStr && g_luaToBool && g_luaGettop && g_luaSettop;
        if (canRunLua && g_cfg.inputEdgeGate && !g_inputGate.installed &&
            g_inputGate.tries < kLuaSetupMaxTries)
            InstallInputEdgeGate(L);
    }
}

int __cdecl HookedPcallk(void* L, int nargs, int nresults, int msgh, intptr_t ctx, void* k) {
    if (SuppressLuaNow()) { EmulateLuaCall(L, nargs, nresults); return 0; /* LUA_OK */ }
    PublishPresence(L);
    return g_realPcallk(L, nargs, nresults, msgh, ctx, k);
}

void __cdecl HookedCallk(void* L, int nargs, int nresults, intptr_t ctx, void* k) {
    if (SuppressLuaNow()) { EmulateLuaCall(L, nargs, nresults); return; }
    PublishPresence(L);
    g_realCallk(L, nargs, nresults, ctx, k);
}

// Take the game's Lua runtime as it is wired RIGHT NOW. The import slots are the truth,
// not the Lua5.3.3r.dll export table: REPENTOGON re-points the game's entire Lua import
// table at its own Lua 5.4, and a "real" function resolved from the 5.3 DLL would then
// run 5.3 code against a 5.4 state. So the forward targets come out of the slots, and
// every helper we call ourselves comes from whichever module those slots point into.
bool AdoptLuaRuntime() {
    void* pc = ReadImport("Lua5.3.3r.dll", "lua_pcallk");
    void* ck = ReadImport("Lua5.3.3r.dll", "lua_callk");
    if (!pc || !ck) return false;
    if (pc == reinterpret_cast<void*>(&HookedPcallk) ||
        ck == reinterpret_cast<void*>(&HookedCallk))
        return true;   // the slots are already ours; nothing changed

    HMODULE rt = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            static_cast<LPCSTR>(pc), &rt) || !rt)
        return false;

    auto* gettop  = reinterpret_cast<LuaGettopFn >(GetProcAddress(rt, "lua_gettop"));
    auto* settop  = reinterpret_cast<LuaSettopFn >(GetProcAddress(rt, "lua_settop"));
    auto* pushnil = reinterpret_cast<LuaPushnilFn>(GetProcAddress(rt, "lua_pushnil"));
    if (!gettop || !settop || !pushnil) return false;

    g_luaGettop  = gettop;
    g_luaSettop  = settop;
    g_luaPushnil = pushnil;
    // Optional: without these the gate still works, mods just cannot see that we are here.
    g_luaPushInt   = reinterpret_cast<LuaPushIntFn  >(GetProcAddress(rt, "lua_pushinteger"));
    g_luaPushStr   = reinterpret_cast<LuaPushStrFn  >(GetProcAddress(rt, "lua_pushstring"));
    g_luaSetGlobal = reinterpret_cast<LuaSetGlobalFn>(GetProcAddress(rt, "lua_setglobal"));
    if (!g_luaPushInt || !g_luaSetGlobal)
        Log("[warn] lua_pushinteger/lua_setglobal missing - mods cannot detect the native part");
    // Optional too: the input edge gate needs to run a chunk and read back a boolean.
    // luaL_loadstring is lauxlib, exported by both the game's 5.3 and REPENTOGON's 5.4.
    g_luaPushBool  = reinterpret_cast<LuaPushBoolFn >(GetProcAddress(rt, "lua_pushboolean"));
    g_luaToBool    = reinterpret_cast<LuaToBoolFn   >(GetProcAddress(rt, "lua_toboolean"));
    g_luaLoadStr   = reinterpret_cast<LuaLoadStrFn  >(GetProcAddress(rt, "luaL_loadstring"));
    g_luaToLString = reinterpret_cast<LuaToLStringFn>(GetProcAddress(rt, "lua_tolstring"));
    g_luaGetGlobal = reinterpret_cast<LuaGetGlobalFn>(GetProcAddress(rt, "lua_getglobal"));
    g_luaRawGetI   = reinterpret_cast<LuaRawGetIFn  >(GetProcAddress(rt, "lua_rawgeti"));
    g_luaRawGet    = reinterpret_cast<LuaRawGetFn   >(GetProcAddress(rt, "lua_rawget"));
    g_luaRawSet    = reinterpret_cast<LuaRawSetFn   >(GetProcAddress(rt, "lua_rawset"));
    g_luaPushValue = reinterpret_cast<LuaPushValueFn>(GetProcAddress(rt, "lua_pushvalue"));
    g_luaType      = reinterpret_cast<LuaTypeFn     >(GetProcAddress(rt, "lua_type"));
    g_luaJit       = GetProcAddress(rt, "luaJIT_setmode") != nullptr;
    Log("[lua] runtime ABI: %s", g_luaJit ? "LuaJIT (Lua 5.1 stack)" : "Lua 5.3/5.4");
    static bool probeSet = false;
    if (g_luaJit && !probeSet) { probeSet = true; AddVectoredExceptionHandler(1, CrashProbe); }
    if (!RawGlobals())
        Log("[warn] raw table access missing - our globals go through _G's metatable");
    if (!g_luaPushBool || !g_luaToBool || !g_luaLoadStr)
        Log("[warn] lua_pushboolean/lua_toboolean/luaL_loadstring missing - input edge gate off");

    // Assigned last, exactly like the file cache: the hooks forward through these on
    // their first line, so they must never be observable half-set.
    g_realPcallk = reinterpret_cast<LuaPcallkFn>(pc);
    g_realCallk  = reinterpret_cast<LuaCallkFn >(ck);
    g_lastLuaState = nullptr;   // republish presence into whatever state dispatches next

    char mod[MAX_PATH] = "?";
    GetModuleFileNameA(rt, mod, MAX_PATH);
    const char* base = strrchr(mod, '\\');
    Log("[lua] runtime adopted from import table: %s", base ? base + 1 : mod);
    return true;
}

bool InstallLuaGate() {
    // The game we know imports its Lua through this name; if that changes, every
    // assumption below is up for review, so refuse rather than guess.
    if (!GetModuleHandleA("Lua5.3.3r.dll")) return false;
    if (!AdoptLuaRuntime()) return false;

    if (!HookImport("Lua5.3.3r.dll", "lua_pcallk", reinterpret_cast<void*>(&HookedPcallk)))
        return false;
    if (!HookImport("Lua5.3.3r.dll", "lua_callk", reinterpret_cast<void*>(&HookedCallk))) {
        // Half a gate is worse than none: put the first hook back.
        HookImport("Lua5.3.3r.dll", "lua_pcallk", reinterpret_cast<void*>(g_realPcallk));
        return false;
    }
    return true;
}

// Called once a second from the frame loop. REPENTOGON's loader rewrites the same import
// slots we hold - whichever of us runs last wins - and its injection time is not ours to
// control. If the slots stopped pointing at us, adopt whatever runtime they point at now
// and put the gate back on top. Costs two import-table walks per second when idle.
void RearmLuaGateIfRepointed() {
    if (!g_realPcallk) return;   // gate never installed; nothing to guard
    void* slot = ReadImport("Lua5.3.3r.dll", "lua_pcallk");
    if (!slot || slot == reinterpret_cast<void*>(&HookedPcallk)) return;
    if (AdoptLuaRuntime() &&
        HookImport("Lua5.3.3r.dll", "lua_pcallk", reinterpret_cast<void*>(&HookedPcallk)) &&
        HookImport("Lua5.3.3r.dll", "lua_callk",  reinterpret_cast<void*>(&HookedCallk)))
        Log("[lua] import table was re-pointed after install (REPENTOGON?) - gate re-armed");
    else
        Log("[warn] lua import table re-pointed and re-adoption failed - gate is off");
}

namespace Sig {
enum Kind { Addr, Abs32, Disp32, Witness };
enum Group { Core, Scene, Ray, Overlay, kGroups };
struct Entry {
    const char* name;
    uintptr_t*  out;
    Kind        kind;
    int         at;
    Group       group;
    const char* pattern;
};
}  // namespace Sig

const Sig::Entry kSignatures[] = {
#include "signatures.inc"
};
constexpr int kSignatureCount = sizeof kSignatures / sizeof kSignatures[0];

constexpr int kMaxPattern = 160;
struct Pattern {
    uint8_t bytes[kMaxPattern];
    uint8_t fixed[kMaxPattern];
    int     len;
};

bool ParsePattern(const char* s, Pattern& p) {
    p.len = 0;
    for (;;) {
        while (*s == ' ') ++s;
        if (!*s) break;
        if (p.len >= kMaxPattern || !s[1]) return false;
        if (s[0] == '?') {
            p.bytes[p.len] = 0;
            p.fixed[p.len] = 0;
        } else {
            const char hex[3] = {s[0], s[1], 0};
            p.bytes[p.len] = static_cast<uint8_t>(strtoul(hex, nullptr, 16));
            p.fixed[p.len] = 1;
        }
        ++p.len;
        s += 2;
    }
    return p.len > 0 && p.fixed[0];
}

int ScanPattern(const uint8_t* text, size_t len, const Pattern& p, int stopAt, const uint8_t** first) {
    if (len < static_cast<size_t>(p.len)) return 0;
    int found = 0;
    const uint8_t* cur = text;
    const uint8_t* last = text + len - p.len;
    while (cur <= last) {
        cur = static_cast<const uint8_t*>(memchr(cur, p.bytes[0], last - cur + 1));
        if (!cur) break;
        int i = 1;
        while (i < p.len && (!p.fixed[i] || cur[i] == p.bytes[i])) ++i;
        if (i == p.len) {
            if (!found && first) *first = cur;
            if (++found >= stopAt) break;
        }
        ++cur;
    }
    return found;
}

bool TextSection(const uint8_t** begin, size_t* len) {
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(g_base);
    auto* nt  = reinterpret_cast<IMAGE_NT_HEADERS32*>(g_base + dos->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (memcmp(sec->Name, ".text\0\0\0", 8) != 0) continue;
        *begin = reinterpret_cast<const uint8_t*>(g_base + sec->VirtualAddress);
        *len = sec->Misc.VirtualSize;
        return *len > 0x100 && Readable(*begin, *len);
    }
    return false;
}

uintptr_t ImportSlot(const char* funcName) {
    return reinterpret_cast<uintptr_t>(FirstImport(g_base, nullptr, funcName));
}

uintptr_t ImportThunk(const uint8_t* text, size_t len, const char* funcName) {
    const uint32_t slot = static_cast<uint32_t>(ImportSlot(funcName));
    if (!slot) return 0;
    Pattern p = {};
    p.len = 6;
    p.bytes[0] = 0xFF;
    p.bytes[1] = 0x25;
    memcpy(p.bytes + 2, &slot, 4);
    memset(p.fixed, 1, 6);
    const uint8_t* hit = nullptr;
    if (ScanPattern(text, len, p, 2, &hit) != 1) return 0;
    return reinterpret_cast<uintptr_t>(hit) - (g_base - isaac::kImageBase);
}

bool ResolveBySignature(bool haveTable) {
    const uint8_t* text = nullptr;
    size_t len = 0;
    if (!TextSection(&text, &len)) {
        Log("[sig] no readable .text section in the host image");
        return false;
    }

    static Pattern pats[kSignatureCount];
    for (int i = 0; i < kSignatureCount; ++i) {
        if (!ParsePattern(kSignatures[i].pattern, pats[i])) {
            Log("[sig] %s: pattern does not parse", kSignatures[i].name);
            return false;
        }
    }

    for (int waited = 0; ScanPattern(text, len, pats[0], 2, nullptr) != 1; ++waited) {
        if (waited >= 300) {
            Log("[sig] %s did not show up in .text within 30 s", kSignatures[0].name);
            return false;
        }
        Sleep(100);
    }

    const uintptr_t delta = g_base - isaac::kImageBase;
    static uintptr_t value[kSignatureCount];
    static bool ok[kSignatureCount];
    static int matches[kSignatureCount];
    bool groupOk[Sig::kGroups] = {true, true, true, true};

    // The Steam stub decrypts .text in place while we run, and the first pattern showing up
    // does not prove the rest has. A pattern with no match is therefore retried for a few
    // seconds before it counts; only then does a feature (or the whole mod) go off.
    for (int attempt = 0;; ++attempt) {
        bool missing = false;
        for (int i = 0; i < kSignatureCount; ++i) {
            const Sig::Entry& e = kSignatures[i];
            const uint8_t* hit = nullptr;
            const int n = ScanPattern(text, len, pats[i], e.kind == Sig::Witness ? 1 : 2, &hit);
            matches[i] = n;
            ok[i] = e.kind == Sig::Witness ? n >= 1 : n == 1;
            value[i] = 0;
            if (ok[i] && e.kind == Sig::Addr)
                value[i] = reinterpret_cast<uintptr_t>(hit) - delta + e.at;
            if (ok[i] && e.kind == Sig::Abs32)
                value[i] = *reinterpret_cast<const uint32_t*>(hit + e.at) - delta;
            if (ok[i] && e.kind == Sig::Disp32)
                value[i] = *reinterpret_cast<const uint32_t*>(hit + e.at);
            if (n == 0) missing = true;
        }
        if (!missing || attempt >= 10) break;
        Sleep(500);
    }
    for (int i = 0; i < kSignatureCount; ++i) {
        if (ok[i]) continue;
        if (kSignatures[i].kind == Sig::Witness) groupOk[kSignatures[i].group] = false;
        Log("[sig] %s: %s", kSignatures[i].name, matches[i] == 0 ? "no match" : "more than one match");
    }

    // A value is read at up to three sites that have nothing to do with each other. The
    // compiler is free to rearrange any one of them between two game builds - a stack slot
    // moves, a loop gets laid out differently - so a site that no longer matches is expected
    // and is not held against the value. What is required is that two sites still match,
    // which is what makes a unique match trustworthy, and that no two matching sites
    // disagree. A value with a single site (a function or a patch location, found by its own
    // bytes) has to match there.
    for (int i = 0; i < kSignatureCount; ++i) {
        const Sig::Entry& a = kSignatures[i];
        if (!a.out) continue;
        bool first = true;
        for (int j = 0; j < i; ++j)
            if (kSignatures[j].out == a.out) first = false;
        if (!first) continue;

        int sites = 0, matched = 0;
        uintptr_t agreed = 0;
        bool disagree = false;
        for (int j = i; j < kSignatureCount; ++j) {
            if (kSignatures[j].out != a.out) continue;
            ++sites;
            if (!ok[j]) continue;
            if (matched && value[j] != agreed) {
                disagree = true;
                Log("[sig] %s: two sites disagree (0x%08X and 0x%08X)", a.name,
                    (unsigned)agreed, (unsigned)value[j]);
            }
            if (!matched) agreed = value[j];
            ++matched;
        }
        const int need = sites >= 2 ? 2 : 1;
        if (disagree || matched < need) {
            groupOk[a.group] = false;
            if (!disagree)
                Log("[sig] %s: only %d of %d sites matched, %d needed", a.name, matched, sites, need);
        } else if (matched < sites) {
            Log("[sig] %s: %d of %d sites matched and agree - resolved", a.name, matched, sites);
        }
    }

    if (!groupOk[Sig::Core]) return false;

    int resolved = 0, compared = 0, differ = 0;
    for (int i = 0; i < kSignatureCount; ++i) {
        const Sig::Entry& e = kSignatures[i];
        if (!e.out || !ok[i] || !groupOk[e.group]) continue;
        bool counted = false;
        for (int j = 0; j < i; ++j)
            if (kSignatures[j].out == e.out && ok[j]) counted = true;
        if (counted) continue;
        ++resolved;
        if (haveTable) {
            ++compared;
            if (*e.out != value[i]) {
                ++differ;
                Log("[sig] %s: table 0x%08X, signature 0x%08X", e.name, (unsigned)*e.out,
                    (unsigned)value[i]);
            }
        }
        *e.out = value[i];
    }

    const uintptr_t floorThunk = ImportThunk(text, len, "floor");
    if (floorThunk) {
        if (haveTable && floorThunk != isaac::kCrtFloor)
            Log("[sig] kCrtFloor: table 0x%08X, import thunk 0x%08X", (unsigned)isaac::kCrtFloor,
                (unsigned)floorThunk);
        isaac::kCrtFloor = floorThunk;
    } else if (g_cfg.subpixelSprites) {
        g_cfg.subpixelSprites = false;
        Log("[sig] no thunk for floor() - subpixel sprites off");
    }

    if (groupOk[Sig::Overlay] && isaac::kGraphicsManager + 4 != isaac::kGWindowFlags) {
        groupOk[Sig::Overlay] = false;
        Log("[sig] graphics manager and window flags do not line up");
    }
    if (!groupOk[Sig::Overlay] && g_cfg.luaOverlay) {
        g_cfg.luaOverlay = false;
        Log("[sig] overlay functions not recognised - lua overlay off, mod callbacks run at the "
            "display rate");
    }
    if (!groupOk[Sig::Scene] && g_cfg.sceneMotion) {
        g_cfg.sceneMotion = false;
        Log("[sig] room transition or menu not recognised - scene motion off");
    }
    if (!groupOk[Sig::Ray] && g_cfg.rayCadence) {
        g_cfg.rayCadence = false;
        Log("[sig] light ray advance not recognised - ray cadence off");
    }

    if (haveTable)
        Log("[sig] %d addresses resolved by signature, %d of %d agree with the built-in table",
            resolved, compared - differ, compared);
    else
        Log("[sig] %d addresses resolved by signature", resolved);
    return true;
}

constexpr double kAnnounceAfterSeconds = 3.0;

DWORD AnnounceWithoutPatching(LONG status) {
    g_status = status;
    if (g_realPcallk) return 0;
    const double up = Now();
    if (up < kAnnounceAfterSeconds) Sleep(DWORD((kAnnounceAfterSeconds - up) * 1000.0));
    if (InstallLuaGate())
        Log("[note] lua import hooks installed to announce '%s' to the Workshop companion - "
            "no game code is touched", StatusText(status));
    else
        Log("[note] lua imports not found - the Workshop companion will report 'not installed'");
    return 0;
}

DWORD WINAPI Init(LPVOID) {
    LoadConfig();
    if (!g_cfg.enabled) return 0;

    // The mod ships under two names so that a loader which will not pick up one of them
    // can be given the other. Somebody will inevitably install both "to be safe", and two
    // copies patching the same sites means the second one detours our own trampoline. The
    // first instance to get here wins; the other returns before touching anything.
    // Per process: a second game process (one still closing, or the REPENTOGON copy) must
    // not stop this one from starting.
    char lockName[64];
    _snprintf(lockName, sizeof lockName, "isaac-highfps-single-instance-%lu", GetCurrentProcessId());
    lockName[sizeof lockName - 1] = 0;
    if (CreateMutexA(nullptr, TRUE, lockName) == nullptr || GetLastError() == ERROR_ALREADY_EXISTS)
        return 0;

    if (g_cfg.log) {
        // Wide paths throughout, and a fallback next to the DLL.
        //
        // Both halves of this are the same bug report. The ANSI versions silently fail when
        // the user's profile or install path holds characters their codepage cannot carry,
        // which is easy to have on a non-English Windows and impossible to have on ours. A
        // failed fopen leaves g_log null, and that switches off every diagnostic we have,
        // including the FATAL lines that would say why nothing was patched. The symptom is
        // "no log at all", which is also what a DLL that never loaded looks like.
        wchar_t logPath[MAX_PATH * 2];
        if (GetTempPathW(MAX_PATH, logPath)) {
            wcscat(logPath, L"isaac-highfps.log");
            g_log = _wfopen(logPath, L"w");
        }
        if (!g_log && GetModuleFileNameW(g_self, logPath, MAX_PATH)) {
            if (wchar_t* slash = wcsrchr(logPath, L'\\')) slash[1] = 0;
            wcscat(logPath, L"isaac-highfps.log");
            g_log = _wfopen(logPath, L"w");
        }
    }

    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpcToSeconds = 1.0 / double(f.QuadPart);
    QueryPerformanceCounter(reinterpret_cast<LARGE_INTEGER*>(&g_qpcStart));

    // Which build loaded us? The PE header is never encrypted (on some builds .text is, by a
    // Steam stub that may not have run yet; 1.9.7.20's is plain), so the TimeDateStamp is
    // readable now and selects the address set for everything below. Do this BEFORE the g_Manager wait - that read already uses
    // a build-specific address.
    const uint32_t peOff = *reinterpret_cast<uint32_t*>(g_base + 0x3C);
    const uint32_t tds   = *reinterpret_cast<uint32_t*>(g_base + peOff + 8);
    isaac::SelectBuild(tds);
    const bool knownBuild = isaac::IsKnownBuild(tds);
    const bool bySignature = !isaac::g_isRepentogon && (!knownBuild || g_cfg.useSignatures);
    if (!knownBuild) isaac::g_build = isaac::kBuild_Signature;

    char host[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, host, MAX_PATH);
    Log("isaac-highfps %s (based on upstream %s)", HIGHFPS_VERSION, HIGHFPS_UPSTREAM_VERSION);
    Log("isaac-highfps: module base 0x%08X (ASLR delta 0x%08X)",
        (unsigned)g_base, (unsigned)(g_base - isaac::kImageBase));
    Log("host exe = %s", host);
    Log("build = %s (PE TimeDateStamp 0x%08X)",
        isaac::g_isRepentogon                        ? "1.9.7.12 / REPENTOGON" :
        isaac::g_build == isaac::kBuild_1_9_7_22     ? "1.9.7.22 / Steam" :
        isaac::g_build == isaac::kBuild_1_9_7_20     ? "1.9.7.20 / Steam" :
        isaac::g_build == isaac::kBuild_1_9_7_19     ? "1.9.7.19 / Steam" :
        tds == isaac::kTimeDateStamp_1_9_7_17        ? "1.9.7.17 / Steam"
                                                     : "unknown - resolving addresses by signature",
        tds);

    // The overlay compositor's KAGE render path is not ported to 1.9.7.12 (Clear/Flush/
    // shader select were refactored there), so keep it off on that build. High-FPS, smooth
    // motion and subpixel sprites are unaffected. Without the overlay the cadence gate
    // deliberately lets Lua through on every frame (see SuppressLuaNow), so on this build
    // mod callbacks run at the display rate, as they did before v0.10.0.
    if (isaac::g_isRepentogon && g_cfg.luaOverlay) {
        g_cfg.luaOverlay = false;
        Log("[note] lua overlay not supported on 1.9.7.12 - disabled; mod callbacks run at "
            "the display rate on this build");
    }

    if (g_cfg.pretendUnsupported) {
        Log("[test] PretendUnsupported = 1 - behaving as on a game build we do not know");
        return AnnounceWithoutPatching(kStatusUnsupported);
    }

    if (bySignature && !ResolveBySignature(knownBuild)) {
        Log("[FATAL] addresses could not be resolved by signature - not patching");
        return AnnounceWithoutPatching(kStatusUnsupported);
    }

    // We are loaded as a static import, so DllMain runs before the executable's own
    // entry point — and that entry point is the Steam DRM stub in .bind, which is what
    // decrypts .text. Patching now would write into ciphertext and be overwritten (or
    // worse) moments later. Waiting for g_Manager to be populated puts us safely past
    // both the stub and engine construction.
    //
    // The slot we poll is itself a build-specific address, and this is the first time we
    // dereference one. On a build we do not know it is anybody's guess what is there: the
    // 1.9.7.17 slot sits 0x8CC80 bytes above the 1.9.7.12 one, which on that image lands
    // inside .bind, the Steam stub, and reads 0x174E5452. That passes the >= 0x10000 test
    // below, and a release that only knew 1.9.7.17 then dereferenced it at 0x1753000E for
    // the frameCount log line - which is how v0.13.0 died in the launcher's Repentogon\
    // folder. The byte checks further down never got a chance to refuse anything, because
    // this thread was already dead - and it took the game with it. So: check the slot is
    // mapped before the first read, and check what it holds before the second.
    uint8_t* mgrSlot = Addr(isaac::kGManagerPtr);
    if (!Readable(mgrSlot, sizeof(uintptr_t))) {
        Log("[FATAL] g_Manager slot 0x%08X is not mapped in this image - wrong game build, "
            "not patching", (unsigned)isaac::kGManagerPtr);
        return AnnounceWithoutPatching(kStatusUnsupported);
    }
    uintptr_t mgr = 0;
    for (int waited = 0; waited < 1200; ++waited) {   // up to ~2 minutes of loading
        mgr = *reinterpret_cast<uintptr_t*>(mgrSlot);
        if (mgr >= 0x10000) break;
        if (waited == 100) AnnounceWithoutPatching(kStatusStarting);
        Sleep(100);
    }
    if (mgr < 0x10000) {
        Log("[FATAL] g_Manager never initialised (0x%08X) - not patching", (unsigned)mgr);
        return AnnounceWithoutPatching(kStatusUnsupported);
    }
    // A slot that is mapped but belongs to some other build holds whatever lives there -
    // relocation entries, resource data - and that "pointer" is the second place a wrong
    // build could fault us. Same rule: look before dereferencing.
    if (!Readable(reinterpret_cast<void*>(mgr + isaac::kMgrFrameCount), sizeof(uint32_t))) {
        Log("[FATAL] g_Manager = 0x%08X does not point at readable memory - wrong game build, "
            "not patching", (unsigned)mgr);
        return AnnounceWithoutPatching(kStatusUnsupported);
    }
    Log("g_Manager = 0x%08X, frameCount = %u", (unsigned)mgr,
        *reinterpret_cast<uint32_t*>(mgr + isaac::kMgrFrameCount));

    g_nextWrapper = Now();
    g_statWindow = Now();

    // Order matters: the hook is what keeps gameplay at its normal speed, so it goes in
    // first. Removing the limiter without it leaves the game running at display rate,
    // i.e. several times too fast.
    if (!InstallWrapperHook()) {
        Log("wrapper hook FAILED - leaving the game untouched");
        return AnnounceWithoutPatching(kStatusUnsupported);
    }
    Log("wrapper hook installed, logic cadence pinned to %.2f Hz", 1.0 / kWrapperPeriod);

    if (!RemoveFrameLimiter()) {
        Log("limiter patch FAILED - hook is live, game stays at 60");
        return AnnounceWithoutPatching(kStatusUnsupported);
    }
    Log("limiter removed - render loop now free-running");

    if (g_cfg.subpixelSprites) {
        const int n = InstallSubpixel();
        g_subpixelActive = n > 0;
        if (n > 0)
            Log("subpixel sprites: %d snap sites neutralised - drawn positions are now "
                "continuous, snap-aware camera lock off", n);
        else
            Log("[warn] subpixel scan found no snap sites - RT-pixel snapping stays, "
                "snap-aware camera lock stays on");
    }

    if (g_cfg.rayCadence)
        Log(InstallRayPhaseGate()
                ? "stage light rays: phase advance held to real frames - glimmer back at its 60 Hz pace"
                : "[warn] stage light rays: advance site not recognised - glimmer runs at the display rate");

    if (g_cfg.profile) {
        CreateThread(nullptr, 0, SamplerThread, nullptr, 0, nullptr);
        Log("sampling profiler armed - hitches will dump their hottest addresses");
    }

    if (g_cfg.cacheFileProbes)
        Log(InstallFileCache() ? "file-probe cache installed"
                               : "[warn] no real GetFileAttributesExW found - file-probe cache off");

    g_status = kStatusActive;
    const bool gate = InstallLuaGate();
    if (!gate) {
        Log("[warn] lua hooks failed - mods cannot see the native part, and mod callbacks "
            "will fire per rendered frame");
    } else if (!g_cfg.luaVanillaCadence) {
        g_overlayFailed = true;
        Log("lua hooks installed for presence only (LuaVanillaCadence=0) - mod callbacks run "
            "at the display rate");
    } else {
        Log("lua gate installed (lua_pcallk/lua_callk via import table) - "
            "mod callbacks pinned to the vanilla 60 Hz cadence");

        // The overlay only has a job while the gate is holding Lua back. Without the gate
        // mods already draw on every frame and there is nothing to carry over.
        if (g_cfg.luaOverlay) {
            if (InstallOverlay()) {
                Log("lua overlay armed - mod graphics will be composited onto every frame");
            } else {
                g_overlayFailed = true;
                Log("[warn] lua overlay could not install - gate idle, mod callbacks run at "
                    "the display rate");
            }
        } else {
            // SuppressLuaNow only holds Lua back while the overlay is live, so with it off
            // the gate stays in place but passes every dispatch through.
            g_overlayFailed = true;
            Log("lua overlay off - gate installed but idle, mod callbacks run at the display rate");
        }
    }

    g_previewEnabled = g_cfg.interpolate;
    Log("intermediate frames %s, MaxFps=%d",
        g_previewEnabled ? "ON (self-computed, no engine calls)" : "OFF (config)", g_cfg.maxFps);
    if (g_previewEnabled && g_cfg.sceneMotion)
        Log("scene motion ON: room-transition slide (Game+0x%X) and menu camera (g_MenuManager "
            "0x%08X) previewed, loop stays uncapped while either moves",
            (unsigned)isaac::kRoomTransitionInGame, (unsigned)isaac::kGMenuManager);
    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(mod);
        g_self = mod;
        // Everything real happens on its own thread: DllMain runs under the loader lock,
        // and the game's own entry point (the Steam DRM stub that decrypts .text) has not
        // even run yet.
        CreateThread(nullptr, 0, Init, nullptr, 0, nullptr);
    }
    return TRUE;
}
