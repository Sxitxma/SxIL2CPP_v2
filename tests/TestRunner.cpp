// =============================================================================
// TestRunner.cpp — Portable Multi-ABI End-to-End Test Suite for SxIL2CPP_v2
// =============================================================================
// Includes ONLY ../include.h from SxIL2CPP_v2.
// Portable across Windows (_WIN32), Linux (__linux__), and macOS (__APPLE__),
// both 64-bit and 32-bit, across all 4 SX_MOCK_PROFILEs:
//   - default
//   - unity2022_corefx
//   - unity2019_mono
//   - unity6_obfuscated (with game_il2cpp_*_wasting_your_life O(S) affix exports)
// =============================================================================

#include "../include.h"
#include "../binary.h"
#include "../diagnostics.h"
#include "../devbridge.h"

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <process.h>
#else
    #include <dlfcn.h>
    #include <sys/mman.h>
    #include <unistd.h>
#endif

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

int g_passed = 0;
int g_failed = 0;

#define SX_CHECK(expr)                                                               \
    do {                                                                             \
        if (expr) {                                                                  \
            ++g_passed;                                                              \
        } else {                                                                     \
            ++g_failed;                                                              \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__                    \
                      << " -> " << #expr << "\n";                                    \
        }                                                                            \
    } while (false)

#define SX_CHECK_NEAR(a, b, eps) SX_CHECK(std::fabs((a) - (b)) <= (eps))

// -----------------------------------------------------------------------------
// Portable OS Helpers (Dynamic Library Loading, Env Vars, Sleep)
// -----------------------------------------------------------------------------
#if defined(_WIN32)
using DynLibHandle = HMODULE;
constexpr const char* kStdMockLibName = "MockGameAssembly.dll";
constexpr const char* kObfMockLibName = "MockGameAssemblyObf.dll";
#elif defined(__APPLE__)
using DynLibHandle = void*;
constexpr const char* kStdMockLibName = "libMockGameAssembly.dylib";
constexpr const char* kObfMockLibName = "libMockGameAssemblyObf.dylib";
#else
using DynLibHandle = void*;
constexpr const char* kStdMockLibName = "libMockGameAssembly.so";
constexpr const char* kObfMockLibName = "libMockGameAssemblyObf.so";
#endif

DynLibHandle LoadSharedLib(const std::string& fileName) {
    const std::string binDir = Sx::Platform::Paths::BinaryDir();
    std::vector<std::string> candidates;
    if (!binDir.empty()) {
        candidates.push_back(Sx::Platform::Paths::Join(binDir, fileName));
    }
    candidates.push_back("./" + fileName);
    candidates.push_back(fileName);

    for (const std::string& path : candidates) {
#if defined(_WIN32)
        if (HMODULE h = ::LoadLibraryA(path.c_str())) {
            return h;
        }
#else
        if (void* h = ::dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL)) {
            return h;
        }
#endif
    }
    return nullptr;
}

void* LookupSharedSym(DynLibHandle lib, const char* name) {
    if (!lib || !name) return nullptr;
#if defined(_WIN32)
    return reinterpret_cast<void*>(::GetProcAddress(lib, name));
#else
    return ::dlsym(lib, name);
#endif
}

std::string ReadEnvVar(const char* name) {
    if (!name) return {};
#if defined(_WIN32)
    char buf[256]{};
    DWORD n = ::GetEnvironmentVariableA(name, buf, static_cast<DWORD>(sizeof(buf)));
    if (n == 0 || n >= sizeof(buf)) return {};
    return std::string(buf, static_cast<size_t>(n));
#else
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string{};
#endif
}

void SleepMs(uint32_t ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

uint64_t CurrentProcessId() noexcept {
#if defined(_WIN32)
    return static_cast<uint64_t>(::_getpid());
#else
    return static_cast<uint64_t>(::getpid());
#endif
}

// Pointer-width-agnostic expected mock offsets (must match MockGameAssembly.cpp)
constexpr size_t kPtrSize = sizeof(void*);
constexpr size_t kObjHdr  = 2u * kPtrSize;
constexpr size_t kArrHdr  = 4u * kPtrSize;
constexpr size_t AlignUpConst(size_t v, size_t a) noexcept { return (v + a - 1u) & ~(a - 1u); }

constexpr size_t kExpectedListItemsOff      = kObjHdr;
constexpr size_t kExpectedListSizeOff       = kObjHdr + kPtrSize;
constexpr size_t kExpectedDictCountOff      = kObjHdr + 2u * kPtrSize;
constexpr size_t kExpectedDictFreeCountOff  = kObjHdr + 2u * kPtrSize + 4u;
constexpr size_t kExpectedUnityCachedPtrOff = kObjHdr;
constexpr size_t kExpectedPlayerHealthOff   = kObjHdr + kPtrSize;
constexpr size_t kExpectedPlayerSpeedOff    = kExpectedPlayerHealthOff + 4u;
constexpr size_t kExpectedPlayerNameOff     = AlignUpConst(kExpectedPlayerSpeedOff + 4u, kPtrSize);
constexpr size_t kExpectedPlayerResOff      = kExpectedPlayerNameOff + kPtrSize;
constexpr size_t kExpectedPlayerObfOff      = kExpectedPlayerResOff + 4u;
constexpr size_t kExpectedPlayerOwnerGoOff  = AlignUpConst(kExpectedPlayerObfOff + 4u, kPtrSize);
constexpr size_t kExpectedPlayerAllyOff     = kExpectedPlayerOwnerGoOff + kPtrSize;

// -----------------------------------------------------------------------------
// Real native function for live inline ScopedHook test (padded for trampolines)
// -----------------------------------------------------------------------------
#if SX_ENABLE_HOOKS
SX_NOINLINE int TargetAdd(int a, int b) {
    volatile int x = a;
    volatile int y = b;
    volatile int z = x + y;
    volatile int w = z + 1;
    return w;
}

Sx::Hook::ScopedHook<int(int, int)> g_addHook;
std::atomic<int> g_detourCalls{0};

int DetourAdd(int a, int b) {
    g_detourCalls.fetch_add(1, std::memory_order_relaxed);
    return g_addHook.Original(a, b) * 10;
}
#endif

// VTableHook detour for Game.Player::TakeDamage
using TakeDamageFn = int32_t (*)(Il2CppObject*, int32_t, const MethodInfo*);
TakeDamageFn g_origTakeDamage = nullptr;
std::atomic<int> g_vtableDetourCalls{0};

int32_t DetourTakeDamage(Il2CppObject* self, int32_t amount, const MethodInfo* method) {
    g_vtableDetourCalls.fetch_add(1, std::memory_order_relaxed);
    // Halve incoming damage in detour
    return g_origTakeDamage(self, amount / 2, method);
}

TakeDamageFn g_origTakeDamageReinstall = nullptr;
std::atomic<int> g_vtableReinstallCalls{0};

int32_t DetourTakeDamageReinstall(Il2CppObject* self, int32_t amount, const MethodInfo* method) {
    g_vtableReinstallCalls.fetch_add(1, std::memory_order_relaxed);
    return g_origTakeDamageReinstall(self, amount + 5, method);
}

// -----------------------------------------------------------------------------
// Phase 2 Declarative Mirrors & HookHub / SmartRouter Test Helpers
// -----------------------------------------------------------------------------
class PlayerMirror : public Sx::Mirror<PlayerMirror> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.Player")
    SX_MIRROR_FIELD(int32_t, Health, "health")
    SX_MIRROR_FIELD(float, Speed, "speed")
    SX_MIRROR_FIELD(Sx::String, PlayerName, "playerName")
    SX_MIRROR_STATIC_FIELD(int32_t, TotalPlayers, "totalPlayers")
    SX_MIRROR_METHOD(int32_t, TakeDamage, (int32_t amount), "TakeDamage")
    SX_MIRROR_STATIC_METHOD(int32_t, ComputeBonus, (int32_t baseVal, int32_t mult), "ComputeBonus")
    SX_MIRROR_PROPERTY(Sx::String, Name, "Name")
};

class BossPlayerMirror : public Sx::Mirror<BossPlayerMirror, PlayerMirror> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.BossPlayer")
    SX_MIRROR_FIELD(int32_t, Phase, "phase")
};

class Phase2bProbeMirror : public Sx::Mirror<Phase2bProbeMirror> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.Phase2bProbe")
    SX_MIRROR_STATIC_FIELD(Sx::String, StaticLabel, "staticLabel")
    SX_MIRROR_STATIC_FIELD(Sx::Object, StaticTarget, "staticTarget")
    SX_MIRROR_STATIC_FIELD(int32_t, StaticCounter, "staticCounter")
    SX_MIRROR_METHOD(int32_t, MutateByRef, (int32_t& num, Sx::String& text, Sx::Object& objOut), "MutateByRef")
    SX_MIRROR_METHOD(int32_t, MutateByRefRuntimeOnly, (int32_t& num, Sx::String& text, Sx::Object& objOut), "MutateByRefRuntimeOnly")
    SX_MIRROR_METHOD(int32_t, ComputeScore, (int32_t x), "ComputeScore")
    SX_MIRROR_STATIC_METHOD(void*, EchoIntPtr, (void* rawPtr, int32_t byteOffset), "EchoIntPtr")
    SX_MIRROR_STATIC_METHOD(int32_t, MutateStringByRefStatic, (std::string& text, std::string_view suffix, bool shouldThrow), "MutateStringByRefStatic")
    SX_MIRROR_STATIC_METHOD(int32_t, MutateStringByRefRuntimeOnlyStatic, (std::string& text, std::string_view suffix, bool shouldThrow), "MutateStringByRefRuntimeOnlyStatic")
    SX_MIRROR_STATIC_METHOD(Sx::System::Color32, MakeColor32, (uint8_t r, uint8_t g, uint8_t b, uint8_t a), "MakeColor32")
    SX_MIRROR_METHOD(Sx::System::Color32, TintColor32, (uint8_t deltaR, uint8_t deltaG), "TintColor32")
    SX_MIRROR_STATIC_METHOD(Sx::System::Vector2, MakeVector2, (float x, float y), "MakeVector2")
    SX_MIRROR_METHOD(Sx::System::Vector2, OffsetVector2, (float dx, float dy), "OffsetVector2")
    SX_MIRROR_STATIC_METHOD(Sx::System::TimeSpan, MakeTimeSpan, (int64_t ticks), "MakeTimeSpan")
};

using ComputeScoreFn = int32_t (*)(Il2CppObject*, int32_t, const MethodInfo*);
ComputeScoreFn   g_origComputeScore = nullptr;
std::atomic<int> g_computeScoreDetourHits{0};

int32_t DetourComputeScore(Il2CppObject* self, int32_t x, const MethodInfo* method) {
    g_computeScoreDetourHits.fetch_add(1, std::memory_order_relaxed);
    return g_origComputeScore(self, x, method) + 1000;
}

static_assert(sizeof(PlayerMirror) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<PlayerMirror>);
static_assert(Sx::ManagedHandle<PlayerMirror>);
static_assert(Sx::MirrorHandle<PlayerMirror>);
static_assert(sizeof(BossPlayerMirror) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<BossPlayerMirror>);
static_assert(Sx::ManagedHandle<BossPlayerMirror>);
static_assert(Sx::MirrorHandle<BossPlayerMirror>);

#if SX_ENABLE_HOOKS
std::atomic<int> g_targetMulOrigCalls{0};

SX_NOINLINE int TargetMul(int a, int b) {
    g_targetMulOrigCalls.fetch_add(1, std::memory_order_relaxed);
    volatile int x = a;
    volatile int y = b;
    volatile int p = x * y;
    volatile int q = p + 2;
    return q;
}

struct HubChainCtx {
    std::vector<int> order;
    bool             skipOriginal = false;
    int              skipReturn   = 0;
};

void HubSubP5(Sx::Hook::HookContext<int(int, int)>& ctx, int, int) {
    auto* c = ctx.UserDataAs<HubChainCtx*>();
    if (c) c->order.push_back(5);
}

void HubSubP10(Sx::Hook::HookContext<int(int, int)>& ctx, int, int) {
    auto* c = ctx.UserDataAs<HubChainCtx*>();
    if (c) {
        c->order.push_back(10);
        if (c->skipOriginal) {
            ctx.SkipOriginal(c->skipReturn);
        }
    }
}

void HubSubP20(Sx::Hook::HookContext<int(int, int)>& ctx, int, int) {
    auto* c = ctx.UserDataAs<HubChainCtx*>();
    if (c) c->order.push_back(20);
}

void HubSubSetRetNoSkip(Sx::Hook::HookContext<int(int, int)>& ctx, int, int) {
    auto* hits = ctx.UserDataAs<std::atomic<int>*>();
    if (hits) hits->fetch_add(1, std::memory_order_relaxed);
    // Deliberately call SetReturnValue WITHOUT calling SkipOriginal()!
    ctx.SetReturnValue(555);
}

struct SmartVTableCtx {
    int   calls      = 0;
    void* seenTarget = nullptr;
};

void SmartVTableTakeDamageCb(
    Sx::Hook::HookContext<int32_t(Il2CppObject*, int32_t, const MethodInfo*)>& ctx,
    Il2CppObject* self,
    int32_t amount,
    const MethodInfo* method) {
    auto* c = ctx.UserDataAs<SmartVTableCtx*>();
    if (c) {
        ++c->calls;
        c->seenTarget = ctx.Target();
    }
    // Double incoming damage through the SmartRouter VTable chain!
    ctx.SkipOriginal(ctx.Original(self, amount * 2, method));
}

struct SmartInlineCtx {
    std::atomic<int> calls{0};
    void*            seenTarget = nullptr;
};

void SmartInlineTargetMulCb(Sx::Hook::HookContext<int(int, int)>& ctx, int a, int b) {
    auto* c = ctx.UserDataAs<SmartInlineCtx*>();
    if (c) {
        c->calls.fetch_add(1, std::memory_order_relaxed);
        c->seenTarget = ctx.Target();
    }
    ctx.SkipOriginal(ctx.Original(a, b) + 100);
}

void SmartInlineTargetMulExtraCb(Sx::Hook::HookContext<int(int, int)>& ctx, int a, int b) {
    auto* calls = ctx.UserDataAs<std::atomic<int>*>();
    if (calls) calls->fetch_add(1, std::memory_order_relaxed);
    if (!ctx.IsSkipped()) {
        ctx.SkipOriginal(ctx.Original(a, b) + 200);
    }
}

// Raw Sx::Hook::CallOriginal + OriginalCallGuard test target & detour
SX_NOINLINE int TargetRawCallOrig(int a, int b) {
    volatile int x = a;
    volatile int y = b;
    volatile int s = x * 2 + y;
    return s;
}

void*            g_rawCallOrigPtr = nullptr;
std::atomic<int> g_rawCallOrigHits{0};

int DetourRawCallOrig(int a, int b) {
    g_rawCallOrigHits.fetch_add(1, std::memory_order_relaxed);
    return Sx::Hook::CallOriginal<int(*)(int, int)>(
               reinterpret_cast<void*>(&TargetRawCallOrig), g_rawCallOrigPtr, a, b) + 1000;
}

// Non-default-constructible Ret test for HookHub (verifies zero -Wreturn-type warnings & runtime)
struct NonDefaultRet {
    int value;
    NonDefaultRet() = delete;
    explicit NonDefaultRet(int v) noexcept : value(v) {}
};

SX_NOINLINE NonDefaultRet TargetNonDefault(int x) {
    volatile int v = x;
    volatile int r = v * 5 + 1;
    return NonDefaultRet(r);
}

struct NonDefaultHubCtx {
    int   calls      = 0;
    bool  skip       = false;
    void* seenTarget = nullptr;
};

void NonDefaultHubCb(Sx::Hook::HookContext<NonDefaultRet(int)>& ctx, int x) {
    auto* c = ctx.UserDataAs<NonDefaultHubCtx*>();
    if (c) {
        ++c->calls;
        c->seenTarget = ctx.Target();
        if (c->skip) {
            ctx.SkipOriginal(NonDefaultRet(999));
            return;
        }
    }
    (void)x;
}

// In-place SmartHookHandle test helpers
Sx::Hook::SmartHookHandle g_inPlaceMulHandle;
std::atomic<int>          g_inPlaceMulHits{0};

int DetourInPlaceMul(int a, int b) {
    g_inPlaceMulHits.fetch_add(1, std::memory_order_relaxed);
    return Sx::Hook::CallMethodOriginal<int>(g_inPlaceMulHandle, a, b) + 50;
}

Sx::Hook::SmartHookHandle g_inPlaceDirectDmgHandle;
std::atomic<int>          g_inPlaceDirectDmgHits{0};

int32_t DetourInPlaceDirectTakeDmg(Il2CppObject* self, int32_t amount, const MethodInfo* method) {
    g_inPlaceDirectDmgHits.fetch_add(1, std::memory_order_relaxed);
    return g_inPlaceDirectDmgHandle.CallOriginal<int32_t>(self, amount + 1, method);
}

// Custom mock ICall table (injected via InitOptions::customExportResolver in Section 18)
std::unordered_map<std::string, Il2CppMethodPointer> g_mockICallTable;

SX_NOINLINE int MockCustomICallFn(int x) {
    volatile int a = x;
    volatile int b = a * 3;
    volatile int c = b + 7;
    return c;
}

Il2CppMethodPointer MockResolveICallExport(const char* name) {
    if (name == nullptr) return nullptr;
    auto it = g_mockICallTable.find(name);
    return (it != g_mockICallTable.end()) ? it->second : nullptr;
}

void MockAddInternalCallExport(const char* name, Il2CppMethodPointer fn) {
    if (name == nullptr) return;
    g_mockICallTable[name] = fn;
}

struct ICallHubTestCtx {
    std::vector<int> order;
    void*            seenTarget = nullptr;
};

void ICallHubCb1(Sx::Hook::HookContext<int(int)>& ctx, int x) {
    auto* c = ctx.UserDataAs<ICallHubTestCtx*>();
    if (c) {
        c->order.push_back(1);
        c->seenTarget = ctx.Target();
    }
    ctx.SkipOriginal(ctx.Original(x) + 10);
}

void ICallHubCb2(Sx::Hook::HookContext<int(int)>& ctx, int x) {
    auto* c = ctx.UserDataAs<ICallHubTestCtx*>();
    if (c) {
        c->order.push_back(2);
        c->seenTarget = ctx.Target();
    }
    if (!ctx.IsSkipped()) {
        ctx.SetReturnValue(ctx.Original(x) + 20);
        ctx.SkipOriginal();
    }
}

Sx::Hook::ICallHook g_testICallHook;
std::atomic<int>    g_testICallHookCalls{0};

int DetourCustomICallHook(int x) {
    g_testICallHookCalls.fetch_add(1, std::memory_order_relaxed);
    return g_testICallHook.CallOriginal<int(*)(int)>(x) + 100;
}

Sx::Hook::SmartHookHandle g_rawICallSmartHandle;
std::atomic<int>          g_rawICallSmartCalls{0};

int DetourRawICallSmart(int x) {
    g_rawICallSmartCalls.fetch_add(1, std::memory_order_relaxed);
    return g_rawICallSmartHandle.CallOriginal<int>(x) + 200;
}
#endif

// SafeCall trivial leaf helpers
void SafeCallIncrementLeaf(void* ctx) {
    auto* val = static_cast<int32_t*>(ctx);
    *val += 17;
}

void SafeCallCheckGuardLeaf(void* ctx) {
    if (ctx) {
        *static_cast<bool*>(ctx) = Sx::Platform::SafeMem::IsInSafeGuard();
    }
}

void SafeCallFaultLeaf(void* ctx) {
    volatile uintptr_t rawAddr = static_cast<uintptr_t>(0x1000u);
    auto* badPtr = reinterpret_cast<const volatile int32_t*>(rawAddr);
    int32_t v = *badPtr;
    if (ctx) {
        *static_cast<int32_t*>(ctx) = v;
    }
}

struct CapturedLogRecord {
    Sx::Log::Level level = Sx::Log::Level::Info;
    std::string    tag;
    std::string    message;
};

struct LogCaptureContext {
    std::mutex                     mutex;
    std::vector<CapturedLogRecord> records;
};

void TestLogSink(Sx::Log::Level level, std::string_view tag, std::string_view message, void* userData) {
    auto* ctx = static_cast<LogCaptureContext*>(userData);
    if (!ctx) return;
    std::lock_guard lock(ctx->mutex);
    ctx->records.push_back(CapturedLogRecord{level, std::string(tag), std::string(message)});
}

std::string ReadWholeFile(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

void RunRound2Regressions(Sx::Class probeCls, Sx::Object player) {
    // (a) Collection proxy-to-proxy copy, assignment & PinnedListView::ElementProxy equality
    auto arr = Sx::Array<Sx::String>::New(2);
    SX_CHECK(arr.Valid() && arr.Length() == 2u);
    arr[0] = "ArrFirst";
    arr[1] = "ArrSecond";
    arr[0] = arr[1];
    auto pCopy = arr[0];
    SX_CHECK(static_cast<bool>(pCopy) && pCopy == arr[1] && arr[0] == "ArrSecond");

    Sx::List<Sx::String> list = {"ListFirst", "ListSecond"};
    SX_CHECK(list.Valid() && list.Count() == 2);
    list[0] = list[1];
    auto lCopy = list[0];
    SX_CHECK(static_cast<bool>(lCopy) && lCopy == list[1] && list[0] == "ListSecond");

    auto pinned = list.Pin();
    SX_CHECK(pinned.Valid());
    pinned[1] = "PinnedShared";
    pinned[0] = pinned[1];
    auto pinCopy = pinned[0];
    SX_CHECK(static_cast<bool>(pinned[0]) && (pinned[0] == pinned[1]) && pinCopy == "PinnedShared");

    Sx::Dictionary<Sx::String, Sx::String> dict = {{"k0", "Val0"}, {"k1", "Val1"}};
    SX_CHECK(dict.Valid() && dict.Count() == 2);
    dict["k0"] = dict["k1"];
    auto dCopy = dict["k0"];
    SX_CHECK(dCopy == dict["k1"] && dict["k0"] == "Val1");

    // (b) ByRef std::string& mutation & writeback + non-clobber on failed/throwing calls
    Sx::BoundClass bProbeR2("Assembly-CSharp.dll", "Game", "Phase2bProbe");
    Sx::BoundMethod<int32_t(std::string&, std::string_view, bool)> bMutStr(
        bProbeR2, "MutateStringByRefStatic");
    Sx::BoundMethod<int32_t(std::string&, std::string_view, bool)> bMissingMutStr(
        bProbeR2, "NonExistentByRefMethod");
    Sx::Method mMutStr = probeCls.Method("MutateStringByRefStatic", 3);
    Sx::Method mReadIn = probeCls.Method("ReadInStringByRefStatic", 1);
    SX_CHECK(bMutStr.Valid() && mMutStr.Valid() && mReadIn.Valid());

    std::string sDirect = "seed";
    SX_CHECK(bMutStr.CallDirectStatic(sDirect, "_direct", false) == 11);
    SX_CHECK(sDirect == "seed_direct");

    std::string sTry = "seed";
    const auto rTry = bMutStr.TryInvokeStatic(sTry, "_try", false);
    SX_CHECK(rTry.Ok() && rTry.Value() == 8 && sTry == "seed_try");

    std::string sRt = "seed";
    SX_CHECK(mMutStr.RuntimeInvoke<int32_t>(Sx::Object{}, sRt, std::string_view("_rt"), false) == 7);
    SX_CHECK(sRt == "seed_rt");

    std::string sMir = "seed";
    SX_CHECK(Phase2bProbeMirror::MutateStringByRefStatic(sMir, "_mir", false) == 8);
    SX_CHECK(sMir == "seed_mir");

    std::string sMirRt = "seed";
    SX_CHECK(Phase2bProbeMirror::MutateStringByRefRuntimeOnlyStatic(sMirRt, "_mir_rt", false) == 11);
    SX_CHECK(sMirRt == "seed_mir_rt");

    // `in string` (read-only ByRef string) with non-mutable string_view / const char*
    SX_CHECK(mReadIn.RuntimeInvoke<int32_t>(Sx::Object{}, std::string_view("hello_in")) == 108);
    SX_CHECK(mReadIn.RuntimeInvoke<int32_t>(Sx::Object{}, "abc_in") == 106);
    Sx::BoundMethod<int32_t(std::string_view)> bReadIn(bProbeR2, "ReadInStringByRefStatic");
    const auto rBoundIn = bReadIn.TryInvokeStatic("bound_in");
    SX_CHECK(rBoundIn.Ok() && rBoundIn.Value() == 108);

    // Failed or throwing calls MUST NOT clobber caller ByRef lvalues!
    std::string keepBound = "keep_bound";
    const auto rThrowBound = bMutStr.TryInvokeStatic(keepBound, "_boom", true);
    SX_CHECK(!rThrowBound.Ok() && keepBound == "keep_bound");

    std::string keepUnresolved = "keep_unresolved";
    const auto rFailBound = bMissingMutStr.TryInvokeStatic(keepUnresolved, "_nope", false);
    SX_CHECK(!rFailBound.Ok() && keepUnresolved == "keep_unresolved");

    std::string keepMethod = "keep_method";
    const auto rThrowMethod =
        mMutStr.TryRuntimeInvoke<int32_t>(Sx::Object{}, keepMethod, std::string_view("_boom"), true);
    SX_CHECK(!rThrowMethod.Ok() && rThrowMethod.HasException() && keepMethod == "keep_method");

    std::string keepMirror = "keep_mirror";
    SX_CHECK(Phase2bProbeMirror::MutateStringByRefRuntimeOnlyStatic(keepMirror, "_boom", true) == 0);
    SX_CHECK(keepMirror == "keep_mirror");

    int32_t            keepNum = 42;
    Sx::String         keepStr("keep_handle");
    Sx::Object         keepObj = player;
    Phase2bProbeMirror nullMir{};
    SX_CHECK(nullMir.MutateByRef(keepNum, keepStr, keepObj) == 0);
    SX_CHECK(keepNum == 42 && keepStr == "keep_handle" && keepObj == player);

    // (c) Direct calls returning 4B/8B non-aggregate structs (Color32, Vector2, TimeSpan)
    Sx::Object         probeInstR2 = probeCls.Instantiate(false);
    Phase2bProbeMirror probeMirR2  = Phase2bProbeMirror::Cast(probeInstR2);
    SX_CHECK(probeInstR2.Valid() && probeMirR2.Valid());

    Sx::Method mMakeC32 = probeCls.Method("MakeColor32", 4);
    Sx::Method mTintC32 = probeCls.Method("TintColor32", 2);
    Sx::Method mMakeV2  = probeCls.Method("MakeVector2", 2);
    Sx::Method mOffV2   = probeCls.Method("OffsetVector2", 2);
    Sx::Method mMakeTs  = probeCls.Method("MakeTimeSpan", 1);
    SX_CHECK(mMakeC32.Valid() && mTintC32.Valid() && mMakeV2.Valid() && mOffV2.Valid() && mMakeTs.Valid());

    SX_CHECK(Sx::Debug::VerifyDirectCallAbi<Sx::System::Color32(uint8_t, uint8_t, uint8_t, uint8_t)>(
                 mMakeC32, Sx::Debug::CallMode::Static).Ok());
    SX_CHECK(Sx::Debug::VerifyDirectCallAbi<Sx::System::Vector2(float, float)>(
                 mMakeV2, Sx::Debug::CallMode::Static).Ok());
    SX_CHECK(Sx::Debug::VerifyDirectCallAbi<Sx::System::TimeSpan(int64_t)>(
                 mMakeTs, Sx::Debug::CallMode::Static).Ok());

    Sx::BoundMethod<Sx::System::Color32(uint8_t, uint8_t, uint8_t, uint8_t)> bMakeC32(bProbeR2, "MakeColor32");
    Sx::BoundMethod<Sx::System::Color32(uint8_t, uint8_t)>                   bTintC32(bProbeR2, "TintColor32");
    Sx::BoundMethod<Sx::System::Vector2(float, float)>                       bMakeV2(bProbeR2, "MakeVector2");
    Sx::BoundMethod<Sx::System::Vector2(float, float)>                       bOffV2(bProbeR2, "OffsetVector2");
    Sx::BoundMethod<Sx::System::TimeSpan(int64_t)>                           bMakeTs(bProbeR2, "MakeTimeSpan");

    const Sx::System::Color32 expectC32{12u, 34u, 56u, 200u};
    SX_CHECK(bMakeC32.CallDirectStatic(uint8_t{12}, uint8_t{34}, uint8_t{56}, uint8_t{200}) == expectC32);
    SX_CHECK(mMakeC32.Invoke<Sx::System::Color32>(uint8_t{12}, uint8_t{34}, uint8_t{56}, uint8_t{200}) == expectC32);
    SX_CHECK(Phase2bProbeMirror::MakeColor32(uint8_t{12}, uint8_t{34}, uint8_t{56}, uint8_t{200}) == expectC32);

    const Sx::System::Color32 expectTint{15u, 27u, 30u, 240u};
    SX_CHECK(bTintC32.CallDirect(probeInstR2, uint8_t{5}, uint8_t{7}) == expectTint);
    SX_CHECK(probeMirR2.TintColor32(uint8_t{5}, uint8_t{7}) == expectTint);

    const Sx::System::Vector2 c1 = bMakeV2.CallDirectStatic(3.25f, 4.5f);
    const Sx::System::Vector2 c2 = mMakeV2.Invoke<Sx::System::Vector2>(3.25f, 4.5f);
    const Sx::System::Vector2 c3 = Phase2bProbeMirror::MakeVector2(3.25f, 4.5f);
    SX_CHECK_NEAR(c1.x, 6.5f, 1e-5f);
    SX_CHECK_NEAR(c1.y, 4.0f, 1e-5f);
    SX_CHECK(c1 == c2 && c2 == c3);

    const Sx::System::Vector2 o1 = bOffV2.CallDirect(probeInstR2, 10.0f, 20.0f);
    const Sx::System::Vector2 o2 = probeMirR2.OffsetVector2(10.0f, 20.0f);
    SX_CHECK_NEAR(o1.x, 11.5f, 1e-5f);
    SX_CHECK_NEAR(o1.y, 17.5f, 1e-5f);
    SX_CHECK(o1 == o2);

    const Sx::System::TimeSpan expectTs(123456789000LL + 5000LL);
    SX_CHECK(bMakeTs.CallDirectStatic(123456789000LL) == expectTs);
    SX_CHECK(mMakeTs.Invoke<Sx::System::TimeSpan>(int64_t{123456789000LL}) == expectTs);
    SX_CHECK(Phase2bProbeMirror::MakeTimeSpan(123456789000LL) == expectTs);
}

} // namespace

int main() {
    std::string requestedProfile = ReadEnvVar("SX_MOCK_PROFILE");
    if (requestedProfile.empty()) {
        requestedProfile = "default";
    }
    const bool isMonoProfile       = (requestedProfile == "unity2019_mono");
    const bool isObfuscatedProfile = (requestedProfile == "unity6_obfuscated");
    const char* primaryLibName     = isObfuscatedProfile ? kObfMockLibName : kStdMockLibName;

    std::cout << "=== SxIL2CPP_v2 Portable Runtime Test Suite (profile=" << requestedProfile
              << ", ptr=" << (sizeof(void*) * 8) << "-bit, lib=" << primaryLibName << ") ===\n";

    // -------------------------------------------------------------------------
    // 1. Platform::SafeMem (ReadNoFault, TryRead, IsReadable, SafeCall)
    // -------------------------------------------------------------------------
    std::cout << "[1/16] Platform::SafeMem (Valid & Intentional 0x1000 Fault Safety)...\n";
    {
        constexpr uint64_t kSentinel = 0x1122334455667788ULL;
        const uint64_t validSrc = kSentinel;
        uint64_t outVal = 0;

        SX_CHECK(Sx::Platform::SafeMem::IsReadable(&validSrc, sizeof(validSrc)));
        SX_CHECK(Sx::Platform::SafeMem::ReadNoFault(&validSrc, outVal));
        SX_CHECK(outVal == kSentinel);

        outVal = 0;
        SX_CHECK(Sx::Platform::SafeMem::TryRead(&validSrc, outVal));
        SX_CHECK(outVal == kSentinel);

        // Intentionally invalid low address (0x1000) and nullptr
        const void* badAddr = reinterpret_cast<const void*>(static_cast<uintptr_t>(0x1000u));
        SX_CHECK(!Sx::Platform::SafeMem::IsReadable(nullptr, sizeof(uint64_t)));
        SX_CHECK(!Sx::Platform::SafeMem::IsReadable(badAddr, sizeof(uint64_t)));

        outVal = 0xCAFEu;
        SX_CHECK(!Sx::Platform::SafeMem::ReadNoFault(nullptr, outVal));
        SX_CHECK(!Sx::Platform::SafeMem::ReadNoFault(badAddr, outVal));
        SX_CHECK(!Sx::Platform::SafeMem::TryRead(nullptr, outVal));
        SX_CHECK(!Sx::Platform::SafeMem::TryRead(badAddr, outVal));

        // SafeCall: valid trivial leaf + faulting leaf + null fn
        int32_t counter = 25;
        SX_CHECK(Sx::Platform::SafeMem::SafeCall(&SafeCallIncrementLeaf, &counter));
        SX_CHECK(counter == 42);
        SX_CHECK(!Sx::Platform::SafeMem::SafeCall(&SafeCallFaultLeaf, &counter));
        SX_CHECK(counter == 42);
        SX_CHECK(!Sx::Platform::SafeMem::SafeCall(nullptr, nullptr));
    }

    // -------------------------------------------------------------------------
    // 2. Platform::Paths (WritableDir, CacheDir, BinaryDir, Join, EnsureDir)
    // -------------------------------------------------------------------------
    std::cout << "[2/16] Platform::Paths (WritableDir, CacheDir, BinaryDir, Join, EnsureDir)...\n";
    {
        const std::string writable = Sx::Platform::Paths::WritableDir();
        const std::string cache    = Sx::Platform::Paths::CacheDir();
        const std::string binary   = Sx::Platform::Paths::BinaryDir();
        SX_CHECK(!writable.empty());
        SX_CHECK(!cache.empty());
        SX_CHECK(!binary.empty());
        SX_CHECK(std::filesystem::exists(binary));

        const std::string joined1 = Sx::Platform::Paths::Join("alpha", "beta");
        const std::string joined2 = Sx::Platform::Paths::Join("alpha/", "/beta");
        SX_CHECK(joined1 == joined2);
        SX_CHECK(joined1.find("alpha") != std::string::npos && joined1.find("beta") != std::string::npos);

        const std::string testRoot = Sx::Platform::Paths::Join(
            cache,
            "sxil2cpp_v2_paths_unit_test_" + requestedProfile + "_" + std::to_string(CurrentProcessId()));
        const std::string nested   = Sx::Platform::Paths::Join(testRoot, "sub/leaf");
        SX_CHECK(Sx::Platform::Paths::EnsureDir(nested));
        SX_CHECK(std::filesystem::is_directory(nested));

        std::error_code ec;
        std::filesystem::remove_all(testRoot, ec);
    }

    // -------------------------------------------------------------------------
    // 3. Logging, ModuleWatcher (Timeout + Cancel + Delayed Load), InitAsync & O(S) Affix Recovery
    // -------------------------------------------------------------------------
    std::cout << "[3/16] Logging, ModuleWatcher, InitAsync & O(S) Export Recovery...\n";
    {
        LogCaptureContext logCtx{};
        const Sx::Log::Level prevLevel = Sx::Log::GetLevel();
        Sx::Log::SetLevel(Sx::Log::Level::Trace);
        Sx::Log::ClearRecentLogs();

        const uint32_t sinkToken = Sx::Log::AddSink(&TestLogSink, &logCtx);
        SX_CHECK(sinkToken != 0u);

        SX_LOG_INFO("Phase1Log", "formatted value=%d", 42);
        SX_LOG_WARN("Phase1Log", "zero-arg-warning");

        {
            std::lock_guard lock(logCtx.mutex);
            SX_CHECK(logCtx.records.size() == 2u);
            if (logCtx.records.size() == 2u) {
                SX_CHECK(logCtx.records[0].level == Sx::Log::Level::Info);
                SX_CHECK(logCtx.records[0].tag == "Phase1Log");
                SX_CHECK(logCtx.records[0].message == "formatted value=42");
                SX_CHECK(logCtx.records[1].level == Sx::Log::Level::Warn);
                SX_CHECK(logCtx.records[1].tag == "Phase1Log");
                SX_CHECK(logCtx.records[1].message == "zero-arg-warning");
            }
        }

        const auto recent = Sx::Log::GetRecentLogs();
        SX_CHECK(recent.size() >= 2u);
        bool sawFormatted = false;
        bool sawZeroArg   = false;
        for (const auto& entry : recent) {
            if (entry.tag == "Phase1Log" && entry.message == "formatted value=42") sawFormatted = true;
            if (entry.tag == "Phase1Log" && entry.message == "zero-arg-warning") sawZeroArg = true;
        }
        SX_CHECK(sawFormatted && sawZeroArg);

        SX_CHECK(Sx::Log::RemoveSink(sinkToken));
        SX_CHECK(!Sx::Log::RemoveSink(sinkToken));
        SX_LOG_INFO("Phase1Log", "after-remove");
        {
            std::lock_guard lock(logCtx.mutex);
            SX_CHECK(logCtx.records.size() == 2u);
        }
        Sx::Log::SetLevel(prevLevel);
    }

    // Verify StripThumbBit / IsThumbAddress constexpr helpers
    {
        constexpr uintptr_t kSample = static_cast<uintptr_t>(0x1001u);
#if SX_ARCH_ARM32
        SX_CHECK(Sx::Platform::IsThumbAddress(kSample));
        SX_CHECK(Sx::Platform::StripThumbBit(kSample) == static_cast<uintptr_t>(0x1000u));
#else
        SX_CHECK(!Sx::Platform::IsThumbAddress(kSample));
        SX_CHECK(Sx::Platform::StripThumbBit(kSample) == kSample);
#endif
    }

    // ModuleWatcher timeout & cancel checks on non-existent module names
    {
        struct WatchWaitCtx {
            std::mutex              mtx;
            std::condition_variable cv;
            bool                    fired = false;
            bool                    valid = true;
        } timeoutCtx{};

        auto hTimeout = Sx::Platform::WatchModule(
            "NonExistent_Sx_TimeoutModule_999.so",
            [](Sx::Platform::ModuleHandle mod, void* ud) {
                auto* c = static_cast<WatchWaitCtx*>(ud);
                std::lock_guard lk(c->mtx);
                c->fired = true;
                c->valid = mod.Valid();
                c->cv.notify_all();
            },
            &timeoutCtx,
            /*timeoutMs=*/40);
        SX_CHECK(static_cast<bool>(hTimeout));
        {
            std::unique_lock lk(timeoutCtx.mtx);
            timeoutCtx.cv.wait_for(lk, std::chrono::milliseconds(1500), [&]() { return timeoutCtx.fired; });
        }
        SX_CHECK(timeoutCtx.fired);
        SX_CHECK(!timeoutCtx.valid);
        Sx::Platform::CancelModuleWatch(hTimeout);

        std::atomic<bool> cancelledFired{false};
        auto hCancel = Sx::Platform::WatchModule(
            "NonExistent_Sx_CancelModule_999.so",
            [](Sx::Platform::ModuleHandle, void* ud) {
                static_cast<std::atomic<bool>*>(ud)->store(true, std::memory_order_release);
            },
            &cancelledFired,
            /*timeoutMs=*/5000);
        SX_CHECK(static_cast<bool>(hCancel));
        Sx::Platform::CancelModuleWatch(hCancel);
        SleepMs(25);
        SX_CHECK(!cancelledFired.load(std::memory_order_acquire));
    }

    // Live InitAsync delayed-load test: register InitAsync BEFORE loading the mock library!
    SX_CHECK(!Sx::IsInitialized());
    DynLibHandle mockLib = nullptr;
    {
        struct AsyncInitCtx {
            std::mutex              mtx;
            std::condition_variable cv;
            bool                    done   = false;
            Sx::InitResult          result = Sx::InitResult::ModuleNotFound;
        } asyncCtx{};

        Sx::InitOptions asyncOpts{};
        asyncOpts.moduleName             = primaryLibName;
        asyncOpts.timeoutMs              = 5000;
        asyncOpts.allowObfuscatedExports = true;

        Sx::InitAsync(
            asyncOpts,
            [](Sx::InitResult res, void* ud) {
                auto* c = static_cast<AsyncInitCtx*>(ud);
                std::lock_guard lk(c->mtx);
                c->result = res;
                c->done   = true;
                c->cv.notify_all();
            },
            &asyncCtx);

        SleepMs(20);
        mockLib = LoadSharedLib(primaryLibName);
        SX_CHECK(mockLib != nullptr);
        if (!mockLib) {
            std::cerr << "FATAL: Could not load " << primaryLibName << "\n";
            Sx::CancelInitAsync();
            return 1;
        }

        {
            std::unique_lock lk(asyncCtx.mtx);
            asyncCtx.cv.wait_for(lk, std::chrono::milliseconds(5000), [&]() { return asyncCtx.done; });
        }
        SX_CHECK(asyncCtx.done);
        SX_CHECK(asyncCtx.result == Sx::InitResult::Ok);
        SX_CHECK(Sx::IsInitialized());
    }

    // Immediate WatchModule fast-path on already-loaded mock library + invalid arg check
    {
        auto hInvalid = Sx::Platform::WatchModule("", nullptr, nullptr, 0);
        SX_CHECK(!static_cast<bool>(hInvalid));

        bool immediateFired = false;
        bool immediateValid = false;
        std::pair<bool*, bool*> immPair{&immediateFired, &immediateValid};
        auto hImm = Sx::Platform::WatchModule(
            primaryLibName,
            [](Sx::Platform::ModuleHandle mod, void* ud) {
                auto* pair = static_cast<std::pair<bool*, bool*>*>(ud);
                *(pair->first)  = true;
                *(pair->second) = mod.Valid();
            },
            &immPair,
            0);
        SX_CHECK(static_cast<bool>(hImm));
        SX_CHECK(immediateFired && immediateValid);
        Sx::Platform::CancelModuleWatch(hImm);
    }

    // Also test synchronous Init path (shutdown -> Init -> AlreadyInitialized)
    Sx::Shutdown();
    SX_CHECK(!Sx::IsInitialized());

    auto getProfileName     = reinterpret_cast<const char* (*)()>(LookupSharedSym(mockLib, "mock_get_profile_name"));
    auto hasObfExports      = reinterpret_cast<bool (*)()>(LookupSharedSym(mockLib, "mock_has_obfuscated_exports"));
    auto getSubCount        = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_event_subscribe_count"));
    auto getUnsubCount      = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_event_unsubscribe_count"));
    auto getWbCount         = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_gc_wbarrier_count"));
    auto resetWbCount       = reinterpret_cast<void (*)()>(LookupSharedSym(mockLib, "mock_reset_gc_wbarrier_count"));
    auto getGcDisableCount  = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_gc_disable_count"));
    auto getGcEnableCount   = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_gc_enable_count"));
    auto getGcStopWorldCnt  = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_gc_stop_world_count"));
    auto getGcStartWorldCnt = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_gc_start_world_count"));
    auto getHeapViolations  = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_heap_walk_violations"));
    auto getReentrantClass  = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_reentrant_class_for_each_calls"));
    auto getWeakTrackCalls  = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_weak_track_resurrection_calls"));
    auto setForceEmptyHeap  = reinterpret_cast<void (*)(bool)>(LookupSharedSym(mockLib, "mock_set_force_empty_heap_walk"));
    auto getLargeBufObj     = reinterpret_cast<Il2CppObject* (*)()>(LookupSharedSym(mockLib, "mock_get_large_buffer_obj"));
    auto getExactPageObj    = reinterpret_cast<Il2CppObject* (*)()>(LookupSharedSym(mockLib, "mock_get_exact_page_buffer_obj"));
    auto getContigExactObj  = reinterpret_cast<Il2CppObject* (*)()>(LookupSharedSym(mockLib, "mock_get_contiguous_exact_page_obj"));
    auto getContigFreeGhost = reinterpret_cast<Il2CppObject* (*)()>(LookupSharedSym(mockLib, "mock_get_contiguous_free_large_ghost"));
    auto getTrapPtrs        = reinterpret_cast<void (*)(void**, void**, void**)>(LookupSharedSym(mockLib, "mock_get_trap_ptrs"));
    auto attachValidMonitor = reinterpret_cast<void (*)(Il2CppObject*)>(LookupSharedSym(mockLib, "mock_attach_valid_monitor"));
    auto uses64BitGcHandle  = reinterpret_cast<bool (*)()>(LookupSharedSym(mockLib, "mock_uses_64bit_gchandle"));
    auto getWrongCtorCount  = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_wrong_ctor_count"));
    auto setNullableMono    = reinterpret_cast<void (*)(bool)>(LookupSharedSym(mockLib, "mock_set_nullable_mono_layout"));
    auto getStaticValNullCnt = reinterpret_cast<int (*)()>(LookupSharedSym(mockLib, "mock_get_static_value_null_set_count"));
    auto getMockColliderObj  = reinterpret_cast<Il2CppObject* (*)()>(LookupSharedSym(mockLib, "mock_get_collider_obj"));
    auto setRaycastDirectPtr = reinterpret_cast<void (*)(bool)>(LookupSharedSym(mockLib, "mock_set_raycasthit_direct_ptr"));

    SX_CHECK(getProfileName != nullptr && hasObfExports != nullptr);
    SX_CHECK(getSubCount != nullptr && getUnsubCount != nullptr);
    SX_CHECK(getWbCount != nullptr && resetWbCount != nullptr);
    SX_CHECK(getGcDisableCount != nullptr && getGcEnableCount != nullptr);
    SX_CHECK(getGcStopWorldCnt != nullptr && getGcStartWorldCnt != nullptr);
    SX_CHECK(getHeapViolations != nullptr && getReentrantClass != nullptr);
    SX_CHECK(getWeakTrackCalls != nullptr && setForceEmptyHeap != nullptr);
    SX_CHECK(getLargeBufObj != nullptr && getExactPageObj != nullptr);
    SX_CHECK(getContigExactObj != nullptr && getContigFreeGhost != nullptr);
    SX_CHECK(getTrapPtrs != nullptr && attachValidMonitor != nullptr && uses64BitGcHandle != nullptr);
    SX_CHECK(getWrongCtorCount != nullptr && setNullableMono != nullptr);
    SX_CHECK(getStaticValNullCnt != nullptr && getMockColliderObj != nullptr && setRaycastDirectPtr != nullptr);
    SX_CHECK(std::string(getProfileName()) == requestedProfile);
    SX_CHECK(hasObfExports() == isObfuscatedProfile);

    // If obfuscated profile, verify plain il2cpp_domain_get is genuinely ABSENT!
    if (isObfuscatedProfile) {
        const auto loadedMod = Sx::Platform::GetLoadedModule(primaryLibName);
        SX_CHECK(loadedMod.Valid());
        SX_CHECK(Sx::Platform::GetSymbol(loadedMod, "il2cpp_domain_get") == nullptr);
        SX_CHECK(Sx::Platform::GetSymbol(loadedMod, "il2cpp_domain_get_assemblies") == nullptr);
    }

    Sx::InitOptions opts{};
    opts.moduleName             = primaryLibName;
    opts.timeoutMs              = 2000;
    opts.allowObfuscatedExports = true;
    SX_CHECK(Sx::Init(opts) == Sx::InitResult::Ok);
    SX_CHECK(Sx::IsInitialized());
    SX_CHECK(Sx::Init(opts) == Sx::InitResult::AlreadyInitialized);
    SX_CHECK(Sx::ModuleBase() != 0u);
#if defined(_WIN32)
    SX_CHECK(Sx::ModuleBase() == reinterpret_cast<uintptr_t>(mockLib));
#endif
    SX_CHECK(Sx::RawDomain() != nullptr);

    // Verify O(S) EnumerateExports directly on Sx::Module()
    {
        struct EnumCtx {
            size_t count     = 0;
            bool   sawAnchor = false;
            bool   obf       = false;
        } enumCtx{0, false, isObfuscatedProfile};

        const bool enumOk = Sx::Platform::EnumerateExports(
            Sx::Module(),
            [](std::string_view name, void* addr, void* ud) -> bool {
                auto* c = static_cast<EnumCtx*>(ud);
                ++c->count;
                if (addr != nullptr) {
                    if (c->obf && name == "game_il2cpp_domain_get_wasting_your_life") {
                        c->sawAnchor = true;
                    } else if (!c->obf && name == "il2cpp_domain_get") {
                        c->sawAnchor = true;
                    }
                }
                return true;
            },
            &enumCtx);
        SX_CHECK(enumOk);
        SX_CHECK(enumCtx.count >= 60u);
        SX_CHECK(enumCtx.sawAnchor);
    }

    // RuntimeLayout ABI verification per active SX_MOCK_PROFILE
    const Sx::RuntimeLayout& layout = Sx::Layout();
    SX_CHECK(layout.probed);
    SX_CHECK(layout.objectHeaderSize == kObjHdr);
    SX_CHECK(layout.arrayHeaderSize == kArrHdr);
    SX_CHECK(layout.arrayLengthOffset == 3u * kPtrSize);
    SX_CHECK(layout.list.items == kExpectedListItemsOff);
    SX_CHECK(layout.list.size == kExpectedListSizeOff);
    SX_CHECK(layout.dictionary.count == kExpectedDictCountOff);
    SX_CHECK(layout.dictionary.freeCount == kExpectedDictFreeCountOff);
    SX_CHECK(layout.unityObject.cachedPtr == kExpectedUnityCachedPtrOff);
    SX_CHECK(layout.staticMethodHasDummyThis == isMonoProfile);
    SX_CHECK(layout.nullableHasValueFirst == !isMonoProfile);
    if (isObfuscatedProfile && sizeof(void*) == 8) {
        SX_CHECK(layout.methodInfoSize == 96u); // Unity 6 contiguous MethodInfo slab stride
    }

    // -------------------------------------------------------------------------
    // 4. Domain, Assembly, Image, Class, Field, Method, Property, Event, Type, Object
    // -------------------------------------------------------------------------
    std::cout << "[4/16] Reflection API (Domain..Object)...\n";
    Sx::Domain dom = Sx::Domain::Current();
    SX_CHECK(dom.Valid());
    SX_CHECK(dom.Assemblies().size() == 3);

    Sx::Image corlib   = Sx::Image::Corlib();
    Sx::Image gameImg  = Sx::Image::AssemblyCSharp();
    Sx::Image unityImg = Sx::Image::UnityCore();
    SX_CHECK(corlib.Valid() && corlib.Name() == "mscorlib.dll");
    SX_CHECK(gameImg.Valid() && gameImg.Name() == "Assembly-CSharp.dll");
    SX_CHECK(unityImg.Valid() && unityImg.Name() == "UnityEngine.CoreModule.dll");

    Sx::Class playerCls     = gameImg.Class("Game.Player");
    Sx::Class bossPlayerCls = gameImg.Class("Game.BossPlayer");
    Sx::Class iDamageable   = gameImg.Class("Game.IDamageable");
    Sx::Class gameObjCls    = unityImg.Class("UnityEngine.GameObject");
    SX_CHECK(playerCls.Valid());
    SX_CHECK(bossPlayerCls.Valid());
    SX_CHECK(iDamageable.Valid());
    SX_CHECK(gameObjCls.Valid());
    SX_CHECK(playerCls.Name() == "Player");
    SX_CHECK(playerCls.Namespace() == "Game");
    SX_CHECK(playerCls.Parent().Valid() && playerCls.Parent().Name() == "MonoBehaviour");
    SX_CHECK(playerCls.Implements(iDamageable));
    SX_CHECK(bossPlayerCls.Implements(iDamageable));

    // Nested class lookup
    Sx::Class statsCls = gameImg.Class("Game.Player.Stats");
    SX_CHECK(statsCls.Valid());
    SX_CHECK(statsCls.DeclaringType() == playerCls);

    // Fields (instance + static)
    Sx::Field fHealth     = playerCls.Field("health");
    Sx::Field fSpeed      = playerCls.Field("speed");
    Sx::Field fPlayerName = playerCls.Field("playerName");
    Sx::Field fOwnerGo    = playerCls.Field("ownerGo");
    Sx::Field fAlly       = playerCls.Field("ally");
    Sx::Field fTotal      = playerCls.Field("totalPlayers");
    SX_CHECK(fHealth.Valid() && fHealth.Offset() == kExpectedPlayerHealthOff);
    SX_CHECK(fSpeed.Valid() && fSpeed.Offset() == kExpectedPlayerSpeedOff);
    SX_CHECK(fPlayerName.Valid() && fPlayerName.Offset() == kExpectedPlayerNameOff);
    SX_CHECK(fOwnerGo.Valid() && fOwnerGo.Offset() == kExpectedPlayerOwnerGoOff);
    SX_CHECK(fAlly.Valid() && fAlly.Offset() == kExpectedPlayerAllyOff);
    SX_CHECK(fTotal.Valid() && fTotal.IsStatic());
    SX_CHECK(fTotal.GetStatic<int32_t>() == 7);
    fTotal.SetStatic<int32_t>(42);
    SX_CHECK(fTotal.GetStatic<int32_t>() == 42);

    // Instantiate Player object & manipulate fields/properties/methods/events
    Sx::Object player = playerCls.Instantiate(false);
    SX_CHECK(player.Valid());
    SX_CHECK(player.GetClass() == playerCls);
    player.SetField<int32_t>("health", 100);
    player.SetField<float>("speed", 5.5f);
    SX_CHECK(player.GetField<int32_t>("health") == 100);
    SX_CHECK_NEAR(player.GetField<float>("speed"), 5.5f, 1e-5f);

    // Method invocation (instance + static, runtime + direct ABI)
    Sx::Method mTakeDmg = playerCls.Method("TakeDamage", 1);
    SX_CHECK(mTakeDmg.Valid());
    auto dmgRes = mTakeDmg.TryRuntimeInvoke<int32_t>(player, 25);
    SX_CHECK(dmgRes.Ok() && dmgRes.Value() == 75);
    SX_CHECK(player.GetField<int32_t>("health") == 75);

    Sx::Method mBonus = playerCls.Method("ComputeBonus", 2);
    SX_CHECK(mBonus.Valid() && mBonus.IsStatic());
    SX_CHECK(mBonus.RuntimeInvoke<int32_t>(Sx::Object{}, 4, 5) == 30);
    // Direct native invocation respects staticMethodHasDummyThis (both Unity 2019 Mono & Unity 2022+/6!)
    SX_CHECK(mBonus.Invoke<int32_t>(4, 5) == 30);

    // Property getter & setter
    Sx::Property propName = playerCls.Property("Name");
    SX_CHECK(propName.Valid());
    Sx::System::String heroName = Sx::System::String::NewTemp("HeroOne");
    propName.Set<Il2CppString*>(player, heroName.Raw());
    Il2CppString* gotNameRaw = propName.Get<Il2CppString*>(player);
    SX_CHECK(gotNameRaw != nullptr);
    SX_CHECK(Sx::System::String(gotNameRaw).ToUtf8() == "HeroOne");

    // Event subscribe & unsubscribe
    Sx::Event evDamaged = playerCls.Event("OnDamaged");
    SX_CHECK(evDamaged.Valid());
    SX_CHECK(evDamaged.Adder().Valid() && evDamaged.Remover().Valid() && evDamaged.Raiser().Valid());
    Sx::Object dummyDelegate = Sx::Class::WellKnown::Delegate().Instantiate(false);
    SX_CHECK(evDamaged.Subscribe(player, dummyDelegate));
    SX_CHECK(evDamaged.Unsubscribe(player, dummyDelegate));
    SX_CHECK(getSubCount() == 1);
    SX_CHECK(getUnsubCount() == 1);

    // Type predicates
    Sx::Type playerType = playerCls.GetType();
    SX_CHECK(playerType.Valid() && playerType.IsClass());
    SX_CHECK(fHealth.GetType().IsInt());

    // -------------------------------------------------------------------------
    // 5. Obfuscation Pattern() + FieldByPattern + MethodByPattern + Queries
    // -------------------------------------------------------------------------
    std::cout << "[5/16] Obfuscated Pattern() & Structural Queries...\n";
    SX_CHECK(Sx::IsObfuscated("\xE3\x81\x82\xE3\x81\x84"));
    SX_CHECK(!Sx::IsObfuscated("health"));

    Sx::Field obfField = playerCls.FieldByPattern("{private, Single, nullptr}");
    SX_CHECK(obfField.Valid());
    SX_CHECK(obfField.Offset() == kExpectedPlayerObfOff);
    SX_CHECK(obfField.Pattern() == "{private, Single, nullptr}");

    Sx::Method obfMethod = playerCls.MethodByPattern("{public, Single, nullptr, {Int32, Single}}");
    SX_CHECK(obfMethod.Valid());
    auto obfRes = obfMethod.TryRuntimeInvoke<float>(player, 3, 2.5f);
    SX_CHECK(obfRes.Ok());
    SX_CHECK_NEAR(obfRes.Value(), 7.5f, 1e-5f);

    Sx::Field qField = playerCls.FindField(Sx::FieldQuery().Type("System.Single").Access("private"));
    SX_CHECK(qField == obfField);

    Sx::Method qMethod = playerCls.FindMethod(
        Sx::MethodQuery().Returns("System.Single").Params({"System.Int32", "System.Single"}).IsStatic(false));
    SX_CHECK(qMethod == obfMethod);

    Sx::Class foundObfCls = gameImg.FindClass(
        Sx::ClassQuery()
            .Inherits("UnityEngine.MonoBehaviour")
            .HasFieldType("System.Double")
            .HasMethod(Sx::MethodQuery().Returns("System.Boolean").Params({"System.Int32", "System.Single"}))
            .Unique());
    SX_CHECK(foundObfCls.Valid());
    SX_CHECK(Sx::IsObfuscated(foundObfCls.Name()));

    // -------------------------------------------------------------------------
    // 6. BoundClass / BoundField<T> (incl. static-field guard!) / BoundMethod<Sig>
    // -------------------------------------------------------------------------
    std::cout << "[6/16] BoundClass / BoundField (Static Guard) / BoundMethod...\n";
    Sx::BoundClass bPlayer("Assembly-CSharp.dll", "Game", "Player");
    Sx::BoundField<int32_t> bHealth(bPlayer, "health");
    Sx::BoundField<int32_t> bTotalPlayers(bPlayer, "totalPlayers");
    Sx::BoundMethod<int32_t(int32_t)> bTakeDamage(bPlayer, "TakeDamage");
    Sx::BoundMethod<int32_t(int32_t, int32_t)> bBonus(bPlayer, "ComputeBonus");

    SX_CHECK(bPlayer.Valid());
    SX_CHECK(bHealth.Valid() && !bHealth.IsStatic() && bHealth.Offset() == kExpectedPlayerHealthOff);
    SX_CHECK(bHealth.Get(player.Raw()) == 75);
    SX_CHECK(bHealth.Set(player.Raw(), 90));
    SX_CHECK(bHealth.Get(player.Raw()) == 90);
    SX_CHECK(bTakeDamage.Invoke(player.Raw(), 15) == 75);
    SX_CHECK(bBonus.InvokeStatic(3, 7) == 31);
    SX_CHECK(bTakeDamage.CallDirect(player.Raw(), 5) == 70);
    // Verifies static dummy-this injection on unity2019_mono AND direct call on unity2022_corefx / unity6!
    SX_CHECK(bBonus.CallDirectStatic(4, 6) == 34);

    // BoundField<int>::Set(inst, 42) on a static field MUST return false and NOT corrupt inst->klass!
    SX_CHECK(bTotalPlayers.Valid() && bTotalPlayers.IsStatic());
    Il2CppClass* const klassBefore = player.GetClass().Raw();
    SX_CHECK(klassBefore == playerCls.Raw());
    SX_CHECK(bTotalPlayers.Ptr(player.Raw()) == nullptr);
    SX_CHECK(bTotalPlayers.Get(player.Raw()) == 0);
    SX_CHECK(bTotalPlayers.Set(player.Raw(), 42) == false);
    SX_CHECK(player.GetClass().Raw() == klassBefore);
    SX_CHECK(bTotalPlayers.SetStatic(123) == true);
    SX_CHECK(bTotalPlayers.GetStatic() == 123);

    // -------------------------------------------------------------------------
    // 7. GC Write-Barrier Verification (Field::Set / BoundField::Set / Array<GameObject>::Set)
    // -------------------------------------------------------------------------
    std::cout << "[7/16] GC Write-Barrier Spy Verification...\n";
    {
        Sx::Unity::GameObject go1(gameObjCls.Instantiate(false));
        Sx::Unity::GameObject go2(gameObjCls.Instantiate(false));
        SX_CHECK(go1.Valid() && go2.Valid());

        resetWbCount();
        SX_CHECK(getWbCount() == 0);

        fOwnerGo.Set(player, go1);
        SX_CHECK(getWbCount() == 1);
        SX_CHECK(fOwnerGo.Get<Sx::Unity::GameObject>(player) == go1);

        fPlayerName.Set(player, Sx::String("BarrierFieldStr"));
        SX_CHECK(getWbCount() == 2);
        SX_CHECK(fPlayerName.Get<Sx::String>(player) == "BarrierFieldStr");

        fPlayerName.Set(player, "BarrierFieldLit");
        SX_CHECK(getWbCount() == 3);
        SX_CHECK(fPlayerName.Get<std::string>(player) == "BarrierFieldLit");

        Sx::BoundField<Sx::Unity::GameObject> bOwnerGo(bPlayer, "ownerGo");
        Sx::BoundField<Sx::String>            bPlayerName(bPlayer, "playerName");
        SX_CHECK(bOwnerGo.Set(player, go2));
        SX_CHECK(getWbCount() == 4);
        SX_CHECK(bOwnerGo.Get(player) == go2);

        SX_CHECK(bPlayerName.Set(player, Sx::String("BoundBarrierStr")));
        SX_CHECK(getWbCount() == 5);
        SX_CHECK(bPlayerName.Get(player) == "BoundBarrierStr");

        auto goArr = Sx::Array<Sx::Unity::GameObject>::New(2);
        SX_CHECK(goArr.Valid() && goArr.Length() == 2);
        const int wbBeforeArr = getWbCount();
        goArr.Set(0, go1);
        SX_CHECK(getWbCount() == wbBeforeArr + 1);
        goArr.Set(1, go2);
        SX_CHECK(getWbCount() == wbBeforeArr + 2);
        SX_CHECK(goArr.At(0) == go1 && goArr.At(1) == go2);

        auto goClone = goArr.Clone();
        SX_CHECK(goClone.Valid() && goClone.Length() == 2);
        SX_CHECK(getWbCount() == wbBeforeArr + 4);
        SX_CHECK(goClone.At(0) == go1 && goClone.At(1) == go2);
    }

    // -------------------------------------------------------------------------
    // 8. GcRoot / GcPinned / GcWeakRef / 64-bit Unity 6 GCHandle / GcWriteField / ThreadGuard / UnityDispatcher
    // -------------------------------------------------------------------------
    std::cout << "[8/16] GC Handles (incl. Unity 6 64-bit GCHandle), ThreadGuard & UnityDispatcher...\n";
    {
        static_assert(sizeof(Il2CppGCHandle) == sizeof(uintptr_t));

        Sx::GcRoot<Il2CppObject> root(player.Raw());
        SX_CHECK(root.Valid() && root.Get() == player.Raw());

        Sx::GcPinned<Il2CppObject> pinned(player.Raw());
        SX_CHECK(pinned.Valid() && pinned.Get() == player.Raw());

        Sx::GcWeakRef<Il2CppObject> weak(player.Raw());
        SX_CHECK(weak.Valid());
        auto locked = weak.Lock();
        SX_CHECK(locked.Valid() && locked.Get() == player.Raw());

        if (uses64BitGcHandle()) {
            SX_CHECK((static_cast<uint64_t>(root.Handle()) >> 32) == 0x00007FFFull);
            SX_CHECK((static_cast<uint64_t>(pinned.Handle()) >> 32) == 0x00007FFFull);
            SX_CHECK((static_cast<uint64_t>(weak.Handle()) >> 32) == 0x00007FFFull);
        }

        // Verify trackResurrection=true is safely downgraded to false (avoids Unity BoehmGC NotSupported abort)
        const int trackBefore = getWeakTrackCalls();
        Sx::GcWeakRef<Il2CppObject> weakTracked(player.Raw(), true);
        SX_CHECK(weakTracked.Valid() && weakTracked.Get() == player.Raw());
        SX_CHECK(getWeakTrackCalls() == trackBefore);

        // Verify Release() preserves full pointer-width Il2CppGCHandle without narrowing
        const Il2CppGCHandle rawHandle = pinned.Release();
        SX_CHECK(!pinned.Valid() && rawHandle != 0u);
        SX_CHECK(Sx::GetExports().il2cpp_gchandle_get_target(rawHandle) == player.Raw());
        Sx::GetExports().il2cpp_gchandle_free(rawHandle);
        SX_CHECK(Sx::GetExports().il2cpp_gchandle_get_target(rawHandle) == nullptr);

        Sx::GcRoot<Il2CppObject> moved = std::move(root);
        SX_CHECK(!root.Valid() && moved.Get() == player.Raw());
    }

    {
        const int wbBefore = getWbCount();
        Sx::System::String newName = Sx::System::String::NewTemp("BarrierHero");
        void** nameSlot = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(player.Raw()) + kExpectedPlayerNameOff);
        Sx::GcWriteField(player.Raw(), nameSlot, newName.Raw());
        SX_CHECK(getWbCount() == wbBefore + 1);
        SX_CHECK(Sx::System::String(reinterpret_cast<Il2CppString*>(*nameSlot)).ToUtf8() == "BarrierHero");
    }

    {
        bool workerAttachedInside = false;
        bool workerAttachedAfter  = true;
        std::thread worker([&]() {
            SX_CHECK(!Sx::IsThreadAttached());
            {
                Sx::ThreadGuard guard;
                workerAttachedInside = Sx::IsThreadAttached();
            }
            workerAttachedAfter = Sx::IsThreadAttached();
        });
        worker.join();
        SX_CHECK(workerAttachedInside);
        SX_CHECK(!workerAttachedAfter);
    }

    Sx::Dispatcher::Reset();
    Sx::Dispatcher::AttachMainThread();
    SX_CHECK(Sx::Dispatcher::IsMainThread());

    std::atomic<int> postedSum{0};
    Sx::Dispatcher::Post([&]() { postedSum.fetch_add(10); });
    Sx::Dispatcher::Post([&]() { postedSum.fetch_add(20); });
    SX_CHECK(Sx::Dispatcher::PendingCount() == 2);
    SX_CHECK(Sx::Dispatcher::Tick() == 2);
    SX_CHECK(postedSum.load() == 30);

    {
        std::atomic<int> syncValue{0};
        std::thread syncWorker([&]() {
            bool ok = Sx::Dispatcher::RunSync([&]() {
                syncValue.store(777);
            }, 2000);
            SX_CHECK(ok);
        });
        for (int i = 0; i < 400 && syncValue.load() == 0; ++i) {
            Sx::Dispatcher::Tick();
            SleepMs(1);
        }
        syncWorker.join();
        SX_CHECK(syncValue.load() == 777);
    }

    {
        std::atomic<int> gotResult{0};
        std::thread resWorker([&]() {
            auto opt = Sx::Dispatcher::RunSyncResult([]() -> int {
                return 1337;
            }, 2000);
            SX_CHECK(opt.has_value() && *opt == 1337);
            if (opt.has_value()) gotResult.store(*opt);
        });
        for (int i = 0; i < 400 && gotResult.load() == 0; ++i) {
            Sx::Dispatcher::Tick();
            SleepMs(1);
        }
        resWorker.join();
        SX_CHECK(gotResult.load() == 1337);
    }

    // RunSyncResult timeout while Pending -> returns std::nullopt, zero stack UAF
    {
        std::atomic<bool> timedOutLambdaRan{false};
        std::atomic<bool> workerSawNullopt{false};
        std::thread timeoutWorker([&]() {
            std::string stackLocal = "must-not-be-touched-after-timeout";
            auto opt = Sx::Dispatcher::RunSyncResult([&timedOutLambdaRan, stackLocal]() -> std::string {
                timedOutLambdaRan.store(true);
                return stackLocal + "-executed";
            }, 25);
            workerSawNullopt.store(!opt.has_value());
        });
        timeoutWorker.join();
        SX_CHECK(workerSawNullopt.load());
        SX_CHECK(Sx::Dispatcher::Tick() == 0);
        SX_CHECK(!timedOutLambdaRan.load());
    }

    // RunSyncResult timeout while ALREADY Running -> heap ResultBox prevents stack UAF
    {
        std::atomic<bool> taskStarted{false};
        std::atomic<bool> taskFinished{false};
        std::atomic<bool> workerReturned{false};
        std::atomic<bool> workerSawNullopt{false};

        auto invokeTimedOutRunning = [&]() {
            auto opt = Sx::Dispatcher::RunSyncResult([&taskStarted, &taskFinished, &workerReturned]() -> std::string {
                taskStarted.store(true, std::memory_order_release);
                for (int i = 0; i < 50 && !workerReturned.load(std::memory_order_acquire); ++i) {
                    SleepMs(10);
                }
                taskFinished.store(true, std::memory_order_release);
                return std::string("late-result-written-to-heap-box");
            }, 40);
            workerSawNullopt.store(!opt.has_value(), std::memory_order_release);
        };

        std::thread slowTimeoutWorker([&]() {
            invokeTimedOutRunning();
            workerReturned.store(true, std::memory_order_release);
        });

        for (int i = 0; i < 2000 && Sx::Dispatcher::PendingCount() == 0 && !workerReturned.load(std::memory_order_acquire); ++i) {
            if (i < 100) {
                std::this_thread::yield();
            } else {
                SleepMs(1);
            }
        }
        SX_CHECK(Sx::Dispatcher::Tick() == 1);
        slowTimeoutWorker.join();
        SX_CHECK(taskStarted.load());
        SX_CHECK(taskFinished.load());
        SX_CHECK(workerSawNullopt.load());
    }

    // -------------------------------------------------------------------------
    // 9. C#-Style Managed Ergonomics (String, Array, List, Dictionary, ManagedArg) & Enum
    // -------------------------------------------------------------------------
    std::cout << "[9/16] C#-Style Managed Ergonomics (String, Array, List, Dictionary) & Enum...\n";
    {
        Sx::String s = "Hello, World!";
        SX_CHECK(s.Valid());
        SX_CHECK(s.Length() == 13);
        SX_CHECK(s.ToUtf8() == "Hello, World!");
        SX_CHECK(s == "Hello, World!");
        SX_CHECK(s != "Goodbye");

        Sx::Array<Sx::byte> bytes = u8"byte arr";
        SX_CHECK(bytes.Valid());
        SX_CHECK(bytes.Length() == 8);
        SX_CHECK(bytes.AsSpan().size() == 8);
        SX_CHECK(bytes.ToString() == "byte arr");

        Sx::Array<int> nums = { 10, 20, 30 };
        SX_CHECK(nums.Valid());
        SX_CHECK(nums.Length() == 3);
        SX_CHECK(nums.AsSpan().size() == 3);
        SX_CHECK(nums[0] == 10 && nums[1] == 20 && nums[2] == 30);

        Sx::List<Sx::String> names = { "Alice", "Bob" };
        SX_CHECK(names.Valid());
        SX_CHECK(names.Count() == 2);
        SX_CHECK(names.At(0) == "Alice");
        SX_CHECK(names.At(1) == "Bob");
        SX_CHECK(names.AsSpan().size() == 2);

        std::vector<std::string> iterNames;
        for (Sx::String item : names) {
            iterNames.push_back(item.ToUtf8());
        }
        SX_CHECK(iterNames.size() == 2 && iterNames[0] == "Alice" && iterNames[1] == "Bob");

        names.push_back("Charlie");
        SX_CHECK(names.Count() == 3);
        SX_CHECK(names.At(2) == "Charlie");
        SX_CHECK(names.Contains("Bob"));
        SX_CHECK(!names.Contains("Missing"));
        names.RemoveAt(0);
        SX_CHECK(names.Count() == 2 && names.At(0) == "Bob" && names.At(1) == "Charlie");

        Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> myDict = { {"key", u8"byte arr"} };
        SX_CHECK(myDict.Valid());
        SX_CHECK(myDict.Count() == 1);
        SX_CHECK(myDict.ContainsKey("key"));
        SX_CHECK(!myDict.ContainsKey("other"));

        Sx::Array<Sx::byte> fetchedBytes{};
        SX_CHECK(myDict.TryGet("key", fetchedBytes));
        SX_CHECK(fetchedBytes.Valid() && fetchedBytes.ToString() == "byte arr");

        int forEachVisited = 0;
        myDict.ForEach([&](Sx::String k, Sx::Array<Sx::byte> v) {
            ++forEachVisited;
            SX_CHECK(k == "key");
            SX_CHECK(v.Valid() && v.ToString() == "byte arr");
        });
        SX_CHECK(forEachVisited == 1);

        myDict.Set("key2", u8"second");
        SX_CHECK(myDict.Count() == 2);
        SX_CHECK(myDict.Remove("key"));
        SX_CHECK(myDict.Count() == 1);
        SX_CHECK(!myDict.ContainsKey("key"));
        SX_CHECK(myDict.ContainsKey("key2"));

        Sx::Dictionary<Sx::String, Sx::Object> payload = {
            {"title",  "SxIL2CPP"},
            {"raw",    u8"bin!"},
            {"score",  int32_t{42}},
            {"nested", {{"inner", "ok"}}},
        };
        SX_CHECK(payload.Valid() && payload.Count() == 4);

        Sx::Object objTitle{};
        SX_CHECK(payload.TryGet("title", objTitle) && objTitle.Valid());
        SX_CHECK(Sx::String(objTitle) == "SxIL2CPP");

        Sx::Object objRaw{};
        SX_CHECK(payload.TryGet("raw", objRaw) && objRaw.Valid());
        SX_CHECK(Sx::ByteArray(objRaw).ToString() == "bin!");

        Sx::Object objScore{};
        SX_CHECK(payload.TryGet("score", objScore) && objScore.Valid());
        SX_CHECK(objScore.Unbox<int32_t>() == 42);

        Sx::Object objNested{};
        SX_CHECK(payload.TryGet("nested", objNested) && objNested.Valid());
        Sx::Dictionary<Sx::String, Sx::Object> innerDict(objNested);
        Sx::Object objInnerVal{};
        SX_CHECK(innerDict.TryGet("inner", objInnerVal) && Sx::String(objInnerVal) == "ok");

        SX_CHECK(getWrongCtorCount() == 0);
    }

    {
        Sx::System::String sTemp = Sx::System::String::NewTemp("Hello UTF-8 \xE2\x9C\x93");
        SX_CHECK(sTemp.Valid());
        SX_CHECK(sTemp.ToUtf8() == "Hello UTF-8 \xE2\x9C\x93");
        SX_CHECK(sTemp == std::string_view("Hello UTF-8 \xE2\x9C\x93"));

        auto sPinned = Sx::System::String::NewPinned("PinnedStr");
        SX_CHECK(sPinned.Valid());
        SX_CHECK(Sx::System::String(sPinned.Get()).ToUtf8() == "PinnedStr");

        Sx::System::String sIntern1 = Sx::System::String::Intern("InternKey");
        Sx::System::String sIntern2 = Sx::System::String::Intern("InternKey");
        SX_CHECK(sIntern1.Valid() && sIntern1.Raw() == sIntern2.Raw());

        std::vector<int32_t> initInts = {10, 20, 30, 40};
        auto intArr = Sx::System::Array<int32_t>::New(initInts);
        SX_CHECK(intArr.Valid() && intArr.Length() == 4);
        SX_CHECK(intArr.At(2) == 30);
        intArr.Set(2, 99);
        SX_CHECK(intArr[2] == 99);
        auto clonedArr = intArr.Clone();
        SX_CHECK(clonedArr.Valid() && clonedArr.Raw() != intArr.Raw() && clonedArr.At(2) == 99);

        auto emptyBytes = Sx::System::ByteArray::FromString("");
        SX_CHECK(emptyBytes.Valid() && emptyBytes.Empty() && emptyBytes.Length() == 0);
        SX_CHECK(emptyBytes.ToString().empty());

        auto bytesLegacy = Sx::System::ByteArray::FromString("SxIL2CPP_v2");
        SX_CHECK(bytesLegacy.Valid() && bytesLegacy.Length() == 11);
        SX_CHECK(bytesLegacy.ToString() == "SxIL2CPP_v2");

        Sx::Class dmgEnumCls = gameImg.Class("Game.DamageType");
        SX_CHECK(dmgEnumCls.Valid() && dmgEnumCls.IsEnum());
        SX_CHECK(Sx::System::Enum::NameOf(dmgEnumCls, 1) == "Fire");
        SX_CHECK(Sx::System::Enum::NameOf(dmgEnumCls, 99) == "True");
        int64_t parsedVal = -1;
        SX_CHECK(Sx::System::Enum::Parse(dmgEnumCls, "Ice", parsedVal) && parsedVal == 2);
        SX_CHECK(Sx::System::Enum::Values(dmgEnumCls).size() == 4);
    }

    // -------------------------------------------------------------------------
    // 10. Math (Quaternion::FromEuler/ToEuler Y-X-Z & Gimbal Lock) + Nullable (Profile-Aware)
    // -------------------------------------------------------------------------
    std::cout << "[10/16] Math (Quaternion Euler Y-X-Z) & Nullable ("
              << (isMonoProfile ? "Mono" : "CoreFX") << " Layout)...\n";
    {
        using Sx::System::Vector3;
        using Sx::System::Quaternion;
        using Sx::System::Matrix4x4;

        Vector3 orthBack = Vector3::Orthogonal(Vector3::Backward());
        SX_CHECK(orthBack.SqrMagnitude() > 0.5f);
        SX_CHECK_NEAR(Vector3::Dot(orthBack, Vector3::Backward()), 0.0f, 1e-5f);

        Vector3 subLeft = 10.0f - Vector3(1.0f, 2.0f, 3.0f);
        SX_CHECK_NEAR(subLeft.x, 9.0f, 1e-5f);
        SX_CHECK_NEAR(subLeft.y, 8.0f, 1e-5f);
        SX_CHECK_NEAR(subLeft.z, 7.0f, 1e-5f);

        Quaternion qRot = Quaternion::AngleAxis(90.0f, Vector3::Up());
        float outAngle = 0.0f;
        Vector3 outAxis{};
        qRot.ToAngleAxis(outAngle, outAxis);
        SX_CHECK_NEAR(outAngle, 90.0f, 1e-3f);
        SX_CHECK_NEAR(outAxis.y, 1.0f, 1e-3f);

        Vector3 euler = qRot.ToEuler();
        SX_CHECK_NEAR(euler.y, 90.0f, 1e-2f);

        const Vector3 e09090 = Quaternion::FromEuler(0.0f, 90.0f, 90.0f).ToEuler();
        SX_CHECK_NEAR(e09090.x, 0.0f, 1e-3f);
        SX_CHECK_NEAR(e09090.y, 90.0f, 1e-3f);
        SX_CHECK_NEAR(e09090.z, 90.0f, 1e-3f);

        const Vector3 cases[] = {
            {30.0f, 45.0f, 60.0f},
            {-20.0f, 110.0f, -35.0f},
            {90.0f, 35.0f, 0.0f},
            {-90.0f, 35.0f, 0.0f},
        };
        for (const Vector3& c : cases) {
            const Quaternion q1 = Quaternion::FromEuler(c.x, c.y, c.z);
            const Vector3    e1 = q1.ToEuler();
            SX_CHECK(!std::isnan(e1.x) && !std::isnan(e1.y) && !std::isnan(e1.z));
            const Quaternion q2 = Quaternion::FromEuler(e1.x, e1.y, e1.z);
            SX_CHECK(std::fabs(Quaternion::Dot(q1, q2)) > 0.9999f);
        }

        Matrix4x4 id = Matrix4x4::Identity();
        Vector3 pt = id.MultiplyPoint({1.0f, 2.0f, 3.0f});
        SX_CHECK_NEAR(pt.x, 1.0f, 1e-5f);
        SX_CHECK_NEAR(pt.y, 2.0f, 1e-5f);
        SX_CHECK_NEAR(pt.z, 3.0f, 1e-5f);

        SX_CHECK(Sx::System::NullableLayout<int32_t>::HasValueFirst() == !isMonoProfile);
        SX_CHECK(Sx::System::NullableLayout<int32_t>::Size() == 8u);
        if (!isMonoProfile) {
            SX_CHECK(Sx::System::NullableLayout<int32_t>::HasValueOffset() == 0u);
            SX_CHECK(Sx::System::NullableLayout<int32_t>::ValueOffset() == 4u);

            Sx::System::NullableCoreFX<int32_t> corefxMem{};
            Sx::System::NullableView<int32_t>   corefxView(&corefxMem);
            SX_CHECK(corefxView.Valid() && !corefxView.HasValue());
            SX_CHECK(!corefxView.ToOptional().has_value());
            corefxView.Set(555);
            SX_CHECK(corefxMem.hasValue && corefxMem.value == 555);
            SX_CHECK(corefxView.HasValue() && corefxView.Value() == 555);
            SX_CHECK(corefxView.ToOptional().value_or(0) == 555);

            const auto readBack = Sx::System::Nullable<int32_t>::ReadFrom(&corefxMem);
            SX_CHECK(readBack.HasValue() && readBack.Value() == 555);
            corefxView.Clear();
            SX_CHECK(!corefxView.HasValue() && !corefxMem.hasValue && corefxMem.value == 0);
            Sx::System::Nullable<int32_t>(888).WriteTo(&corefxMem);
            SX_CHECK(corefxMem.hasValue && corefxMem.value == 888);
        } else {
            SX_CHECK(Sx::System::NullableLayout<int32_t>::ValueOffset() == 0u);
            SX_CHECK(Sx::System::NullableLayout<int32_t>::HasValueOffset() == 4u);

            Sx::System::NullableMono<int32_t> monoMem{};
            Sx::System::NullableView<int32_t> monoView(&monoMem);
            SX_CHECK(monoView.Valid() && !monoView.HasValue());
            monoView.Set(555);
            SX_CHECK(monoMem.value == 555 && monoMem.hasValue);
            SX_CHECK(monoView.HasValue() && monoView.Value() == 555);
            const auto readBack = Sx::System::Nullable<int32_t>::ReadFrom(&monoMem);
            SX_CHECK(readBack.HasValue() && readBack.Value() == 555);
            monoView.Clear();
            SX_CHECK(!monoView.HasValue() && !monoMem.hasValue && monoMem.value == 0);
        }
    }

    // -------------------------------------------------------------------------
    // 11. Sx::Hook::ScopedHook (MinHook / Dobby + Telemetry) + VTableHook (subclass propagation)
    // -------------------------------------------------------------------------
    std::cout << "[11/16] Hooking (Inline Backend, Telemetry & VTableHook Subclass Propagation)...\n";
#if SX_ENABLE_HOOKS
    #if SX_PLATFORM_WINDOWS
        SX_CHECK(Sx::Hook::ActiveBackend() == Sx::Hook::Backend::MinHook);
    #elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
        SX_CHECK(Sx::Hook::ActiveBackend() == Sx::Hook::Backend::Dobby);
    #endif
    SX_CHECK(TargetAdd(2, 3) == 6);

    const Sx::Hook::HookTelemetry telBefore = Sx::Hook::GetTelemetry();
    SX_CHECK(telBefore.activeHooks == 0u);
    SX_CHECK(telBefore.lastForeignPc == 0u);

    SX_CHECK(g_addHook.InstallHook("TargetAdd", reinterpret_cast<void*>(&TargetAdd),
                                   reinterpret_cast<void*>(&DetourAdd)) == Sx::Hook::Status::Ok);
    SX_CHECK(g_addHook.IsActive());
    SX_CHECK(Sx::Hook::IsHooked("TargetAdd"));
    const Sx::Hook::Telemetry telActive = Sx::Hook::GetTelemetry();
    SX_CHECK(telActive.activeHooks == 1u);
    SX_CHECK(telActive.lastForeignPc == 0u);

    SX_CHECK(TargetAdd(2, 3) == 60);
    SX_CHECK(g_detourCalls.load() == 1);

    SX_CHECK(Sx::Hook::Disable("TargetAdd") == Sx::Hook::Status::Ok);
    SX_CHECK(TargetAdd(2, 3) == 6);
    SX_CHECK(g_detourCalls.load() == 1);

    // Duplicate target on a currently-disabled hook must still be rejected as AlreadyHooked!
    SX_CHECK(Sx::Hook::Install("TargetAddDupWhileDisabled",
                               reinterpret_cast<void*>(&TargetAdd),
                               reinterpret_cast<void*>(&DetourAdd)) == Sx::Hook::Status::AlreadyHooked);

    SX_CHECK(Sx::Hook::Enable("TargetAdd") == Sx::Hook::Status::Ok);
    SX_CHECK(TargetAdd(2, 3) == 60);
    SX_CHECK(g_detourCalls.load() == 2);

    g_addHook.Reset();
    SX_CHECK(!Sx::Hook::IsHooked("TargetAdd"));
    SX_CHECK(Sx::Hook::GetTelemetry().activeHooks == 0u);
    SX_CHECK(TargetAdd(2, 3) == 6);

    // Calling Original() on an inactive/moved-from ScopedHook must not crash (returns Ret{}).
    {
        Sx::Hook::ScopedHook<int(int, int)> emptyScoped;
        SX_CHECK(emptyScoped.Original(2, 3) == 0);
    }

    // Sx::Hook::OriginalCallGuard + Sx::Hook::CallOriginal<FnPtr> & CallOriginal<Sig>
    {
        Sx::Hook::OriginalCallGuard nullGuard(nullptr);
        SX_CHECK(!nullGuard.IsArmed());
        Sx::Hook::OriginalCallGuard validGuard(reinterpret_cast<void*>(&TargetRawCallOrig));
        SX_CHECK(!validGuard.IsArmed()); // Non-Titanox backend is a safe no-op
        Sx::Hook::OriginalCallGuard movedGuard(std::move(validGuard));
        SX_CHECK(!movedGuard.IsArmed());

        SX_CHECK(Sx::Hook::CallOriginal<int(*)(int, int)>(nullptr, nullptr, 4, 5) == 0);
        SX_CHECK(Sx::Hook::CallOriginal<int(int, int)>(
                     reinterpret_cast<void*>(&TargetRawCallOrig),
                     reinterpret_cast<void*>(&TargetRawCallOrig), 4, 5) == 13);

        g_rawCallOrigPtr = nullptr;
        g_rawCallOrigHits.store(0, std::memory_order_relaxed);
        SX_CHECK(Sx::Hook::Install("RawCallOrigTest",
                                   reinterpret_cast<void*>(&TargetRawCallOrig),
                                   reinterpret_cast<void*>(&DetourRawCallOrig),
                                   &g_rawCallOrigPtr) == Sx::Hook::Status::Ok);
        SX_CHECK(g_rawCallOrigPtr != nullptr);
        SX_CHECK(TargetRawCallOrig(4, 5) == 1013);
        SX_CHECK(g_rawCallOrigHits.load() == 1);
        SX_CHECK(Sx::Hook::Remove("RawCallOrigTest") == Sx::Hook::Status::Ok);
        SX_CHECK(TargetRawCallOrig(4, 5) == 13);
    }
#else
    SX_CHECK(Sx::Hook::ActiveBackend() == Sx::Hook::Backend::None);
#endif

    // VTableHook works on ALL platforms even when SX_ENABLE_HOOKS == 0!
    {
        Sx::Hook::VTableHook vhook;
        SX_CHECK(vhook.Install(playerCls.Raw(), mTakeDmg.Raw(), reinterpret_cast<void*>(&DetourTakeDamage), true));
        SX_CHECK(vhook.IsInstalled());
        SX_CHECK(vhook.HasVTablePatch());
        SX_CHECK(vhook.PatchedVTableSlotCount() == 2u); // Player + BossPlayer!
        g_origTakeDamage = vhook.Original<TakeDamageFn>();
        void* const firstOrigPtr = vhook.OriginalPtr();
        SX_CHECK(g_origTakeDamage != nullptr && firstOrigPtr != nullptr);

        player.SetField<int32_t>("health", 100);
        auto res = mTakeDmg.TryRuntimeInvoke<int32_t>(player, 40);
        SX_CHECK(res.Ok() && res.Value() == 80);
        SX_CHECK(g_vtableDetourCalls.load() == 1);

        // Re-installing on an already-active VTableHook MUST Restore() BEFORE probing
        // so the saved original pointer remains the real function (never DetourTakeDamage!).
        g_vtableReinstallCalls.store(0, std::memory_order_relaxed);
        SX_CHECK(vhook.Install(playerCls.Raw(), mTakeDmg.Raw(),
                               reinterpret_cast<void*>(&DetourTakeDamageReinstall), true));
        SX_CHECK(vhook.IsInstalled());
        SX_CHECK(vhook.OriginalPtr() == firstOrigPtr);
        SX_CHECK(vhook.PatchedVTableSlotCount() == 2u);
        g_origTakeDamageReinstall = vhook.Original<TakeDamageFn>();

        player.SetField<int32_t>("health", 100);
        auto resRe = mTakeDmg.TryRuntimeInvoke<int32_t>(player, 10);
        SX_CHECK(resRe.Ok() && resRe.Value() == 85); // 100 - (10 + 5)
        SX_CHECK(g_vtableReinstallCalls.load() == 1);
        SX_CHECK(g_vtableDetourCalls.load() == 1); // Old detour must NOT have been chained!
    }
    player.SetField<int32_t>("health", 100);
    auto resAfterRestore = mTakeDmg.TryRuntimeInvoke<int32_t>(player, 40);
    SX_CHECK(resAfterRestore.Ok() && resAfterRestore.Value() == 60);
    SX_CHECK(g_vtableDetourCalls.load() == 1);

    // -------------------------------------------------------------------------
    // 12. Inspector (DumpObject DAG vs Cycle + Emoji, FindHeapObjects w/ Raw GC Blocks, FastStackWalk)
    // -------------------------------------------------------------------------
    std::cout << "[12/16] Inspector (DumpObject, FindHeapObjects w/ BoehmGC Junk & FastStackWalk)...\n";
    {
        Sx::Object boss = bossPlayerCls.Instantiate(false);
        SX_CHECK(boss.Valid());
        Sx::Unity::GameObject sharedGo(gameObjCls.Instantiate(false));
        fOwnerGo.Set(player, sharedGo);
        fOwnerGo.Set(boss, sharedGo);
        fAlly.Set(player, boss);
        fAlly.Set(boss, player);
        fPlayerName.Set(player, "BarrierHero \xF0\x9F\x98\x80");

        Sx::Inspector::InspectOptions inspOpts{};
        inspOpts.maxDepth = 4;
        std::string dumpStr = Sx::Inspector::DumpObject(player.Raw(), inspOpts);
        SX_CHECK(!dumpStr.empty());
        SX_CHECK(dumpStr.find("Player") != std::string::npos);
        SX_CHECK(dumpStr.find("health") != std::string::npos);
        SX_CHECK(dumpStr.find("BarrierHero \xF0\x9F\x98\x80") != std::string::npos);
        SX_CHECK(dumpStr.find("<cycle>") != std::string::npos);
        SX_CHECK(dumpStr.find("<ref 0x") != std::string::npos);

        fAlly.Set(player, nullptr);
        fAlly.Set(boss, nullptr);

        // Attach a valid native MonitorData* to player to prove valid non-null monitors pass validation
        attachValidMonitor(player.Raw());

        void* interiorTrapPtr       = nullptr;
        void* invalidMonitorTrapPtr = nullptr;
        void* freeHblkGhostPtr      = nullptr;
        getTrapPtrs(&interiorTrapPtr, &invalidMonitorTrapPtr, &freeHblkGhostPtr);
        SX_CHECK(interiorTrapPtr != nullptr && invalidMonitorTrapPtr != nullptr && freeHblkGhostPtr != nullptr);

        const int disBefore   = getGcDisableCount();
        const int enBefore    = getGcEnableCount();
        const int stopBefore  = getGcStopWorldCnt();
        const int startBefore = getGcStartWorldCnt();
        auto foundAll = Sx::Inspector::FindHeapObjects(playerCls.Raw(), true, 64);
        SX_CHECK(getGcDisableCount() == disBefore + 1);
        SX_CHECK(getGcEnableCount() == enBefore + 1);
        SX_CHECK(getGcStopWorldCnt() == stopBefore + 1);
        SX_CHECK(getGcStartWorldCnt() == startBefore + 1);
        SX_CHECK(getHeapViolations() == 0);
        SX_CHECK(getReentrantClass() == 0);

        bool sawPlayer = false;
        bool sawBoss   = false;
        bool sawTrap   = false;
        std::vector<const void*> seenPtrs;
        for (const auto& r : foundAll) {
            Il2CppObject* obj = r.Get();
            SX_CHECK(obj != nullptr);
            seenPtrs.push_back(obj);
            if (obj == player.Raw()) sawPlayer = true;
            if (obj == boss.Raw()) sawBoss = true;
            if (obj == interiorTrapPtr || obj == invalidMonitorTrapPtr || obj == freeHblkGhostPtr) {
                sawTrap = true;
            }
            Il2CppClass* objCls = Sx::GetExports().il2cpp_object_get_class(obj);
            SX_CHECK(objCls == playerCls.Raw() || objCls == bossPlayerCls.Raw());
        }
        SX_CHECK(sawPlayer && sawBoss && !sawTrap);
        // Verify zero duplicate matches
        std::sort(seenPtrs.begin(), seenPtrs.end());
        SX_CHECK(std::unique(seenPtrs.begin(), seenPtrs.end()) == seenPtrs.end());

        // Exact class scan (includeSubclasses = false)
        auto foundExact = Sx::Inspector::FindHeapObjects(playerCls.Raw(), false, 64);
        bool exactSawPlayer = false;
        bool exactSawBoss   = false;
        for (const auto& r : foundExact) {
            Il2CppObject* obj = r.Get();
            SX_CHECK(obj != interiorTrapPtr && obj != invalidMonitorTrapPtr && obj != freeHblkGhostPtr);
            if (obj == player.Raw()) exactSawPlayer = true;
            if (obj == boss.Raw()) exactSawBoss = true;
        }
        SX_CHECK(exactSawPlayer && !exactSawBoss);

        // Interface scan (Game.IDamageable -> finds Player + BossPlayer, zero traps)
        SX_CHECK(iDamageable.Valid() && iDamageable.IsInterface());
        auto foundIface = Sx::Inspector::FindHeapObjects(iDamageable.Raw(), true, 64);
        bool ifaceSawPlayer = false;
        bool ifaceSawBoss   = false;
        for (const auto& r : foundIface) {
            Il2CppObject* obj = r.Get();
            SX_CHECK(obj != interiorTrapPtr && obj != invalidMonitorTrapPtr && obj != freeHblkGhostPtr);
            if (obj == player.Raw()) ifaceSawPlayer = true;
            if (obj == boss.Raw()) ifaceSawBoss = true;
        }
        SX_CHECK(ifaceSawPlayer && ifaceSawBoss);

        // Large-object hblk (3000B + 1096B slack), exact-4096-multiple large object,
        // AND contiguous 8KB pair (FREE 4KB w/ stale LargeBuffer followed by live 4KB ExactPageBuffer)
        Sx::Class largeBufCls = gameImg.Class("Game.LargeBuffer");
        SX_CHECK(largeBufCls.Valid());
        auto foundLarge = Sx::Inspector::FindHeapObjects(largeBufCls.Raw(), false, 64);
        SX_CHECK(foundLarge.size() == 1u && foundLarge[0].Get() == getLargeBufObj());
        SX_CHECK(foundLarge[0].Get() != getContigFreeGhost());

        Sx::Class exactPageCls = gameImg.Class("Game.ExactPageBuffer");
        SX_CHECK(exactPageCls.Valid());
        auto foundExactPage = Sx::Inspector::FindHeapObjects(exactPageCls.Raw(), false, 64);
        SX_CHECK(foundExactPage.size() == 2u);
        bool sawExact1 = false;
        bool sawExact2 = false;
        for (const auto& r : foundExactPage) {
            if (r.Get() == getExactPageObj()) sawExact1 = true;
            if (r.Get() == getContigExactObj()) sawExact2 = true;
        }
        SX_CHECK(sawExact1 && sawExact2);

        // maxResults cap enforcement
        auto foundCapped = Sx::Inspector::FindHeapObjects(playerCls.Raw(), true, 1);
        SX_CHECK(foundCapped.size() == 1u);

        // GCHandle fallback path (when il2cpp_gc_foreach_heap emits 0 chunks) + FindGCHandleObjects
        {
            Sx::GcRoot<Il2CppObject> rootedPlayer(player.Raw());
            SX_CHECK(rootedPlayer.Valid());

            setForceEmptyHeap(true);
            auto foundFallback = Sx::Inspector::FindHeapObjects(playerCls.Raw(), true, 64);
            setForceEmptyHeap(false);
            SX_CHECK(getHeapViolations() == 0);
            bool fbSawPlayer = false;
            for (const auto& r : foundFallback) {
                if (r.Get() == player.Raw()) fbSawPlayer = true;
            }
            SX_CHECK(fbSawPlayer);

            const int stopBeforeGcScan = getGcStopWorldCnt();
            auto foundDirectGc = Sx::Inspector::FindGCHandleObjects(playerCls.Raw(), true, 64);
            SX_CHECK(getGcStopWorldCnt() == stopBeforeGcScan);
            bool directSawPlayer = false;
            for (const auto& r : foundDirectGc) {
                if (r.Get() == player.Raw()) directSawPlayer = true;
            }
            SX_CHECK(directSawPlayer);
        }

        // ObjectInspector hardening: HasFieldRVA skip, data_size bounds check & SafeMem invalid-pointer guard
        {
            Sx::Class staticProbeCls = gameImg.Class("Game.StaticInspectProbe");
            SX_CHECK(staticProbeCls.Valid());
            std::string staticDump = Sx::Inspector::DumpStaticFields(staticProbeCls.Raw());
            SX_CHECK(staticDump.find("validCount") != std::string::npos);
            SX_CHECK(staticDump.find("4242") != std::string::npos);
            SX_CHECK(staticDump.find("rvaBlob = <rva>") != std::string::npos);
            SX_CHECK(staticDump.find("oobStatic") != std::string::npos);
            SX_CHECK(staticDump.find("<out-of-bounds>") != std::string::npos);

            auto* badObjPtr = reinterpret_cast<Il2CppObject*>(static_cast<uintptr_t>(0x1000u));
            std::string badObjDump = Sx::Inspector::DumpObject(badObjPtr);
            SX_CHECK(badObjDump.find("<unreadable-object") != std::string::npos);

            auto* badClsPtr = reinterpret_cast<Il2CppClass*>(static_cast<uintptr_t>(0x1000u));
            std::string badClsDump = Sx::Inspector::DumpStaticFields(badClsPtr);
            SX_CHECK(badClsDump == "<unreadable-class>");
        }

        std::vector<std::string> walked;
        Sx::System::FastStackWalk::Walk([&](Sx::Method m) {
            walked.emplace_back(m.Name());
        });
        SX_CHECK(walked.size() == 2u);
        if (walked.size() == 2u) {
            SX_CHECK(walked[0] == "TakeDamage");
            SX_CHECK(walked[1] == "ComputeBonus");
        }

        int earlyCount = 0;
        Sx::System::FastStackWalk::Walk([&](Sx::Method) -> bool {
            ++earlyCount;
            return false;
        });
        SX_CHECK(earlyCount == 1);
    }

    // -------------------------------------------------------------------------
    // 13. Standalone Dumpers (Normal & Advanced + Byte-for-Byte Canonical Pattern Parity)
    // -------------------------------------------------------------------------
    std::cout << "[13/16] Standalone Dumpers & Byte-for-Byte Canonical Pattern Parity...\n";
#if SX_ENABLE_DUMPER
    {
        // Standalone DumperEngine resolves standard il2cpp_* exports; in unity6_obfuscated
        // profile, load the standard mock alongside solely for the standalone Dumper test.
        DynLibHandle dumperExtraLib = nullptr;
        const char*  dumperModName  = primaryLibName;
        if (isObfuscatedProfile) {
            dumperExtraLib = LoadSharedLib(kStdMockLibName);
            SX_CHECK(dumperExtraLib != nullptr);
            dumperModName = kStdMockLibName;
        }

        const auto tempDir = std::filesystem::temp_directory_path() /
                             ("sxil2cpp_v2_test_dumps_" + requestedProfile + "_" +
                              std::to_string(CurrentProcessId()));
        std::filesystem::create_directories(tempDir);
        const auto normalFile   = tempDir / "normal_dump.cs";
        const auto advancedFile = tempDir / "advanced_dump.cs";

        Sx::Dumper::NormalOptions nOpts{};
        nOpts.ModuleName        = dumperModName;
        nOpts.VersionInFileName = false;
        nOpts.ParameterDefaults = false;
        auto nRes = Sx::Dumper::Normal(normalFile.string().c_str(), nOpts);
        SX_CHECK(nRes.Success);
        SX_CHECK(nRes.Images == 3);
        SX_CHECK(nRes.Classes > 0);
        std::string nContent = ReadWholeFile(normalFile);
        SX_CHECK(!nContent.empty());
        SX_CHECK(nContent.find("class Player") != std::string::npos);
        SX_CHECK(nContent.find("TakeDamage") != std::string::npos);

        Sx::Dumper::AdvancedOptions aOpts{};
        aOpts.ModuleName        = dumperModName;
        aOpts.VersionInFileName = false;
        aOpts.Attributes        = false;
        aOpts.ParameterDefaults = false;
        auto aRes = Sx::Dumper::Advanced(advancedFile.string().c_str(), aOpts);
        SX_CHECK(aRes.Success);
        SX_CHECK(aRes.Images == 3);
        SX_CHECK(aRes.Classes > 0);
        std::string aContent = ReadWholeFile(advancedFile);
        SX_CHECK(!aContent.empty());
        SX_CHECK(aContent.find("class Player") != std::string::npos);
        SX_CHECK(aContent.find("SignaturePattern:") != std::string::npos);

        const auto verifyPatternParity = [&](Sx::Class cls) {
            const std::string expectedClassFieldPat = "// FieldPattern: " + cls.FieldPattern() + "\n";
            SX_CHECK(aContent.find(expectedClassFieldPat) != std::string::npos);
            SX_CHECK(cls.FieldPattern().find('"') == std::string::npos);

            for (const Sx::Field& f : cls.Fields()) {
                const std::string pat = f.Pattern();
                SX_CHECK(!pat.empty() && pat.find('"') == std::string::npos);
                SX_CHECK(aContent.find("Pattern: " + pat + "\n") != std::string::npos);
            }
            for (const Sx::Method& m : cls.Methods()) {
                const std::string pat = m.Pattern();
                SX_CHECK(!pat.empty() && pat.find('"') == std::string::npos);
                SX_CHECK(aContent.find("// SignaturePattern: " + pat + "\n") != std::string::npos);
            }
        };
        verifyPatternParity(playerCls);
        verifyPatternParity(foundObfCls);

        // Pattern Collision Linter verification (Game.CollisionProbe: 2 fields + 2 methods)
        SX_CHECK(aRes.PatternCollisions == 4u);
        SX_CHECK(aContent.find("// [COLLISION x2]") != std::string::npos);

        // Standalone Streamed JSON Dumper (Schema v1)
        const auto jsonFile = tempDir / "dump.json";
        Sx::Dumper::JsonOptions jOpts{};
        jOpts.ModuleName        = dumperModName;
        jOpts.VersionInFileName = false;
        jOpts.ParameterDefaults = false;
        jOpts.LintPatterns      = true;
        jOpts.Compact           = false;
        const auto jRes = Sx::Dumper::Json(jsonFile.string().c_str(), jOpts);
        SX_CHECK(jRes.Success);
        SX_CHECK(jRes.Images == 3u);
        SX_CHECK(jRes.Classes == aRes.Classes);
        SX_CHECK(jRes.PatternCollisions == 4u);

        const std::string jContent = ReadWholeFile(jsonFile);
        SX_CHECK(!jContent.empty() && jContent.front() == '{');
        SX_CHECK(jContent.find("\"schemaVersion\": 1") != std::string::npos ||
                 jContent.find("\"schemaVersion\":1") != std::string::npos);
        SX_CHECK(jContent.find("\"Game.Player\"") != std::string::npos);
        SX_CHECK(jContent.find("\"CollisionProbe\"") != std::string::npos);
        SX_CHECK(jContent.find("\"unique\": false") != std::string::npos ||
                 jContent.find("\"unique\":false") != std::string::npos);
        SX_CHECK(jContent.find("\"unique\": true") != std::string::npos ||
                 jContent.find("\"unique\":true") != std::string::npos);

        // StreamJsonToCallback (zero-disk streaming, byte-for-byte parity with Json())
        std::string streamedJson;
        size_t streamChunks = 0u;
        struct StreamCtx {
            std::string* out;
            size_t*      chunks;
        } sCtx{&streamedJson, &streamChunks};
        auto streamCb = [](const char* data, size_t size, void* ud) -> void {
            auto* ctx = static_cast<StreamCtx*>(ud);
            ctx->out->append(data, size);
            ++(*ctx->chunks);
        };
        const auto sRes = Sx::Dumper::StreamJsonToCallback(streamCb, &sCtx, jOpts);
        SX_CHECK(sRes.Success);
        SX_CHECK(sRes.Classes == jRes.Classes);
        SX_CHECK(sRes.PatternCollisions == 4u);
        SX_CHECK(streamChunks >= 1u);
        SX_CHECK(streamedJson == jContent);

        // Single-Pass Multi-Sink RunPipeline (all 5 sinks simultaneously, byte-for-byte parity)
        const auto pipeNormalFile   = tempDir / "pipe_normal.cs";
        const auto pipeAdvancedFile = tempDir / "pipe_advanced.cs";
        const auto pipeJsonFile     = tempDir / "pipe_dump.json";
        std::string pipeStreamedJson;
        size_t pipeStreamChunks = 0u;
        StreamCtx pipeStreamCtx{&pipeStreamedJson, &pipeStreamChunks};

        struct SummaryCtx {
            size_t count = 0u;
            bool   sawPlayer = false;
            bool   sawCollisionProbe = false;
        } sumCtx{};
        auto summaryCb = [](const Sx::Dumper::ClassSummary& cs, void* ud) -> void {
            auto* ctx = static_cast<SummaryCtx*>(ud);
            ++ctx->count;
            if (cs.Name && cs.Namespace &&
                std::string_view(cs.Namespace) == "Game" &&
                std::string_view(cs.Name) == "Player") {
                ctx->sawPlayer = true;
            }
            if (cs.Name && std::string_view(cs.Name) == "CollisionProbe" &&
                cs.FieldCount == 2u && cs.MethodCount == 2u) {
                ctx->sawCollisionProbe = true;
            }
        };

        const std::string pipeNormalStr   = pipeNormalFile.string();
        const std::string pipeAdvancedStr = pipeAdvancedFile.string();
        const std::string pipeJsonStr     = pipeJsonFile.string();

        Sx::Dumper::PipelineOptions pOpts{};
        pOpts.ModuleName         = dumperModName;
        pOpts.VersionInFileName  = false;
        pOpts.NormalPath         = pipeNormalStr.c_str();
        pOpts.AdvancedPath       = pipeAdvancedStr.c_str();
        pOpts.JsonPath           = pipeJsonStr.c_str();
        pOpts.CallbackSink       = summaryCb;
        pOpts.CallbackUserData   = &sumCtx;
        pOpts.JsonStreamCallback = streamCb;
        pOpts.JsonStreamUserData = &pipeStreamCtx;
        pOpts.Attributes         = false;
        pOpts.ParameterDefaults  = false;
        pOpts.LintPatterns       = true;
        pOpts.CompactJson        = false;

        const auto pRes = Sx::Dumper::RunPipeline(pOpts);
        SX_CHECK(pRes.Success);
        SX_CHECK(pRes.Images == 3u);
        SX_CHECK(pRes.Classes == nRes.Classes);
        SX_CHECK(pRes.PatternCollisions == 4u);
        SX_CHECK(pRes.Normal.Success && pRes.Advanced.Success && pRes.Json.Success);
        SX_CHECK(pRes.CallbackCount == pRes.Classes && pipeStreamChunks >= 1u);
        SX_CHECK(sumCtx.count == pRes.Classes && sumCtx.sawPlayer && sumCtx.sawCollisionProbe);
        SX_CHECK(ReadWholeFile(pipeNormalFile) == nContent);
        SX_CHECK(ReadWholeFile(pipeAdvancedFile) == aContent);
        SX_CHECK(ReadWholeFile(pipeJsonFile) == jContent);
        SX_CHECK(pipeStreamedJson == jContent);

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        (void)dumperExtraLib;
    }
#endif

    // -------------------------------------------------------------------------
    // 14. Phase 2 Integration: Result, DebugChecks/ABI, Mirror, Bindings v2,
    //     FlatClassTable, RuntimeLayout::Summary, Quiescence, HookHub & SmartRouter
    // -------------------------------------------------------------------------
    std::cout << "[14/16] Phase 2 (Result, DebugChecks, Mirror, Bindings v2, FlatClassTable, Layout, HookHub, SmartRouter)...\n";

    // 14a. Sx::Result<T, Error> + SX_DEBUG_CHECKS + VerifyDirectCallAbi
    {
        const auto okRes = Sx::Result<int>::Success(21)
                               .Map([](int v) { return v * 2; })
                               .AndThen([](int v) -> Sx::Result<int> { return Sx::Result<int>::Success(v + 8); });
        SX_CHECK(okRes.Ok() && static_cast<bool>(okRes) && okRes.Value() == 50 && *okRes == 50);
        SX_CHECK(okRes.ValueOr(0) == 50);

        bool mapRanOnErr = false;
        const auto errRes =
            Sx::Result<int>::Failure(Sx::Error::Formatted(Sx::ErrorCode::AbiMismatch, "abi", "slot=%d", 2))
                .Map([&](int v) {
                    mapRanOnErr = true;
                    return v + 1;
                });
        SX_CHECK(!errRes.Ok() && errRes.HasError() && !mapRanOnErr);
        SX_CHECK(errRes.ValueOr(99) == 99);
        SX_CHECK(errRes.Err().code == Sx::ErrorCode::AbiMismatch);
        SX_CHECK(std::string(errRes.Err().What()).find("slot=2") != std::string::npos);

        const auto voidOk = Sx::Result<void>::Success().Map([]() { return 7; });
        SX_CHECK(voidOk.Ok() && voidOk.Value() == 7);
        const auto voidErr = Sx::Result<void>::Failure(Sx::ErrorCode::InvalidArgument, "bad-arg");
        SX_CHECK(voidErr.HasError() && voidErr.Err().code == Sx::ErrorCode::InvalidArgument);

        auto moveOnly = Sx::Result<std::unique_ptr<int>>::Emplace(new int(314));
        auto movedRes = std::move(moveOnly);
        SX_CHECK(movedRes.Ok() && movedRes.Value() != nullptr && *movedRes.Value() == 314);

        // SX_DEBUG_CHECKS macros (one-shot diagnostics in Debug, zero-overhead no-op in Release)
        SX_CHECK(Sx::Dispatcher::HasMainThread());
        {
            LogCaptureContext dbgLog{};
            const Sx::Log::Level prevLevel = Sx::Log::GetLevel();
            Sx::Log::SetLevel(Sx::Log::Level::Trace);
            const uint32_t tok = Sx::Log::AddSink(&TestLogSink, &dbgLog);

            Sx::Object nullObj{};
            (void)nullObj;
            SX_CHECK_NON_NULL(player, "valid-player");
            for (int i = 0; i < 3; ++i) {
                SX_CHECK_NON_NULL(nullObj, "null-test-obj");
            }
            SX_CHECK_MAIN_THREAD();
            SX_CHECK_THREAD_ATTACHED();

            Sx::Log::RemoveSink(tok);
            Sx::Log::SetLevel(prevLevel);

            std::lock_guard lock(dbgLog.mutex);
            size_t nullWarnings = 0;
            for (const auto& rec : dbgLog.records) {
                if (rec.tag == "DebugChecks" && rec.message.find("null-test-obj") != std::string::npos) {
                    ++nullWarnings;
                }
            }
#if SX_DEBUG_CHECKS
            SX_CHECK(nullWarnings == 1u); // One-shot per call site in Debug
#else
            SX_CHECK(nullWarnings == 0u); // Compiled out completely in Release
#endif
        }

        // Bind-time ABI verification
        SX_CHECK(Sx::Debug::VerifyDirectCallAbi<int32_t(Il2CppObject*, int32_t)>(mTakeDmg, Sx::Debug::CallMode::Direct).Ok());
        SX_CHECK(Sx::Debug::VerifyDirectCallAbi<int32_t(int32_t)>(mTakeDmg, Sx::Debug::CallMode::Instance).Ok());
        SX_CHECK(Sx::Debug::VerifyDirectCallAbi<int32_t(int32_t)>(mTakeDmg, Sx::Debug::CallMode::Direct).Err().code == Sx::ErrorCode::AbiMismatch);
        SX_CHECK(Sx::Debug::VerifyDirectCallAbi<int32_t(float)>(mTakeDmg, Sx::Debug::CallMode::Instance).Err().code == Sx::ErrorCode::AbiMismatch);
        SX_CHECK(Sx::Debug::VerifyDirectCallAbi<int32_t(int32_t)>(mTakeDmg, Sx::Debug::CallMode::Static).Err().code == Sx::ErrorCode::AbiMismatch);

        SX_CHECK(Sx::Debug::VerifyDirectCallAbi<int32_t(int32_t, int32_t)>(mBonus, Sx::Debug::CallMode::Static).Ok());
        SX_CHECK(Sx::Debug::VerifyDirectCallAbi<int32_t(int32_t, int32_t)>(mBonus, Sx::Debug::CallMode::Direct).Ok());
        SX_CHECK(Sx::Debug::VerifyDirectCallAbi<int32_t(Il2CppObject*, int32_t, int32_t)>(mBonus, Sx::Debug::CallMode::Direct).Err().code == Sx::ErrorCode::AbiMismatch);
    }

    // 14b. Sx::Mirror (SX_MIRROR_CLASS / FIELD / METHOD + List<Mirror> / Array<Mirror>)
    {
        SX_CHECK(PlayerMirror::StaticClass() == playerCls);
        SX_CHECK(BossPlayerMirror::StaticClass() == bossPlayerCls);
        SX_CHECK(Sx::System::ToIl2CppClass<PlayerMirror>() == playerCls);

        PlayerMirror pm = PlayerMirror::Cast(player);
        SX_CHECK(pm.Valid() && pm.IsInstance());
        SX_CHECK(pm.Set_Health(120) && pm.Health() == 120);
        SX_CHECK(pm.Set_Speed(7.25f));
        SX_CHECK_NEAR(pm.Speed(), 7.25f, 1e-5f);
        SX_CHECK(pm.TakeDamage(20) == 100);
        SX_CHECK(pm.Health() == 100);
        SX_CHECK(PlayerMirror::ComputeBonus(3, 4) == 22);
        SX_CHECK(pm.Set_Name(Sx::String("MirrorHero")));
        SX_CHECK(pm.Name() == "MirrorHero");
        SX_CHECK(PlayerMirror::Set_TotalPlayers(55) && PlayerMirror::TotalPlayers() == 55);

        BossPlayerMirror bm = BossPlayerMirror::New(false);
        SX_CHECK(bm.Valid() && bm.IsInstance());
        SX_CHECK(bm.Set_Phase(3) && bm.Phase() == 3);
        SX_CHECK(bm.Set_Health(500) && bm.TakeDamage(50) == 450);

        PlayerMirror upcast = bm;
        SX_CHECK(upcast.Valid() && upcast.Is<BossPlayerMirror>());
        SX_CHECK(upcast.As<BossPlayerMirror>() == bm);
        SX_CHECK(!pm.Is<BossPlayerMirror>() && !pm.As<BossPlayerMirror>().Valid());

        auto pArr = Sx::Array<PlayerMirror>::New(2);
        SX_CHECK(pArr.Valid() && pArr.Length() == 2);
        pArr.Set(0, pm);
        pArr.Set(1, bm);
        SX_CHECK(pArr.At(0) == pm && pArr.At(1) == bm);
        SX_CHECK(pArr.At(0).Health() == 100 && pArr.At(1).Health() == 450);

        auto pList = Sx::List<PlayerMirror>::New();
        SX_CHECK(pList.Valid());
        pList.Add(pm);
        pList.Add(bm);
        SX_CHECK(pList.Count() == 2 && pList.At(0) == pm && pList.At(1) == bm);
        SX_CHECK(pList.Contains(pm) && pList.Contains(bm));
    }

    // 14c. Bindings v2 (Negative cache, ResolveChain, BindingSet + HealthReport, CallDirect/CallVirtual)
    {
        int missCalls = 0;
        Sx::BoundClass bMissing([&missCalls]() -> Il2CppClass* {
            ++missCalls;
            return nullptr;
        });
        SX_CHECK(bMissing.State() == Sx::BindState::Unresolved);
        SX_CHECK(!bMissing.Valid());
        SX_CHECK(bMissing.State() == Sx::BindState::Failed);
        SX_CHECK(!bMissing.Valid() && bMissing.Raw() == nullptr);
        SX_CHECK(missCalls == 1);
        bMissing.Reset();
        SX_CHECK(bMissing.State() == Sx::BindState::Unresolved);

        Sx::ResolveChain<Il2CppClass*> clsChain;
        clsChain.ThenName("Assembly-CSharp.dll", "Game", "NonExistentPlayer")
                .ThenName("Assembly-CSharp.dll", "Game", "Player");
        Sx::BoundClass bChainPlayer(std::move(clsChain));
        SX_CHECK(bChainPlayer.Valid() && bChainPlayer.Raw() == playerCls.Raw());
        SX_CHECK(bChainPlayer.State() == Sx::BindState::Resolved);

        Sx::BoundField<int32_t> bFallbackHealth(bChainPlayer, "missing_hp");
        bFallbackHealth.Or("health");
        SX_CHECK(bFallbackHealth.Valid() && bFallbackHealth.Offset() == kExpectedPlayerHealthOff);

        Sx::BoundMethod<int32_t(int32_t)> bDualTakeDmg(bChainPlayer, "TakeDamage");
        player.SetField<int32_t>("health", 200);
        SX_CHECK(bDualTakeDmg.CallDirect(player, 25) == 175);
        SX_CHECK(bDualTakeDmg.CallVirtual(player, 25) == 150);
        auto tryInvokeRes = bDualTakeDmg.TryInvoke(player, 10);
        SX_CHECK(tryInvokeRes.Ok() && tryInvokeRes.Value() == 140);

        Sx::BindingSet goodSet;
        goodSet.Add(bChainPlayer, "Player")
               .Add(bFallbackHealth, "Player.health", Sx::ExpectedStatic::Instance)
               .Add(bDualTakeDmg, "Player.TakeDamage", Sx::ExpectedStatic::Instance)
               .Add(bBonus, "Player.ComputeBonus", Sx::ExpectedStatic::Static);
        const Sx::BindingHealthReport goodReport = goodSet.ResolveAll();
        SX_CHECK(goodReport.AllOk() && goodReport.total == 4u && goodReport.resolved == 4u && goodReport.failed == 0u);
        SX_CHECK(!goodReport.Format().empty());

        Sx::BoundField<int32_t> bTypoField(bChainPlayer, "helth");
        Sx::BoundField<double>  bBadAbiField(bChainPlayer, "health");
        Sx::BindingSet badSet;
        badSet.Add(bTypoField, "Player.helth", Sx::ExpectedStatic::Instance)
              .Add(bBadAbiField, "Player.health_wrong_abi", Sx::ExpectedStatic::Instance);
        const Sx::BindingHealthReport badReport = badSet.ResolveAll();
        SX_CHECK(!badReport.AllOk() && badReport.failed == 2u && badReport.failures.size() == 2u);
        bool suggestedHealth = false;
        for (const std::string& cand : badReport.failures[0].candidates) {
            if (cand.find("health") != std::string::npos) suggestedHealth = true;
        }
        SX_CHECK(suggestedHealth);
        SX_CHECK(badReport.Format().find("Player.helth") != std::string::npos);
    }

    // 14d. Class::FieldsSpan() / MethodsSpan() lock-free FlatClassTable
    {
        const auto fSpan1 = playerCls.FieldsSpan();
        const auto fSpan2 = playerCls.FieldsSpan();
        SX_CHECK(!fSpan1.empty() && fSpan1.size() == playerCls.Fields().size());
        SX_CHECK(fSpan1.data() == fSpan2.data());
        SX_CHECK(playerCls.Field(0).Raw() == fSpan1[0]);

        const auto mSpan1 = playerCls.MethodsSpan();
        const auto mSpan2 = playerCls.MethodsSpan();
        SX_CHECK(!mSpan1.empty() && mSpan1.size() == playerCls.Methods().size());
        SX_CHECK(mSpan1.data() == mSpan2.data());
        SX_CHECK(playerCls.Method(0).Raw() == mSpan1[0]);
    }

    // 14e. 3-tier RuntimeLayout::Summary()
    {
        const Sx::RuntimeLayout& rl = Sx::Layout();
        SX_CHECK(rl.list.source == Sx::LayoutSource::Name);
        SX_CHECK(rl.dictionary.source == Sx::LayoutSource::Name);
        SX_CHECK(rl.unityObject.source == Sx::LayoutSource::Name);
        SX_CHECK(rl.nullableSource == Sx::LayoutSource::Name);
        SX_CHECK(std::string_view(Sx::LayoutSourceName(Sx::LayoutSource::Structural)) == "Structural");

        const std::string summary = rl.Summary();
        SX_CHECK(!summary.empty());
        SX_CHECK(summary.find("RuntimeLayout(probed=yes") != std::string::npos);
        SX_CHECK(summary.find("List[Name]") != std::string::npos);
        SX_CHECK(summary.find("Dictionary[Name]") != std::string::npos);
        SX_CHECK(summary.find("UnityObject[Name]") != std::string::npos);
    }

    // 14f. Quiescence, HookHub priority chain + SkipOriginal, SmartRouter waterfall + BudgetSummary()
#if SX_ENABLE_HOOKS
    {
        // Quiescence: self-reentrancy never deadlocks + cross-thread drain succeeds cleanly
        Sx::Hook::QuiescenceSlot qSlot;
        SX_CHECK(qSlot.IsIdle() && qSlot.ActiveCount() == 0);
        {
            Sx::Hook::QuiescenceGuard g1(qSlot);
            Sx::Hook::QuiescenceGuard g2(qSlot);
            SX_CHECK(qSlot.ActiveCount() == 2 && qSlot.SelfActiveCount() == 2);
            SX_CHECK(qSlot.IsQuiescentForCaller());
            SX_CHECK(Sx::Hook::WaitForQuiescence(qSlot, 50));
        }
        SX_CHECK(qSlot.IsIdle());

        {
            std::atomic<bool> entered{false};
            std::thread qWorker([&]() {
                Sx::Hook::QuiescenceGuard g(qSlot);
                entered.store(true, std::memory_order_release);
                SleepMs(20);
            });
            while (!entered.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            SX_CHECK(Sx::Hook::WaitForQuiescence(qSlot, 2000));
            qWorker.join();
            SX_CHECK(qSlot.IsIdle());
        }

        // HookHub multi-subscriber priority chain (5 -> 10 -> 20) + SkipOriginal
        g_targetMulOrigCalls.store(0, std::memory_order_relaxed);
        SX_CHECK(TargetMul(3, 4) == 14);
        SX_CHECK(g_targetMulOrigCalls.load() == 1);

        HubChainCtx chainCtx{};
        auto hP20 = Sx::Hook::HookHub::Attach<int(int, int)>(
            reinterpret_cast<void*>(&TargetMul), 20, &HubSubP20, &chainCtx);
        auto hP5  = Sx::Hook::HookHub::Attach<int(int, int)>(
            reinterpret_cast<void*>(&TargetMul), 5, &HubSubP5, &chainCtx);
        auto hP10 = Sx::Hook::HookHub::Attach<int(int, int)>(
            reinterpret_cast<void*>(&TargetMul), 10, &HubSubP10, &chainCtx);

        SX_CHECK(hP20.IsActive() && !hP20.SharedExistingSlot());
        SX_CHECK(hP5.IsActive() && hP5.SharedExistingSlot());
        SX_CHECK(hP10.IsActive() && hP10.SharedExistingSlot());
        SX_CHECK(Sx::Hook::HookHub::SubscriberCount(reinterpret_cast<void*>(&TargetMul)) == 3u);
        SX_CHECK(Sx::Hook::HookHub::SlotsSaved() >= 2u);

        SX_CHECK(TargetMul(3, 4) == 14);
        SX_CHECK(g_targetMulOrigCalls.load() == 2);
        SX_CHECK(chainCtx.order.size() == 3u &&
                 chainCtx.order[0] == 5 && chainCtx.order[1] == 10 && chainCtx.order[2] == 20);

        chainCtx.order.clear();
        chainCtx.skipOriginal = true;
        chainCtx.skipReturn   = 777;
        SX_CHECK(TargetMul(3, 4) == 777);
        SX_CHECK(g_targetMulOrigCalls.load() == 2); // Original was skipped!
        SX_CHECK(chainCtx.order.size() == 3u &&
                 chainCtx.order[0] == 5 && chainCtx.order[1] == 10 && chainCtx.order[2] == 20);

        hP20.Reset();
        hP5.Reset();
        hP10.Reset();
        SX_CHECK(!Sx::Hook::HookHub::IsTargetHooked(reinterpret_cast<void*>(&TargetMul)));
        SX_CHECK(TargetMul(3, 4) == 14);

        // HookHub non-default-constructible Ret (verifies 0 -Wreturn-type warnings & runtime!)
        {
            NonDefaultHubCtx ndCtx{};
            auto hNd = Sx::Hook::HookHub::Attach<NonDefaultRet(int)>(
                reinterpret_cast<void*>(&TargetNonDefault), 0, &NonDefaultHubCb, &ndCtx);
            SX_CHECK(hNd.IsActive());
            const NonDefaultRet r1 = TargetNonDefault(4);
            SX_CHECK(r1.value == 21 && ndCtx.calls == 1);
            SX_CHECK(ndCtx.seenTarget == reinterpret_cast<void*>(&TargetNonDefault));

            ndCtx.skip = true;
            const NonDefaultRet r2 = TargetNonDefault(4);
            SX_CHECK(r2.value == 999 && ndCtx.calls == 2);
            hNd.Reset();
            SX_CHECK(TargetNonDefault(4).value == 21);
        }

        // SmartRouter zero-slot-first waterfall + BudgetSummary() + shared-slot non-double-counting
        Sx::Method mGetName = playerCls.Method("get_Name", 0);
        SX_CHECK(mGetName.Valid());
        SX_CHECK(Sx::Hook::SmartRouter::ResolveTier(mTakeDmg) == Sx::Hook::HookTier::VTable);
        SX_CHECK(Sx::Hook::SmartRouter::ResolveTier(mGetName) != Sx::Hook::HookTier::VTable);

        Sx::Hook::SmartHookOptions zeroSlotOpts{};
        zeroSlotOpts.tier = Sx::Hook::HookTier::ZeroSlotOnly;
        auto rejectedNonVirt = Sx::Hook::SmartRouter::HookMethod(
            mGetName, reinterpret_cast<void*>(&TargetMul), zeroSlotOpts);
        SX_CHECK(!rejectedNonVirt.IsActive() && rejectedNonVirt.GetStatus() == Sx::Hook::Status::Unsupported);

        // Raw SmartRouter::InstallICall with HookTier::ICall without il2cpp_add_internal_call -> Unsupported
        Sx::Hook::SmartHookOptions explicitICallOpts{};
        explicitICallOpts.tier = Sx::Hook::HookTier::ICall;
        auto rejectedRawICall = Sx::Hook::SmartRouter::InstallICall(
            "Game.Player::ComputeBonus", reinterpret_cast<void*>(&TargetMul), explicitICallOpts);
        SX_CHECK(!rejectedRawICall.IsActive() && rejectedRawICall.GetStatus() == Sx::Hook::Status::Unsupported);

        SmartVTableCtx vCtx{};
        auto smartVirt = Sx::Hook::SmartRouter::HookMethod<int32_t(Il2CppObject*, int32_t, const MethodInfo*)>(
            mTakeDmg, &SmartVTableTakeDamageCb, &vCtx);
        SX_CHECK(smartVirt.IsActive() && smartVirt.ActiveTier() == Sx::Hook::HookTier::VTable);

        SmartInlineCtx smartInlineCtx{};
        auto smartInline = Sx::Hook::SmartRouter::Install<int(int, int)>(
            reinterpret_cast<void*>(&TargetMul), &SmartInlineTargetMulCb, &smartInlineCtx);
        SX_CHECK(smartInline.IsActive() && smartInline.ActiveTier() == Sx::Hook::HookTier::Inline);

        // Attach a 2nd SmartRouter subscriber to the SAME native target: must NOT double-count budget!
        std::atomic<int> smartInlineExtraCalls{0};
        Sx::Hook::SmartHookOptions extraOpts{};
        extraOpts.priority = 10;
        auto smartInline2 = Sx::Hook::SmartRouter::Install<int(int, int)>(
            reinterpret_cast<void*>(&TargetMul), &SmartInlineTargetMulExtraCb, &smartInlineExtraCalls, extraOpts);
        SX_CHECK(smartInline2.IsActive() && smartInline2.ActiveTier() == Sx::Hook::HookTier::Inline);

        player.SetField<int32_t>("health", 100);
        auto vSmartRes = mTakeDmg.TryRuntimeInvoke<int32_t>(player, 15);
        SX_CHECK(vSmartRes.Ok() && vSmartRes.Value() == 70 && vCtx.calls == 1);
        SX_CHECK(vCtx.seenTarget != nullptr); // HookContext::Target() must return real target for VTable!

        SX_CHECK(TargetMul(3, 4) == 114 && smartInlineCtx.calls.load() == 1);
        SX_CHECK(smartInlineCtx.seenTarget == reinterpret_cast<void*>(&TargetMul));
        SX_CHECK(smartInlineExtraCalls.load() == 1);

        const Sx::Hook::TierBudget budget = Sx::Hook::SmartRouter::GetBudget();
        SX_CHECK(budget.activeVTable == 1u && budget.activeInline == 1u);
        SX_CHECK(budget.zeroSlotHooks == 1u && budget.totalSmartHooks == 2u);
        SX_CHECK(budget.slotsSavedByHub >= 1u);
        const std::string budgetStr = Sx::Hook::SmartRouter::BudgetSummary();
        SX_CHECK(!budgetStr.empty());
        SX_CHECK(budgetStr.find("VTable=1") != std::string::npos);
        SX_CHECK(budgetStr.find("Inline=1") != std::string::npos);
        SX_CHECK(budgetStr.find("Zero-Slot: 1") != std::string::npos);

        // Detaching subscriber #1 must keep activeInline == 1 while subscriber #2 remains active!
        smartInline.Reset();
        SX_CHECK(Sx::Hook::SmartRouter::GetBudget().activeInline == 1u);
        SX_CHECK(TargetMul(3, 4) == 214 && smartInlineExtraCalls.load() == 2);

        smartVirt.Reset();
        smartInline2.Reset();
        SX_CHECK(Sx::Hook::SmartRouter::GetBudget().totalSmartHooks == 0u);
        SX_CHECK(TargetMul(3, 4) == 14);

        // In-place SmartHookHandle::Install & InstallMethodDirect (pre-published before activation!)
        g_inPlaceMulHits.store(0, std::memory_order_relaxed);
        SX_CHECK(g_inPlaceMulHandle.Install(
                     reinterpret_cast<void*>(&TargetMul),
                     reinterpret_cast<void*>(&DetourInPlaceMul)) == Sx::Hook::Status::Ok);
        SX_CHECK(g_inPlaceMulHandle.IsActive());
        SX_CHECK(TargetMul(3, 4) == 64 && g_inPlaceMulHits.load() == 1);
        g_inPlaceMulHandle.Reset();
        SX_CHECK(TargetMul(3, 4) == 14);

        g_inPlaceDirectDmgHits.store(0, std::memory_order_relaxed);
        SX_CHECK(g_inPlaceDirectDmgHandle.InstallMethodDirect<int32_t(Il2CppObject*, int32_t, const MethodInfo*)>(
                     mTakeDmg, &DetourInPlaceDirectTakeDmg) == Sx::Hook::Status::Ok);
        SX_CHECK(g_inPlaceDirectDmgHandle.IsActive());
        player.SetField<int32_t>("health", 100);
        auto directRes = mTakeDmg.TryRuntimeInvoke<int32_t>(player, 10);
        SX_CHECK(directRes.Ok() && directRes.Value() == 89 && g_inPlaceDirectDmgHits.load() == 1);
        g_inPlaceDirectDmgHandle.Reset();
    }
#endif

    // -------------------------------------------------------------------------
    // 15. Phase 3 Integration: NameClassifier, MetadataIndex, Query v2,
    //     Stateful ManagedCallback & EventSubscription, Unity::Lifecycle,
    //     TripleSnapshot/CameraProjection/UnityObjectCache, Unity::Engine
    // -------------------------------------------------------------------------
    std::cout << "[15/16] Phase 3 (NameClassifier, MetadataIndex, Query v2, ManagedCallback, Lifecycle, Snapshot/Screen, Engine)...\n";

    // 15a. NameClassifier (normal C# = false, obfuscated = true, custom rule, SemanticObfTag)
    {
        SX_CHECK(!Sx::NameClassifier::IsLikelyObfuscated("PlayerController"));
        SX_CHECK(!Sx::NameClassifier::IsLikelyObfuscated("m_CachedPtr"));
        SX_CHECK(!Sx::NameClassifier::IsLikelyObfuscated("get_transform"));
        SX_CHECK(!Sx::NameClassifier::IsLikelyObfuscated("List`1"));
        SX_CHECK(!Sx::NameClassifier::IsLikelyObfuscated("<Update>d__12"));
        SX_CHECK(Sx::NameClassifier::Classify("TakeDamage") == Sx::ObfuscationReason::None);

        SX_CHECK(Sx::NameClassifier::IsLikelyObfuscated("\xE3\x81\x82\xE3\x81\x84"));
        SX_CHECK(Sx::NameClassifier::Classify("\xE3\x81\x82\xE3\x81\x84") == Sx::ObfuscationReason::NonAscii);
        SX_CHECK(Sx::NameClassifier::IsLikelyObfuscated("O0O0l1IlI0"));
        SX_CHECK(Sx::NameClassifier::Classify("O0O0l1IlI0") == Sx::ObfuscationReason::ConfusableCharset);
        SX_CHECK(Sx::NameClassifier::IsLikelyObfuscated("QZXCVBNMLKJH"));
        SX_CHECK(Sx::NameClassifier::Classify("QZXCVBNMLKJH") == Sx::ObfuscationReason::BeeBytePattern);

        Sx::NameClassifier::SetCustomClassifier([](std::string_view name, void*) -> bool {
            return name.starts_with("OBF_CUSTOM_");
        });
        SX_CHECK(Sx::NameClassifier::Classify("OBF_CUSTOM_99") == Sx::ObfuscationReason::UserRule);
        Sx::NameClassifier::ClearCustomClassifier();
        SX_CHECK(Sx::NameClassifier::Classify("OBF_CUSTOM_99") == Sx::ObfuscationReason::None);

        const Sx::Class dmgEnumCls = gameImg.Class("Game.DamageType");
        const Sx::Class vec3Cls    = unityImg.Class("UnityEngine.Vector3");
        SX_CHECK(Sx::NameClassifier::SemanticObfTag(dmgEnumCls) == "OBF_ENUM");
        SX_CHECK(Sx::NameClassifier::SemanticObfTag(iDamageable) == "OBF_IFACE");
        SX_CHECK(Sx::NameClassifier::SemanticObfTag(vec3Cls) == "OBF_STRUCT");
        SX_CHECK(Sx::NameClassifier::SemanticObfTag(Sx::Class::WellKnown::Delegate()) == "OBF_DELEGATE");
        SX_CHECK(Sx::NameClassifier::SemanticObfTag(playerCls) == "OBF_CLASS");
        SX_CHECK(Sx::NameClassifier::SemanticObfTag(Sx::Class{}).empty());
    }

    // 15b. MetadataIndex (DerivedClasses, Implementers, ClassesWithFieldOfType, NestedClassesOf, ApproxMemoryBytes)
    {
        auto containsClass = [](const std::vector<Sx::Class>& list, Sx::Class target) -> bool {
            for (const Sx::Class& c : list) {
                if (c == target) return true;
            }
            return false;
        };

        Sx::MetadataIndex::EnsureBuilt();
        SX_CHECK(Sx::MetadataIndex::IsBuilt());
        SX_CHECK(Sx::MetadataIndex::ClassCount() > 0u);
        SX_CHECK(Sx::MetadataIndex::AllClasses().size() == Sx::MetadataIndex::ClassCount());
        const size_t memBytes = Sx::MetadataIndex::ApproxMemoryBytes();
        SX_CHECK(memBytes > 0u && memBytes < (4u * 1024u * 1024u));

        const auto derivedFromPlayer = Sx::MetadataIndex::DerivedClasses(playerCls, true);
        SX_CHECK(containsClass(derivedFromPlayer, bossPlayerCls));

        const Sx::Class monoCls = unityImg.Class("UnityEngine.MonoBehaviour");
        const auto derivedFromMono = Sx::MetadataIndex::DerivedClasses(monoCls, true);
        SX_CHECK(containsClass(derivedFromMono, playerCls));
        SX_CHECK(containsClass(derivedFromMono, bossPlayerCls));
        SX_CHECK(containsClass(derivedFromMono, foundObfCls));

        const auto impls = Sx::MetadataIndex::Implementers(iDamageable);
        SX_CHECK(containsClass(impls, playerCls));
        SX_CHECK(containsClass(impls, bossPlayerCls));

        const auto ownersOfGo = Sx::MetadataIndex::ClassesWithFieldOfType(gameObjCls);
        SX_CHECK(containsClass(ownersOfGo, playerCls));

        const auto nestedOfPlayer = Sx::MetadataIndex::NestedClassesOf(playerCls);
        SX_CHECK(containsClass(nestedOfPlayer, statsCls));
    }

    // 15c. Query v2 (FieldQuery::Between/Nth/Unique, ClassQuery::HasFieldMultiset/Subsequence/ReferencedByFieldOf/FindBest, Domain::FindClass)
    {
        const Sx::Field betweenSpeed = Sx::FieldQuery()
            .Between(Sx::FieldQuery().Name("health"), Sx::FieldQuery().Name("playerName"))
            .Find(playerCls);
        SX_CHECK(betweenSpeed == fSpeed);

        SX_CHECK(Sx::FieldQuery().Type("System.Single").Nth(0).Find(playerCls) == fSpeed);
        SX_CHECK(Sx::FieldQuery().Type("System.Single").Nth(1).Find(playerCls) == obfField);
        SX_CHECK(Sx::FieldQuery().Type("System.String").Unique().Find(playerCls) == fPlayerName);
        SX_CHECK(!Sx::FieldQuery().Type("System.Single").Unique().Find(playerCls).Valid());

        const Sx::Class multiMatch = Sx::ClassQuery()
            .HasFieldMultiset({{"System.Single", 2u}, {"System.String", 1u}})
            .Unique()
            .Find(gameImg);
        SX_CHECK(multiMatch == playerCls);

        const Sx::Class subseqMatch = Sx::ClassQuery()
            .HasFieldSubsequence({"System.Int32", "System.Single", "System.String"}, 2u)
            .Unique()
            .Find(gameImg);
        SX_CHECK(subseqMatch == playerCls);

        const Sx::Class refEnum = Sx::ClassQuery()
            .ReferencedByFieldOf(playerCls)
            .IsEnum(true)
            .Unique()
            .Find(gameImg);
        SX_CHECK(refEnum == gameImg.Class("Game.DamageType"));

        const Sx::Class refGo = Sx::ClassQuery()
            .ReferencedByFieldOf(playerCls)
            .Name("GameObject")
            .AcrossAllImages()
            .Find(unityImg);
        SX_CHECK(refGo == gameObjCls);

        const Sx::ScoredClassMatch bestPlayer = Sx::ClassQuery()
            .Inherits("UnityEngine.MonoBehaviour")
            .PreferFieldType("System.Single", 1.5f)
            .PreferFieldType("System.String", 1.5f)
            .PreferMethod(Sx::MethodQuery().Name("TakeDamage"), 2.0f)
            .FindBest(gameImg, 0.5f, 0.1f);
        SX_CHECK(bestPlayer.Valid() && bestPlayer.klass == playerCls);
        SX_CHECK(bestPlayer.score > 0.8f && bestPlayer.Margin() >= 0.1f);

        const Sx::Class domObf = dom.FindClass(
            Sx::ClassQuery()
                .Inherits("UnityEngine.MonoBehaviour")
                .HasFieldType("System.Double")
                .Unique());
        SX_CHECK(domObf == foundObfCls);

        const Sx::Class domBoss = dom.FindClass(Sx::ClassQuery().Namespace("Game").Name("BossPlayer"));
        SX_CHECK(domBoss == bossPlayerCls);
    }

    // 15d. Stateful ManagedCallback (lambda capture + tombstone safety) & EventSubscription
    {
        int32_t capturedSum = 0;
        int32_t multiplier = 3;
        bool functorDestroyed = false;

        struct DestroyTracker {
            bool* flag = nullptr;
            explicit DestroyTracker(bool* f) : flag(f) {}
            ~DestroyTracker() { if (flag) *flag = true; }
            DestroyTracker(const DestroyTracker&) = delete;
            DestroyTracker& operator=(const DestroyTracker&) = delete;
            DestroyTracker(DestroyTracker&& o) noexcept : flag(std::exchange(o.flag, nullptr)) {}
            DestroyTracker& operator=(DestroyTracker&& o) noexcept {
                if (this != &o) {
                    if (flag) *flag = true;
                    flag = std::exchange(o.flag, nullptr);
                }
                return *this;
            }
        };

        auto tracker = std::make_shared<DestroyTracker>(&functorDestroyed);
        Sx::ManagedCallback closureCb = Sx::ManagedCallback::CreateClosure<int32_t, int32_t>(
            Sx::Class::WellKnown::Delegate(),
            [&capturedSum, multiplier, t = std::move(tracker)](int32_t delta) -> int32_t {
                (void)t;
                capturedSum += delta * multiplier;
                return capturedSum;
            },
            "Phase3Closure");
        SX_CHECK(closureCb.Valid());

        const Sx::Delegate rawDel = closureCb.GetDelegate();
        SX_CHECK(rawDel.Valid() && rawDel.MethodPtr() != nullptr && rawDel.GetMethod().Valid());

        auto callIntDelegate = [](Sx::Delegate del, int32_t arg) -> int32_t {
            if (Sx::Layout().staticMethodHasDummyThis) {
                auto fn = reinterpret_cast<int32_t (*)(void*, int32_t, const MethodInfo*)>(del.MethodPtr());
                return fn(nullptr, arg, del.GetMethod().Raw());
            }
            auto fn = reinterpret_cast<int32_t (*)(int32_t, const MethodInfo*)>(del.MethodPtr());
            return fn(arg, del.GetMethod().Raw());
        };

        SX_CHECK(callIntDelegate(rawDel, 7) == 21 && capturedSum == 21);
        SX_CHECK(callIntDelegate(rawDel, 5) == 36 && capturedSum == 36);
        SX_CHECK(!functorDestroyed);

        // Tombstone safety: Reset() destroys captured state and turns stale delegate calls into safe no-ops
        closureCb.Reset();
        SX_CHECK(!closureCb.Valid());
        SX_CHECK(functorDestroyed);
        SX_CHECK(callIntDelegate(rawDel, 10) == 0 && capturedSum == 36);

        // EventSubscription RAII subscribe / invoke / unsubscribe / tombstone
        const int subBefore   = getSubCount();
        const int unsubBefore = getUnsubCount();
        int evCalls = 0;
        Sx::Delegate staleEvDel{};
        {
            auto evCb = Sx::ManagedCallback::CreateClosure<void>(
                Sx::Class::WellKnown::Delegate(),
                [&evCalls]() { ++evCalls; },
                "Phase3EventSub");
            auto sub = Sx::EventSubscription::Subscribe(evDamaged, player, std::move(evCb));
            SX_CHECK(sub.Active() && sub.Valid());
            SX_CHECK(getSubCount() == subBefore + 1);
            staleEvDel = sub.GetDelegate();
            SX_CHECK(staleEvDel.Valid());

            if (Sx::Layout().staticMethodHasDummyThis) {
                auto fn = reinterpret_cast<void (*)(void*, const MethodInfo*)>(staleEvDel.MethodPtr());
                fn(nullptr, staleEvDel.GetMethod().Raw());
            } else {
                auto fn = reinterpret_cast<void (*)(const MethodInfo*)>(staleEvDel.MethodPtr());
                fn(staleEvDel.GetMethod().Raw());
            }
            SX_CHECK(evCalls == 1);
        }
        SX_CHECK(getUnsubCount() == unsubBefore + 1);
        if (Sx::Layout().staticMethodHasDummyThis) {
            auto fn = reinterpret_cast<void (*)(void*, const MethodInfo*)>(staleEvDel.MethodPtr());
            fn(nullptr, staleEvDel.GetMethod().Raw());
        } else {
            auto fn = reinterpret_cast<void (*)(const MethodInfo*)>(staleEvDel.MethodPtr());
            fn(staleEvDel.GetMethod().Raw());
        }
        SX_CHECK(evCalls == 1);
    }

    // 15e. Unity::Lifecycle (Start / OnFrame / NotifyManualFrame / self-unsubscribe / Dispatcher auto-drain / Stop)
    {
        namespace LC = Sx::Unity::Lifecycle;
        LC::LifecycleOptions lOpts{};
        lOpts.dispatchBudgetPerFrame = 8u;
        const LC::AttachMode mode = LC::Start(lOpts);
        SX_CHECK(mode == LC::AttachMode::Manual);
        SX_CHECK(LC::IsRunning() && LC::ActiveMode() == LC::AttachMode::Manual);

        int persistCalls = 0;
        float dtSum = 0.0f;
        int selfCalls = 0;
        LC::LifecycleToken tokPersist = LC::OnFrame([&](float dt) {
            ++persistCalls;
            dtSum += dt;
        });
        LC::LifecycleToken tokSelf;
        tokSelf = LC::OnFrame([&]() {
            ++selfCalls;
            tokSelf.Reset(); // Mid-frame self-unsubscribe
        });
        SX_CHECK(tokPersist.Valid() && tokSelf.Valid());

        std::atomic<int> drained{0};
        Sx::Dispatcher::Post([&]() { drained.fetch_add(1, std::memory_order_relaxed); });
        Sx::Dispatcher::Post([&]() { drained.fetch_add(2, std::memory_order_relaxed); });

        LC::NotifyManualFrame(0.016f);
        SX_CHECK(drained.load(std::memory_order_relaxed) == 3);
        SX_CHECK(persistCalls == 1 && selfCalls == 1 && !tokSelf.Valid());
        SX_CHECK_NEAR(dtSum, 0.016f, 1e-5f);

        LC::NotifyManualFrame(0.032f);
        SX_CHECK(persistCalls == 2 && selfCalls == 1);
        SX_CHECK_NEAR(dtSum, 0.048f, 1e-5f);

        LC::Stop();
        SX_CHECK(!LC::IsRunning() && LC::ActiveMode() == LC::AttachMode::Detached);
        LC::NotifyManualFrame(0.016f);
        SX_CHECK(persistCalls == 2);
    }

    // 15f. TripleSnapshot<CameraProjection> + CameraProjection + UnityObjectCache
    {
        using Sx::System::Matrix4x4;
        using Sx::System::Vector3;
        using Sx::System::Rect;
        using Sx::System::Bounds;

        Matrix4x4 proj = Matrix4x4::Zero();
        constexpr float kNear = 0.1f;
        constexpr float kFar  = 100.0f;
        proj.m00 = 1.0f;
        proj.m11 = 1.0f;
        proj.m22 = -(kFar + kNear) / (kFar - kNear);
        proj.m23 = -(2.0f * kFar * kNear) / (kFar - kNear);
        proj.m32 = -1.0f;

        const Sx::Unity::CameraProjection cam = Sx::Unity::CameraProjection::FromMatrices(
            Matrix4x4::Identity(),
            proj,
            Rect{0.0f, 0.0f, 1920.0f, 1080.0f},
            1920.0f,
            1080.0f,
            /*dpiScale=*/2.0f,
            /*originTopLeft=*/true);
        SX_CHECK(cam.valid);

        Sx::Unity::TripleSnapshot<Sx::Unity::CameraProjection> snap;
        SX_CHECK(snap.Generation() == 0u && !snap.HasNew());
        snap.PublishValue(cam);
        SX_CHECK(snap.Generation() == 1u && snap.HasNew());

        const Sx::Unity::CameraProjection& rd = snap.Read();
        SX_CHECK(!snap.HasNew() && rd.valid);

        Vector3 screenCenter{};
        SX_CHECK(rd.WorldToScreen(Vector3{0.0f, 0.0f, -10.0f}, screenCenter));
        SX_CHECK_NEAR(screenCenter.x, 480.0f, 1e-2f);
        SX_CHECK_NEAR(screenCenter.y, 270.0f, 1e-2f);

        Vector3 screenQ1{};
        SX_CHECK(rd.WorldToScreen(Vector3{5.0f, 5.0f, -10.0f}, screenQ1));
        SX_CHECK_NEAR(screenQ1.x, 720.0f, 1e-2f);
        SX_CHECK_NEAR(screenQ1.y, 135.0f, 1e-2f);

        Vector3 behind{};
        SX_CHECK(!rd.WorldToScreen(Vector3{0.0f, 0.0f, 5.0f}, behind));

        Rect boxRect{};
        SX_CHECK(rd.WorldBoundsToScreenRect(Bounds(Vector3{0.0f, 0.0f, -10.0f}, Vector3{4.0f, 4.0f, 2.0f}), boxRect));
        SX_CHECK(boxRect.width > 10.0f && boxRect.height > 10.0f);
        SX_CHECK_NEAR(boxRect.Center().x, 480.0f, 1.0f);
        SX_CHECK_NEAR(boxRect.Center().y, 270.0f, 1.0f);

        Rect straddleRect{};
        SX_CHECK(rd.WorldBoundsToScreenRect(Bounds(Vector3{0.0f, 0.0f, 0.0f}, Vector3{4.0f, 4.0f, 10.0f}), straddleRect));
        SX_CHECK(straddleRect.width > 0.0f && straddleRect.height > 0.0f);

        // UnityObjectCache: weak caching + single-pass compaction on m_CachedPtr zeroing
        auto setCachedPtr = [](Il2CppObject* raw, uintptr_t val) {
            void* p = reinterpret_cast<void*>(val);
            std::memcpy(reinterpret_cast<uint8_t*>(raw) + Sx::Layout().unityObject.cachedPtr, &p, sizeof(p));
        };

        Sx::Unity::GameObject goA(gameObjCls.Instantiate(false));
        Sx::Unity::GameObject goB(gameObjCls.Instantiate(false));
        setCachedPtr(goA.Raw(), static_cast<uintptr_t>(0x30001000u));
        setCachedPtr(goB.Raw(), static_cast<uintptr_t>(0x30002000u));

        Sx::Unity::UnityObjectCache<Sx::Unity::GameObject> objCache;
        SX_CHECK(objCache.Add(goA) && objCache.Add(goB));
        SX_CHECK(objCache.Size() == 2u && objCache.AliveCount() == 2u);

        int visited = 0;
        objCache.ForEachAlive([&](Sx::Unity::GameObject g) {
            SX_CHECK(g.IsAlive());
            ++visited;
        });
        SX_CHECK(visited == 2);

        // Simulate native Unity Object.Destroy(goA)
        setCachedPtr(goA.Raw(), 0u);
        SX_CHECK(objCache.AliveCount() == 1u);
        visited = 0;
        objCache.ForEachAlive([&](Sx::Unity::GameObject g) {
            SX_CHECK(g == goB);
            ++visited;
        });
        SX_CHECK(visited == 1 && objCache.Size() == 1u && objCache.AliveCount() == 1u);

        setCachedPtr(goB.Raw(), 0u);
        SX_CHECK(objCache.PruneDead() == 1u && objCache.Empty());
    }

    // 15g. Unity::Engine (Behaviour, Scene / SceneManager, GameObject::FindByPath)
    {
        // Behaviour enable/disable + IsActiveAndEnabled
        Sx::Class behCls = unityImg.Class("UnityEngine.Behaviour");
        SX_CHECK(behCls.Valid());
        Sx::Unity::Behaviour beh(behCls.Instantiate(false));
        void* fakeBehNative = reinterpret_cast<void*>(static_cast<uintptr_t>(0x40001000u));
        std::memcpy(reinterpret_cast<uint8_t*>(beh.Raw()) + Sx::Layout().unityObject.cachedPtr,
                    &fakeBehNative, sizeof(fakeBehNative));
        SX_CHECK(beh.IsAlive());
        SX_CHECK(beh.Enabled() && beh.IsActiveAndEnabled());
        beh.SetEnabled(false);
        SX_CHECK(!beh.Enabled() && !beh.IsActiveAndEnabled());
        beh.SetEnabled(true);
        SX_CHECK(beh.Enabled() && beh.IsActiveAndEnabled());

        // Scene & SceneManager
        SX_CHECK(Sx::Unity::SceneManager::SceneCount() == 1);
        const Sx::Unity::Scene activeScene = Sx::Unity::SceneManager::ActiveScene();
        SX_CHECK(activeScene.Valid() && activeScene.IsLoaded());
        SX_CHECK(activeScene.Name() == "MainScene");
        SX_CHECK(activeScene.Path() == "Assets/Scenes/MainScene.unity");
        SX_CHECK(activeScene.BuildIndex() == 0);
        SX_CHECK(activeScene.RootCount() == 2);
        SX_CHECK(Sx::Unity::SceneManager::SceneAt(0) == activeScene);
        SX_CHECK(!Sx::Unity::SceneManager::SceneAt(1).Valid());
        const auto roots = activeScene.GetRootGameObjects();
        SX_CHECK(roots.size() == 2u);

        // GameObject::FindByPath (active path, inactive child, inactive scene-root fallback, missing path)
        const Sx::Unity::GameObject healthBar = Sx::Unity::GameObject::FindByPath("Canvas/HUD/HealthBar");
        SX_CHECK(healthBar.IsAlive() && healthBar.Name() == "HealthBar");

        const Sx::Unity::GameObject hiddenIcon = Sx::Unity::GameObject::FindByPath("Canvas/HUD/HiddenIcon");
        SX_CHECK(hiddenIcon.IsAlive() && hiddenIcon.Name() == "HiddenIcon");

        const Sx::Unity::GameObject secretPanel = Sx::Unity::GameObject::FindByPath("HiddenRoot/SecretPanel");
        SX_CHECK(secretPanel.IsAlive() && secretPanel.Name() == "SecretPanel");

        SX_CHECK(!Sx::Unity::GameObject::FindByPath("Canvas/HUD/Missing").IsAlive());
    }

    // -------------------------------------------------------------------------
    // 16. Phase 4 Integration: Platform::Env, A7 Zero-Alloc String / List::Pin /
    //     Dictionary::operator[], and Opt-In Module Stub Safety
    // -------------------------------------------------------------------------
    std::cout << "[16/17] Phase 4 (Platform::Env, Zero-Alloc String/List::Pin/Dict[], Opt-In Stubs)...\n";
    {
        // 16a. Platform::Env (ProcessName, ModuleBuildId, Summary)
        const std::string procName = Sx::Platform::Env::ProcessName();
        SX_CHECK(!procName.empty());

        const Sx::Platform::ModuleHandle loadedMod = Sx::Platform::GetLoadedModule(primaryLibName);
        SX_CHECK(loadedMod.Valid());
        const std::string modBuildId = Sx::Platform::Env::ModuleBuildId(loadedMod);
        SX_CHECK(!modBuildId.empty());
        SX_CHECK(Sx::Platform::Env::ModuleBuildId(Sx::Platform::ModuleHandle{}).empty());

        const std::string envSummary = Sx::Platform::Env::Summary();
        SX_CHECK(!envSummary.empty());
        SX_CHECK(envSummary.find(procName) != std::string::npos);
        SX_CHECK(!Sx::Platform::Env::IsAndroidEmulator());
        SX_CHECK(!Sx::Platform::Env::IsIosJailbrokenRuntime());
        SX_CHECK(Sx::Platform::Env::DiagnoseAbiMismatch().empty());

        // 16b. A7 Zero-Alloc String::Equals / ToUtf8(span) / SmallCStr<128> / Intern
        constexpr std::string_view kUtf8Sample = "Hi \xE2\x9C\x93 \xF0\x9F\x98\x80!";
        const Sx::String sSample = Sx::String::NewTemp(kUtf8Sample);
        SX_CHECK(sSample.Valid());
        SX_CHECK(sSample.Equals(kUtf8Sample));
        SX_CHECK(sSample == kUtf8Sample);
        SX_CHECK(!sSample.Equals("Hi \xE2\x9C\x93 \xF0\x9F\x98\x81!"));
        SX_CHECK(!sSample.Equals("Hi"));

        char stackBuf[64]{};
        const size_t written = sSample.ToUtf8(std::span<char>(stackBuf));
        SX_CHECK(written == kUtf8Sample.size());
        SX_CHECK(stackBuf[written] == '\0');
        SX_CHECK(std::string_view(stackBuf, written) == kUtf8Sample);

        // UTF-8 code-point boundary-safe truncation: "Hi " (3B) fits in 6B buf, 3B check-mark doesn't
        char truncBuf[6]{};
        const size_t truncN = sSample.ToUtf8(std::span<char>(truncBuf));
        SX_CHECK(truncN == 3u && truncBuf[3] == '\0' && std::string_view(truncBuf, truncN) == "Hi ");

        const Sx::System::SmallCStr<128> smallStr = sSample.ToSmallUtf8();
        SX_CHECK(!smallStr.Truncated() && smallStr.Size() == kUtf8Sample.size());
        SX_CHECK(smallStr == kUtf8Sample && smallStr.c_str()[smallStr.Size()] == '\0');

        const auto tinySmall = sSample.ToSmallUtf8<6>();
        SX_CHECK(tinySmall.Truncated() && tinySmall == "Hi ");

        const Sx::String p4Int1 = Sx::String::Intern("Phase4TransparentIntern");
        const Sx::String p4Int2 = Sx::String::Intern("Phase4TransparentIntern");
        SX_CHECK(p4Int1.Valid() && p4Int1.Raw() == p4Int2.Raw());

        // 16c. A7 List::Pin() RAII PinnedListView
        auto pinList = Sx::List<int32_t>::New();
        SX_CHECK(pinList.Valid());
        pinList.Add(11);
        pinList.Add(22);
        pinList.Add(33);

        auto pinned = pinList.Pin();
        SX_CHECK(pinned.Valid() && static_cast<bool>(pinned));
        SX_CHECK(pinned.Size() == 3u && !pinned.Empty());
        SX_CHECK(pinned[0] == 11 && pinned[1] == 22 && pinned.At(2) == 33 && pinned.At(99) == 0);
        int32_t pinSum = 0;
        for (int32_t v : pinned) pinSum += v;
        SX_CHECK(pinSum == 66);

        auto movedPin = std::move(pinned);
        SX_CHECK(!pinned.Valid() && movedPin.Valid() && movedPin.Size() == 3u);
        movedPin.Release();
        SX_CHECK(!movedPin.Valid() && movedPin.Empty());

        // 16d. A7 Dictionary::operator[] (myDict["key"] = u8"val")
        Sx::Dictionary<Sx::String, Sx::ByteArray> subDict = {{"seed", u8"init"}};
        SX_CHECK(subDict.Valid() && subDict.Count() == 1);
        subDict["key"] = u8"val";
        SX_CHECK(subDict.Count() == 2 && subDict["key"].Exists());
        Sx::ByteArray readBack = subDict["key"];
        SX_CHECK(readBack.Valid() && readBack.ToString() == "val");

        subDict["copy"] = subDict["key"];
        SX_CHECK(subDict["copy"].Exists() && subDict["copy"].Get().ToString() == "val");
        SX_CHECK(subDict["copy"] == subDict["key"]);
        SX_CHECK(!subDict["missing"].Exists());

        Sx::Dictionary<Sx::String, Sx::Object> objSubDict = {{"tag", "p4"}};
        objSubDict["bytes"] = u8"raw!";
        objSubDict["num"]   = int32_t{77};
        SX_CHECK(objSubDict["bytes"].Exists() && Sx::ByteArray(objSubDict["bytes"].Get()).ToString() == "raw!");
        SX_CHECK(objSubDict["num"].Exists() && objSubDict["num"].Get().Unbox<int32_t>() == 77);

        // 16e. Opt-in module zero-overhead stub verification when disabled
#if !SX_ENABLE_DEVBRIDGE
        SX_CHECK(!Sx::DevBridge::Start() && !Sx::DevBridge::IsRunning());
        SX_CHECK(Sx::DevBridge::BoundPort() == 0u && Sx::DevBridge::EndpointUrl().empty());
        Sx::DevBridge::Stop();
#endif
#if !SX_ENABLE_PROFILES
        Sx::BindingSet stubSet;
        SX_CHECK(!Sx::Profile::SaveCache(stubSet, "unused.json", Sx::Profile::MakeKey("b0")));
        SX_CHECK(!Sx::Profile::ApplyOverridesJson(stubSet, "{}").ok);
#endif
#if !SX_ENABLE_CRASHGUARD
        SX_CHECK(!Sx::CrashGuard::Install() && !Sx::CrashGuard::IsInstalled());
        SX_CHECK(Sx::CrashGuard::LastCrashPath().empty());
        SX_CHECK(Sx::CrashGuard::FormatDiagnosticsSnapshot().empty());
        Sx::CrashGuard::Uninstall();
#endif
    }

    // -------------------------------------------------------------------------
    // 17. Phase 5 Integration: Memory::Patch, ModernTypes, HashSet/Queue/Stack,
    //     Unity Physics/Rendering/Services, and Opt-In Stub/Live Safety
    // -------------------------------------------------------------------------
    std::cout << "[17/18] Phase 5 (Memory::Patch, ModernTypes, HashSet/Queue/Stack, Physics/Rendering/Services, Opt-In)...\n";
    {
        // 17a. Memory::Patch live RX page ReturnInt + Disable + Enable + RAII restore
        {
            using RetIntFn = int (*)();
#if defined(_WIN32)
            void* rxPage = ::VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            SX_CHECK(rxPage != nullptr);
            if (rxPage) {
                // mov eax, 10; ret (valid on both x86 and x64)
                static constexpr uint8_t kRet10[6] = {0xB8u, 0x0Au, 0x00u, 0x00u, 0x00u, 0xC3u};
                std::memcpy(rxPage, kRet10, sizeof(kRet10));
                DWORD oldProt = 0;
                SX_CHECK(::VirtualProtect(rxPage, 4096u, PAGE_EXECUTE_READ, &oldProt) != 0);
                ::FlushInstructionCache(::GetCurrentProcess(), rxPage, sizeof(kRet10));

                auto fn = reinterpret_cast<RetIntFn>(rxPage);
                SX_CHECK(fn() == 10);

                Sx::Memory::Patch patch = Sx::Memory::Patch::ReturnInt(rxPage, 99);
                SX_CHECK(patch.Valid() && patch.IsActive() && static_cast<bool>(patch));
                SX_CHECK(patch.LastStatus() == Sx::Memory::PatchStatus::Ok);
                SX_CHECK(patch.Address() == rxPage);
                SX_CHECK(fn() == 99);

                SX_CHECK(patch.Disable() == Sx::Memory::PatchStatus::Ok);
                SX_CHECK(!patch.IsActive() && fn() == 10);

                MEMORY_BASIC_INFORMATION mbi{};
                SX_CHECK(::VirtualQuery(rxPage, &mbi, sizeof(mbi)) == sizeof(mbi));
                SX_CHECK(mbi.Protect == PAGE_EXECUTE_READ);

                SX_CHECK(patch.Enable() == Sx::Memory::PatchStatus::Ok);
                SX_CHECK(patch.IsActive() && fn() == 99);
                SX_CHECK(patch.Disable() == Sx::Memory::PatchStatus::Ok);
                SX_CHECK(fn() == 10);

                // RAII auto-restore on scope exit
                {
                    Sx::Memory::Patch scoped = Sx::Memory::Patch::ReturnInt(rxPage, 777);
                    SX_CHECK(scoped.IsActive() && fn() == 777);
                }
                SX_CHECK(fn() == 10);
                SX_CHECK(::VirtualQuery(rxPage, &mbi, sizeof(mbi)) == sizeof(mbi));
                SX_CHECK(mbi.Protect == PAGE_EXECUTE_READ);

                ::VirtualFree(rxPage, 0u, MEM_RELEASE);
            }
#else
#if defined(MAP_ANONYMOUS)
            constexpr int kMapAnon = MAP_ANONYMOUS;
#else
            constexpr int kMapAnon = MAP_ANON;
#endif
            void* rxPage = ::mmap(nullptr, 4096u, PROT_READ | PROT_WRITE, MAP_PRIVATE | kMapAnon, -1, 0);
            SX_CHECK(rxPage != MAP_FAILED && rxPage != nullptr);
            if (rxPage != MAP_FAILED && rxPage != nullptr) {
#if SX_ARCH_ARM64
                // mov w0, #10; ret
                static constexpr uint8_t kRet10[8] = {0x40u, 0x01u, 0x80u, 0x52u, 0xC0u, 0x03u, 0x5Fu, 0xD6u};
#else
                // mov eax, 10; ret
                static constexpr uint8_t kRet10[6] = {0xB8u, 0x0Au, 0x00u, 0x00u, 0x00u, 0xC3u};
#endif
                std::memcpy(rxPage, kRet10, sizeof(kRet10));
                SX_CHECK(::mprotect(rxPage, 4096u, PROT_READ | PROT_EXEC) == 0);
                __builtin___clear_cache(static_cast<char*>(rxPage), static_cast<char*>(rxPage) + sizeof(kRet10));

                auto fn = reinterpret_cast<RetIntFn>(rxPage);
                SX_CHECK(fn() == 10);

                Sx::Memory::Patch patch = Sx::Memory::Patch::ReturnInt(rxPage, 99);
                SX_CHECK(patch.Valid() && patch.IsActive() && patch.LastStatus() == Sx::Memory::PatchStatus::Ok);
                SX_CHECK(fn() == 99);

                SX_CHECK(patch.Disable() == Sx::Memory::PatchStatus::Ok);
                SX_CHECK(!patch.IsActive() && fn() == 10);

                {
                    Sx::Memory::Patch scoped = Sx::Memory::Patch::ReturnInt(rxPage, 777);
                    SX_CHECK(scoped.IsActive() && fn() == 777);
                }
                SX_CHECK(fn() == 10);
                ::munmap(rxPage, 4096u);
            }
#endif
            const uint8_t dummyBytes[1] = {0x90u};
            const Sx::Memory::Patch badPatch = Sx::Memory::Patch::Create(nullptr, dummyBytes);
            SX_CHECK(!badPatch.Valid() && !badPatch.IsActive());
            SX_CHECK(badPatch.LastStatus() == Sx::Memory::PatchStatus::InvalidArgument);
            SX_CHECK(std::string_view(Sx::Memory::PatchStatusName(Sx::Memory::PatchStatus::Ok)) == "Ok");
        }

        // 17b. ModernTypes (DateTime, TimeSpan, Guid, Decimal, ValueTuple, NativeArray, Task, AsyncOperation)
        {
            static_assert(std::is_same_v<Sx::DateTime, Sx::System::DateTime>);
            static_assert(std::is_same_v<Sx::TimeSpan, Sx::System::TimeSpan>);
            static_assert(std::is_same_v<Sx::Guid, Sx::System::Guid>);
            static_assert(std::is_same_v<Sx::Decimal, Sx::System::Decimal>);
            static_assert(std::is_same_v<Sx::ValueTuple<int32_t, float>, Sx::System::ValueTuple<int32_t, float>>);
            static_assert(std::is_same_v<Sx::NativeArray<int32_t>, Sx::System::NativeArray<int32_t>>);
            static_assert(std::is_same_v<Sx::Task<int32_t>, Sx::System::Task<int32_t>>);
            static_assert(std::is_same_v<Sx::AsyncOperation, Sx::System::AsyncOperation>);

            const Sx::DateTime dt = Sx::DateTime::FromUnixSeconds(1700000000LL);
            SX_CHECK(dt.ToUnixSeconds() == 1700000000LL);
            SX_CHECK(dt.Kind() == Sx::System::DateTimeKind::Utc);
            const Sx::TimeSpan ts = Sx::TimeSpan::FromMilliseconds(2500.0);
            SX_CHECK_NEAR(ts.TotalSeconds(), 2.5, 1e-6);
            const Sx::DateTime dt2 = dt + Sx::TimeSpan::FromSeconds(60.0);
            SX_CHECK(dt2.ToUnixSeconds() == 1700000060LL);
            SX_CHECK_NEAR((dt2 - dt).TotalSeconds(), 60.0, 1e-6);

            Sx::Guid parsedGuid{};
            SX_CHECK(Sx::Guid::Empty().IsEmpty());
            SX_CHECK(Sx::Guid::TryParse("{12345678-9abc-def0-1234-56789abcdef0}", parsedGuid));
            SX_CHECK(!parsedGuid.IsEmpty());
            SX_CHECK(parsedGuid.ToString() == "12345678-9abc-def0-1234-56789abcdef0");
            SX_CHECK(Sx::Guid::FromBytes(parsedGuid.ToBytes()) == parsedGuid);
            Sx::Guid badGuid{};
            SX_CHECK(!Sx::Guid::TryParse("not-a-guid", badGuid));

            const Sx::Decimal decNeg = Sx::Decimal::FromInt64(-12345);
            SX_CHECK(decNeg.IsNegative() && decNeg.Scale() == 0u);
            SX_CHECK_NEAR(decNeg.ToDouble(), -12345.0, 1e-9);
            const Sx::Decimal decScaled = Sx::Decimal::FromParts(12345, 0, 0, false, 2u);
            SX_CHECK(!decScaled.IsNegative() && decScaled.Scale() == 2u);
            SX_CHECK_NEAR(decScaled.ToDouble(), 123.45, 1e-9);

            Sx::ValueTuple<int32_t, float, int64_t> vt{7, 2.5f, 99LL};
            auto [vt0, vt1, vt2] = vt;
            SX_CHECK(vt0 == 7 && vt1 == 2.5f && vt2 == 99LL);
            SX_CHECK(vt.Get<0>() == 7 && vt.Get<2>() == 99LL);
            Sx::ValueTuple<int, int, int, int, int, int, int, int> vt8{1, 2, 3, 4, 5, 6, 7, {8}};
            SX_CHECK(vt8.Get<7>() == 8);

            int32_t rawArr[4] = {10, 20, 30, 40};
            Sx::NativeArray<int32_t> na(rawArr, 4, 2);
            SX_CHECK(na.Valid() && !na.Empty() && na.Length() == 4);
            SX_CHECK(na[2] == 30 && na.At(3) == 40 && na.At(9) == 0);
            SX_CHECK(na.AsSpan().size() == 4u);
            int32_t naSum = 0;
            for (int32_t v : na) naSum += v;
            SX_CHECK(naSum == 100);

            Sx::Task<int32_t> nullTask{};
            Sx::AsyncOperation nullOp{};
            SX_CHECK(!nullTask.Valid() && !nullTask.IsCompleted());
            SX_CHECK(!nullOp.Valid() && !nullOp.IsDone());
        }

        // 17c. HashSet / Queue / Stack (sizeof == sizeof(void*), ManagedHandle, C#-style ergonomics)
        {
            static_assert(sizeof(Sx::HashSet<int32_t>) == sizeof(void*));
            static_assert(sizeof(Sx::Queue<int32_t>)   == sizeof(void*));
            static_assert(sizeof(Sx::Stack<int32_t>)   == sizeof(void*));
            static_assert(Sx::ManagedHandle<Sx::HashSet<Sx::String>>);
            static_assert(Sx::ManagedHandle<Sx::Queue<int32_t>>);
            static_assert(Sx::ManagedHandle<Sx::Stack<int32_t>>);

            Sx::HashSet<Sx::String> tags = {"alpha", "beta", "alpha"};
            SX_CHECK(tags.Valid() && tags.Count() == 2);
            SX_CHECK(tags.Contains(Sx::String::NewTemp("alpha")));
            SX_CHECK(!tags.Add(Sx::String::NewTemp("alpha")));
            SX_CHECK(tags.Add(Sx::String::NewTemp("gamma")));
            SX_CHECK(tags.Count() == 3);
            int visitedTags = 0;
            tags.ForEach([&](Sx::String s) {
                if (s.Valid()) ++visitedTags;
            });
            SX_CHECK(visitedTags == 3);
            SX_CHECK(tags.Remove(Sx::String::NewTemp("beta")) && tags.Count() == 2);
            tags.Clear();
            SX_CHECK(tags.Empty());

            Sx::Queue<int32_t> q = {10, 20, 30};
            SX_CHECK(q.Valid() && q.Count() == 3 && q.Peek() == 10);
            SX_CHECK(q.Dequeue() == 10 && q.Count() == 2);
            int32_t qVal = 0;
            SX_CHECK(q.TryDequeue(qVal) && qVal == 20);
            SX_CHECK(q.TryPeek(qVal) && qVal == 30);
            q.Enqueue(40);
            SX_CHECK(q.Contains(40) && q.Count() == 2);
            q.Clear();
            SX_CHECK(q.Empty());

            Sx::Stack<int32_t> st = {1, 2, 3};
            SX_CHECK(st.Valid() && st.Count() == 3 && st.Peek() == 3);
            SX_CHECK(st.Pop() == 3 && st.Count() == 2);
            int32_t stVal = 0;
            SX_CHECK(st.TryPop(stVal) && stVal == 2);
            st.Push(99);
            SX_CHECK(st.Contains(99) && st.Peek() == 99);
            st.Clear();
            SX_CHECK(st.Empty());

            Sx::Dictionary<Sx::String, Sx::HashSet<int32_t>> nested = {{"primes", {2, 3, 5}}};
            SX_CHECK(nested.Valid() && nested["primes"].Exists());
            const Sx::HashSet<int32_t> primes = nested["primes"].Get();
            SX_CHECK(primes.Valid() && primes.Count() == 3 && primes.Contains(5));
        }

        // 17d. Unity Physics / Rendering / Services null-safety & basic calls
        {
            const Sx::Unity::Ray r = Sx::Unity::Ray::Normalized({0.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f});
            const Sx::System::Vector3 pt = r.GetPoint(5.0f);
            SX_CHECK_NEAR(pt.y, 5.0f, 1e-5f);
            SX_CHECK(static_cast<int32_t>(Sx::Unity::LayerMask::FromLayer(3)) == 8);

            Sx::Unity::Collider nullCol{};
            Sx::Unity::Rigidbody nullRb{};
            SX_CHECK(!nullCol.Enabled() && !nullCol.IsTrigger());
            SX_CHECK(nullRb.Mass() == 0.0f && !nullRb.UseGravity());
            Sx::Unity::RaycastHit hit{};
            SX_CHECK(!Sx::Unity::Physics::Raycast({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, hit));
            SX_CHECK(Sx::Unity::Physics::OverlapSphere({0.0f, 0.0f, 0.0f}, 5.0f).empty());
            Sx::Unity::RaycastHit2D hit2d{};
            SX_CHECK(!Sx::Unity::Physics2D::Raycast({0.0f, 0.0f}, {1.0f, 0.0f}, hit2d));

            Sx::Unity::Material nullMat{};
            Sx::Unity::Renderer nullRend{};
            Sx::Unity::SkinnedMeshRenderer nullSmr{};
            Sx::Unity::Animator nullAnim{};
            Sx::Unity::Texture2D nullTex{};
            SX_CHECK(!Sx::Unity::Shader::Find("Standard").Valid());
            SX_CHECK(!nullMat.HasProperty("_BaseColor"));
            nullMat.SetColorAny(Sx::System::Color::Red());
            SX_CHECK(!nullRend.IsVisible() && !nullSmr.RootBone().Valid());
            SX_CHECK(!nullAnim.GetBoneTransform(Sx::Unity::HumanBodyBones::Head).Valid());
            SX_CHECK(nullTex.Width() == 0 && !nullTex.EncodeToPNG().Valid() && !nullTex.ReadBackPNG().Valid());

            SX_CHECK(Sx::Unity::Application::Version() == "2.0.0-mock");
            SX_CHECK(!Sx::Unity::Input::UsesNewInputSystem() && !Sx::Unity::Input::GetKey(32));
            SX_CHECK(!Sx::Unity::Cursor::Visible());
            SX_CHECK(Sx::Unity::PlayerPrefs::GetInt("missing_key", 77) == 77);
            SX_CHECK(Sx::Unity::PlayerPrefs::GetString("missing_str", "fb") == "fb");
            SX_CHECK(Sx::Unity::Resources::FindObjectsOfTypeAll(gameObjCls).empty());
            SX_CHECK(!Sx::Unity::AssetBundle::LoadFromFile("nonexistent.bundle").Valid());
            SX_CHECK(Sx::Unity::Json::ToJson(Sx::Object{}).empty());
        }

        // 17e. Opt-in Phase 5 stubs when disabled (Binary, Coroutine, Tracer, Watch)
#if !SX_ENABLE_BINARY_ANALYSIS
        SX_CHECK(!Sx::Binary::ImageView::FromModule(Sx::Module()).Valid());
        SX_CHECK(Sx::Binary::ParseIdaPattern("48 89 5C").Empty());
        SX_CHECK(Sx::Binary::ScanFirst(nullptr, 0u, Sx::Binary::BytePattern{}) == Sx::Binary::kPatternNotFound);
        SX_CHECK(!Sx::Binary::XRefEngine::Build(Sx::Binary::ImageView{}).Valid());
        SX_CHECK(!Sx::Binary::GlobalMetadataView::FindInMemory().Valid());
        SX_CHECK(!Sx::Binary::ExportRecovery::BuildResolver().Valid());
#endif
#if !SX_ENABLE_COROUTINES
        {
            Sx::Unity::CoroHandle ch;
            SX_CHECK(!ch.Valid() && !ch.IsRunning() && ch.IsDone());
            SX_CHECK(Sx::Unity::ActiveCoroutineCount() == 0u);
            Sx::Unity::CancelAllCoroutines();
            SX_CHECK(!Sx::Unity::StartManagedCoroutine(Sx::Unity::Behaviour{}, Sx::Object{}).Valid());
        }
#endif
#if !SX_ENABLE_TRACER
        SX_CHECK(!Sx::Tracer::TraceMethod(mTakeDmg) && !Sx::Tracer::IsTracing(mTakeDmg));
        SX_CHECK(Sx::Tracer::TraceClass(playerCls) == 0u && Sx::Tracer::TracedMethodCount() == 0u);
        SX_CHECK(Sx::Tracer::GetEvents().empty() && Sx::Tracer::GetStats().empty());
        SX_CHECK(Sx::Tracer::FormatPerfettoJson().empty() && !Sx::Tracer::ExportPerfettoJson("unused.json"));
        Sx::Tracer::StopAll();
        Sx::Tracer::Clear();
#endif
#if !SX_ENABLE_WATCH
        {
            Sx::Watch::FieldWatcher fw(player);
            SX_CHECK(!fw.IsAlive() && !fw.Capture() && fw.Diff().empty());
            SX_CHECK(Sx::Watch::WatchManager::WatchField(player, fHealth, nullptr) == 0u);
            SX_CHECK(Sx::Watch::WatchManager::PollAll() == 0u);
            SX_CHECK(Sx::Watch::WatchManager::InstallDataWatch(nullptr, 4u, nullptr) == 0u);
            SX_CHECK(Sx::Watch::WatchManager::ActiveFieldWatchCount() == 0u);
            SX_CHECK(Sx::Watch::WatchManager::ActiveDataWatchCount() == 0u);
            Sx::Watch::WatchManager::ClearAll();
        }
#endif
    }

    // -------------------------------------------------------------------------
    // 17f. Phase 2b Regression Suite (Static Ref ABI, ByRef/IntPtr, Delegate invoke_impl,
    //      Dictionary CoreFX tombstones/neg-hash, Nullable Box/Unbox, ElementProxy,
    //      VTableHook Override Safety, SetReturnValue, Overlapping Patch, BytePattern,
    //      SafeMem::IsInSafeGuard, UnityObject::IsAliveSafe, RaycastHit/Scene Value-This)
    // -------------------------------------------------------------------------
    std::cout << "[17f] Phase 2b Regression Suite...\n";
    {
        Sx::Class probeCls     = gameImg.Class("Game.Phase2bProbe");
        Sx::Class probeInhCls  = gameImg.Class("Game.Phase2bDerivedInherited");
        Sx::Class probeOvrCls  = gameImg.Class("Game.Phase2bDerivedOverride");
        SX_CHECK(probeCls.Valid() && probeInhCls.Valid() && probeOvrCls.Valid());

        // (1) Static reference/string field SetStatic + GetStatic (Field, BoundField, Mirror)
        //     and safe rejection of SetStatic(nullptr) on value-type static fields
        {
            Sx::Field fLabel   = probeCls.Field("staticLabel");
            Sx::Field fTarget  = probeCls.Field("staticTarget");
            Sx::Field fCounter = probeCls.Field("staticCounter");
            Sx::Field fMagic   = probeCls.Field("constMagic");
            SX_CHECK(fLabel.Valid() && fLabel.IsStatic());
            SX_CHECK(fTarget.Valid() && fTarget.IsStatic());
            SX_CHECK(fCounter.Valid() && fCounter.IsStatic());
            SX_CHECK(fMagic.Valid() && fMagic.IsStatic() && fMagic.IsLiteral());

            // Field::SetStatic + GetStatic on String & Object reference fields
            fLabel.SetStatic("Phase2b_FieldStr");
            SX_CHECK(fLabel.GetStatic<Sx::String>() == "Phase2b_FieldStr");
            SX_CHECK(fLabel.GetStatic<std::string>() == "Phase2b_FieldStr");
            fLabel.SetStatic(nullptr);
            SX_CHECK(!fLabel.GetStatic<Sx::String>().Valid());

            fTarget.SetStatic(player);
            SX_CHECK(fTarget.GetStatic<Sx::Object>() == player);
            fTarget.SetStatic(nullptr);
            SX_CHECK(!fTarget.GetStatic<Sx::Object>().Valid());

            // BoundField::SetStatic + GetStatic on String & Object reference fields
            Sx::BoundClass             bProbe("Assembly-CSharp.dll", "Game", "Phase2bProbe");
            Sx::BoundField<Sx::String> bStaticLabel(bProbe, "staticLabel");
            Sx::BoundField<Sx::Object> bStaticTarget(bProbe, "staticTarget");
            Sx::BoundField<int32_t>    bStaticCounter(bProbe, "staticCounter");
            SX_CHECK(bStaticLabel.SetStatic(Sx::String("Phase2b_BoundStr")));
            SX_CHECK(bStaticLabel.GetStatic() == "Phase2b_BoundStr");
            SX_CHECK(bStaticLabel.SetStatic(Sx::String{}));
            SX_CHECK(!bStaticLabel.GetStatic().Valid());

            SX_CHECK(bStaticTarget.SetStatic(player));
            SX_CHECK(bStaticTarget.GetStatic() == player);
            SX_CHECK(bStaticTarget.SetStatic(Sx::Object{}));
            SX_CHECK(!bStaticTarget.GetStatic().Valid());

            // Mirror static reference fields
            SX_CHECK(Phase2bProbeMirror::Set_StaticLabel(Sx::String("Phase2b_MirrorStr")));
            SX_CHECK(Phase2bProbeMirror::StaticLabel() == "Phase2b_MirrorStr");
            SX_CHECK(Phase2bProbeMirror::Set_StaticTarget(player));
            SX_CHECK(Phase2bProbeMirror::StaticTarget() == player);
            SX_CHECK(Phase2bProbeMirror::Set_StaticLabel(Sx::String{}));
            SX_CHECK(!Phase2bProbeMirror::StaticLabel().Valid());
            SX_CHECK(Phase2bProbeMirror::Set_StaticTarget(Sx::Object{}));
            SX_CHECK(!Phase2bProbeMirror::StaticTarget().Valid());

            // Safe rejection of SetStatic(nullptr) on value-type static field & writes to Literal field
            fCounter.SetStatic<int32_t>(789);
            SX_CHECK(fCounter.GetStatic<int32_t>() == 789);
            const int nullAttemptsBefore = getStaticValNullCnt();
            fCounter.SetStatic(nullptr);
            SX_CHECK(getStaticValNullCnt() == nullAttemptsBefore); // Rejected BEFORE calling il2cpp_field_static_set_value!
            SX_CHECK(fCounter.GetStatic<int32_t>() == 789);
            SX_CHECK(bStaticCounter.GetStatic() == 789);
            SX_CHECK(Phase2bProbeMirror::StaticCounter() == 789);

            // Mismatched BoundField<Sx::Object> bound to value-type staticCounter must fail SetStatic safely
            Sx::BoundField<Sx::Object> bWrongRefOnVal(bProbe, "staticCounter");
            SX_CHECK(!bWrongRefOnVal.SetStatic(Sx::Object{}));
            SX_CHECK(getStaticValNullCnt() == nullAttemptsBefore);
            SX_CHECK(fCounter.GetStatic<int32_t>() == 789);

            fMagic.SetStatic<int32_t>(999);
            SX_CHECK(fMagic.GetStatic<int32_t>() == 777);
        }

        // (2) ByRef (int& and Sx::String& / Sx::Object&) direct & runtime calls
        //     (BoundMethod, Method, Mirror) + void* (System.IntPtr) Invoke
        {
            Sx::Object         probeInst = probeCls.Instantiate(false);
            Phase2bProbeMirror probeMir  = Phase2bProbeMirror::Cast(probeInst);
            SX_CHECK(probeInst.Valid() && probeMir.Valid());

            Sx::BoundClass bProbe("Assembly-CSharp.dll", "Game", "Phase2bProbe");
            Sx::BoundMethod<int32_t(int32_t&, Sx::String&, Sx::Object&)> bMutate(bProbe, "MutateByRef");
            Sx::BoundMethod<void*(void*, int32_t)>                       bEchoPtr(bProbe, "EchoIntPtr");
            SX_CHECK(bMutate.Valid() && bEchoPtr.Valid());

            Sx::BindingSet byRefSet;
            byRefSet.Add(bProbe, "Phase2bProbe")
                    .Add(bMutate, "Phase2bProbe.MutateByRef", Sx::ExpectedStatic::Instance)
                    .Add(bEchoPtr, "Phase2bProbe.EchoIntPtr", Sx::ExpectedStatic::Static);
            const Sx::BindingHealthReport byRefRep = byRefSet.ResolveAll();
            SX_CHECK(byRefRep.AllOk());

            // BoundMethod::CallDirect with ByRef
            {
                int32_t    num    = 10;
                Sx::String txt    = "direct";
                Sx::Object outObj = {};
                SX_CHECK(bMutate.CallDirect(probeInst, num, txt, outObj) == 60);
                SX_CHECK(num == 60 && txt == "direct_ref" && outObj == probeInst);
            }
            // BoundMethod::Invoke / TryInvoke (il2cpp_runtime_invoke) with ByRef
            {
                int32_t    num    = 25;
                Sx::String txt    = "runtime";
                Sx::Object outObj = {};
                auto       r      = bMutate.TryInvoke(probeInst, num, txt, outObj);
                SX_CHECK(r.Ok() && r.Value() == 75);
                SX_CHECK(num == 75 && txt == "runtime_ref" && outObj == probeInst);
            }
            // Sx::Method::TryRuntimeInvoke & Invoke with ByRef
            {
                Sx::Method mMut = probeCls.Method("MutateByRef", 3);
                SX_CHECK(mMut.Valid());
                int32_t    num    = 5;
                Sx::String txt    = "method";
                Sx::Object outObj = {};
                auto       mr     = mMut.TryRuntimeInvoke<int32_t>(probeInst, num, txt, outObj);
                SX_CHECK(mr.Ok() && mr.Value() == 55);
                SX_CHECK(num == 55 && txt == "method_ref" && outObj == probeInst);
            }
            // Sx::Mirror direct & runtime-only ByRef
            {
                int32_t    num    = 100;
                Sx::String txt    = "mirror";
                Sx::Object outObj = {};
                SX_CHECK(probeMir.MutateByRef(num, txt, outObj) == 150);
                SX_CHECK(num == 150 && txt == "mirror_ref" && outObj == probeInst);

                int32_t    num2    = 200;
                Sx::String txt2    = "mirror_rt";
                Sx::Object outObj2 = {};
                SX_CHECK(probeMir.MutateByRefRuntimeOnly(num2, txt2, outObj2) == 250);
                SX_CHECK(num2 == 250 && txt2 == "mirror_rt_ref" && outObj2 == probeInst);
            }
            // void* (System.IntPtr) direct & runtime Invoke across Method, BoundMethod & Mirror
            {
                alignas(16) uint8_t localBytes[32]{};
                void* const basePtr     = &localBytes[0];
                void* const expectedPtr = &localBytes[12];

                Sx::Method mEcho = probeCls.Method("EchoIntPtr", 2);
                SX_CHECK(mEcho.Valid() && mEcho.IsStatic());
                SX_CHECK(mEcho.Invoke<void*>(basePtr, int32_t{12}) == expectedPtr);
                SX_CHECK(mEcho.RuntimeInvoke<void*>(Sx::Object{}, basePtr, int32_t{12}) == expectedPtr);
                SX_CHECK(bEchoPtr.CallDirectStatic(basePtr, 12) == expectedPtr);
                SX_CHECK(bEchoPtr.InvokeStatic(basePtr, 12) == expectedPtr);
                SX_CHECK(Phase2bProbeMirror::EchoIntPtr(basePtr, 12) == expectedPtr);
            }
        }

        // (3) ManagedCallback::CreateClosure invoked via BOTH method_ptr AND
        //     C# Delegate::Invoke (invoke_impl passing method_code)
        {
            SX_CHECK(Sx::Layout().delegate.methodCode != Sx::RuntimeLayout::kInvalidOffset);

            int32_t     acc  = 100;
            std::string last = "";
            auto cb = Sx::ManagedCallback::CreateClosure<int32_t, int32_t, Sx::String>(
                Sx::Class::WellKnown::Delegate(),
                [&acc, &last](int32_t delta, Sx::String tag) -> int32_t {
                    acc += delta;
                    last = tag.ToUtf8();
                    return acc;
                },
                "Phase2bDualTrampolineClosure");
            SX_CHECK(cb.Valid());

            const Sx::Delegate del = cb.GetDelegate();
            SX_CHECK(del.Valid() && del.MethodPtr() != nullptr && del.InvokeImpl() != nullptr);
            SX_CHECK(del.GetMethod().Valid());

            void* methodCode = nullptr;
            std::memcpy(&methodCode,
                        reinterpret_cast<const uint8_t*>(del.Raw()) + Sx::Layout().delegate.methodCode,
                        sizeof(methodCode));
            SX_CHECK(methodCode == del.Raw());

            // (a) Direct method_ptr ABI
            Sx::String tag1 = Sx::String::NewTemp("via_method_ptr");
            int32_t    r1   = 0;
            if (Sx::Layout().staticMethodHasDummyThis) {
                auto fn = reinterpret_cast<int32_t (*)(void*, int32_t, Il2CppString*, const MethodInfo*)>(del.MethodPtr());
                r1 = fn(nullptr, 25, tag1.Raw(), del.GetMethod().Raw());
            } else {
                auto fn = reinterpret_cast<int32_t (*)(int32_t, Il2CppString*, const MethodInfo*)>(del.MethodPtr());
                r1 = fn(25, tag1.Raw(), del.GetMethod().Raw());
            }
            SX_CHECK(r1 == 125 && acc == 125 && last == "via_method_ptr");

            // (b) C# Delegate::Invoke ABI: invoke_impl(this->method_code, args..., this->method)
            Sx::String tag2 = Sx::String::NewTemp("via_invoke_impl");
            auto invokeImplFn =
                reinterpret_cast<int32_t (*)(void*, int32_t, Il2CppString*, const MethodInfo*)>(del.InvokeImpl());
            const int32_t r2 = invokeImplFn(methodCode, 35, tag2.Raw(), del.GetMethod().Raw());
            SX_CHECK(r2 == 160 && acc == 160 && last == "via_invoke_impl");

            // Tombstone safety across BOTH method_ptr and invoke_impl after Reset()
            cb.Reset();
            int32_t r3 = 0;
            if (Sx::Layout().staticMethodHasDummyThis) {
                auto fn = reinterpret_cast<int32_t (*)(void*, int32_t, Il2CppString*, const MethodInfo*)>(del.MethodPtr());
                r3 = fn(nullptr, 10, tag1.Raw(), del.GetMethod().Raw());
            } else {
                auto fn = reinterpret_cast<int32_t (*)(int32_t, Il2CppString*, const MethodInfo*)>(del.MethodPtr());
                r3 = fn(10, tag1.Raw(), del.GetMethod().Raw());
            }
            const int32_t r4 = invokeImplFn(methodCode, 10, tag2.Raw(), del.GetMethod().Raw());
            SX_CHECK(r3 == 0 && r4 == 0 && acc == 160);
        }

        // (4) Dictionary<K,V>::ForEach with CoreFX next < -1 tombstones & negative hashes (entryFreeUsesNext)
        {
            SX_CHECK(Sx::Layout().dictionary.entryFreeUsesNext == !isMonoProfile);

            Sx::Dictionary<int32_t, int32_t> dict = {{10, 100}, {20, 200}, {30, 300}};
            SX_CHECK(dict.Valid() && dict.Count() == 3);
            SX_CHECK(dict.Remove(20) && dict.Count() == 2);

            if (!isMonoProfile) {
                // CoreFX: manually craft a positive-hash tombstone (next = -3 < -1, hashCode = +123)
                // AND a negative-hash live entry (next = -1, hashCode = 0x80005678 < 0)!
                Il2CppArray* rawEntries = nullptr;
                std::memcpy(&rawEntries,
                            reinterpret_cast<const uint8_t*>(dict.Raw()) + Sx::Layout().dictionary.entries,
                            sizeof(rawEntries));
                SX_CHECK(rawEntries != nullptr);
                Sx::Array<Sx::Dictionary<int32_t, int32_t>::Entry> entriesArr(rawEntries);
                SX_CHECK(entriesArr.Length() >= 3u);
                auto* rawSlots = entriesArr.Data();
                SX_CHECK(rawSlots != nullptr);

                // Slot 1 (removed key 20): positive hashCode, next = -3 -> MUST be skipped on CoreFX!
                rawSlots[1].hashCode = 12345;
                rawSlots[1].next     = -3;
                // Slot 2 (live key 30): negative hashCode (high bit set), next = -1 -> MUST be visited on CoreFX!
                rawSlots[2].hashCode = static_cast<int32_t>(0x80005678u);
                rawSlots[2].next     = -1;
            }

            std::vector<std::pair<int32_t, int32_t>> seen;
            dict.ForEach([&](int32_t k, int32_t v) {
                seen.emplace_back(k, v);
            });
            SX_CHECK(seen.size() == 2u);
            if (seen.size() == 2u) {
                SX_CHECK(seen[0].first == 10 && seen[0].second == 100);
                SX_CHECK(seen[1].first == 30 && seen[1].second == 300);
            }
        }

        // (5) Nullable<T> dynamic CoreFX {bool, T} vs Mono {T, bool} layout + Object::Box / Unbox<Nullable<T>>
        {
            const Sx::Class nullableIntCls = Sx::System::ToIl2CppClass<Sx::System::Nullable<int32_t>>();
            SX_CHECK(nullableIntCls.Valid() && nullableIntCls.IsValueType());

            Sx::System::Nullable<int32_t> nSome(4321);
            SX_CHECK(nSome.HasValue() && nSome.Value() == 4321);
            const auto* rawBytes = static_cast<const uint8_t*>(nSome.RawStorage());
            int32_t storedInt = 0;
            if (!isMonoProfile) {
                SX_CHECK(rawBytes[0] == 1u);
                std::memcpy(&storedInt, rawBytes + 4u, sizeof(storedInt));
            } else {
                SX_CHECK(rawBytes[4] == 1u);
                std::memcpy(&storedInt, rawBytes + 0u, sizeof(storedInt));
            }
            SX_CHECK(storedInt == 4321);

            // ECMA-335 Box/Unbox: non-null Nullable<int32_t> boxes as System.Int32; null boxes as nullptr
            const Sx::Object boxedSome = Sx::Object::Box(nullableIntCls, nSome);
            SX_CHECK(boxedSome.Valid());
            SX_CHECK(boxedSome.GetClass() == Sx::Image::Corlib().Class("System.Int32"));
            SX_CHECK(boxedSome.Unbox<int32_t>() == 4321);
            const auto unboxedSome = boxedSome.Unbox<Sx::System::Nullable<int32_t>>();
            SX_CHECK(unboxedSome.HasValue() && unboxedSome.Value() == 4321);

            const Sx::System::Nullable<int32_t> nEmpty{};
            const Sx::Object boxedNull = Sx::Object::Box(nullableIntCls, nEmpty);
            SX_CHECK(!boxedNull.Valid());
            const auto unboxedNull = boxedNull.Unbox<Sx::System::Nullable<int32_t>>();
            SX_CHECK(!unboxedNull.HasValue());

            // Runtime-invoke returning Nullable<int32_t> (both non-null and null, Method + BoundMethod)
            const Sx::Method mAddNull = probeCls.Method("AddNullableInt", 2);
            SX_CHECK(mAddNull.Valid());
            const auto rSome = mAddNull.TryRuntimeInvoke<Sx::System::Nullable<int32_t>>(Sx::Object{}, nSome, 79);
            SX_CHECK(rSome.Ok() && rSome.Value().HasValue() && rSome.Value().Value() == 4400);
            const auto rNone = mAddNull.TryRuntimeInvoke<Sx::System::Nullable<int32_t>>(Sx::Object{}, nEmpty, 79);
            SX_CHECK(rNone.Ok() && !rNone.Value().HasValue());

            Sx::BoundClass bProbeNull("Assembly-CSharp.dll", "Game", "Phase2bProbe");
            Sx::BoundMethod<Sx::System::Nullable<int32_t>(Sx::System::Nullable<int32_t>, int32_t)> bAddNull(
                bProbeNull, "AddNullableInt");
            const auto brSome = bAddNull.TryInvokeStatic(nSome, 79);
            SX_CHECK(brSome.Ok() && brSome.Value().HasValue() && brSome.Value().Value() == 4400);
            const auto brNone = bAddNull.TryInvokeStatic(nEmpty, 79);
            SX_CHECK(brNone.Ok() && !brNone.Value().HasValue());
        }

        // (6) Array<T>::operator[] and List<T>::operator[] ElementProxy assignment (+ GC write barrier & _version)
        {
            resetWbCount();
            auto refArr = Sx::Array<Sx::String>::New(3);
            SX_CHECK(refArr.Valid() && refArr.Length() == 3u);
            const int wb0 = getWbCount();
            refArr[0] = Sx::String("ProxyA");
            SX_CHECK(getWbCount() == wb0 + 1 && refArr[0] == "ProxyA");
            refArr[1] = "ProxyB";
            SX_CHECK(getWbCount() == wb0 + 2 && refArr[1] == "ProxyB");
            refArr[2] = refArr[0];
            SX_CHECK(getWbCount() == wb0 + 3 && refArr[2] == "ProxyA");

            Sx::List<Sx::String> refList = {"L0", "L1", "L2"};
            SX_CHECK(refList.Valid() && refList.Count() == 3);
            auto readListVer = [&](const Sx::List<Sx::String>& lst) -> int32_t {
                int32_t ver = 0;
                std::memcpy(&ver, reinterpret_cast<const uint8_t*>(lst.Raw()) + Sx::Layout().list.version, sizeof(ver));
                return ver;
            };
            const int32_t verBefore = readListVer(refList);
            const int     wbList0   = getWbCount();
            refList[1] = Sx::String("L1_Modified");
            SX_CHECK(getWbCount() == wbList0 + 1);
            SX_CHECK(readListVer(refList) == verBefore + 1);
            SX_CHECK(refList[1] == "L1_Modified");

            refList[2] = refList[1];
            SX_CHECK(getWbCount() == wbList0 + 2);
            SX_CHECK(readListVer(refList) == verBefore + 2);
            SX_CHECK(refList[2] == "L1_Modified");

            auto pinnedRef = refList.Pin();
            SX_CHECK(pinnedRef.Valid());
            const int wbPin0 = getWbCount();
            pinnedRef[0] = Sx::String("L0_Pinned");
            SX_CHECK(getWbCount() == wbPin0 + 1 && refList[0] == "L0_Pinned");
        }

        // (7) VTableHook propagateSubclasses preserving distinct overriding subclass implementations
        //     while hooking inherited non-overridden slots
        {
            Sx::Object baseObj = probeCls.Instantiate(false);
            Sx::Object inhObj  = probeInhCls.Instantiate(false);
            Sx::Object ovrObj  = probeOvrCls.Instantiate(false);
            Sx::Method mScore  = probeCls.Method("ComputeScore", 1);
            SX_CHECK(baseObj.Valid() && inhObj.Valid() && ovrObj.Valid() && mScore.Valid());

            Sx::BoundClass               bProbe("Assembly-CSharp.dll", "Game", "Phase2bProbe");
            Sx::BoundMethod<int32_t(int32_t)> bScore(bProbe, "ComputeScore");
            SX_CHECK(bScore.CallVirtual(baseObj, 5) == 15);
            SX_CHECK(bScore.CallVirtual(inhObj, 5) == 15);
            SX_CHECK(bScore.CallVirtual(ovrObj, 5) == 500);

            g_computeScoreDetourHits.store(0, std::memory_order_relaxed);
            {
                Sx::Hook::VTableHook vhook;
                SX_CHECK(vhook.Install(probeCls.Raw(),
                                       mScore.Raw(),
                                       reinterpret_cast<void*>(&DetourComputeScore),
                                       /*propagateSubclasses=*/true));
                g_origComputeScore = vhook.Original<ComputeScoreFn>();
                SX_CHECK(g_origComputeScore != nullptr);
                // Phase2bProbe + Phase2bDerivedInherited patched; Phase2bDerivedOverride MUST NOT be hijacked!
                SX_CHECK(vhook.PatchedVTableSlotCount() == 2u);

                SX_CHECK(mScore.RuntimeInvoke<int32_t>(baseObj, 5) == 1015);
                SX_CHECK(mScore.RuntimeInvoke<int32_t>(inhObj, 5) == 1015);
                SX_CHECK(mScore.RuntimeInvoke<int32_t>(ovrObj, 5) == 500);
                SX_CHECK(bScore.CallVirtual(ovrObj, 5) == 500);
                SX_CHECK(g_computeScoreDetourHits.load() == 2);
            }
            SX_CHECK(mScore.RuntimeInvoke<int32_t>(baseObj, 5) == 15);
            SX_CHECK(mScore.RuntimeInvoke<int32_t>(inhObj, 5) == 15);
            SX_CHECK(mScore.RuntimeInvoke<int32_t>(ovrObj, 5) == 500);
        }

        // (8) HookContext::SetReturnValue overriding return value WITHOUT SkipOriginal()
#if SX_ENABLE_HOOKS
        {
            g_targetMulOrigCalls.store(0, std::memory_order_relaxed);
            std::atomic<int> subHits{0};
            auto hSetRet = Sx::Hook::HookHub::Attach<int(int, int)>(
                reinterpret_cast<void*>(&TargetMul), 0, &HubSubSetRetNoSkip, &subHits);
            SX_CHECK(hSetRet.IsActive());
            // Original TargetMul(3, 4) MUST run for side effects (g_targetMulOrigCalls == 1),
            // while caller receives SetReturnValue(555)!
            SX_CHECK(TargetMul(3, 4) == 555);
            SX_CHECK(subHits.load() == 1);
            SX_CHECK(g_targetMulOrigCalls.load() == 1);
            hSetRet.Reset();
            SX_CHECK(TargetMul(3, 4) == 14);
        }
#endif

        // (9) Memory::Patch non-LIFO overlapping patch enable/disable restoration
        {
            alignas(16) uint8_t buf[8] = {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u, 0x17u};
            const uint8_t origExpect[8] = {0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u, 0x17u};
            const uint8_t bytesA[4]     = {0xA0u, 0xA1u, 0xA2u, 0xA3u}; // [0..3]
            const uint8_t bytesB[4]     = {0xB2u, 0xB3u, 0xB4u, 0xB5u}; // [2..5] (overlaps [2..3]!)

            Sx::Memory::Patch patchA = Sx::Memory::Patch::Create(buf + 0, bytesA);
            SX_CHECK(patchA.IsActive());
            Sx::Memory::Patch patchB = Sx::Memory::Patch::Create(buf + 2, bytesB);
            SX_CHECK(patchB.IsActive());

            const uint8_t bothAB[8] = {0xA0u, 0xA1u, 0xB2u, 0xB3u, 0xB4u, 0xB5u, 0x16u, 0x17u};
            SX_CHECK(std::memcmp(buf, bothAB, 8u) == 0);

            // Non-LIFO disable: disable older patchA FIRST while newer patchB remains active!
            SX_CHECK(patchA.Disable() == Sx::Memory::PatchStatus::Ok);
            const uint8_t onlyB[8] = {0x10u, 0x11u, 0xB2u, 0xB3u, 0xB4u, 0xB5u, 0x16u, 0x17u};
            SX_CHECK(std::memcmp(buf, onlyB, 8u) == 0);

            // Now disable patchB: overlap [2..3] MUST restore to canonical {0x12, 0x13}, NOT {0xA2, 0xA3}!
            SX_CHECK(patchB.Disable() == Sx::Memory::PatchStatus::Ok);
            SX_CHECK(std::memcmp(buf, origExpect, 8u) == 0);

            // Re-enable B first, then A on top, then disable A -> B stays intact -> disable B -> canonical!
            SX_CHECK(patchB.Enable() == Sx::Memory::PatchStatus::Ok);
            SX_CHECK(patchA.Enable() == Sx::Memory::PatchStatus::Ok);
            const uint8_t bothBA[8] = {0xA0u, 0xA1u, 0xA2u, 0xA3u, 0xB4u, 0xB5u, 0x16u, 0x17u};
            SX_CHECK(std::memcmp(buf, bothBA, 8u) == 0);
            SX_CHECK(patchA.Disable() == Sx::Memory::PatchStatus::Ok);
            SX_CHECK(std::memcmp(buf, onlyB, 8u) == 0);
            SX_CHECK(patchB.Disable() == Sx::Memory::PatchStatus::Ok);
            SX_CHECK(std::memcmp(buf, origExpect, 8u) == 0);
        }

        // (10) Direct-constructed BytePattern scan, SafeMem::IsInSafeGuard(),
        //      UnityObject::IsAliveSafe(), and RaycastHit/RaycastHit2D value-type `this` ABI
        {
            // SafeMem::IsInSafeGuard()
            SX_CHECK(!Sx::Platform::SafeMem::IsInSafeGuard());
            bool sawGuardInside = false;
            SX_CHECK(Sx::Platform::SafeMem::SafeCall(&SafeCallCheckGuardLeaf, &sawGuardInside));
            SX_CHECK(sawGuardInside);
            SX_CHECK(!Sx::Platform::SafeMem::IsInSafeGuard());
            SX_CHECK(!Sx::Platform::SafeMem::SafeCall(&SafeCallFaultLeaf, nullptr));
            SX_CHECK(!Sx::Platform::SafeMem::IsInSafeGuard());

            // UnityObject::IsAliveSafe() on null, unaligned, unmapped 0x1008, alive, and destroyed objects
            SX_CHECK(!Sx::Unity::UnityObject{}.IsAliveSafe());
            const Sx::Unity::UnityObject badUnaligned(reinterpret_cast<Il2CppObject*>(static_cast<uintptr_t>(0x1003u)));
            const Sx::Unity::UnityObject badLowAddr(reinterpret_cast<Il2CppObject*>(static_cast<uintptr_t>(0x1008u)));
            SX_CHECK(!badUnaligned.IsAliveSafe() && badUnaligned.CachedPtr() == nullptr);
            SX_CHECK(!badLowAddr.IsAliveSafe() && badLowAddr.CachedPtr() == nullptr);

            Sx::Unity::GameObject liveGo(gameObjCls.Instantiate(false));
            void* validNative = reinterpret_cast<void*>(static_cast<uintptr_t>(0x50001000u));
            std::memcpy(reinterpret_cast<uint8_t*>(liveGo.Raw()) + Sx::Layout().unityObject.cachedPtr,
                        &validNative, sizeof(validNative));
            SX_CHECK(liveGo.IsAliveSafe() && liveGo.AsUnityObject().IsAliveSafe());
            SX_CHECK(liveGo.AsUnityObject().CachedPtr() == validNative);
            void* zeroNative = nullptr;
            std::memcpy(reinterpret_cast<uint8_t*>(liveGo.Raw()) + Sx::Layout().unityObject.cachedPtr,
                        &zeroNative, sizeof(zeroNative));
            SX_CHECK(!liveGo.IsAliveSafe() && !liveGo.AsUnityObject().IsAliveSafe());
            SX_CHECK(liveGo.AsUnityObject().CachedPtr() == nullptr);

            // RaycastHit (3D) & RaycastHit2D (2D) value-type `this` ABI (both unboxed directPtr AND boxed runtime_invoke)
            for (bool useDirectPtr : {true, false}) {
                setRaycastDirectPtr(useDirectPtr);

                Sx::Unity::RaycastHit hit3d{};
                SX_CHECK(Sx::Unity::Physics::Raycast({60.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, hit3d));
                SX_CHECK_NEAR(hit3d.point.x, 50.0f, 1e-4f);
                SX_CHECK_NEAR(hit3d.distance, 12.5f, 1e-4f);
                SX_CHECK(hit3d.collider.IsAlive() && hit3d.collider.IsAliveSafe());
                SX_CHECK(hit3d.collider.Raw() == getMockColliderObj());
                SX_CHECK(hit3d.collider.AsUnityObject().Name() == "MockHitCollider");

                Sx::Unity::RaycastHit2D hit2d{};
                SX_CHECK(Sx::Unity::Physics2D::Raycast({60.0f, 0.0f}, {1.0f, 0.0f}, hit2d));
                SX_CHECK_NEAR(hit2d.point.x, 50.0f, 1e-4f);
                SX_CHECK_NEAR(hit2d.fraction, 0.5f, 1e-4f);
                SX_CHECK(hit2d.collider.IsAlive() && hit2d.collider.IsAliveSafe());
                SX_CHECK(hit2d.collider.Raw() == getMockColliderObj());
            }
            setRaycastDirectPtr(true);

            // Direct-constructed BytePattern validation & SIMD scan (without ParseIdaPattern!)
            Sx::Binary::BytePattern directPat{};
            directPat.bytes = {0x48u, 0x89u, 0x00u, 0x24u, 0x57u};
            directPat.mask  = {0xFFu, 0xFFu, 0x00u, 0xFFu, 0xFFu};
            SX_CHECK(directPat.Valid());

            Sx::Binary::BytePattern badAnchorPat = directPat;
            badAnchorPat.hasAnchor   = true;
            badAnchorPat.anchorIndex = 2u; // mask[2] == 0 -> invalid anchor!
            SX_CHECK(!badAnchorPat.Valid());
            badAnchorPat.anchorIndex = 99u; // OOB anchor -> invalid!
            SX_CHECK(!badAnchorPat.Valid());

#if SX_ENABLE_BINARY_ANALYSIS
            std::vector<uint8_t> scanBuf(128u, 0xCCu);
            const uint8_t seq1[5] = {0x48u, 0x89u, 0x5Cu, 0x24u, 0x57u};
            const uint8_t seq2[5] = {0x48u, 0x89u, 0x74u, 0x24u, 0x57u};
            std::memcpy(scanBuf.data() + 37u, seq1, 5u);
            std::memcpy(scanBuf.data() + 91u, seq2, 5u);

            SX_CHECK(Sx::Binary::ScanFirst(scanBuf.data(), scanBuf.size(), directPat) == 37u);
            const auto matches = Sx::Binary::Scan(scanBuf.data(), scanBuf.size(), directPat);
            SX_CHECK(matches.size() == 2u && matches[0] == 37u && matches[1] == 91u);
            SX_CHECK(Sx::Binary::ScanFirst(scanBuf.data(), scanBuf.size(), badAnchorPat) == Sx::Binary::kPatternNotFound);

            Sx::Binary::BytePattern allWildcard{};
            allWildcard.bytes = {0x00u, 0x00u};
            allWildcard.mask  = {0x00u, 0x00u};
            SX_CHECK(allWildcard.Valid());
            SX_CHECK(Sx::Binary::ScanFirst(scanBuf.data(), 8u, allWildcard) == 0u);

            const auto imgView = Sx::Binary::ImageView::FromModule(Sx::Module());
            SX_CHECK(imgView.Valid());
#endif
        }

        // (11) Round 2 Regressions: Proxy copy/assignment & PinnedListView equality,
        //      ByRef std::string& writeback & non-clobber on failure/exception,
        //      and Windows x64/x86 4B/8B non-aggregate struct direct returns (Color32, Vector2, TimeSpan)
        RunRound2Regressions(probeCls, player);
    }

    // -------------------------------------------------------------------------
    // 18. Nullable Opposite-Layout Re-Init Probe Verification & Clean Shutdown
    // -------------------------------------------------------------------------
    std::cout << "[18/18] Nullable Opposite-Layout Re-Init Probe & Clean Shutdown...\n";
    Sx::Shutdown();
    SX_CHECK(!Sx::IsInitialized());
    SX_CHECK(!Sx::MetadataIndex::IsBuilt());

    const bool toggledMono = !isMonoProfile;
    setNullableMono(toggledMono);
    SX_CHECK(Sx::Init(opts) == Sx::InitResult::Ok);
    SX_CHECK(PlayerMirror::StaticClass().Valid());
    SX_CHECK(bPlayer.Valid());
    SX_CHECK(Sx::Layout().nullableHasValueFirst == !toggledMono);
    SX_CHECK(Sx::System::NullableLayout<int32_t>::HasValueFirst() == !toggledMono);
    SX_CHECK(Sx::System::NullableLayout<int32_t>::Size() == 8u);

    if (toggledMono) {
        SX_CHECK(Sx::System::NullableLayout<int32_t>::ValueOffset() == 0u);
        SX_CHECK(Sx::System::NullableLayout<int32_t>::HasValueOffset() == 4u);

        Sx::System::NullableMono<int32_t> monoMem{};
        Sx::System::NullableView<int32_t> monoView(&monoMem);
        SX_CHECK(monoView.Valid() && !monoView.HasValue());
        monoView.Set(777);
        SX_CHECK(monoMem.value == 777 && monoMem.hasValue);
        SX_CHECK(monoView.HasValue() && monoView.Value() == 777);
        SX_CHECK(monoView.ToOptional().value_or(0) == 777);

        const auto monoRead = Sx::System::Nullable<int32_t>::ReadFrom(&monoMem);
        SX_CHECK(monoRead.HasValue() && monoRead.Value() == 777);
        monoView.Clear();
        SX_CHECK(!monoView.HasValue() && !monoMem.hasValue && monoMem.value == 0);
        Sx::System::Nullable<int32_t>(999).WriteTo(&monoMem);
        SX_CHECK(monoMem.value == 999 && monoMem.hasValue);
    } else {
        SX_CHECK(Sx::System::NullableLayout<int32_t>::HasValueOffset() == 0u);
        SX_CHECK(Sx::System::NullableLayout<int32_t>::ValueOffset() == 4u);

        Sx::System::NullableCoreFX<int32_t> corefxMem{};
        Sx::System::NullableView<int32_t>   corefxView(&corefxMem);
        SX_CHECK(corefxView.Valid() && !corefxView.HasValue());
        corefxView.Set(777);
        SX_CHECK(corefxMem.hasValue && corefxMem.value == 777);
        SX_CHECK(corefxView.HasValue() && corefxView.Value() == 777);
        const auto corefxRead = Sx::System::Nullable<int32_t>::ReadFrom(&corefxMem);
        SX_CHECK(corefxRead.HasValue() && corefxRead.Value() == 777);
    }

    setNullableMono(isMonoProfile);
    Sx::Shutdown();
    SX_CHECK(!Sx::IsInitialized());

#if SX_ENABLE_HOOKS
    // -------------------------------------------------------------------------
    // 19. ICallHook::CallOriginal, Default 0-Slot InstallICall Routing,
    //     Double-Attach InstallICall<Sig> Sharing (No UAF), & Hub Key Isolation
    // -------------------------------------------------------------------------
    std::cout << "[19/19] SmartRouter ICall 0-Slot Routing, Double-Attach Sharing & ICallHook::CallOriginal...\n";
    {
        using CustomICallFn = int (*)(int);
        g_mockICallTable.clear();
        g_mockICallTable["Game.Test::CustomICall"] =
            reinterpret_cast<Il2CppMethodPointer>(&MockCustomICallFn);

        // 19a. With il2cpp_add_internal_call present: Auto + Normal routes to 0-slot ICall!
        Sx::InitOptions icallOpts = opts;
        icallOpts.customExportResolver = [](std::string_view sym) -> void* {
            if (sym == "il2cpp_resolve_icall") {
                return reinterpret_cast<void*>(&MockResolveICallExport);
            }
            if (sym == "il2cpp_add_internal_call") {
                return reinterpret_cast<void*>(&MockAddInternalCallExport);
            }
            return nullptr;
        };
        SX_CHECK(Sx::Init(icallOpts) == Sx::InitResult::Ok);
        SX_CHECK(Sx::GetExports().il2cpp_add_internal_call != nullptr);

        // Default SmartHookOptions (HookTier::Auto, HookFreq::Normal) MUST pick 0-slot HookTier::ICall!
        ICallHubTestCtx icallCtx{};
        auto hICall1 = Sx::Hook::SmartRouter::InstallICall<int(int)>(
            "Game.Test::CustomICall", &ICallHubCb1, &icallCtx);
        SX_CHECK(hICall1.IsActive() && hICall1.ActiveTier() == Sx::Hook::HookTier::ICall);

        void* const stubAfter1 = Sx::ResolveICallRaw("Game.Test::CustomICall");
        SX_CHECK(stubAfter1 != nullptr &&
                 stubAfter1 != reinterpret_cast<void*>(&MockCustomICallFn));
        SX_CHECK(Sx::Hook::SmartRouter::GetBudget().activeICall == 1u);
        SX_CHECK(Sx::Hook::SmartRouter::GetBudget().activeInline == 0u);

        auto invokeICall = [](int x) -> int {
            void* fn = Sx::ResolveICallRaw("Game.Test::CustomICall");
            return reinterpret_cast<CustomICallFn>(reinterpret_cast<uintptr_t>(fn))(x);
        };
        SX_CHECK(invokeICall(5) == 32); // 5*3+7 + 10
        SX_CHECK(icallCtx.order.size() == 1u && icallCtx.order[0] == 1);
        SX_CHECK(icallCtx.seenTarget == reinterpret_cast<void*>(&MockCustomICallFn));

        // Double-attach on the SAME icall name: MUST reuse canonical original target & shared HookHub slot!
        Sx::Hook::SmartHookOptions hiPrioOpts{};
        hiPrioOpts.priority = -10;
        auto hICall2 = Sx::Hook::SmartRouter::InstallICall<int(int)>(
            "Game.Test::CustomICall", &ICallHubCb2, &icallCtx, hiPrioOpts);
        SX_CHECK(hICall2.IsActive() && hICall2.ActiveTier() == Sx::Hook::HookTier::ICall);
        SX_CHECK(Sx::ResolveICallRaw("Game.Test::CustomICall") == stubAfter1); // Same stub, NOT chained!
        {
            const Sx::Hook::TierBudget b = Sx::Hook::SmartRouter::GetBudget();
            SX_CHECK(b.activeICall == 1u && b.hubTargets == 1u &&
                     b.hubSubscribers == 2u && b.slotsSavedByHub >= 1u);
        }

        icallCtx.order.clear();
        SX_CHECK(invokeICall(5) == 32); // hICall2 runs first (sets 42), hICall1 overrides to 32
        SX_CHECK(icallCtx.order.size() == 2u && icallCtx.order[0] == 2 && icallCtx.order[1] == 1);

        // Destroy Handle 1 FIRST: must NOT restore origTarget or recycle stub1 while Handle 2 is live!
        hICall1.Reset();
        SX_CHECK(!hICall1.IsActive() && hICall2.IsActive());
        SX_CHECK(Sx::ResolveICallRaw("Game.Test::CustomICall") == stubAfter1);
        SX_CHECK(Sx::Hook::SmartRouter::GetBudget().activeICall == 1u);

        icallCtx.order.clear();
        SX_CHECK(invokeICall(5) == 42); // 5*3+7 + 20 (zero UAF!)
        SX_CHECK(icallCtx.order.size() == 1u && icallCtx.order[0] == 2);

        // Destroy Handle 2: icall table cleanly restored to MockCustomICallFn!
        hICall2.Reset();
        SX_CHECK(Sx::ResolveICallRaw("Game.Test::CustomICall") ==
                 reinterpret_cast<void*>(&MockCustomICallFn));
        SX_CHECK(Sx::Hook::SmartRouter::GetBudget().totalSmartHooks == 0u);
        SX_CHECK(invokeICall(5) == 22);

        // Raw SmartRouter::InstallICall default Auto -> 0-slot HookTier::ICall + CallOriginal
        g_rawICallSmartCalls.store(0, std::memory_order_relaxed);
        SX_CHECK(g_rawICallSmartHandle.InstallICall(
                     "Game.Test::CustomICall",
                     reinterpret_cast<void*>(&DetourRawICallSmart)) == Sx::Hook::Status::Ok);
        SX_CHECK(g_rawICallSmartHandle.ActiveTier() == Sx::Hook::HookTier::ICall);
        SX_CHECK(invokeICall(5) == 222 && g_rawICallSmartCalls.load() == 1);
        g_rawICallSmartHandle.Reset();
        SX_CHECK(Sx::ResolveICallRaw("Game.Test::CustomICall") ==
                 reinterpret_cast<void*>(&MockCustomICallFn));

        // Explicit HookTier::Inline on raw InstallICall must NOT be silently redirected to ICallTable!
        g_rawICallSmartCalls.store(0, std::memory_order_relaxed);
        {
            Sx::Hook::SmartHookOptions explicitInlineOpts{};
            explicitInlineOpts.tier = Sx::Hook::HookTier::Inline;
            SX_CHECK(g_rawICallSmartHandle.InstallICall(
                         "Game.Test::CustomICall",
                         reinterpret_cast<void*>(&DetourRawICallSmart),
                         explicitInlineOpts) == Sx::Hook::Status::Ok);
            SX_CHECK(g_rawICallSmartHandle.ActiveTier() == Sx::Hook::HookTier::Inline);
            SX_CHECK(MockCustomICallFn(5) == 222 && g_rawICallSmartCalls.load() == 1);
            g_rawICallSmartHandle.Reset();
            SX_CHECK(MockCustomICallFn(5) == 22);
        }

        // Standalone ICallHook::CallOriginal in Mode::ICallTable
        g_testICallHookCalls.store(0, std::memory_order_relaxed);
        SX_CHECK(g_testICallHook.Install("Game.Test::CustomICall",
                                         reinterpret_cast<void*>(&DetourCustomICallHook)));
        SX_CHECK(g_testICallHook.ActiveTier() == Sx::Hook::HookTier::ICall);
        SX_CHECK(invokeICall(5) == 122 && g_testICallHookCalls.load() == 1);
        g_testICallHook.Restore();
        SX_CHECK(invokeICall(5) == 22);

        // Separate HookHub TargetKey backing for HubBacking::ICall vs HubBacking::VTable on same MethodInfo*!
        Sx::Class playerCls2 = Sx::Image::Find("Assembly-CSharp.dll").Class("Game.Player");
        Sx::Method mTakeDmg2 = playerCls2.Method("TakeDamage", 1);
        SX_CHECK(mTakeDmg2.Valid());
        {
            SmartVTableCtx vCtx2{};
            Sx::Hook::SmartHookOptions icallMethodOpts{};
            icallMethodOpts.tier = Sx::Hook::HookTier::ICall;
            auto hMethodICall = Sx::Hook::SmartRouter::HookMethod<int32_t(Il2CppObject*, int32_t, const MethodInfo*)>(
                mTakeDmg2, &SmartVTableTakeDamageCb, &vCtx2, icallMethodOpts);
            Sx::Hook::SmartHookOptions vtableMethodOpts{};
            vtableMethodOpts.tier = Sx::Hook::HookTier::VTable;
            auto hMethodVTable = Sx::Hook::SmartRouter::HookMethod<int32_t(Il2CppObject*, int32_t, const MethodInfo*)>(
                mTakeDmg2, &SmartVTableTakeDamageCb, &vCtx2, vtableMethodOpts);
            SX_CHECK(hMethodICall.IsActive() && hMethodVTable.IsActive());
            const Sx::Hook::TierBudget bSplit = Sx::Hook::SmartRouter::GetBudget();
            SX_CHECK(bSplit.activeICall == 1u && bSplit.activeVTable == 1u && bSplit.hubTargets == 2u);
            hMethodVTable.Reset();
            hMethodICall.Reset();
        }

        Sx::Shutdown();
        SX_CHECK(!Sx::IsInitialized());

        // 19b. Standalone ICallHook::CallOriginal in Mode::NativeHook (il2cpp_add_internal_call absent!)
        Sx::InitOptions nativeICallOpts = opts;
        nativeICallOpts.customExportResolver = [](std::string_view sym) -> void* {
            if (sym == "il2cpp_resolve_icall") {
                return reinterpret_cast<void*>(&MockResolveICallExport);
            }
            return nullptr;
        };
        SX_CHECK(Sx::Init(nativeICallOpts) == Sx::InitResult::Ok);
        SX_CHECK(Sx::GetExports().il2cpp_add_internal_call == nullptr);

        g_testICallHookCalls.store(0, std::memory_order_relaxed);
        SX_CHECK(g_testICallHook.Install("Game.Test::CustomICall",
                                         reinterpret_cast<void*>(&DetourCustomICallHook)));
        SX_CHECK(g_testICallHook.ActiveTier() == Sx::Hook::HookTier::Inline);
        SX_CHECK(MockCustomICallFn(5) == 122 && g_testICallHookCalls.load() == 1);
        g_testICallHook.Restore();
        SX_CHECK(MockCustomICallFn(5) == 22);

        Sx::Shutdown();
        SX_CHECK(!Sx::IsInitialized());
        g_mockICallTable.clear();
    }
#endif

    std::cout << "\n=== Test Summary (" << requestedProfile << "): "
              << g_passed << " passed, " << g_failed << " failed ===\n";
    return g_failed == 0 ? 0 : 1;
}
