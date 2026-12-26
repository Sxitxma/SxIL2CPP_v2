// =============================================================================
// MockGameAssembly.cpp — Portable Multi-ABI Mock IL2CPP Runtime (Win/Linux/macOS)
// =============================================================================
// Exports all required and optional il2cpp_* symbols for SxIL2CPP_v2 tests:
//   - mscorlib.dll, UnityEngine.CoreModule.dll, Assembly-CSharp.dll
//   - Classes, nested classes, enums, interfaces, obfuscated UTF-8 names
//   - Fields (instance, static, literal), Methods (native + runtime_invoke),
//     Properties, Events, VTable slots
//   - Strings, Arrays, List<T>, Dictionary<K,V>, Nullable<T>, Boxing/Unboxing,
//     GC handles, GC write-barrier & disable/enable spies, Heap enumeration
//     with raw BoehmGC junk blocks, Stack walk, Threads
//
// Supported SX_MOCK_PROFILE environment variable values:
//   - "default" / "unity2022_corefx" : Unity 2022+ CoreFX ABI (default)
//   - "unity2019_mono"               : Unity 2019 Mono ABI (4-word MethodInfo,
//                                      static dummyThis, Mono Nullable & Dict)
//   - "unity6_obfuscated"            : Unity 6 CoreFX ABI (96B MethodInfo slab);
//                                      when compiled with -DSX_MOCK_OBFUSCATED_EXPORTS=1,
//                                      exports ONLY game_il2cpp_*_wasting_your_life!
// =============================================================================

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #define IL2CPP_EXPORT extern "C" __declspec(dllexport)
#else
    #include <pthread.h>
    #include <unistd.h>
    #define IL2CPP_EXPORT extern "C" __attribute__((visibility("default")))
#endif

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(SX_MOCK_OBFUSCATED_EXPORTS) && SX_MOCK_OBFUSCATED_EXPORTS
    #define SX_API_FN(name) game_##name##_wasting_your_life
#else
    #define SX_API_FN(name) name
#endif

namespace {

// -----------------------------------------------------------------------------
// Pointer-Width-Agnostic ABI Constants (32-bit & 64-bit clean)
// -----------------------------------------------------------------------------
constexpr size_t kPtrSize = sizeof(void*);
constexpr size_t kObjHdr  = 2u * kPtrSize; // 16 on 64-bit, 8 on 32-bit
constexpr size_t kArrHdr  = 4u * kPtrSize; // 32 on 64-bit, 16 on 32-bit

constexpr size_t AlignUpConst(size_t value, size_t align) noexcept {
    return (value + align - 1u) & ~(align - 1u);
}

// List<T> layout offsets
constexpr size_t kListItemsOff   = kObjHdr;
constexpr size_t kListSizeOff    = kObjHdr + kPtrSize;
constexpr size_t kListVersionOff = kObjHdr + kPtrSize + 4u;
constexpr size_t kListInstSize   = AlignUpConst(kListVersionOff + 4u, kPtrSize);

// Dictionary<K, V> layout offsets
constexpr size_t kDictBucketsOff   = kObjHdr;
constexpr size_t kDictEntriesOff   = kObjHdr + kPtrSize;
constexpr size_t kDictCountOff     = kObjHdr + 2u * kPtrSize;
constexpr size_t kDictFreeCountOff = kObjHdr + 2u * kPtrSize + 4u;
constexpr size_t kDictVersionOff   = kObjHdr + 2u * kPtrSize + 8u;
constexpr size_t kDictInstSize     = AlignUpConst(kDictVersionOff + 4u, kPtrSize);

// UnityEngine.Object layout offset
constexpr size_t kUnityCachedPtrOff = kObjHdr;

// Game.Player layout offsets (matches 64-bit: 24, 28, 32, 40, 44, 48, 56, size=64)
constexpr size_t kPlayerHealthOff  = kObjHdr + kPtrSize;
constexpr size_t kPlayerSpeedOff   = kPlayerHealthOff + 4u;
constexpr size_t kPlayerNameOff    = AlignUpConst(kPlayerSpeedOff + 4u, kPtrSize);
constexpr size_t kPlayerResOff     = kPlayerNameOff + kPtrSize;
constexpr size_t kPlayerObfOff     = kPlayerResOff + 4u;
constexpr size_t kPlayerOwnerGoOff = AlignUpConst(kPlayerObfOff + 4u, kPtrSize);
constexpr size_t kPlayerAllyOff    = kPlayerOwnerGoOff + kPtrSize;
constexpr size_t kPlayerInstSize   = kPlayerAllyOff + kPtrSize;
constexpr size_t kBossPhaseOff     = kPlayerInstSize;
constexpr size_t kBossInstSize     = kBossPhaseOff + 8u;

// -----------------------------------------------------------------------------
// Portable Environment & Thread Helpers
// -----------------------------------------------------------------------------
static std::string ReadEnvString(const char* name) {
    if (!name) return {};
#if defined(_WIN32)
    char buf[256]{};
    DWORD n = ::GetEnvironmentVariableA(name, buf, static_cast<DWORD>(sizeof(buf)));
    if (n == 0 || n >= sizeof(buf)) return {};
    return std::string(buf, static_cast<size_t>(n));
#else
    const char* val = std::getenv(name);
    return val ? std::string(val) : std::string{};
#endif
}

static uint64_t GetPortableThreadId() noexcept {
#if defined(_WIN32)
    return static_cast<uint64_t>(::GetCurrentThreadId());
#else
    const pthread_t selfThread = pthread_self();
    uint64_t tidVal = 0;
    std::memcpy(&tidVal, &selfThread, (std::min)(sizeof(tidVal), sizeof(selfThread)));
    return tidVal;
#endif
}

// -----------------------------------------------------------------------------
// Portable UTF-8 <-> UTF-16 Converters (handles BMP + 4-byte surrogate pairs)
// -----------------------------------------------------------------------------
using Il2CppChar          = char16_t;
using Il2CppArraySize     = uintptr_t;
using Il2CppGCHandle      = uintptr_t;
using Il2CppMethodPointer = void (*)();

static std::vector<Il2CppChar> Utf8ToUtf16(const char* utf8, size_t byteLen) {
    std::vector<Il2CppChar> out;
    if (!utf8 || byteLen == 0) return out;
    out.reserve(byteLen);

    size_t i = 0;
    while (i < byteLen) {
        const uint8_t b0 = static_cast<uint8_t>(utf8[i]);
        uint32_t cp = 0xFFFDu;

        if (b0 < 0x80u) {
            cp = b0;
            i += 1;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < byteLen) {
            const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
            cp = ((static_cast<uint32_t>(b0 & 0x1Fu) << 6) |
                  static_cast<uint32_t>(b1 & 0x3Fu));
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < byteLen) {
            const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(utf8[i + 2]);
            cp = ((static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                  (static_cast<uint32_t>(b1 & 0x3Fu) << 6) |
                  static_cast<uint32_t>(b2 & 0x3Fu));
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < byteLen) {
            const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(utf8[i + 2]);
            const uint8_t b3 = static_cast<uint8_t>(utf8[i + 3]);
            cp = ((static_cast<uint32_t>(b0 & 0x07u) << 18) |
                  (static_cast<uint32_t>(b1 & 0x3Fu) << 12) |
                  (static_cast<uint32_t>(b2 & 0x3Fu) << 6) |
                  static_cast<uint32_t>(b3 & 0x3Fu));
            i += 4;
        } else {
            i += 1;
        }

        if (cp <= 0xFFFFu) {
            out.push_back(static_cast<Il2CppChar>(cp));
        } else if (cp <= 0x10FFFFu) {
            cp -= 0x10000u;
            out.push_back(static_cast<Il2CppChar>(0xD800u + (cp >> 10)));
            out.push_back(static_cast<Il2CppChar>(0xDC00u + (cp & 0x3FFu)));
        } else {
            out.push_back(static_cast<Il2CppChar>(0xFFFDu));
        }
    }
    return out;
}

static std::string Utf16ToUtf8(const Il2CppChar* chars, int32_t len) {
    std::string out;
    if (!chars || len <= 0) return out;
    out.reserve(static_cast<size_t>(len));

    for (int32_t i = 0; i < len; ++i) {
        uint32_t cp = static_cast<uint32_t>(chars[i]);
        if (cp >= 0xD800u && cp <= 0xDBFFu && i + 1 < len) {
            const uint32_t lo = static_cast<uint32_t>(chars[i + 1]);
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                ++i;
            }
        }
        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return out;
}

// -----------------------------------------------------------------------------
// Mock Profile Selection
// -----------------------------------------------------------------------------
enum class MockProfileKind : uint8_t {
    Default = 0,
    Unity2022CoreFX,
    Unity2019Mono,
    Unity6Obfuscated,
};

struct MockProfileConfig {
    MockProfileKind kind                    = MockProfileKind::Default;
    std::string     name                    = "default";
    bool            isPre2021MethodInfo     = false; // true => 4-word MethodInfo + static dummyThis
    bool            isMonoNullableLayout    = false; // true => value@+0, hasValue@+4
    bool            isMonoDictionaryNames   = false; // true => buckets/entries/count without '_'
    bool            useContiguousUnity6Slab = false; // true => 96B (x64) / 48B (x86) MethodInfo slab
    bool            use64BitGcHandle        = false; // true => Unity 6000.3+ 64-bit void* GCHandle
};

static MockProfileConfig DetectProfile() {
    MockProfileConfig cfg{};
    const std::string env = ReadEnvString("SX_MOCK_PROFILE");
    if (env == "unity2019_mono") {
        cfg.kind                    = MockProfileKind::Unity2019Mono;
        cfg.name                    = "unity2019_mono";
        cfg.isPre2021MethodInfo     = true;
        cfg.isMonoNullableLayout    = true;
        cfg.isMonoDictionaryNames   = true;
        cfg.useContiguousUnity6Slab = false;
        cfg.use64BitGcHandle        = false;
    } else if (env == "unity6_obfuscated") {
        cfg.kind                    = MockProfileKind::Unity6Obfuscated;
        cfg.name                    = "unity6_obfuscated";
        cfg.isPre2021MethodInfo     = false;
        cfg.isMonoNullableLayout    = false;
        cfg.isMonoDictionaryNames   = false;
        cfg.useContiguousUnity6Slab = true;
        cfg.use64BitGcHandle        = (sizeof(void*) == 8u);
    } else if (env == "unity2022_corefx") {
        cfg.kind                    = MockProfileKind::Unity2022CoreFX;
        cfg.name                    = "unity2022_corefx";
    } else {
        cfg.kind                    = MockProfileKind::Default;
        cfg.name                    = "default";
    }
    return cfg;
}

// -----------------------------------------------------------------------------
// Forward declarations & ABI-compatible mock structs
// -----------------------------------------------------------------------------
struct MockDomain;
struct MockAssembly;
struct MockImage;
struct MockClass;
struct MockType;
struct MockField;
struct MockMethod;
struct MockMethodMeta;
struct MockProperty;
struct MockEvent;
struct MockObject;
struct MockString;
struct MockArray;
struct MockThread;
struct MockException;

// ECMA-335 TypeEnum values
enum : uint8_t {
    kTypeEnd        = 0x00,
    kTypeVoid       = 0x01,
    kTypeBoolean    = 0x02,
    kTypeChar       = 0x03,
    kTypeI1         = 0x04,
    kTypeU1         = 0x05,
    kTypeI2         = 0x06,
    kTypeU2         = 0x07,
    kTypeI4         = 0x08,
    kTypeU4         = 0x09,
    kTypeI8         = 0x0A,
    kTypeU8         = 0x0B,
    kTypeR4         = 0x0C,
    kTypeR8         = 0x0D,
    kTypeString     = 0x0E,
    kTypePtr        = 0x0F,
    kTypeValueType  = 0x11,
    kTypeClass      = 0x12,
    kTypeArray      = 0x14,
    kTypeGenericInst= 0x15,
    kTypeI          = 0x18,
    kTypeU          = 0x19,
    kTypeObject     = 0x1C,
    kTypeSzArray    = 0x1D,
};

// ECMA-335 FieldAttributes
enum : int {
    kFieldPrivate     = 0x0001,
    kFieldPublic      = 0x0006,
    kFieldStatic      = 0x0010,
    kFieldLiteral     = 0x0040,
    kFieldHasFieldRVA = 0x0100,
};

// ECMA-335 MethodAttributes
enum : uint32_t {
    kMethodPublic   = 0x0006,
    kMethodStatic   = 0x0010,
    kMethodVirtual  = 0x0040,
};

// ECMA-335 TypeAttributes
enum : int {
    kTypeAttrPublic     = 0x00000001,
    kTypeAttrNestedPub  = 0x00000002,
    kTypeAttrInterface  = 0x00000020,
    kTypeAttrAbstract   = 0x00000080,
    kTypeAttrSealed     = 0x00000100,
};

// Matches DumperEngine::TypeView
struct MockType {
    const void* data = nullptr;
    uint32_t    bits = 0;

    // Extra metadata after the stable TypeView prefix
    std::string fullName;
    MockClass*  klass = nullptr;
    bool        isByRef = false;
    bool        isStatic = false;
    bool        isPointer = false;
    uint8_t     kind = 0;
};

static uint32_t MakeTypeBits(uint8_t kind, uint16_t attrs = 0, bool byref = false, bool valuetype = false) {
    uint32_t b = static_cast<uint32_t>(attrs);
    b |= (static_cast<uint32_t>(kind) << 16);
    if (byref) b |= (1u << 29);
    if (valuetype) b |= (1u << 31);
    return b;
}

struct MockVirtualInvokeData {
    void*             methodPtr = nullptr;
    const MockMethod* method = nullptr;
};

struct MockMethodMeta {
    const char*     name = nullptr;
    MockClass*      declaringType = nullptr;
    const MockType* returnType = nullptr;
    uint32_t        token = 0x06000001;
    uint32_t        flags = 0;
    bool            isGeneric = false;
    bool            isInflated = false;
    bool            isInstance = true;
    std::vector<const MockType*> paramTypes;
    std::vector<std::string>     paramNames;

    using InvokeHandler = MockObject* (*)(const MockMethod*, void*, void**, MockException**);
    InvokeHandler handler = nullptr;
};

// Pure fixed-size MethodInfo ABI block:
//   - 64-bit: 96 bytes (matches Unity 6 slab stride; words[0..4] cover both pre-2021 & 2021+ headers)
//   - 32-bit: 48 bytes (words[0..4] cover both pre-2021 & 2021+ headers)
// words[7] stores MockMethodMeta* (never inspected by RuntimeLayout / VTableHook / Method / Dumper).
struct MockMethod {
    void*    words[8]{};
    uint32_t token = 0x06000001;
    uint32_t flags = 0;
    uint8_t  pad[(sizeof(void*) == 8) ? 24 : 8]{};

    MockMethodMeta* Meta() const noexcept {
        return static_cast<MockMethodMeta*>(words[7]);
    }
    void* MethodPointer() const noexcept {
        return words[0];
    }
};
static_assert(offsetof(MockMethod, words) == 0);
static_assert(sizeof(MockMethod) == ((sizeof(void*) == 8) ? 96u : 48u));

struct MockField {
    const char*     name = nullptr;
    const MockType* type = nullptr;
    MockClass*      parent = nullptr;
    size_t          offset = 0;
    int             flags = 0;
    int64_t         literalValue = 0;
    uint8_t         staticStorage[64]{};
};

struct MockProperty {
    const char*       name = nullptr;
    MockClass*        parent = nullptr;
    const MockMethod* getter = nullptr;
    const MockMethod* setter = nullptr;
    uint32_t          flags = 0;
};

// Matches EventView ABI exactly
struct MockEvent {
    const char*       name = nullptr;
    const MockType*   type = nullptr;
    MockClass*        parent = nullptr;
    const MockMethod* add = nullptr;
    const MockMethod* remove = nullptr;
    const MockMethod* raise = nullptr;
    uint32_t          token = 0x14000001;
};
static_assert(offsetof(MockEvent, add) == 3 * sizeof(void*));

// Matches VTableHook probe (vtable[0] at 16 * sizeof(void*): 0x80 on 64-bit, 0x40 on 32-bit)
struct MockClass {
    uint8_t               pad0[16 * sizeof(void*)]{};
    MockVirtualInvokeData vtable[8]{};

    // Mock metadata after vtable
    const MockImage* image = nullptr;
    std::string      name;
    std::string      ns;
    MockClass*       parent = nullptr;
    MockClass*       declaringType = nullptr;
    MockClass*       elementClass = nullptr;
    MockType         thisType{};
    const MockType*  enumBaseType = nullptr;
    int              flags = kTypeAttrPublic;
    uint32_t         typeToken = 0x02000001;
    int32_t          instanceSize = static_cast<int32_t>(kPlayerInstSize);
    int32_t          valueSize = 4;
    int              arrayElementSize = static_cast<int>(kPtrSize);
    int              rank = 0;
    bool             isValueType = false;
    bool             isEnum = false;
    bool             isInterface = false;
    bool             isAbstract = false;
    bool             isGeneric = false;
    bool             isInflated = false;
    bool             isBlittable = false;
    bool             hasReferences = false;
    uint8_t          staticData[128]{};

    std::vector<MockField*>    fields;
    std::vector<MockMethod*>   methods;
    std::vector<MockProperty*> properties;
    std::vector<MockEvent*>    events;
    std::vector<MockClass*>    nestedTypes;
    std::vector<MockClass*>    interfaces;

    // Generic inflation metadata (for mock List<T> / Dictionary<K,V>)
    MockClass*              genericDef = nullptr;
    std::vector<MockClass*> genericArgs;
    MockClass*              dictEntryClass = nullptr;
    size_t                  dictKeyOffset = 0;
    size_t                  dictValOffset = 0;
    size_t                  dictEntrySize = 0;
};
static_assert(offsetof(MockClass, vtable) == 16 * sizeof(void*));

struct MockImage {
    std::string             name;
    std::string             filename;
    const MockAssembly*     assembly = nullptr;
    std::vector<MockClass*> classes;
};

struct MockAssembly {
    MockImage* image = nullptr;
};

struct MockDomain {
    std::vector<const MockAssembly*> assemblies;
};

struct MockObject {
    MockClass* klass = nullptr;
    void*      monitor = nullptr;
};
static_assert(sizeof(MockObject) == kObjHdr);

struct MockString {
    MockClass* klass = nullptr;
    void*      monitor = nullptr;
    int32_t    length = 0;
    Il2CppChar chars[1]{};
};

struct MockArray {
    MockClass*      klass = nullptr;
    void*           monitor = nullptr;
    void*           bounds = nullptr;
    Il2CppArraySize maxLength = 0;
    // Elements follow at offset kArrHdr
};
static_assert(sizeof(MockArray) == kArrHdr);

struct MockThread {
    uint64_t tid = 0;
};

struct MockException {
    MockClass*  klass = nullptr;
    void*       monitor = nullptr;
    std::string message;
};

// -----------------------------------------------------------------------------
// Global Mock Runtime State
// -----------------------------------------------------------------------------
struct MockRuntime {
    std::mutex        mutex;
    bool              initialized = false;
    MockProfileConfig profile{};

    MockDomain domain{};

    MockImage    imgCorlib{};
    MockImage    imgUnity{};
    MockImage    imgGame{};
    MockAssembly asmCorlib{};
    MockAssembly asmUnity{};
    MockAssembly asmGame{};

    // Contiguous 4-slot slab for System.Object virtual methods (used in unity6_obfuscated profile)
    MockMethod objectMethodSlab[4]{};

    std::vector<MockClass*>      ownedClasses;
    std::vector<MockField*>      ownedFields;
    std::vector<MockMethod*>     ownedMethods;
    std::vector<MockMethodMeta*> ownedMethodMetas;
    std::vector<MockProperty*>   ownedProperties;
    std::vector<MockEvent*>      ownedEvents;
    std::vector<MockType*>       ownedTypes;
    std::vector<MockObject*>     heapObjects;

    std::unordered_map<MockClass*, MockClass*>   arrayClassCache;
    std::unordered_map<std::string, MockString*> internPool;
    std::unordered_map<std::string, MockClass*>  inflatedClassCache;

    // GC handle table (1-based)
    struct HandleEntry {
        MockObject* target = nullptr;
        bool        weak = false;
        bool        alive = false;
    };
    std::vector<HandleEntry> gcHandles;

    // Well-known classes
    MockClass* clsObject = nullptr;
    MockClass* clsValueType = nullptr;
    MockClass* clsEnum = nullptr;
    MockClass* clsVoid = nullptr;
    MockClass* clsBoolean = nullptr;
    MockClass* clsChar = nullptr;
    MockClass* clsSByte = nullptr;
    MockClass* clsByte = nullptr;
    MockClass* clsInt16 = nullptr;
    MockClass* clsUInt16 = nullptr;
    MockClass* clsInt32 = nullptr;
    MockClass* clsUInt32 = nullptr;
    MockClass* clsInt64 = nullptr;
    MockClass* clsUInt64 = nullptr;
    MockClass* clsSingle = nullptr;
    MockClass* clsDouble = nullptr;
    MockClass* clsIntPtr = nullptr;
    MockClass* clsUIntPtr = nullptr;
    MockClass* clsTimeSpan = nullptr;
    MockClass* clsString = nullptr;
    MockClass* clsType = nullptr;
    MockClass* clsArray = nullptr;
    MockClass* clsException = nullptr;
    MockClass* clsDelegate = nullptr;
    MockClass* clsMulticastDelegate = nullptr;
    MockClass* clsNullable = nullptr;
    MockField* fNullableHasValue = nullptr;
    MockField* fNullableValue = nullptr;
    MockClass* clsList = nullptr;
    MockClass* clsDictionary = nullptr;
    MockClass* clsHashSet = nullptr;
    MockClass* clsQueue = nullptr;
    MockClass* clsStack = nullptr;
    std::unordered_map<MockObject*, std::vector<std::vector<uint8_t>>> collectionStorage;

    MockClass* clsUnityObject = nullptr;
    MockClass* clsGameObject = nullptr;
    MockClass* clsComponent = nullptr;
    MockClass* clsTransform = nullptr;
    MockClass* clsBehaviour = nullptr;
    MockClass* clsMonoBehaviour = nullptr;
    MockClass* clsVector2 = nullptr;
    MockClass* clsVector3 = nullptr;
    MockClass* clsColor32 = nullptr;
    MockClass* clsCollider = nullptr;
    MockClass* clsRaycastHit = nullptr;
    MockClass* clsPhysics = nullptr;
    MockClass* clsRaycastHit2D = nullptr;
    MockClass* clsPhysics2D = nullptr;
    MockMethod* mRaycastHitGetCol = nullptr;
    MockMethod* mRaycastHit2DGetCol = nullptr;
    MockObject* mockColliderObj = nullptr;
    MockClass* clsApplication = nullptr;
    MockClass* clsScene = nullptr;
    MockClass* clsSceneManager = nullptr;

    // Minimal Unity hierarchy state for Unity::Engine integration tests
    std::unordered_map<MockObject*, std::string>              unityNames;
    std::unordered_map<MockObject*, bool>                     behaviourEnabled;
    std::unordered_map<MockObject*, MockObject*>              goToTransform;
    std::unordered_map<MockObject*, MockObject*>              transformToGo;
    std::unordered_map<MockObject*, MockObject*>              transformParent;
    std::unordered_map<MockObject*, std::vector<MockObject*>> transformChildren;
    std::unordered_map<MockObject*, bool>                     goActiveSelf;
    std::vector<MockObject*>                                  sceneRoots;
    std::vector<MockObject*>                                  allGameObjects;

    MockClass* clsDamageType = nullptr;
    MockClass* clsIDamageable = nullptr;
    MockClass* clsPlayer = nullptr;
    MockClass* clsBossPlayer = nullptr;
    MockClass* clsPlayerStats = nullptr;
    MockClass* clsObfClass = nullptr;
    MockClass* clsLargeBuffer = nullptr;
    MockClass* clsExactPageBuffer = nullptr;
    MockClass* clsStaticInspectProbe = nullptr;
    MockClass* clsPhase2bProbe = nullptr;
    MockClass* clsPhase2bDerivedInherited = nullptr;
    MockClass* clsPhase2bDerivedOverride = nullptr;

    // Exact Unity il2cpp_heap_chunk ABI + 4 KB BoehmGC hblk simulation
    struct MockHeapChunk {
        void*    start = nullptr;
        uint32_t size  = 0u;
    };

    struct alignas(4096) MockHblk {
        uint8_t bytes[4096]{};
    };

    struct MockSmallHblk {
        MockHblk* page     = nullptr;
        uint32_t  slotSize = 0u;
        uint32_t  nextSlot = 0u;
    };

    struct MockLargeHblk {
        void*    start     = nullptr;
        uint32_t usedSize  = 0u;
        uint32_t totalSize = 0u;
    };

    std::vector<MockSmallHblk> smallHblks;
    std::vector<MockLargeHblk> largeHblks;
    MockHblk*                  trapSmallHblk           = nullptr;
    MockHblk*                  trapFreeHblk            = nullptr;
    void*                      contiguous8kPair        = nullptr; // [0..4096): FREE hblk w/ stale LargeBuffer; [4096..8192): live ExactPageBuffer
    MockObject*                largeBufferObj          = nullptr;
    MockObject*                exactPageBufferObj      = nullptr;
    MockObject*                contiguousExactPageObj  = nullptr;
    MockObject*                contiguousFreeLargeGhost = nullptr;
    void*                      interiorTrapPtr         = nullptr;
    void*                      invalidMonitorTrapPtr   = nullptr;
    void*                      freeHblkGhostPtr        = nullptr;
    uint64_t                   dummyMonitorData[4]{};

    // Track event / GC / overload spies for runtime verification
    int              eventSubscribeCount = 0;
    int              eventUnsubscribeCount = 0;
    std::atomic<int> gcWriteBarrierCount{0};
    std::atomic<int> gcDisableCount{0};
    std::atomic<int> gcEnableCount{0};
    std::atomic<int> gcDisableDepth{0};
    std::atomic<int> gcStopWorldCount{0};
    std::atomic<int> gcStartWorldCount{0};
    std::atomic<int> gcWorldStopped{0};
    std::atomic<int> gcHeapWalkWithoutStopWorld{0};
    std::atomic<int> gcHeapWalkWithoutDisable{0};
    std::atomic<int> gcGcHandleForeachWhileStopped{0};
    std::atomic<int> gcWeakTrackResurrectionCalls{0};
    std::atomic<bool> inClassForEach{false};
    std::atomic<int> reentrantClassForEachCalls{0};
    std::atomic<bool> forceEmptyHeapWalk{false};
    std::atomic<int> wrongCtorCallCount{0};
    std::atomic<int> staticValueNullSetAttempts{0};

    // Raw non-object BoehmGC junk blocks (GC_malloc_atomic) for ObjectScanner safety testing
    uintptr_t gcJunkBadPtr[8]{};
    uintptr_t gcJunkLowPtr[8]{};
    uint8_t   gcJunkAscii[64]{};
};

static uint8_t* AllocFromMockHeapLocked(MockRuntime& rt, size_t sz) {
    constexpr size_t kHblkBytes = 4096u;
    constexpr size_t kMaxSmall  = 2048u;
    if (sz < kObjHdr) sz = kObjHdr;

    if (sz <= kMaxSmall) {
        const uint32_t slotSize = static_cast<uint32_t>(AlignUpConst(sz, 2u * kPtrSize));
        for (auto& blk : rt.smallHblks) {
            if (blk.slotSize == slotSize &&
                static_cast<size_t>(blk.nextSlot + 1u) * static_cast<size_t>(slotSize) <= kHblkBytes) {
                uint8_t* ptr = blk.page->bytes + static_cast<size_t>(blk.nextSlot) * static_cast<size_t>(slotSize);
                ++blk.nextSlot;
                return ptr;
            }
        }
        auto* page = new MockRuntime::MockHblk{};
        rt.smallHblks.push_back({page, slotSize, 1u});
        return page->bytes;
    }

    const size_t totalBytes = AlignUpConst(sz, kHblkBytes);
    void* mem = ::operator new(totalBytes, std::align_val_t{kHblkBytes});
    std::memset(mem, 0, totalBytes);
    rt.largeHblks.push_back({mem, static_cast<uint32_t>(sz), static_cast<uint32_t>(totalBytes)});
    return static_cast<uint8_t*>(mem);
}

MockRuntime& RT() {
    static MockRuntime rt;
    return rt;
}

thread_local MockThread* tls_attachedThread = nullptr;

// -----------------------------------------------------------------------------
// Mock Native Functions for Methods (can be called directly or hooked!)
// -----------------------------------------------------------------------------
static int32_t Mock_Object_Equals(MockObject* self, MockObject* other, const MockMethod*) {
    return self == other ? 1 : 0;
}

static int32_t Mock_Object_GetHashCode(MockObject* self, const MockMethod*) {
    return static_cast<int32_t>(reinterpret_cast<uintptr_t>(self) & 0x7FFFFFFF);
}

static MockString* Mock_Object_ToString(MockObject*, const MockMethod*);

static void Mock_Object_Finalize(MockObject*, const MockMethod*) {}

static int32_t Mock_Player_TakeDamage(MockObject* self, int32_t amount, const MockMethod*) {
    if (!self) return 0;
    auto* healthPtr = reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(self) + kPlayerHealthOff);
    *healthPtr -= amount;
    return *healthPtr;
}

static int32_t Mock_Player_ComputeBonus_Modern(int32_t baseVal, int32_t mult, const MockMethod*) {
    return baseVal * mult + 10;
}

static int32_t Mock_Player_ComputeBonus_Mono(void* /*dummyThis*/, int32_t baseVal, int32_t mult, const MockMethod*) {
    return baseVal * mult + 10;
}

static MockString* Mock_Player_GetName(MockObject* self, const MockMethod*) {
    if (!self) return nullptr;
    MockString* s = nullptr;
    std::memcpy(&s, reinterpret_cast<uint8_t*>(self) + kPlayerNameOff, sizeof(s));
    return s;
}

static void Mock_Player_SetName(MockObject* self, MockString* val, const MockMethod*) {
    if (!self) return;
    std::memcpy(reinterpret_cast<uint8_t*>(self) + kPlayerNameOff, &val, sizeof(val));
}

static float Mock_Player_ObfMethod(MockObject*, int32_t a, float b, const MockMethod*) {
    return static_cast<float>(a) * b;
}

static void Mock_Player_AddOnDamaged(MockObject*, MockObject*, const MockMethod*) {
    RT().eventSubscribeCount++;
}

static void Mock_Player_RemoveOnDamaged(MockObject*, MockObject*, const MockMethod*) {
    RT().eventUnsubscribeCount++;
}

static void Mock_Player_RaiseOnDamaged(MockObject*, const MockMethod*) {}

static bool Mock_ObfClass_Check(MockObject*, int32_t a, float b, const MockMethod*) {
    return static_cast<float>(a) > b;
}

// Helper to allocate a MockString
static MockString* AllocStringUtf16(const Il2CppChar* chars, int32_t len) {
    if (len < 0) len = 0;
    const size_t totalBytes = offsetof(MockString, chars) + static_cast<size_t>(len + 1) * sizeof(Il2CppChar);
    auto* mem = static_cast<uint8_t*>(std::calloc(1, totalBytes));
    auto* str = reinterpret_cast<MockString*>(mem);
    str->klass = RT().clsString;
    str->length = len;
    if (chars && len > 0) {
        std::memcpy(str->chars, chars, static_cast<size_t>(len) * sizeof(Il2CppChar));
    }
    str->chars[len] = 0;
    {
        std::lock_guard lock(RT().mutex);
        RT().heapObjects.push_back(reinterpret_cast<MockObject*>(str));
    }
    return str;
}

static MockString* AllocStringUtf8(const char* utf8, size_t byteLen) {
    const std::vector<Il2CppChar> u16 = Utf8ToUtf16(utf8, byteLen);
    return AllocStringUtf16(u16.data(), static_cast<int32_t>(u16.size()));
}

static MockObject* BoxValue(MockClass* klass, const void* data, size_t size) {
    const size_t total = kObjHdr + (size > 0 ? size : 8u);
    auto* mem = static_cast<uint8_t*>(std::calloc(1, total));
    auto* obj = reinterpret_cast<MockObject*>(mem);
    obj->klass = klass;
    if (data && size > 0) {
        std::memcpy(mem + kObjHdr, data, size);
    }
    {
        std::lock_guard lock(RT().mutex);
        RT().heapObjects.push_back(obj);
    }
    return obj;
}

static MockString* Mock_Object_ToString(MockObject* self, const MockMethod*) {
    if (!self || !self->klass) return AllocStringUtf8("System.Object", 13);
    std::string full = self->klass->ns.empty()
                           ? self->klass->name
                           : (self->klass->ns + "." + self->klass->name);
    return AllocStringUtf8(full.c_str(), full.size());
}

// Runtime invoke handlers
static MockObject* Invoke_TakeDamage(const MockMethod* m, void* obj, void** params, MockException**) {
    int32_t amount = params && params[0] ? *reinterpret_cast<int32_t*>(params[0]) : 0;
    auto fn = reinterpret_cast<int32_t (*)(MockObject*, int32_t, const MockMethod*)>(m->MethodPointer());
    int32_t res = fn(reinterpret_cast<MockObject*>(obj), amount, m);
    return BoxValue(RT().clsInt32, &res, sizeof(res));
}

static MockObject* Invoke_ComputeBonus(const MockMethod* m, void*, void** params, MockException**) {
    int32_t a = params && params[0] ? *reinterpret_cast<int32_t*>(params[0]) : 0;
    int32_t b = params && params[1] ? *reinterpret_cast<int32_t*>(params[1]) : 0;
    int32_t res = 0;
    if (RT().profile.isPre2021MethodInfo) {
        auto fn = reinterpret_cast<int32_t (*)(void*, int32_t, int32_t, const MockMethod*)>(m->MethodPointer());
        res = fn(nullptr, a, b, m);
    } else {
        auto fn = reinterpret_cast<int32_t (*)(int32_t, int32_t, const MockMethod*)>(m->MethodPointer());
        res = fn(a, b, m);
    }
    return BoxValue(RT().clsInt32, &res, sizeof(res));
}

static MockObject* Invoke_GetName(const MockMethod* m, void* obj, void**, MockException**) {
    auto fn = reinterpret_cast<MockString* (*)(MockObject*, const MockMethod*)>(m->MethodPointer());
    return reinterpret_cast<MockObject*>(fn(reinterpret_cast<MockObject*>(obj), m));
}

static MockObject* Invoke_SetName(const MockMethod* m, void* obj, void** params, MockException**) {
    auto fn = reinterpret_cast<void (*)(MockObject*, MockString*, const MockMethod*)>(m->MethodPointer());
    MockString* val = params ? reinterpret_cast<MockString*>(params[0]) : nullptr;
    fn(reinterpret_cast<MockObject*>(obj), val, m);
    return nullptr;
}

static MockObject* Invoke_ObfMethod(const MockMethod* m, void* obj, void** params, MockException**) {
    int32_t a = params && params[0] ? *reinterpret_cast<int32_t*>(params[0]) : 0;
    float   b = params && params[1] ? *reinterpret_cast<float*>(params[1]) : 0.0f;
    auto fn = reinterpret_cast<float (*)(MockObject*, int32_t, float, const MockMethod*)>(m->MethodPointer());
    float res = fn(reinterpret_cast<MockObject*>(obj), a, b, m);
    return BoxValue(RT().clsSingle, &res, sizeof(res));
}

static MockObject* Invoke_AddOnDamaged(const MockMethod* m, void* obj, void** params, MockException**) {
    auto fn = reinterpret_cast<void (*)(MockObject*, MockObject*, const MockMethod*)>(m->MethodPointer());
    fn(reinterpret_cast<MockObject*>(obj), params ? reinterpret_cast<MockObject*>(params[0]) : nullptr, m);
    return nullptr;
}

static MockObject* Invoke_RemoveOnDamaged(const MockMethod* m, void* obj, void** params, MockException**) {
    auto fn = reinterpret_cast<void (*)(MockObject*, MockObject*, const MockMethod*)>(m->MethodPointer());
    fn(reinterpret_cast<MockObject*>(obj), params ? reinterpret_cast<MockObject*>(params[0]) : nullptr, m);
    return nullptr;
}

static MockObject* Invoke_AppVersion(const MockMethod*, void*, void**, MockException**) {
    return reinterpret_cast<MockObject*>(AllocStringUtf8("2.0.0-mock", 10));
}

// -----------------------------------------------------------------------------
// Mock UnityEngine Helpers (Object, Component, Behaviour, Transform, GameObject, Scene)
// -----------------------------------------------------------------------------
struct MockScene {
    int32_t handle = 0;
};
static_assert(sizeof(MockScene) == sizeof(int32_t));

static MockArray* AllocArray(MockClass* elementTypeInfo, Il2CppArraySize length);

static MockString* Mock_UnityObject_GetName(MockObject* self, const MockMethod*) {
    if (!self) return AllocStringUtf8("", 0);
    std::string nm;
    {
        std::lock_guard lock(RT().mutex);
        auto it = RT().unityNames.find(self);
        if (it != RT().unityNames.end()) nm = it->second;
    }
    return AllocStringUtf8(nm.c_str(), nm.size());
}

static MockObject* Invoke_UnityObject_GetName(const MockMethod* m, void* obj, void**, MockException**) {
    return reinterpret_cast<MockObject*>(Mock_UnityObject_GetName(reinterpret_cast<MockObject*>(obj), m));
}

static MockObject* Mock_Component_GetGameObject(MockObject* self, const MockMethod*) {
    if (!self) return nullptr;
    std::lock_guard lock(RT().mutex);
    auto it = RT().transformToGo.find(self);
    return (it != RT().transformToGo.end()) ? it->second : nullptr;
}

static MockObject* Invoke_Component_GetGameObject(const MockMethod* m, void* obj, void**, MockException**) {
    return Mock_Component_GetGameObject(reinterpret_cast<MockObject*>(obj), m);
}

static MockObject* Mock_GameObject_GetTransform(MockObject* self, const MockMethod*) {
    if (!self) return nullptr;
    std::lock_guard lock(RT().mutex);
    auto it = RT().goToTransform.find(self);
    return (it != RT().goToTransform.end()) ? it->second : nullptr;
}

static MockObject* Invoke_GameObject_GetTransform(const MockMethod* m, void* obj, void**, MockException**) {
    return Mock_GameObject_GetTransform(reinterpret_cast<MockObject*>(obj), m);
}

static bool Mock_Behaviour_GetEnabled(MockObject* self, const MockMethod*) {
    if (!self) return false;
    std::lock_guard lock(RT().mutex);
    auto it = RT().behaviourEnabled.find(self);
    return (it != RT().behaviourEnabled.end()) ? it->second : true;
}

static void Mock_Behaviour_SetEnabled(MockObject* self, bool enabled, const MockMethod*) {
    if (!self) return;
    std::lock_guard lock(RT().mutex);
    RT().behaviourEnabled[self] = enabled;
}

static bool Mock_Behaviour_IsActiveAndEnabled(MockObject* self, const MockMethod*) {
    if (!self) return false;
    void* cached = nullptr;
    std::memcpy(&cached, reinterpret_cast<const uint8_t*>(self) + kUnityCachedPtrOff, sizeof(cached));
    if (!cached) return false;
    return Mock_Behaviour_GetEnabled(self, nullptr);
}

static MockObject* Invoke_Behaviour_GetEnabled(const MockMethod* m, void* obj, void**, MockException**) {
    bool v = Mock_Behaviour_GetEnabled(reinterpret_cast<MockObject*>(obj), m);
    return BoxValue(RT().clsBoolean, &v, sizeof(v));
}

static MockObject* Invoke_Behaviour_SetEnabled(const MockMethod* m, void* obj, void** params, MockException**) {
    bool v = (params && params[0]) ? (*reinterpret_cast<uint8_t*>(params[0]) != 0) : false;
    Mock_Behaviour_SetEnabled(reinterpret_cast<MockObject*>(obj), v, m);
    return nullptr;
}

static MockObject* Invoke_Behaviour_IsActiveAndEnabled(const MockMethod* m, void* obj, void**, MockException**) {
    bool v = Mock_Behaviour_IsActiveAndEnabled(reinterpret_cast<MockObject*>(obj), m);
    return BoxValue(RT().clsBoolean, &v, sizeof(v));
}

static MockObject* Mock_Transform_FindPath(MockObject* startTr, const std::string& relPath) {
    if (!startTr || relPath.empty()) return nullptr;
    std::lock_guard lock(RT().mutex);
    MockObject* cur = startTr;
    size_t pos = 0;
    while (cur && pos < relPath.size()) {
        size_t slash = relPath.find('/', pos);
        const std::string seg = (slash == std::string::npos)
                                    ? relPath.substr(pos)
                                    : relPath.substr(pos, slash - pos);
        if (!seg.empty()) {
            MockObject* next = nullptr;
            auto it = RT().transformChildren.find(cur);
            if (it != RT().transformChildren.end()) {
                for (MockObject* child : it->second) {
                    auto nit = RT().unityNames.find(child);
                    if (nit != RT().unityNames.end() && nit->second == seg) {
                        next = child;
                        break;
                    }
                }
            }
            cur = next;
        }
        if (slash == std::string::npos) break;
        pos = slash + 1u;
    }
    return cur;
}

static MockObject* Invoke_Transform_Find(const MockMethod*, void* obj, void** params, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    auto* str  = (params && params[0]) ? reinterpret_cast<MockString*>(params[0]) : nullptr;
    if (!self || !str) return nullptr;
    return Mock_Transform_FindPath(self, Utf16ToUtf8(str->chars, str->length));
}

static MockObject* Mock_Transform_GetParent(MockObject* self, const MockMethod*) {
    if (!self) return nullptr;
    std::lock_guard lock(RT().mutex);
    auto it = RT().transformParent.find(self);
    return (it != RT().transformParent.end()) ? it->second : nullptr;
}

static int32_t Mock_Transform_GetChildCount(MockObject* self, const MockMethod*) {
    if (!self) return 0;
    std::lock_guard lock(RT().mutex);
    auto it = RT().transformChildren.find(self);
    return (it != RT().transformChildren.end()) ? static_cast<int32_t>(it->second.size()) : 0;
}

static MockObject* Mock_Transform_GetChild(MockObject* self, int32_t index, const MockMethod*) {
    if (!self || index < 0) return nullptr;
    std::lock_guard lock(RT().mutex);
    auto it = RT().transformChildren.find(self);
    if (it == RT().transformChildren.end() || static_cast<size_t>(index) >= it->second.size()) return nullptr;
    return it->second[static_cast<size_t>(index)];
}

static MockObject* Invoke_GameObject_Find(const MockMethod*, void*, void** params, MockException**) {
    auto* str = (params && params[0]) ? reinterpret_cast<MockString*>(params[0]) : nullptr;
    if (!str) return nullptr;
    const std::string target = Utf16ToUtf8(str->chars, str->length);
    std::lock_guard lock(RT().mutex);
    for (MockObject* go : RT().allGameObjects) {
        auto ait = RT().goActiveSelf.find(go);
        if (ait == RT().goActiveSelf.end() || !ait->second) continue; // GameObject.Find skips inactive objects
        auto nit = RT().unityNames.find(go);
        if (nit != RT().unityNames.end() && nit->second == target) {
            return go;
        }
    }
    return nullptr;
}

static void* UnboxValueThis(void* boxedObj, const MockClass* expectedCls) noexcept {
    if (!boxedObj) return nullptr;
    auto* obj = static_cast<MockObject*>(boxedObj);
    if (expectedCls && obj->klass != expectedCls) return nullptr;
    return reinterpret_cast<uint8_t*>(obj) + kObjHdr;
}

static bool Mock_Scene_IsValid(void* self, const MockMethod*) {
    return self != nullptr && (*reinterpret_cast<const int32_t*>(self) == 1);
}

static MockString* Mock_Scene_GetName(void* self, const MockMethod*) {
    if (!Mock_Scene_IsValid(self, nullptr)) return AllocStringUtf8("", 0);
    return AllocStringUtf8("MainScene", 9);
}

static MockString* Mock_Scene_GetPath(void* self, const MockMethod*) {
    if (!Mock_Scene_IsValid(self, nullptr)) return AllocStringUtf8("", 0);
    return AllocStringUtf8("Assets/Scenes/MainScene.unity", 29);
}

static int32_t Mock_Scene_GetBuildIndex(void* self, const MockMethod*) {
    return Mock_Scene_IsValid(self, nullptr) ? 0 : -1;
}

static bool Mock_Scene_GetIsLoaded(void* self, const MockMethod*) {
    return Mock_Scene_IsValid(self, nullptr);
}

static int32_t Mock_Scene_GetRootCount(void* self, const MockMethod*) {
    if (!Mock_Scene_IsValid(self, nullptr)) return 0;
    std::lock_guard lock(RT().mutex);
    return static_cast<int32_t>(RT().sceneRoots.size());
}

static MockObject* Invoke_Scene_IsValid(const MockMethod* m, void* obj, void**, MockException**) {
    bool v = Mock_Scene_IsValid(UnboxValueThis(obj, RT().clsScene), m);
    return BoxValue(RT().clsBoolean, &v, sizeof(v));
}

static MockObject* Invoke_Scene_GetName(const MockMethod* m, void* obj, void**, MockException**) {
    return reinterpret_cast<MockObject*>(Mock_Scene_GetName(UnboxValueThis(obj, RT().clsScene), m));
}

static MockObject* Invoke_Scene_GetPath(const MockMethod* m, void* obj, void**, MockException**) {
    return reinterpret_cast<MockObject*>(Mock_Scene_GetPath(UnboxValueThis(obj, RT().clsScene), m));
}

static MockObject* Invoke_Scene_GetBuildIndex(const MockMethod* m, void* obj, void**, MockException**) {
    int32_t v = Mock_Scene_GetBuildIndex(UnboxValueThis(obj, RT().clsScene), m);
    return BoxValue(RT().clsInt32, &v, sizeof(v));
}

static MockObject* Invoke_Scene_GetIsLoaded(const MockMethod* m, void* obj, void**, MockException**) {
    bool v = Mock_Scene_GetIsLoaded(UnboxValueThis(obj, RT().clsScene), m);
    return BoxValue(RT().clsBoolean, &v, sizeof(v));
}

static MockObject* Invoke_Scene_GetRootCount(const MockMethod* m, void* obj, void**, MockException**) {
    int32_t v = Mock_Scene_GetRootCount(UnboxValueThis(obj, RT().clsScene), m);
    return BoxValue(RT().clsInt32, &v, sizeof(v));
}

static MockObject* Invoke_Scene_GetRootGameObjects(const MockMethod*, void* obj, void**, MockException**) {
    void* unboxed = UnboxValueThis(obj, RT().clsScene);
    if (!Mock_Scene_IsValid(unboxed, nullptr)) return nullptr;
    std::vector<MockObject*> roots;
    {
        std::lock_guard lock(RT().mutex);
        roots = RT().sceneRoots;
    }
    MockArray* arr = AllocArray(RT().clsGameObject, static_cast<Il2CppArraySize>(roots.size()));
    auto** elems = reinterpret_cast<MockObject**>(reinterpret_cast<uint8_t*>(arr) + kArrHdr);
    for (size_t i = 0; i < roots.size(); ++i) {
        elems[i] = roots[i];
    }
    return reinterpret_cast<MockObject*>(arr);
}

// Mock RaycastHit (3D) & RaycastHit2D (2D):
// Direct AOT methodPointer receives UNBOXED struct `this*`;
// il2cpp_runtime_invoke receives BOXED `Il2CppObject*` (`static_cast<uint8_t*>(obj) + kObjHdr`).
struct MockRaycastHit {
    float   point[3]{};
    float   normal[3]{};
    float   distance = 0.0f;
    float   uv[2]{};
    int32_t colliderId = 0;
};
static_assert(sizeof(MockRaycastHit) == 40u);

struct MockRaycastHit2D {
    float   point[2]{};
    float   normal[2]{};
    float   distance   = 0.0f;
    float   fraction   = 0.0f;
    int32_t colliderId = 0;
};
static_assert(sizeof(MockRaycastHit2D) == 28u);

static MockObject* Mock_RaycastHit_GetCollider(const void* unboxedSelf, const MockMethod*) {
    if (!unboxedSelf) return nullptr;
    const auto* h = static_cast<const MockRaycastHit*>(unboxedSelf);
    return (h->colliderId == 777) ? RT().mockColliderObj : nullptr;
}

static MockObject* Invoke_RaycastHit_GetCollider(const MockMethod* m, void* boxedObj, void**, MockException**) {
    const void* unboxed = UnboxValueThis(boxedObj, RT().clsRaycastHit);
    return Mock_RaycastHit_GetCollider(unboxed, m);
}

static MockObject* Mock_RaycastHit2D_GetCollider(const void* unboxedSelf, const MockMethod*) {
    if (!unboxedSelf) return nullptr;
    const auto* h = static_cast<const MockRaycastHit2D*>(unboxedSelf);
    return (h->colliderId == 888) ? RT().mockColliderObj : nullptr;
}

static MockObject* Invoke_RaycastHit2D_GetCollider(const MockMethod* m, void* boxedObj, void**, MockException**) {
    const void* unboxed = UnboxValueThis(boxedObj, RT().clsRaycastHit2D);
    return Mock_RaycastHit2D_GetCollider(unboxed, m);
}

static MockObject* Invoke_Physics_Raycast5(const MockMethod*, void*, void** params, MockException**) {
    bool hit = false;
    if (params && params[0] && params[2]) {
        const float* orig = static_cast<const float*>(params[0]);
        auto* outHit = static_cast<MockRaycastHit*>(params[2]);
        *outHit = MockRaycastHit{};
        if (orig[0] >= 50.0f) {
            outHit->point[0]   = 50.0f;
            outHit->point[1]   = 1.0f;
            outHit->point[2]   = 2.0f;
            outHit->normal[0]  = 0.0f;
            outHit->normal[1]  = 1.0f;
            outHit->normal[2]  = 0.0f;
            outHit->distance   = 12.5f;
            outHit->uv[0]      = 0.25f;
            outHit->uv[1]      = 0.75f;
            outHit->colliderId = 777;
            hit = true;
        }
    }
    return BoxValue(RT().clsBoolean, &hit, sizeof(hit));
}

static MockObject* Invoke_Physics2D_Raycast4(const MockMethod*, void*, void** params, MockException**) {
    MockRaycastHit2D outHit{};
    if (params && params[0]) {
        const float* orig = static_cast<const float*>(params[0]);
        if (orig[0] >= 50.0f) {
            outHit.point[0]   = 50.0f;
            outHit.point[1]   = 3.0f;
            outHit.normal[0]  = -1.0f;
            outHit.normal[1]  = 0.0f;
            outHit.distance   = 6.0f;
            outHit.fraction   = 0.5f;
            outHit.colliderId = 888;
        }
    }
    return BoxValue(RT().clsRaycastHit2D, &outHit, sizeof(outHit));
}

// Phase 2b Probe native & runtime-invoke handlers (ByRef, IntPtr, Nullable, Virtual Override)
static int32_t Mock_Probe_MutateByRef(MockObject* self,
                                      int32_t* num,
                                      MockString** text,
                                      MockObject** objOut,
                                      const MockMethod*) {
    if (num) *num += 50;
    if (text) {
        const std::string cur = *text ? Utf16ToUtf8((*text)->chars, (*text)->length) : std::string{};
        const std::string next = cur + "_ref";
        *text = AllocStringUtf8(next.c_str(), next.size());
    }
    if (objOut) *objOut = self;
    return num ? *num : 0;
}

static MockObject* Invoke_Probe_MutateByRef(const MockMethod* m, void* obj, void** params, MockException**) {
    int32_t*     numPtr  = (params && params[0]) ? static_cast<int32_t*>(params[0])     : nullptr;
    MockString** textPtr = (params && params[1]) ? static_cast<MockString**>(params[1]) : nullptr;
    MockObject** objPtr  = (params && params[2]) ? static_cast<MockObject**>(params[2]) : nullptr;
    int32_t res = Mock_Probe_MutateByRef(static_cast<MockObject*>(obj), numPtr, textPtr, objPtr, m);
    return BoxValue(RT().clsInt32, &res, sizeof(res));
}

static void* Mock_Probe_EchoIntPtr_Modern(void* ptr, int32_t byteOffset, const MockMethod*) {
    return ptr ? static_cast<void*>(static_cast<uint8_t*>(ptr) + byteOffset) : nullptr;
}

static void* Mock_Probe_EchoIntPtr_Mono(void* /*dummyThis*/, void* ptr, int32_t byteOffset, const MockMethod*) {
    return ptr ? static_cast<void*>(static_cast<uint8_t*>(ptr) + byteOffset) : nullptr;
}

static MockObject* Invoke_Probe_EchoIntPtr(const MockMethod*, void*, void** params, MockException**) {
    void*   inPtr = (params && params[0]) ? *static_cast<void**>(params[0])   : nullptr;
    int32_t off   = (params && params[1]) ? *static_cast<int32_t*>(params[1]) : 0;
    void*   res   = inPtr ? static_cast<void*>(static_cast<uint8_t*>(inPtr) + off) : nullptr;
    return BoxValue(RT().clsIntPtr, &res, sizeof(res));
}

static MockException* AllocMockException(const char* msg) {
    auto* ex    = new MockException();
    ex->klass   = RT().clsException;
    ex->monitor = nullptr;
    ex->message = msg ? msg : "MockException";
    return ex;
}

static int32_t Mock_Probe_MutateStringByRefStatic_Modern(MockString** text,
                                                         MockString* suffix,
                                                         bool shouldThrow,
                                                         const MockMethod*) {
    if (shouldThrow || !text) return -1;
    const std::string cur = *text ? Utf16ToUtf8((*text)->chars, (*text)->length) : std::string{};
    const std::string suf = suffix ? Utf16ToUtf8(suffix->chars, suffix->length) : std::string{};
    const std::string next = cur + suf;
    *text = AllocStringUtf8(next.c_str(), next.size());
    return static_cast<int32_t>(next.size());
}

static int32_t Mock_Probe_MutateStringByRefStatic_Mono(void* /*dummyThis*/,
                                                       MockString** text,
                                                       MockString* suffix,
                                                       bool shouldThrow,
                                                       const MockMethod* m) {
    return Mock_Probe_MutateStringByRefStatic_Modern(text, suffix, shouldThrow, m);
}

static MockObject* Invoke_Probe_MutateStringByRefStatic(const MockMethod* m,
                                                        void*,
                                                        void** params,
                                                        MockException** exc) {
    MockString** textPtr     = (params && params[0]) ? static_cast<MockString**>(params[0]) : nullptr;
    MockString*  suffix      = (params && params[1]) ? static_cast<MockString*>(params[1])  : nullptr;
    const bool   shouldThrow = (params && params[2]) ? (*static_cast<const uint8_t*>(params[2]) != 0u) : false;
    if (shouldThrow) {
        // Deliberately mutate *textPtr before throwing to verify callers do NOT commit on exception!
        if (textPtr) {
            *textPtr = AllocStringUtf8("CLOBBERED_BEFORE_THROW", 22);
        }
        if (exc) {
            *exc = AllocMockException("SimulatedByRefThrow");
        }
        return nullptr;
    }
    int32_t res = Mock_Probe_MutateStringByRefStatic_Modern(textPtr, suffix, false, m);
    return BoxValue(RT().clsInt32, &res, sizeof(res));
}

static MockObject* Invoke_Probe_ReadInStringByRefStatic(const MockMethod*,
                                                        void*,
                                                        void** params,
                                                        MockException**) {
    MockString* const* inPtr = (params && params[0]) ? static_cast<MockString* const*>(params[0]) : nullptr;
    const MockString*  s     = inPtr ? *inPtr : nullptr;
    int32_t res = s ? (100 + s->length) : -1;
    return BoxValue(RT().clsInt32, &res, sizeof(res));
}

// Pure C aggregate POD structs matching real Unity IL2CPP C codegen (returned in RAX / EAX / EDX:EAX on Win x64/x86)
struct MockColor32Pod {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
};
static_assert(std::is_aggregate_v<MockColor32Pod> && sizeof(MockColor32Pod) == 4u);

struct MockVector2Pod {
    float x;
    float y;
};
static_assert(std::is_aggregate_v<MockVector2Pod> && sizeof(MockVector2Pod) == 8u);

struct MockTimeSpanPod {
    int64_t ticks;
};
static_assert(std::is_aggregate_v<MockTimeSpanPod> && sizeof(MockTimeSpanPod) == 8u);

static MockColor32Pod Mock_Probe_MakeColor32_Modern(uint8_t r, uint8_t g, uint8_t b, uint8_t a, const MockMethod*) {
    return MockColor32Pod{r, g, b, a};
}
static MockColor32Pod Mock_Probe_MakeColor32_Mono(void*, uint8_t r, uint8_t g, uint8_t b, uint8_t a, const MockMethod* m) {
    return Mock_Probe_MakeColor32_Modern(r, g, b, a, m);
}
static MockObject* Invoke_Probe_MakeColor32(const MockMethod* m, void*, void** params, MockException**) {
    const uint8_t r = (params && params[0]) ? *static_cast<const uint8_t*>(params[0]) : 0u;
    const uint8_t g = (params && params[1]) ? *static_cast<const uint8_t*>(params[1]) : 0u;
    const uint8_t b = (params && params[2]) ? *static_cast<const uint8_t*>(params[2]) : 0u;
    const uint8_t a = (params && params[3]) ? *static_cast<const uint8_t*>(params[3]) : 0u;
    MockColor32Pod c = Mock_Probe_MakeColor32_Modern(r, g, b, a, m);
    return BoxValue(RT().clsColor32, &c, sizeof(c));
}

static MockColor32Pod Mock_Probe_TintColor32(MockObject* self, uint8_t dr, uint8_t dg, const MockMethod*) {
    if (!self) return MockColor32Pod{0u, 0u, 0u, 0u};
    return MockColor32Pod{static_cast<uint8_t>(10u + dr), static_cast<uint8_t>(20u + dg), 30u, 240u};
}
static MockObject* Invoke_Probe_TintColor32(const MockMethod* m, void* obj, void** params, MockException**) {
    const uint8_t dr = (params && params[0]) ? *static_cast<const uint8_t*>(params[0]) : 0u;
    const uint8_t dg = (params && params[1]) ? *static_cast<const uint8_t*>(params[1]) : 0u;
    MockColor32Pod c = Mock_Probe_TintColor32(static_cast<MockObject*>(obj), dr, dg, m);
    return BoxValue(RT().clsColor32, &c, sizeof(c));
}

static MockVector2Pod Mock_Probe_MakeVector2_Modern(float x, float y, const MockMethod*) {
    return MockVector2Pod{x * 2.0f, y - 0.5f};
}
static MockVector2Pod Mock_Probe_MakeVector2_Mono(void*, float x, float y, const MockMethod* m) {
    return Mock_Probe_MakeVector2_Modern(x, y, m);
}
static MockObject* Invoke_Probe_MakeVector2(const MockMethod* m, void*, void** params, MockException**) {
    const float x = (params && params[0]) ? *static_cast<const float*>(params[0]) : 0.0f;
    const float y = (params && params[1]) ? *static_cast<const float*>(params[1]) : 0.0f;
    MockVector2Pod v = Mock_Probe_MakeVector2_Modern(x, y, m);
    return BoxValue(RT().clsVector2, &v, sizeof(v));
}

static MockVector2Pod Mock_Probe_OffsetVector2(MockObject* self, float dx, float dy, const MockMethod*) {
    if (!self) return MockVector2Pod{0.0f, 0.0f};
    return MockVector2Pod{dx + 1.5f, dy - 2.5f};
}
static MockObject* Invoke_Probe_OffsetVector2(const MockMethod* m, void* obj, void** params, MockException**) {
    const float dx = (params && params[0]) ? *static_cast<const float*>(params[0]) : 0.0f;
    const float dy = (params && params[1]) ? *static_cast<const float*>(params[1]) : 0.0f;
    MockVector2Pod v = Mock_Probe_OffsetVector2(static_cast<MockObject*>(obj), dx, dy, m);
    return BoxValue(RT().clsVector2, &v, sizeof(v));
}

static MockTimeSpanPod Mock_Probe_MakeTimeSpan_Modern(int64_t ticks, const MockMethod*) {
    return MockTimeSpanPod{ticks + 5000LL};
}
static MockTimeSpanPod Mock_Probe_MakeTimeSpan_Mono(void*, int64_t ticks, const MockMethod* m) {
    return Mock_Probe_MakeTimeSpan_Modern(ticks, m);
}
static MockObject* Invoke_Probe_MakeTimeSpan(const MockMethod* m, void*, void** params, MockException**) {
    const int64_t ticks = (params && params[0]) ? *static_cast<const int64_t*>(params[0]) : 0LL;
    MockTimeSpanPod ts = Mock_Probe_MakeTimeSpan_Modern(ticks, m);
    return BoxValue(RT().clsTimeSpan, &ts, sizeof(ts));
}

static MockObject* Invoke_Probe_AddNullableInt(const MockMethod*, void*, void** params, MockException**) {
    if (!params || !params[0]) return nullptr;
    const auto* raw = static_cast<const uint8_t*>(params[0]);
    const bool mono = RT().fNullableHasValue && RT().fNullableValue &&
                      (RT().fNullableValue->offset < RT().fNullableHasValue->offset);
    const size_t hasOff = mono ? 4u : 0u;
    const size_t valOff = mono ? 0u : 4u;
    if (raw[hasOff] == 0u) {
        return nullptr; // ECMA-335: boxed null Nullable<T> is nullptr!
    }
    int32_t v = 0;
    std::memcpy(&v, raw + valOff, sizeof(v));
    const int32_t delta = params[1] ? *static_cast<const int32_t*>(params[1]) : 0;
    int32_t sum = v + delta;
    return BoxValue(RT().clsInt32, &sum, sizeof(sum)); // ECMA-335: boxed non-null Nullable<T> is boxed T!
}

static int32_t Mock_Probe_ComputeScore_Base(MockObject*, int32_t x, const MockMethod*) {
    return x + 10;
}

static int32_t Mock_Probe_ComputeScore_Override(MockObject*, int32_t x, const MockMethod*) {
    return x * 100;
}

static MockObject* Invoke_Probe_ComputeScore_Virtual(const MockMethod* m, void* obj, void** params, MockException**) {
    int32_t x = (params && params[0]) ? *static_cast<int32_t*>(params[0]) : 0;
    auto* self = static_cast<MockObject*>(obj);
    const MockMethod* callMethod = m;
    void* targetFn = m ? m->MethodPointer() : nullptr;
    if (self && self->klass && self->klass->vtable[4].methodPtr != nullptr) {
        targetFn   = self->klass->vtable[4].methodPtr;
        callMethod = self->klass->vtable[4].method ? self->klass->vtable[4].method : m;
    }
    int32_t res = 0;
    if (targetFn) {
        auto fn = reinterpret_cast<int32_t (*)(MockObject*, int32_t, const MockMethod*)>(targetFn);
        res = fn(self, x, callMethod);
    }
    return BoxValue(RT().clsInt32, &res, sizeof(res));
}

static int32_t Mock_SceneManager_GetSceneCount_Modern(const MockMethod*) { return 1; }
static int32_t Mock_SceneManager_GetSceneCount_Mono(void*, const MockMethod*) { return 1; }
static MockScene Mock_SceneManager_GetActiveScene_Modern(const MockMethod*) { return MockScene{1}; }
static MockScene Mock_SceneManager_GetActiveScene_Mono(void*, const MockMethod*) { return MockScene{1}; }
static MockScene Mock_SceneManager_GetSceneAt_Modern(int32_t idx, const MockMethod*) { return idx == 0 ? MockScene{1} : MockScene{0}; }
static MockScene Mock_SceneManager_GetSceneAt_Mono(void*, int32_t idx, const MockMethod*) { return idx == 0 ? MockScene{1} : MockScene{0}; }

static MockObject* Invoke_SceneManager_GetSceneCount(const MockMethod*, void*, void**, MockException**) {
    int32_t v = 1;
    return BoxValue(RT().clsInt32, &v, sizeof(v));
}

static MockObject* Invoke_SceneManager_GetActiveScene(const MockMethod*, void*, void**, MockException**) {
    MockScene sc{1};
    return BoxValue(RT().clsScene, &sc, sizeof(sc));
}

static MockObject* Invoke_SceneManager_GetSceneAt(const MockMethod*, void*, void** params, MockException**) {
    int32_t idx = (params && params[0]) ? *reinterpret_cast<int32_t*>(params[0]) : -1;
    MockScene sc{idx == 0 ? 1 : 0};
    return BoxValue(RT().clsScene, &sc, sizeof(sc));
}

// -----------------------------------------------------------------------------
// Mock Array / Generic Collection Runtime Helpers (List<T>, Dictionary<K,V>)
// -----------------------------------------------------------------------------
static MockClass* GetOrCreateArrayClass(MockClass* elementClass, uint32_t rank) {
    if (!elementClass) return nullptr;
    std::lock_guard lock(RT().mutex);
    auto it = RT().arrayClassCache.find(elementClass);
    if (it != RT().arrayClassCache.end()) return it->second;

    auto* arrCls = new MockClass();
    arrCls->image = elementClass->image;
    arrCls->ns = elementClass->ns;
    arrCls->name = elementClass->name + "[]";
    arrCls->parent = RT().clsArray;
    arrCls->elementClass = elementClass;
    arrCls->rank = static_cast<int>(rank > 0 ? rank : 1);
    arrCls->arrayElementSize = elementClass->arrayElementSize;
    arrCls->thisType.data = &elementClass->thisType;
    arrCls->thisType.kind = kTypeSzArray;
    arrCls->thisType.klass = arrCls;
    arrCls->thisType.bits = MakeTypeBits(kTypeSzArray);
    arrCls->thisType.fullName = elementClass->thisType.fullName + "[]";

    RT().ownedClasses.push_back(arrCls);
    RT().arrayClassCache[elementClass] = arrCls;
    return arrCls;
}

static MockArray* AllocArray(MockClass* elementTypeInfo, Il2CppArraySize length) {
    MockClass* arrCls = GetOrCreateArrayClass(elementTypeInfo, 1);
    const size_t elemSz = elementTypeInfo ? static_cast<size_t>(elementTypeInfo->arrayElementSize) : kPtrSize;
    const size_t total = kArrHdr + static_cast<size_t>(length) * elemSz;
    auto* mem = static_cast<uint8_t*>(std::calloc(1, total));
    auto* arr = reinterpret_cast<MockArray*>(mem);
    arr->klass = arrCls;
    arr->bounds = nullptr;
    arr->maxLength = length;
    {
        std::lock_guard lock(RT().mutex);
        RT().heapObjects.push_back(reinterpret_cast<MockObject*>(arr));
    }
    return arr;
}

static size_t StorageSizeOf(const MockClass* cls) {
    if (!cls) return kPtrSize;
    return cls->isValueType ? static_cast<size_t>(cls->valueSize > 0 ? cls->valueSize : 4) : kPtrSize;
}

static size_t StorageAlignOf(const MockClass* cls) {
    const size_t sz = StorageSizeOf(cls);
    if (sz >= 8) return 8;
    if (sz >= 4) return 4;
    if (sz >= 2) return 2;
    return 1;
}

static size_t AlignUpSize(size_t value, size_t align) {
    return (value + align - 1u) & ~(align - 1u);
}

static bool MockStringsEqual(const MockString* a, const MockString* b) {
    if (a == b) return true;
    if (!a || !b) return false;
    if (a->length != b->length) return false;
    if (a->length <= 0) return true;
    return std::memcmp(a->chars, b->chars, static_cast<size_t>(a->length) * sizeof(Il2CppChar)) == 0;
}

static bool ManagedValuesEqual(const MockClass* cls, const void* storedPtr, void* invokeParam) {
    if (!cls || !storedPtr) return false;
    if (cls == RT().clsString) {
        const MockString* stored = nullptr;
        std::memcpy(&stored, storedPtr, sizeof(stored));
        return MockStringsEqual(stored, static_cast<const MockString*>(invokeParam));
    }
    if (cls->isValueType) {
        if (!invokeParam) return false;
        return std::memcmp(storedPtr, invokeParam, StorageSizeOf(cls)) == 0;
    }
    const void* storedRef = nullptr;
    std::memcpy(&storedRef, storedPtr, sizeof(storedRef));
    return storedRef == invokeParam;
}

static void WriteInvokeParamToSlot(const MockClass* cls, void* dstSlot, void* invokeParam) {
    if (!cls || !dstSlot) return;
    if (cls->isValueType) {
        if (invokeParam) {
            std::memcpy(dstSlot, invokeParam, StorageSizeOf(cls));
        } else {
            std::memset(dstSlot, 0, StorageSizeOf(cls));
        }
    } else {
        std::memcpy(dstSlot, &invokeParam, sizeof(void*));
    }
}

static MockObject* Invoke_WrongCtor(const MockMethod*, void*, void**, MockException**) {
    RT().wrongCtorCallCount.fetch_add(1, std::memory_order_relaxed);
    return nullptr;
}

// --- List<T> mock handlers ---
static void ListInitStorage(MockObject* self, int32_t capacity) {
    if (!self || !self->klass || self->klass->genericArgs.empty()) return;
    MockClass* elemCls = self->klass->genericArgs[0];
    MockArray* arr = AllocArray(elemCls, static_cast<Il2CppArraySize>(capacity > 0 ? capacity : 0));
    auto* bytes = reinterpret_cast<uint8_t*>(self);
    std::memcpy(bytes + kListItemsOff, &arr, sizeof(arr));
    int32_t zero = 0;
    std::memcpy(bytes + kListSizeOff, &zero, sizeof(zero));
    std::memcpy(bytes + kListVersionOff, &zero, sizeof(zero));
}

static MockObject* Invoke_List_CtorDefault(const MockMethod*, void* obj, void**, MockException**) {
    ListInitStorage(reinterpret_cast<MockObject*>(obj), 0);
    return nullptr;
}

static MockObject* Invoke_List_CtorCap(const MockMethod*, void* obj, void** params, MockException**) {
    int32_t cap = (params && params[0]) ? *reinterpret_cast<int32_t*>(params[0]) : 0;
    ListInitStorage(reinterpret_cast<MockObject*>(obj), cap);
    return nullptr;
}

static MockObject* Invoke_List_Add(const MockMethod*, void* obj, void** params, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (!self || !self->klass || self->klass->genericArgs.empty()) return nullptr;
    MockClass* elemCls = self->klass->genericArgs[0];
    const size_t elemSz = StorageSizeOf(elemCls);

    auto* bytes = reinterpret_cast<uint8_t*>(self);
    MockArray* items = nullptr;
    int32_t size = 0;
    int32_t version = 0;
    std::memcpy(&items, bytes + kListItemsOff, sizeof(items));
    std::memcpy(&size, bytes + kListSizeOff, sizeof(size));
    std::memcpy(&version, bytes + kListVersionOff, sizeof(version));

    if (!items || static_cast<size_t>(size) >= static_cast<size_t>(items->maxLength)) {
        const size_t oldCap = items ? static_cast<size_t>(items->maxLength) : 0u;
        const size_t newCap = oldCap == 0u ? 4u : oldCap * 2u;
        MockArray* grown = AllocArray(elemCls, static_cast<Il2CppArraySize>(newCap));
        if (items && size > 0) {
            std::memcpy(reinterpret_cast<uint8_t*>(grown) + kArrHdr,
                        reinterpret_cast<uint8_t*>(items) + kArrHdr,
                        static_cast<size_t>(size) * elemSz);
        }
        items = grown;
        std::memcpy(bytes + kListItemsOff, &items, sizeof(items));
    }

    uint8_t* slot = reinterpret_cast<uint8_t*>(items) + kArrHdr + static_cast<size_t>(size) * elemSz;
    WriteInvokeParamToSlot(elemCls, slot, params ? params[0] : nullptr);
    ++size;
    ++version;
    std::memcpy(bytes + kListSizeOff, &size, sizeof(size));
    std::memcpy(bytes + kListVersionOff, &version, sizeof(version));
    return nullptr;
}

static MockObject* Invoke_List_Clear(const MockMethod*, void* obj, void**, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (!self) return nullptr;
    auto* bytes = reinterpret_cast<uint8_t*>(self);
    int32_t zero = 0;
    int32_t version = 0;
    std::memcpy(&version, bytes + kListVersionOff, sizeof(version));
    ++version;
    std::memcpy(bytes + kListSizeOff, &zero, sizeof(zero));
    std::memcpy(bytes + kListVersionOff, &version, sizeof(version));
    return nullptr;
}

static MockObject* Invoke_List_RemoveAt(const MockMethod*, void* obj, void** params, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (!self || !self->klass || self->klass->genericArgs.empty() || !params || !params[0]) return nullptr;
    MockClass* elemCls = self->klass->genericArgs[0];
    const size_t elemSz = StorageSizeOf(elemCls);
    const int32_t idx = *reinterpret_cast<int32_t*>(params[0]);

    auto* bytes = reinterpret_cast<uint8_t*>(self);
    MockArray* items = nullptr;
    int32_t size = 0;
    int32_t version = 0;
    std::memcpy(&items, bytes + kListItemsOff, sizeof(items));
    std::memcpy(&size, bytes + kListSizeOff, sizeof(size));
    std::memcpy(&version, bytes + kListVersionOff, sizeof(version));

    if (!items || idx < 0 || idx >= size) return nullptr;
    uint8_t* data = reinterpret_cast<uint8_t*>(items) + kArrHdr;
    const int32_t tailCount = size - idx - 1;
    if (tailCount > 0) {
        std::memmove(data + static_cast<size_t>(idx) * elemSz,
                     data + static_cast<size_t>(idx + 1) * elemSz,
                     static_cast<size_t>(tailCount) * elemSz);
    }
    std::memset(data + static_cast<size_t>(size - 1) * elemSz, 0, elemSz);
    --size;
    ++version;
    std::memcpy(bytes + kListSizeOff, &size, sizeof(size));
    std::memcpy(bytes + kListVersionOff, &version, sizeof(version));
    return nullptr;
}

static MockObject* Invoke_List_Contains(const MockMethod*, void* obj, void** params, MockException**) {
    bool found = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && !self->klass->genericArgs.empty()) {
        MockClass* elemCls = self->klass->genericArgs[0];
        const size_t elemSz = StorageSizeOf(elemCls);
        auto* bytes = reinterpret_cast<uint8_t*>(self);
        MockArray* items = nullptr;
        int32_t size = 0;
        std::memcpy(&items, bytes + kListItemsOff, sizeof(items));
        std::memcpy(&size, bytes + kListSizeOff, sizeof(size));
        if (items && size > 0) {
            const uint8_t* data = reinterpret_cast<const uint8_t*>(items) + kArrHdr;
            void* target = params ? params[0] : nullptr;
            for (int32_t i = 0; i < size; ++i) {
                if (ManagedValuesEqual(elemCls, data + static_cast<size_t>(i) * elemSz, target)) {
                    found = true;
                    break;
                }
            }
        }
    }
    return BoxValue(RT().clsBoolean, &found, sizeof(found));
}

// --- Dictionary<K, V> mock handlers ---
static bool IsDictEntryFree(const uint8_t* entry) noexcept {
    if (!RT().profile.isMonoDictionaryNames) {
        // CoreFX / Unity 2021.2+: entry is free iff next < -1 (hashCode may be negative!)
        int32_t next = -1;
        std::memcpy(&next, entry + 4, sizeof(next));
        return next < -1;
    }
    // Mono / Unity <2021.2: entry is free iff hashCode < 0
    int32_t hash = -1;
    std::memcpy(&hash, entry, sizeof(hash));
    return hash < 0;
}

static void MarkDictEntryFree(uint8_t* entry) noexcept {
    if (!RT().profile.isMonoDictionaryNames) {
        int32_t zeroHash = 0;
        int32_t freeNext = -3; // CoreFX: -3 - freeList (< -1)
        std::memcpy(entry + 0, &zeroHash, sizeof(zeroHash));
        std::memcpy(entry + 4, &freeNext, sizeof(freeNext));
    } else {
        int32_t negOne = -1;
        std::memcpy(entry + 0, &negOne, sizeof(negOne));
    }
}

static void DictInitStorage(MockObject* self, int32_t capacity) {
    if (!self || !self->klass || !self->klass->dictEntryClass) return;
    const int32_t cap = capacity > 0 ? capacity : 4;
    MockArray* entries = AllocArray(self->klass->dictEntryClass, static_cast<Il2CppArraySize>(cap));
    auto* bytes = reinterpret_cast<uint8_t*>(self);
    std::memcpy(bytes + kDictEntriesOff, &entries, sizeof(entries));
    int32_t zero = 0;
    std::memcpy(bytes + kDictCountOff, &zero, sizeof(zero));
    std::memcpy(bytes + kDictFreeCountOff, &zero, sizeof(zero));
    std::memcpy(bytes + kDictVersionOff, &zero, sizeof(zero));
}

static MockObject* Invoke_Dict_CtorDefault(const MockMethod*, void* obj, void**, MockException**) {
    DictInitStorage(reinterpret_cast<MockObject*>(obj), 0);
    return nullptr;
}

static MockObject* Invoke_Dict_CtorCap(const MockMethod*, void* obj, void** params, MockException**) {
    int32_t cap = (params && params[0]) ? *reinterpret_cast<int32_t*>(params[0]) : 0;
    DictInitStorage(reinterpret_cast<MockObject*>(obj), cap);
    return nullptr;
}

static MockObject* Invoke_Dict_SetItem(const MockMethod*, void* obj, void** params, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (!self || !self->klass || self->klass->genericArgs.size() < 2 || !self->klass->dictEntryClass) {
        return nullptr;
    }
    MockClass* cls = self->klass;
    MockClass* kCls = cls->genericArgs[0];
    MockClass* vCls = cls->genericArgs[1];
    void* keyParam = params ? params[0] : nullptr;
    void* valParam = params ? params[1] : nullptr;

    auto* bytes = reinterpret_cast<uint8_t*>(self);
    MockArray* entries = nullptr;
    int32_t count = 0;
    int32_t version = 0;
    std::memcpy(&entries, bytes + kDictEntriesOff, sizeof(entries));
    std::memcpy(&count, bytes + kDictCountOff, sizeof(count));
    std::memcpy(&version, bytes + kDictVersionOff, sizeof(version));

    if (entries && count > 0) {
        uint8_t* data = reinterpret_cast<uint8_t*>(entries) + kArrHdr;
        for (int32_t i = 0; i < count; ++i) {
            uint8_t* entry = data + static_cast<size_t>(i) * cls->dictEntrySize;
            if (IsDictEntryFree(entry)) continue;
            if (ManagedValuesEqual(kCls, entry + cls->dictKeyOffset, keyParam)) {
                WriteInvokeParamToSlot(vCls, entry + cls->dictValOffset, valParam);
                ++version;
                std::memcpy(bytes + kDictVersionOff, &version, sizeof(version));
                return nullptr;
            }
        }
    }

    if (!entries || static_cast<size_t>(count) >= static_cast<size_t>(entries->maxLength)) {
        const size_t oldCap = entries ? static_cast<size_t>(entries->maxLength) : 0u;
        const size_t newCap = oldCap == 0u ? 4u : oldCap * 2u;
        MockArray* grown = AllocArray(cls->dictEntryClass, static_cast<Il2CppArraySize>(newCap));
        if (entries && count > 0) {
            std::memcpy(reinterpret_cast<uint8_t*>(grown) + kArrHdr,
                        reinterpret_cast<uint8_t*>(entries) + kArrHdr,
                        static_cast<size_t>(count) * cls->dictEntrySize);
        }
        entries = grown;
        std::memcpy(bytes + kDictEntriesOff, &entries, sizeof(entries));
    }

    uint8_t* entry = reinterpret_cast<uint8_t*>(entries) + kArrHdr + static_cast<size_t>(count) * cls->dictEntrySize;
    int32_t hash = (count + 1) & 0x7FFFFFFF;
    int32_t next = -1;
    std::memcpy(entry + 0, &hash, sizeof(hash));
    std::memcpy(entry + 4, &next, sizeof(next));
    WriteInvokeParamToSlot(kCls, entry + cls->dictKeyOffset, keyParam);
    WriteInvokeParamToSlot(vCls, entry + cls->dictValOffset, valParam);

    ++count;
    ++version;
    std::memcpy(bytes + kDictCountOff, &count, sizeof(count));
    std::memcpy(bytes + kDictVersionOff, &version, sizeof(version));
    return nullptr;
}

static MockObject* Invoke_Dict_TryGetValue(const MockMethod*, void* obj, void** params, MockException**) {
    bool found = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && self->klass->genericArgs.size() >= 2 && params) {
        MockClass* cls = self->klass;
        MockClass* kCls = cls->genericArgs[0];
        MockClass* vCls = cls->genericArgs[1];
        void* keyParam = params[0];
        void* outParam = params[1];

        auto* bytes = reinterpret_cast<uint8_t*>(self);
        MockArray* entries = nullptr;
        int32_t count = 0;
        std::memcpy(&entries, bytes + kDictEntriesOff, sizeof(entries));
        std::memcpy(&count, bytes + kDictCountOff, sizeof(count));

        if (entries && count > 0) {
            const uint8_t* data = reinterpret_cast<const uint8_t*>(entries) + kArrHdr;
            for (int32_t i = 0; i < count; ++i) {
                const uint8_t* entry = data + static_cast<size_t>(i) * cls->dictEntrySize;
                if (IsDictEntryFree(entry)) continue;
                if (ManagedValuesEqual(kCls, entry + cls->dictKeyOffset, keyParam)) {
                    if (outParam) {
                        std::memcpy(outParam, entry + cls->dictValOffset, StorageSizeOf(vCls));
                    }
                    found = true;
                    break;
                }
            }
        }
    }
    return BoxValue(RT().clsBoolean, &found, sizeof(found));
}

static MockObject* Invoke_Dict_ContainsKey(const MockMethod*, void* obj, void** params, MockException**) {
    bool found = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && self->klass->genericArgs.size() >= 2) {
        MockClass* cls = self->klass;
        MockClass* kCls = cls->genericArgs[0];
        void* keyParam = params ? params[0] : nullptr;

        auto* bytes = reinterpret_cast<uint8_t*>(self);
        MockArray* entries = nullptr;
        int32_t count = 0;
        std::memcpy(&entries, bytes + kDictEntriesOff, sizeof(entries));
        std::memcpy(&count, bytes + kDictCountOff, sizeof(count));

        if (entries && count > 0) {
            const uint8_t* data = reinterpret_cast<const uint8_t*>(entries) + kArrHdr;
            for (int32_t i = 0; i < count; ++i) {
                const uint8_t* entry = data + static_cast<size_t>(i) * cls->dictEntrySize;
                if (IsDictEntryFree(entry)) continue;
                if (ManagedValuesEqual(kCls, entry + cls->dictKeyOffset, keyParam)) {
                    found = true;
                    break;
                }
            }
        }
    }
    return BoxValue(RT().clsBoolean, &found, sizeof(found));
}

static MockObject* Invoke_Dict_Remove(const MockMethod*, void* obj, void** params, MockException**) {
    bool removed = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && self->klass->genericArgs.size() >= 2) {
        MockClass* cls = self->klass;
        MockClass* kCls = cls->genericArgs[0];
        void* keyParam = params ? params[0] : nullptr;

        auto* bytes = reinterpret_cast<uint8_t*>(self);
        MockArray* entries = nullptr;
        int32_t count = 0;
        int32_t freeCount = 0;
        int32_t version = 0;
        std::memcpy(&entries, bytes + kDictEntriesOff, sizeof(entries));
        std::memcpy(&count, bytes + kDictCountOff, sizeof(count));
        std::memcpy(&freeCount, bytes + kDictFreeCountOff, sizeof(freeCount));
        std::memcpy(&version, bytes + kDictVersionOff, sizeof(version));

        if (entries && count > 0) {
            uint8_t* data = reinterpret_cast<uint8_t*>(entries) + kArrHdr;
            for (int32_t i = 0; i < count; ++i) {
                uint8_t* entry = data + static_cast<size_t>(i) * cls->dictEntrySize;
                if (IsDictEntryFree(entry)) continue;
                if (ManagedValuesEqual(kCls, entry + cls->dictKeyOffset, keyParam)) {
                    MarkDictEntryFree(entry);
                    ++freeCount;
                    ++version;
                    std::memcpy(bytes + kDictFreeCountOff, &freeCount, sizeof(freeCount));
                    std::memcpy(bytes + kDictVersionOff, &version, sizeof(version));
                    removed = true;
                    break;
                }
            }
        }
    }
    return BoxValue(RT().clsBoolean, &removed, sizeof(removed));
}

static MockObject* Invoke_Dict_Clear(const MockMethod*, void* obj, void**, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (!self) return nullptr;
    auto* bytes = reinterpret_cast<uint8_t*>(self);
    int32_t zero = 0;
    int32_t version = 0;
    std::memcpy(&version, bytes + kDictVersionOff, sizeof(version));
    ++version;
    std::memcpy(bytes + kDictCountOff, &zero, sizeof(zero));
    std::memcpy(bytes + kDictFreeCountOff, &zero, sizeof(zero));
    std::memcpy(bytes + kDictVersionOff, &version, sizeof(version));
    return nullptr;
}

// --- HashSet<T> / Queue<T> / Stack<T> mock handlers ---
static std::vector<uint8_t> MakeCollectionElemBytes(const MockClass* elemCls, void* invokeParam) {
    std::vector<uint8_t> buf(StorageSizeOf(elemCls), 0u);
    WriteInvokeParamToSlot(elemCls, buf.data(), invokeParam);
    return buf;
}

static MockObject* ReturnCollectionElem(MockClass* elemCls, const std::vector<uint8_t>& data) {
    if (!elemCls || data.empty()) return nullptr;
    if (elemCls->isValueType) {
        return BoxValue(elemCls, data.data(), data.size());
    }
    MockObject* ref = nullptr;
    if (data.size() >= sizeof(ref)) {
        std::memcpy(&ref, data.data(), sizeof(ref));
    }
    return ref;
}

static MockObject* Invoke_Collection_Ctor(const MockMethod*, void* obj, void**, MockException**) {
    if (auto* self = reinterpret_cast<MockObject*>(obj)) {
        std::lock_guard lock(RT().mutex);
        RT().collectionStorage[self].clear();
    }
    return nullptr;
}

static MockObject* Invoke_Collection_GetCount(const MockMethod*, void* obj, void**, MockException**) {
    int32_t count = 0;
    if (auto* self = reinterpret_cast<MockObject*>(obj)) {
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end()) {
            count = static_cast<int32_t>(it->second.size());
        }
    }
    return BoxValue(RT().clsInt32, &count, sizeof(count));
}

static MockObject* Invoke_Collection_Clear(const MockMethod*, void* obj, void**, MockException**) {
    if (auto* self = reinterpret_cast<MockObject*>(obj)) {
        std::lock_guard lock(RT().mutex);
        RT().collectionStorage[self].clear();
    }
    return nullptr;
}

static MockObject* Invoke_Collection_Contains(const MockMethod*, void* obj, void** params, MockException**) {
    bool found = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && !self->klass->genericArgs.empty()) {
        MockClass* elemCls = self->klass->genericArgs[0];
        void* target = params ? params[0] : nullptr;
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end()) {
            for (const auto& elem : it->second) {
                if (ManagedValuesEqual(elemCls, elem.data(), target)) {
                    found = true;
                    break;
                }
            }
        }
    }
    return BoxValue(RT().clsBoolean, &found, sizeof(found));
}

static MockObject* Invoke_HashSet_Add(const MockMethod*, void* obj, void** params, MockException**) {
    bool added = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && !self->klass->genericArgs.empty()) {
        MockClass* elemCls = self->klass->genericArgs[0];
        void* target = params ? params[0] : nullptr;
        std::lock_guard lock(RT().mutex);
        auto& vec = RT().collectionStorage[self];
        bool exists = false;
        for (const auto& elem : vec) {
            if (ManagedValuesEqual(elemCls, elem.data(), target)) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            vec.push_back(MakeCollectionElemBytes(elemCls, target));
            added = true;
        }
    }
    return BoxValue(RT().clsBoolean, &added, sizeof(added));
}

static MockObject* Invoke_HashSet_Remove(const MockMethod*, void* obj, void** params, MockException**) {
    bool removed = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && !self->klass->genericArgs.empty()) {
        MockClass* elemCls = self->klass->genericArgs[0];
        void* target = params ? params[0] : nullptr;
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end()) {
            auto& vec = it->second;
            for (auto vit = vec.begin(); vit != vec.end(); ++vit) {
                if (ManagedValuesEqual(elemCls, vit->data(), target)) {
                    vec.erase(vit);
                    removed = true;
                    break;
                }
            }
        }
    }
    return BoxValue(RT().clsBoolean, &removed, sizeof(removed));
}

static MockObject* Invoke_HashSet_CopyTo(const MockMethod*, void* obj, void** params, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    auto* arr  = (params && params[0]) ? reinterpret_cast<MockArray*>(params[0]) : nullptr;
    if (self && arr && self->klass && !self->klass->genericArgs.empty()) {
        MockClass* elemCls = self->klass->genericArgs[0];
        const size_t elemSz = StorageSizeOf(elemCls);
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end()) {
            const auto& vec = it->second;
            const size_t limit = (std::min)(vec.size(), static_cast<size_t>(arr->maxLength));
            uint8_t* dst = reinterpret_cast<uint8_t*>(arr) + kArrHdr;
            for (size_t i = 0u; i < limit; ++i) {
                std::memcpy(dst + i * elemSz, vec[i].data(), (std::min)(elemSz, vec[i].size()));
            }
        }
    }
    return nullptr;
}

static MockObject* Invoke_QueueStack_PushBack(const MockMethod*, void* obj, void** params, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && !self->klass->genericArgs.empty()) {
        MockClass* elemCls = self->klass->genericArgs[0];
        void* target = params ? params[0] : nullptr;
        std::lock_guard lock(RT().mutex);
        RT().collectionStorage[self].push_back(MakeCollectionElemBytes(elemCls, target));
    }
    return nullptr;
}

static MockObject* Invoke_Queue_Dequeue(const MockMethod*, void* obj, void**, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (!self || !self->klass || self->klass->genericArgs.empty()) return nullptr;
    MockClass* elemCls = self->klass->genericArgs[0];
    std::vector<uint8_t> front;
    bool has = false;
    {
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end() && !it->second.empty()) {
            front = std::move(it->second.front());
            it->second.erase(it->second.begin());
            has = true;
        }
    }
    return has ? ReturnCollectionElem(elemCls, front) : nullptr;
}

static MockObject* Invoke_Queue_TryDequeue(const MockMethod*, void* obj, void** params, MockException**) {
    bool ok = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && !self->klass->genericArgs.empty() && params && params[0]) {
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end() && !it->second.empty()) {
            std::memcpy(params[0], it->second.front().data(), it->second.front().size());
            it->second.erase(it->second.begin());
            ok = true;
        }
    }
    return BoxValue(RT().clsBoolean, &ok, sizeof(ok));
}

static MockObject* Invoke_Queue_Peek(const MockMethod*, void* obj, void**, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (!self || !self->klass || self->klass->genericArgs.empty()) return nullptr;
    MockClass* elemCls = self->klass->genericArgs[0];
    std::vector<uint8_t> front;
    bool has = false;
    {
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end() && !it->second.empty()) {
            front = it->second.front();
            has = true;
        }
    }
    return has ? ReturnCollectionElem(elemCls, front) : nullptr;
}

static MockObject* Invoke_Queue_TryPeek(const MockMethod*, void* obj, void** params, MockException**) {
    bool ok = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && !self->klass->genericArgs.empty() && params && params[0]) {
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end() && !it->second.empty()) {
            std::memcpy(params[0], it->second.front().data(), it->second.front().size());
            ok = true;
        }
    }
    return BoxValue(RT().clsBoolean, &ok, sizeof(ok));
}

static MockObject* Invoke_Stack_Pop(const MockMethod*, void* obj, void**, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (!self || !self->klass || self->klass->genericArgs.empty()) return nullptr;
    MockClass* elemCls = self->klass->genericArgs[0];
    std::vector<uint8_t> back;
    bool has = false;
    {
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end() && !it->second.empty()) {
            back = std::move(it->second.back());
            it->second.pop_back();
            has = true;
        }
    }
    return has ? ReturnCollectionElem(elemCls, back) : nullptr;
}

static MockObject* Invoke_Stack_TryPop(const MockMethod*, void* obj, void** params, MockException**) {
    bool ok = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && !self->klass->genericArgs.empty() && params && params[0]) {
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end() && !it->second.empty()) {
            std::memcpy(params[0], it->second.back().data(), it->second.back().size());
            it->second.pop_back();
            ok = true;
        }
    }
    return BoxValue(RT().clsBoolean, &ok, sizeof(ok));
}

static MockObject* Invoke_Stack_Peek(const MockMethod*, void* obj, void**, MockException**) {
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (!self || !self->klass || self->klass->genericArgs.empty()) return nullptr;
    MockClass* elemCls = self->klass->genericArgs[0];
    std::vector<uint8_t> back;
    bool has = false;
    {
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end() && !it->second.empty()) {
            back = it->second.back();
            has = true;
        }
    }
    return has ? ReturnCollectionElem(elemCls, back) : nullptr;
}

static MockObject* Invoke_Stack_TryPeek(const MockMethod*, void* obj, void** params, MockException**) {
    bool ok = false;
    auto* self = reinterpret_cast<MockObject*>(obj);
    if (self && self->klass && !self->klass->genericArgs.empty() && params && params[0]) {
        std::lock_guard lock(RT().mutex);
        if (auto it = RT().collectionStorage.find(self); it != RT().collectionStorage.end() && !it->second.empty()) {
            std::memcpy(params[0], it->second.back().data(), it->second.back().size());
            ok = true;
        }
    }
    return BoxValue(RT().clsBoolean, &ok, sizeof(ok));
}

static MockField* AddField(MockClass* owner, const char* name, const MockType* type,
                           size_t offset, int flags, int64_t literalVal = 0);
static MockMethod* AddMethod(MockClass* owner, const char* name, const MockType* retType,
                             std::initializer_list<std::pair<const MockType*, const char*>> params,
                             uint32_t flags, void* nativeFn,
                             MockMethodMeta::InvokeHandler handler = nullptr,
                             MockMethod* placementSlot = nullptr);

static MockObject* Invoke_Type_MakeGenericType(const MockMethod*, void* obj, void** params, MockException**) {
    if (!obj || !params || !params[0]) return nullptr;
    const MockType* defType = nullptr;
    std::memcpy(&defType, reinterpret_cast<const uint8_t*>(obj) + kObjHdr, sizeof(defType));
    if (!defType || !defType->klass) return nullptr;
    MockClass* defCls = defType->klass;

    auto* argArr = reinterpret_cast<MockArray*>(params[0]);
    const size_t argc = static_cast<size_t>(argArr->maxLength);
    if (argc == 0) return nullptr;

    std::vector<MockClass*> argClasses;
    argClasses.reserve(argc);
    auto** elems = reinterpret_cast<MockObject**>(reinterpret_cast<uint8_t*>(argArr) + kArrHdr);
    for (size_t i = 0; i < argc; ++i) {
        if (!elems[i]) return nullptr;
        const MockType* argType = nullptr;
        std::memcpy(&argType, reinterpret_cast<const uint8_t*>(elems[i]) + kObjHdr, sizeof(argType));
        if (!argType || !argType->klass) return nullptr;
        argClasses.push_back(argType->klass);
    }

    std::string cacheKey = defCls->thisType.fullName + "<";
    for (size_t i = 0; i < argc; ++i) {
        if (i > 0) cacheKey += ",";
        cacheKey += argClasses[i]->thisType.fullName;
    }
    cacheKey += ">";

    auto& rt = RT();
    const MockType* resultType = nullptr;
    {
        std::lock_guard lock(rt.mutex);
        if (auto it = rt.inflatedClassCache.find(cacheKey); it != rt.inflatedClassCache.end()) {
            resultType = &it->second->thisType;
        } else {
            auto* inf = new MockClass();
            inf->image = defCls->image;
            inf->ns = defCls->ns;
            inf->name = defCls->name;
            inf->parent = defCls->parent;
            inf->isGeneric = false;
            inf->isInflated = true;
            inf->genericDef = defCls;
            inf->genericArgs = argClasses;
            inf->thisType.data = inf;
            inf->thisType.kind = kTypeClass;
            inf->thisType.klass = inf;
            inf->thisType.bits = MakeTypeBits(kTypeClass);
            inf->thisType.fullName = cacheKey;

            if (defCls == rt.clsList && argc == 1) {
                inf->instanceSize = static_cast<int32_t>(kListInstSize);
                AddField(inf, "_items", &rt.clsArray->thisType, kListItemsOff, kFieldPrivate);
                AddField(inf, "_size", &rt.clsInt32->thisType, kListSizeOff, kFieldPrivate);
                AddField(inf, "_version", &rt.clsInt32->thisType, kListVersionOff, kFieldPrivate);

                // Intentionally register non-Int32 1-arg .ctor BEFORE .ctor(Int32) to verify overload disambiguation!
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {{&rt.clsObject->thisType, "collection"}},
                          kMethodPublic, nullptr, &Invoke_WrongCtor);
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {{&rt.clsInt32->thisType, "capacity"}},
                          kMethodPublic, nullptr, &Invoke_List_CtorCap);
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_List_CtorDefault);
                AddMethod(inf, "Add", &rt.clsVoid->thisType, {{&argClasses[0]->thisType, "item"}},
                          kMethodPublic, nullptr, &Invoke_List_Add);
                AddMethod(inf, "Clear", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_List_Clear);
                AddMethod(inf, "RemoveAt", &rt.clsVoid->thisType, {{&rt.clsInt32->thisType, "index"}},
                          kMethodPublic, nullptr, &Invoke_List_RemoveAt);
                AddMethod(inf, "Contains", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "item"}},
                          kMethodPublic, nullptr, &Invoke_List_Contains);
            } else if (defCls == rt.clsDictionary && argc == 2) {
                inf->instanceSize = static_cast<int32_t>(kDictInstSize);
                MockClass* kCls = argClasses[0];
                MockClass* vCls = argClasses[1];
                const size_t kSz = StorageSizeOf(kCls);
                const size_t vSz = StorageSizeOf(vCls);
                const size_t kAlign = StorageAlignOf(kCls);
                const size_t vAlign = StorageAlignOf(vCls);
                const size_t keyOff = AlignUpSize(8u, kAlign);
                const size_t valOff = AlignUpSize(keyOff + kSz, vAlign);
                const size_t entryAlign = (std::max)({size_t{4}, kAlign, vAlign});
                const size_t entrySz = AlignUpSize(valOff + vSz, entryAlign);

                auto* entryCls = new MockClass();
                entryCls->image = defCls->image;
                entryCls->ns = defCls->ns;
                entryCls->name = "Entry";
                entryCls->parent = rt.clsValueType;
                entryCls->isValueType = true;
                entryCls->valueSize = static_cast<int32_t>(entrySz);
                entryCls->arrayElementSize = static_cast<int>(entrySz);
                entryCls->thisType.data = entryCls;
                entryCls->thisType.kind = kTypeValueType;
                entryCls->thisType.klass = entryCls;
                entryCls->thisType.bits = MakeTypeBits(kTypeValueType, 0, false, true);
                entryCls->thisType.fullName = cacheKey + ".Entry";
                rt.ownedClasses.push_back(entryCls);

                inf->dictEntryClass = entryCls;
                inf->dictKeyOffset = keyOff;
                inf->dictValOffset = valOff;
                inf->dictEntrySize = entrySz;

                const bool monoNames = rt.profile.isMonoDictionaryNames;
                AddField(inf, monoNames ? "buckets" : "_buckets", &rt.clsArray->thisType, kDictBucketsOff, kFieldPrivate);
                AddField(inf, monoNames ? "entries" : "_entries", &rt.clsArray->thisType, kDictEntriesOff, kFieldPrivate);
                AddField(inf, monoNames ? "count" : "_count", &rt.clsInt32->thisType, kDictCountOff, kFieldPrivate);
                AddField(inf, monoNames ? "freeCount" : "_freeCount", &rt.clsInt32->thisType, kDictFreeCountOff, kFieldPrivate);
                AddField(inf, monoNames ? "version" : "_version", &rt.clsInt32->thisType, kDictVersionOff, kFieldPrivate);

                // Intentionally register non-Int32 1-arg .ctor BEFORE .ctor(Int32) to verify overload disambiguation!
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {{&rt.clsObject->thisType, "comparer"}},
                          kMethodPublic, nullptr, &Invoke_WrongCtor);
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {{&rt.clsInt32->thisType, "capacity"}},
                          kMethodPublic, nullptr, &Invoke_Dict_CtorCap);
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Dict_CtorDefault);
                AddMethod(inf, "set_Item", &rt.clsVoid->thisType,
                          {{&kCls->thisType, "key"}, {&vCls->thisType, "value"}},
                          kMethodPublic, nullptr, &Invoke_Dict_SetItem);
                AddMethod(inf, "TryGetValue", &rt.clsBoolean->thisType,
                          {{&kCls->thisType, "key"}, {&vCls->thisType, "value"}},
                          kMethodPublic, nullptr, &Invoke_Dict_TryGetValue);
                AddMethod(inf, "ContainsKey", &rt.clsBoolean->thisType, {{&kCls->thisType, "key"}},
                          kMethodPublic, nullptr, &Invoke_Dict_ContainsKey);
                AddMethod(inf, "Remove", &rt.clsBoolean->thisType, {{&kCls->thisType, "key"}},
                          kMethodPublic, nullptr, &Invoke_Dict_Remove);
                AddMethod(inf, "Clear", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Dict_Clear);
            } else if (defCls == rt.clsHashSet && argc == 1) {
                inf->instanceSize = static_cast<int32_t>(kListInstSize);
                auto* szArrType = new MockType();
                szArrType->data     = &argClasses[0]->thisType;
                szArrType->kind     = kTypeSzArray;
                szArrType->klass    = rt.clsArray;
                szArrType->bits     = MakeTypeBits(kTypeSzArray);
                szArrType->fullName = argClasses[0]->thisType.fullName + "[]";
                rt.ownedTypes.push_back(szArrType);

                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {{&rt.clsInt32->thisType, "capacity"}},
                          kMethodPublic, nullptr, &Invoke_Collection_Ctor);
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Collection_Ctor);
                AddMethod(inf, "get_Count", &rt.clsInt32->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Collection_GetCount);
                AddMethod(inf, "Add", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "item"}},
                          kMethodPublic, nullptr, &Invoke_HashSet_Add);
                AddMethod(inf, "Contains", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "item"}},
                          kMethodPublic, nullptr, &Invoke_Collection_Contains);
                AddMethod(inf, "Remove", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "item"}},
                          kMethodPublic, nullptr, &Invoke_HashSet_Remove);
                AddMethod(inf, "Clear", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Collection_Clear);
                AddMethod(inf, "CopyTo", &rt.clsVoid->thisType, {{szArrType, "array"}},
                          kMethodPublic, nullptr, &Invoke_HashSet_CopyTo);
            } else if (defCls == rt.clsQueue && argc == 1) {
                inf->instanceSize = static_cast<int32_t>(kListInstSize);
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {{&rt.clsInt32->thisType, "capacity"}},
                          kMethodPublic, nullptr, &Invoke_Collection_Ctor);
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Collection_Ctor);
                AddMethod(inf, "get_Count", &rt.clsInt32->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Collection_GetCount);
                AddMethod(inf, "Enqueue", &rt.clsVoid->thisType, {{&argClasses[0]->thisType, "item"}},
                          kMethodPublic, nullptr, &Invoke_QueueStack_PushBack);
                AddMethod(inf, "Dequeue", &argClasses[0]->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Queue_Dequeue);
                AddMethod(inf, "TryDequeue", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "result"}},
                          kMethodPublic, nullptr, &Invoke_Queue_TryDequeue);
                AddMethod(inf, "Peek", &argClasses[0]->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Queue_Peek);
                AddMethod(inf, "TryPeek", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "result"}},
                          kMethodPublic, nullptr, &Invoke_Queue_TryPeek);
                AddMethod(inf, "Contains", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "item"}},
                          kMethodPublic, nullptr, &Invoke_Collection_Contains);
                AddMethod(inf, "Clear", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Collection_Clear);
            } else if (defCls == rt.clsNullable && argc == 1) {
                const size_t elemSz    = StorageSizeOf(argClasses[0]);
                const size_t elemAlign = StorageAlignOf(argClasses[0]);
                const size_t nullSz    = elemSz + elemAlign;
                inf->isValueType      = true;
                inf->isBlittable      = argClasses[0]->isBlittable;
                inf->valueSize        = static_cast<int32_t>(nullSz);
                inf->instanceSize     = static_cast<int32_t>(kObjHdr + nullSz);
                inf->arrayElementSize = static_cast<int>(nullSz);
                inf->thisType.kind    = kTypeValueType;
                inf->thisType.bits    = MakeTypeBits(kTypeValueType, 0, false, true);
            } else if (defCls == rt.clsStack && argc == 1) {
                inf->instanceSize = static_cast<int32_t>(kListInstSize);
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {{&rt.clsInt32->thisType, "capacity"}},
                          kMethodPublic, nullptr, &Invoke_Collection_Ctor);
                AddMethod(inf, ".ctor", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Collection_Ctor);
                AddMethod(inf, "get_Count", &rt.clsInt32->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Collection_GetCount);
                AddMethod(inf, "Push", &rt.clsVoid->thisType, {{&argClasses[0]->thisType, "item"}},
                          kMethodPublic, nullptr, &Invoke_QueueStack_PushBack);
                AddMethod(inf, "Pop", &argClasses[0]->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Stack_Pop);
                AddMethod(inf, "TryPop", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "result"}},
                          kMethodPublic, nullptr, &Invoke_Stack_TryPop);
                AddMethod(inf, "Peek", &argClasses[0]->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Stack_Peek);
                AddMethod(inf, "TryPeek", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "result"}},
                          kMethodPublic, nullptr, &Invoke_Stack_TryPeek);
                AddMethod(inf, "Contains", &rt.clsBoolean->thisType, {{&argClasses[0]->thisType, "item"}},
                          kMethodPublic, nullptr, &Invoke_Collection_Contains);
                AddMethod(inf, "Clear", &rt.clsVoid->thisType, {},
                          kMethodPublic, nullptr, &Invoke_Collection_Clear);
            }

            rt.ownedClasses.push_back(inf);
            rt.inflatedClassCache[cacheKey] = inf;
            resultType = &inf->thisType;
        }
    }
    return BoxValue(rt.clsType, &resultType, sizeof(resultType));
}

// -----------------------------------------------------------------------------
// Runtime Builder Helpers
// -----------------------------------------------------------------------------
static MockClass* MakeClass(MockImage* img, const char* ns, const char* name,
                            uint8_t typeKind, MockClass* parent,
                            bool isValueType = false, bool isEnum = false,
                            bool isInterface = false, int flags = kTypeAttrPublic) {
    auto* cls = new MockClass();
    cls->image = img;
    cls->ns = ns ? ns : "";
    cls->name = name ? name : "";
    cls->parent = parent;
    cls->isValueType = isValueType;
    cls->isEnum = isEnum;
    cls->isInterface = isInterface;
    cls->isAbstract = isInterface;
    cls->isBlittable = isValueType;
    cls->flags = flags;
    cls->typeToken = 0x02000001u + static_cast<uint32_t>(RT().ownedClasses.size());

    cls->thisType.data = cls;
    cls->thisType.kind = typeKind;
    cls->thisType.klass = cls;
    cls->thisType.bits = MakeTypeBits(typeKind, 0, false, isValueType);
    cls->thisType.fullName = cls->ns.empty() ? cls->name : (cls->ns + "." + cls->name);

    img->classes.push_back(cls);
    RT().ownedClasses.push_back(cls);
    return cls;
}

static MockType* MakeByRefType(MockClass* baseCls, uint16_t paramAttrs = 0) {
    auto* t = new MockType();
    t->data     = baseCls;
    t->kind     = baseCls->thisType.kind;
    t->klass    = baseCls;
    t->isByRef  = true;
    t->bits     = MakeTypeBits(baseCls->thisType.kind, paramAttrs, /*byref=*/true, baseCls->isValueType);
    t->fullName = baseCls->thisType.fullName + "&";
    RT().ownedTypes.push_back(t);
    return t;
}

static MockField* AddField(MockClass* owner, const char* name, const MockType* type,
                           size_t offset, int flags, int64_t literalVal) {
    auto* f = new MockField();
    f->name = name;
    f->type = type;
    f->parent = owner;
    f->offset = offset;
    f->flags = flags;
    f->literalValue = literalVal;
    owner->fields.push_back(f);
    RT().ownedFields.push_back(f);
    return f;
}

static MockMethod* AddMethod(MockClass* owner, const char* name, const MockType* retType,
                             std::initializer_list<std::pair<const MockType*, const char*>> params,
                             uint32_t flags, void* nativeFn,
                             MockMethodMeta::InvokeHandler handler,
                             MockMethod* placementSlot) {
    auto& rt = RT();
    auto* meta = new MockMethodMeta();
    meta->name = name;
    meta->declaringType = owner;
    meta->returnType = retType;
    meta->flags = flags;
    meta->isInstance = (flags & kMethodStatic) == 0;
    meta->handler = handler;
    meta->token = 0x06000001u + static_cast<uint32_t>(rt.ownedMethodMetas.size());
    for (auto& [t, pname] : params) {
        meta->paramTypes.push_back(t);
        meta->paramNames.emplace_back(pname ? pname : "");
    }
    rt.ownedMethodMetas.push_back(meta);

    MockMethod* m = placementSlot ? placementSlot : new MockMethod();
    *m = MockMethod{};
    m->token = meta->token;
    m->flags = flags;
    if (rt.profile.isPre2021MethodInfo) {
        // Unity <2021.2 (IL2CPP <= v27): [0]=methodPtr, [1]=invoker, [2]=name, [3]=klass, [4]=retType
        m->words[0] = nativeFn;
        m->words[1] = nullptr;
        m->words[2] = const_cast<char*>(name);
        m->words[3] = owner;
        m->words[4] = const_cast<MockType*>(retType);
    } else {
        // Unity >=2021.2 / Unity 6: [0]=methodPtr, [1]=virtualMethodPtr, [2]=invoker, [3]=name, [4]=klass, [5]=retType
        m->words[0] = nativeFn;
        m->words[1] = nativeFn;
        m->words[2] = nullptr;
        m->words[3] = const_cast<char*>(name);
        m->words[4] = owner;
        m->words[5] = const_cast<MockType*>(retType);
    }
    m->words[7] = meta;

    owner->methods.push_back(m);
    if (!placementSlot) {
        rt.ownedMethods.push_back(m);
    }
    return m;
}

static void EnsureInitialized() {
    auto& rt = RT();
    std::lock_guard lock(rt.mutex);
    if (rt.initialized) return;
    rt.initialized = true;
    rt.profile = DetectProfile();

    // 1. Setup Images & Assemblies
    rt.imgCorlib.name = "mscorlib.dll";
    rt.imgCorlib.filename = "mscorlib.dll";
    rt.imgCorlib.assembly = &rt.asmCorlib;
    rt.asmCorlib.image = &rt.imgCorlib;

    rt.imgUnity.name = "UnityEngine.CoreModule.dll";
    rt.imgUnity.filename = "UnityEngine.CoreModule.dll";
    rt.imgUnity.assembly = &rt.asmUnity;
    rt.asmUnity.image = &rt.imgUnity;

    rt.imgGame.name = "Assembly-CSharp.dll";
    rt.imgGame.filename = "Assembly-CSharp.dll";
    rt.imgGame.assembly = &rt.asmGame;
    rt.asmGame.image = &rt.imgGame;

    rt.domain.assemblies = {&rt.asmCorlib, &rt.asmUnity, &rt.asmGame};

    // 2. mscorlib.dll core types
    rt.clsObject    = MakeClass(&rt.imgCorlib, "System", "Object", kTypeObject, nullptr);
    rt.clsValueType = MakeClass(&rt.imgCorlib, "System", "ValueType", kTypeClass, rt.clsObject);
    rt.clsEnum      = MakeClass(&rt.imgCorlib, "System", "Enum", kTypeClass, rt.clsValueType);

    rt.clsVoid    = MakeClass(&rt.imgCorlib, "System", "Void",    kTypeVoid,    rt.clsValueType, true);
    rt.clsBoolean = MakeClass(&rt.imgCorlib, "System", "Boolean", kTypeBoolean, rt.clsValueType, true);
    rt.clsBoolean->valueSize = 1; rt.clsBoolean->arrayElementSize = 1;
    rt.clsChar    = MakeClass(&rt.imgCorlib, "System", "Char",    kTypeChar,    rt.clsValueType, true);
    rt.clsChar->valueSize = 2; rt.clsChar->arrayElementSize = 2;
    rt.clsSByte   = MakeClass(&rt.imgCorlib, "System", "SByte",   kTypeI1,      rt.clsValueType, true);
    rt.clsSByte->valueSize = 1; rt.clsSByte->arrayElementSize = 1;
    rt.clsByte    = MakeClass(&rt.imgCorlib, "System", "Byte",    kTypeU1,      rt.clsValueType, true);
    rt.clsByte->valueSize = 1; rt.clsByte->arrayElementSize = 1;
    rt.clsInt16   = MakeClass(&rt.imgCorlib, "System", "Int16",   kTypeI2,      rt.clsValueType, true);
    rt.clsInt16->valueSize = 2; rt.clsInt16->arrayElementSize = 2;
    rt.clsUInt16  = MakeClass(&rt.imgCorlib, "System", "UInt16",  kTypeU2,      rt.clsValueType, true);
    rt.clsUInt16->valueSize = 2; rt.clsUInt16->arrayElementSize = 2;
    rt.clsInt32   = MakeClass(&rt.imgCorlib, "System", "Int32",   kTypeI4,      rt.clsValueType, true);
    rt.clsInt32->valueSize = 4; rt.clsInt32->arrayElementSize = 4;
    rt.clsUInt32  = MakeClass(&rt.imgCorlib, "System", "UInt32",  kTypeU4,      rt.clsValueType, true);
    rt.clsUInt32->valueSize = 4; rt.clsUInt32->arrayElementSize = 4;
    rt.clsInt64   = MakeClass(&rt.imgCorlib, "System", "Int64",   kTypeI8,      rt.clsValueType, true);
    rt.clsInt64->valueSize = 8; rt.clsInt64->arrayElementSize = 8;
    rt.clsUInt64  = MakeClass(&rt.imgCorlib, "System", "UInt64",  kTypeU8,      rt.clsValueType, true);
    rt.clsUInt64->valueSize = 8; rt.clsUInt64->arrayElementSize = 8;
    rt.clsSingle  = MakeClass(&rt.imgCorlib, "System", "Single",  kTypeR4,      rt.clsValueType, true);
    rt.clsSingle->valueSize = 4; rt.clsSingle->arrayElementSize = 4;
    rt.clsDouble  = MakeClass(&rt.imgCorlib, "System", "Double",  kTypeR8,      rt.clsValueType, true);
    rt.clsDouble->valueSize = 8; rt.clsDouble->arrayElementSize = 8;
    rt.clsIntPtr  = MakeClass(&rt.imgCorlib, "System", "IntPtr",  kTypeI,       rt.clsValueType, true);
    rt.clsIntPtr->valueSize = static_cast<int32_t>(kPtrSize); rt.clsIntPtr->arrayElementSize = static_cast<int>(kPtrSize);
    rt.clsUIntPtr = MakeClass(&rt.imgCorlib, "System", "UIntPtr", kTypeU,       rt.clsValueType, true);
    rt.clsUIntPtr->valueSize = static_cast<int32_t>(kPtrSize); rt.clsUIntPtr->arrayElementSize = static_cast<int>(kPtrSize);
    rt.clsTimeSpan = MakeClass(&rt.imgCorlib, "System", "TimeSpan", kTypeValueType, rt.clsValueType, true);
    rt.clsTimeSpan->valueSize = 8; rt.clsTimeSpan->arrayElementSize = 8;
    AddField(rt.clsTimeSpan, "_ticks", &rt.clsInt64->thisType, kObjHdr + 0u, kFieldPrivate);

    rt.clsString            = MakeClass(&rt.imgCorlib, "System", "String", kTypeString, rt.clsObject);
    rt.clsType              = MakeClass(&rt.imgCorlib, "System", "Type", kTypeClass, rt.clsObject);
    rt.clsArray             = MakeClass(&rt.imgCorlib, "System", "Array", kTypeClass, rt.clsObject);
    rt.clsException         = MakeClass(&rt.imgCorlib, "System", "Exception", kTypeClass, rt.clsObject);
    rt.clsDelegate          = MakeClass(&rt.imgCorlib, "System", "Delegate", kTypeClass, rt.clsObject);
    rt.clsDelegate->instanceSize = static_cast<int32_t>(kObjHdr + 8u * kPtrSize);
    AddField(rt.clsDelegate, "method_ptr",          &rt.clsIntPtr->thisType,  kObjHdr + 0u * kPtrSize, kFieldPrivate);
    AddField(rt.clsDelegate, "invoke_impl",         &rt.clsIntPtr->thisType,  kObjHdr + 1u * kPtrSize, kFieldPrivate);
    AddField(rt.clsDelegate, "m_target",            &rt.clsObject->thisType,  kObjHdr + 2u * kPtrSize, kFieldPrivate);
    AddField(rt.clsDelegate, "method",              &rt.clsIntPtr->thisType,  kObjHdr + 3u * kPtrSize, kFieldPrivate);
    AddField(rt.clsDelegate, "delegate_trampoline", &rt.clsIntPtr->thisType,  kObjHdr + 4u * kPtrSize, kFieldPrivate);
    AddField(rt.clsDelegate, "extra_arg",           &rt.clsIntPtr->thisType,  kObjHdr + 5u * kPtrSize, kFieldPrivate);
    AddField(rt.clsDelegate, "method_code",         &rt.clsIntPtr->thisType,  kObjHdr + 6u * kPtrSize, kFieldPrivate);
    AddField(rt.clsDelegate, "method_is_virtual",   &rt.clsBoolean->thisType, kObjHdr + 7u * kPtrSize, kFieldPrivate);

    rt.clsMulticastDelegate = MakeClass(&rt.imgCorlib, "System", "MulticastDelegate", kTypeClass, rt.clsDelegate);
    rt.clsMulticastDelegate->instanceSize = static_cast<int32_t>(kObjHdr + 9u * kPtrSize);
    AddField(rt.clsMulticastDelegate, "delegates", &rt.clsArray->thisType, kObjHdr + 8u * kPtrSize, kFieldPrivate);

    // System.Type::MakeGenericType(Type[]) for generic inflation
    AddMethod(rt.clsType, "MakeGenericType", &rt.clsType->thisType,
              {{&rt.clsArray->thisType, "typeArguments"}},
              kMethodPublic, nullptr, &Invoke_Type_MakeGenericType);

    // System.Nullable`1 (CoreFX vs Mono layout determined by active SX_MOCK_PROFILE)
    rt.clsNullable = MakeClass(&rt.imgCorlib, "System", "Nullable`1", kTypeValueType, rt.clsValueType, true);
    rt.clsNullable->isGeneric = true;
    rt.clsNullable->valueSize = 8;
    if (rt.profile.isMonoNullableLayout) {
        rt.fNullableValue    = AddField(rt.clsNullable, "value",    &rt.clsInt32->thisType,   0, kFieldPrivate);
        rt.fNullableHasValue = AddField(rt.clsNullable, "hasValue", &rt.clsBoolean->thisType, 4, kFieldPrivate);
    } else {
        rt.fNullableHasValue = AddField(rt.clsNullable, "hasValue", &rt.clsBoolean->thisType, 0, kFieldPrivate);
        rt.fNullableValue    = AddField(rt.clsNullable, "value",    &rt.clsInt32->thisType,   4, kFieldPrivate);
    }

    // Populate System.Object virtual methods & vtable slots for VTableHook + ProbeMethodAbi
    const bool useSlab = rt.profile.useContiguousUnity6Slab;
    auto* mEquals = AddMethod(rt.clsObject, "Equals", &rt.clsBoolean->thisType,
                              {{&rt.clsObject->thisType, "obj"}},
                              kMethodPublic | kMethodVirtual,
                              reinterpret_cast<void*>(&Mock_Object_Equals),
                              nullptr,
                              useSlab ? &rt.objectMethodSlab[0] : nullptr);
    auto* mHash = AddMethod(rt.clsObject, "GetHashCode", &rt.clsInt32->thisType,
                            {},
                            kMethodPublic | kMethodVirtual,
                            reinterpret_cast<void*>(&Mock_Object_GetHashCode),
                            nullptr,
                            useSlab ? &rt.objectMethodSlab[1] : nullptr);
    auto* mToStr = AddMethod(rt.clsObject, "ToString", &rt.clsString->thisType,
                             {},
                             kMethodPublic | kMethodVirtual,
                             reinterpret_cast<void*>(&Mock_Object_ToString),
                             nullptr,
                             useSlab ? &rt.objectMethodSlab[2] : nullptr);
    auto* mFinalize = AddMethod(rt.clsObject, "Finalize", &rt.clsVoid->thisType,
                                {},
                                kMethodPublic | kMethodVirtual,
                                reinterpret_cast<void*>(&Mock_Object_Finalize),
                                nullptr,
                                useSlab ? &rt.objectMethodSlab[3] : nullptr);
    rt.clsObject->vtable[0] = {mEquals->MethodPointer(), mEquals};
    rt.clsObject->vtable[1] = {mHash->MethodPointer(), mHash};
    rt.clsObject->vtable[2] = {mToStr->MethodPointer(), mToStr};
    rt.clsObject->vtable[3] = {mFinalize->MethodPointer(), mFinalize};

    // List`1 and Dictionary`2 for RuntimeLayout probing
    rt.clsList = MakeClass(&rt.imgCorlib, "System.Collections.Generic", "List`1", kTypeClass, rt.clsObject);
    rt.clsList->isGeneric = true;
    rt.clsList->instanceSize = static_cast<int32_t>(kListInstSize);
    AddField(rt.clsList, "_items", &rt.clsArray->thisType, kListItemsOff, kFieldPrivate);
    AddField(rt.clsList, "_size", &rt.clsInt32->thisType, kListSizeOff, kFieldPrivate);
    AddField(rt.clsList, "_version", &rt.clsInt32->thisType, kListVersionOff, kFieldPrivate);

    rt.clsDictionary = MakeClass(&rt.imgCorlib, "System.Collections.Generic", "Dictionary`2", kTypeClass, rt.clsObject);
    rt.clsDictionary->isGeneric = true;
    rt.clsDictionary->instanceSize = static_cast<int32_t>(kDictInstSize);
    const bool monoDict = rt.profile.isMonoDictionaryNames;
    AddField(rt.clsDictionary, monoDict ? "buckets" : "_buckets", &rt.clsArray->thisType, kDictBucketsOff, kFieldPrivate);
    AddField(rt.clsDictionary, monoDict ? "entries" : "_entries", &rt.clsArray->thisType, kDictEntriesOff, kFieldPrivate);
    AddField(rt.clsDictionary, monoDict ? "count" : "_count", &rt.clsInt32->thisType, kDictCountOff, kFieldPrivate);
    AddField(rt.clsDictionary, monoDict ? "freeCount" : "_freeCount", &rt.clsInt32->thisType, kDictFreeCountOff, kFieldPrivate);
    AddField(rt.clsDictionary, monoDict ? "version" : "_version", &rt.clsInt32->thisType, kDictVersionOff, kFieldPrivate);

    rt.clsHashSet = MakeClass(&rt.imgCorlib, "System.Collections.Generic", "HashSet`1", kTypeClass, rt.clsObject);
    rt.clsHashSet->isGeneric = true;
    rt.clsHashSet->instanceSize = static_cast<int32_t>(kListInstSize);

    rt.clsQueue = MakeClass(&rt.imgCorlib, "System.Collections.Generic", "Queue`1", kTypeClass, rt.clsObject);
    rt.clsQueue->isGeneric = true;
    rt.clsQueue->instanceSize = static_cast<int32_t>(kListInstSize);

    rt.clsStack = MakeClass(&rt.imgCorlib, "System.Collections.Generic", "Stack`1", kTypeClass, rt.clsObject);
    rt.clsStack->isGeneric = true;
    rt.clsStack->instanceSize = static_cast<int32_t>(kListInstSize);

    // 3. UnityEngine.CoreModule.dll
    rt.clsUnityObject = MakeClass(&rt.imgUnity, "UnityEngine", "Object", kTypeClass, rt.clsObject);
    AddField(rt.clsUnityObject, "m_CachedPtr", &rt.clsIntPtr->thisType, kUnityCachedPtrOff, kFieldPrivate);
    AddMethod(rt.clsUnityObject, "get_name", &rt.clsString->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_UnityObject_GetName), &Invoke_UnityObject_GetName);

    rt.clsGameObject    = MakeClass(&rt.imgUnity, "UnityEngine", "GameObject", kTypeClass, rt.clsUnityObject);
    rt.clsGameObject->instanceSize = static_cast<int32_t>(kObjHdr + 2u * kPtrSize);
    rt.clsGameObject->arrayElementSize = static_cast<int>(kPtrSize);
    rt.clsComponent     = MakeClass(&rt.imgUnity, "UnityEngine", "Component", kTypeClass, rt.clsUnityObject);
    rt.clsComponent->instanceSize = static_cast<int32_t>(kObjHdr + 2u * kPtrSize);
    rt.clsTransform     = MakeClass(&rt.imgUnity, "UnityEngine", "Transform", kTypeClass, rt.clsComponent);
    rt.clsTransform->instanceSize = static_cast<int32_t>(kObjHdr + 2u * kPtrSize);
    rt.clsBehaviour     = MakeClass(&rt.imgUnity, "UnityEngine", "Behaviour", kTypeClass, rt.clsComponent);
    rt.clsBehaviour->instanceSize = static_cast<int32_t>(kObjHdr + 2u * kPtrSize);
    rt.clsMonoBehaviour = MakeClass(&rt.imgUnity, "UnityEngine", "MonoBehaviour", kTypeClass, rt.clsBehaviour);

    AddMethod(rt.clsComponent, "get_gameObject", &rt.clsGameObject->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Component_GetGameObject), &Invoke_Component_GetGameObject);
    AddMethod(rt.clsBehaviour, "get_enabled", &rt.clsBoolean->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Behaviour_GetEnabled), &Invoke_Behaviour_GetEnabled);
    AddMethod(rt.clsBehaviour, "set_enabled", &rt.clsVoid->thisType, {{&rt.clsBoolean->thisType, "value"}},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Behaviour_SetEnabled), &Invoke_Behaviour_SetEnabled);
    AddMethod(rt.clsBehaviour, "get_isActiveAndEnabled", &rt.clsBoolean->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Behaviour_IsActiveAndEnabled), &Invoke_Behaviour_IsActiveAndEnabled);

    AddMethod(rt.clsTransform, "Find", &rt.clsTransform->thisType, {{&rt.clsString->thisType, "n"}},
              kMethodPublic, nullptr, &Invoke_Transform_Find);
    AddMethod(rt.clsTransform, "get_parent", &rt.clsTransform->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Transform_GetParent));
    AddMethod(rt.clsTransform, "get_childCount", &rt.clsInt32->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Transform_GetChildCount));
    AddMethod(rt.clsTransform, "GetChild", &rt.clsTransform->thisType, {{&rt.clsInt32->thisType, "index"}},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Transform_GetChild));

    AddMethod(rt.clsGameObject, "get_transform", &rt.clsTransform->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_GameObject_GetTransform), &Invoke_GameObject_GetTransform);
    AddMethod(rt.clsGameObject, "Find", &rt.clsGameObject->thisType, {{&rt.clsString->thisType, "name"}},
              kMethodPublic | kMethodStatic, nullptr, &Invoke_GameObject_Find);

    rt.clsScene = MakeClass(&rt.imgUnity, "UnityEngine.SceneManagement", "Scene", kTypeValueType, rt.clsValueType, true);
    rt.clsScene->valueSize = 4;
    AddField(rt.clsScene, "m_Handle", &rt.clsInt32->thisType, 0, kFieldPrivate);
    AddMethod(rt.clsScene, "IsValid", &rt.clsBoolean->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Scene_IsValid), &Invoke_Scene_IsValid);
    AddMethod(rt.clsScene, "get_name", &rt.clsString->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Scene_GetName), &Invoke_Scene_GetName);
    // Deliberately leave get_path with nativeFn=nullptr alongside GetRootGameObjects so CallSceneMethod
    // exercises BOTH direct unboxed (&h) methodPointer AND boxed il2cpp_value_box + runtime_invoke paths!
    AddMethod(rt.clsScene, "get_path", &rt.clsString->thisType, {},
              kMethodPublic, nullptr, &Invoke_Scene_GetPath);
    AddMethod(rt.clsScene, "get_buildIndex", &rt.clsInt32->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Scene_GetBuildIndex), &Invoke_Scene_GetBuildIndex);
    AddMethod(rt.clsScene, "get_isLoaded", &rt.clsBoolean->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Scene_GetIsLoaded), &Invoke_Scene_GetIsLoaded);
    AddMethod(rt.clsScene, "get_rootCount", &rt.clsInt32->thisType, {},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Scene_GetRootCount), &Invoke_Scene_GetRootCount);
    AddMethod(rt.clsScene, "GetRootGameObjects", &rt.clsArray->thisType, {},
              kMethodPublic, nullptr, &Invoke_Scene_GetRootGameObjects);

    rt.clsSceneManager = MakeClass(&rt.imgUnity, "UnityEngine.SceneManagement", "SceneManager", kTypeClass, rt.clsObject);
    AddMethod(rt.clsSceneManager, "get_sceneCount", &rt.clsInt32->thisType, {},
              kMethodPublic | kMethodStatic,
              rt.profile.isPre2021MethodInfo
                  ? reinterpret_cast<void*>(&Mock_SceneManager_GetSceneCount_Mono)
                  : reinterpret_cast<void*>(&Mock_SceneManager_GetSceneCount_Modern),
              &Invoke_SceneManager_GetSceneCount);
    AddMethod(rt.clsSceneManager, "GetActiveScene", &rt.clsScene->thisType, {},
              kMethodPublic | kMethodStatic,
              rt.profile.isPre2021MethodInfo
                  ? reinterpret_cast<void*>(&Mock_SceneManager_GetActiveScene_Mono)
                  : reinterpret_cast<void*>(&Mock_SceneManager_GetActiveScene_Modern),
              &Invoke_SceneManager_GetActiveScene);
    AddMethod(rt.clsSceneManager, "GetSceneAt", &rt.clsScene->thisType, {{&rt.clsInt32->thisType, "index"}},
              kMethodPublic | kMethodStatic,
              rt.profile.isPre2021MethodInfo
                  ? reinterpret_cast<void*>(&Mock_SceneManager_GetSceneAt_Mono)
                  : reinterpret_cast<void*>(&Mock_SceneManager_GetSceneAt_Modern),
              &Invoke_SceneManager_GetSceneAt);

    // Pre-wire a 2-root scene hierarchy (active Canvas/HUD/{HealthBar,HiddenIcon} + inactive HiddenRoot/SecretPanel)
    {
        uintptr_t nextNativePtr = static_cast<uintptr_t>(0x20000010u);
        auto makeNode = [&](const char* nodeName, bool active, MockObject* parentTr) -> MockObject* {
            auto* goMem = static_cast<uint8_t*>(std::calloc(1, static_cast<size_t>(rt.clsGameObject->instanceSize)));
            auto* go    = reinterpret_cast<MockObject*>(goMem);
            go->klass   = rt.clsGameObject;
            void* goNat = reinterpret_cast<void*>(nextNativePtr);
            nextNativePtr += 0x10u;
            std::memcpy(goMem + kUnityCachedPtrOff, &goNat, sizeof(goNat));
            rt.heapObjects.push_back(go);

            auto* trMem = static_cast<uint8_t*>(std::calloc(1, static_cast<size_t>(rt.clsTransform->instanceSize)));
            auto* tr    = reinterpret_cast<MockObject*>(trMem);
            tr->klass   = rt.clsTransform;
            void* trNat = reinterpret_cast<void*>(nextNativePtr);
            nextNativePtr += 0x10u;
            std::memcpy(trMem + kUnityCachedPtrOff, &trNat, sizeof(trNat));
            rt.heapObjects.push_back(tr);

            rt.unityNames[go]    = nodeName;
            rt.unityNames[tr]    = nodeName;
            rt.goToTransform[go] = tr;
            rt.transformToGo[tr] = go;
            rt.goActiveSelf[go]  = active;
            rt.allGameObjects.push_back(go);
            if (parentTr) {
                rt.transformParent[tr] = parentTr;
                rt.transformChildren[parentTr].push_back(tr);
            } else {
                rt.sceneRoots.push_back(go);
            }
            return tr;
        };

        MockObject* trCanvas = makeNode("Canvas", true, nullptr);
        MockObject* trHud    = makeNode("HUD", true, trCanvas);
        (void)makeNode("HealthBar", true, trHud);
        (void)makeNode("HiddenIcon", false, trHud);

        MockObject* trHiddenRoot = makeNode("HiddenRoot", false, nullptr);
        (void)makeNode("SecretPanel", false, trHiddenRoot);
    }

    rt.clsVector2 = MakeClass(&rt.imgUnity, "UnityEngine", "Vector2", kTypeValueType, rt.clsValueType, true);
    rt.clsVector2->valueSize = 8;
    AddField(rt.clsVector2, "x", &rt.clsSingle->thisType, kObjHdr + 0u, kFieldPublic);
    AddField(rt.clsVector2, "y", &rt.clsSingle->thisType, kObjHdr + 4u, kFieldPublic);

    rt.clsVector3 = MakeClass(&rt.imgUnity, "UnityEngine", "Vector3", kTypeValueType, rt.clsValueType, true);
    rt.clsVector3->valueSize = 12;
    AddField(rt.clsVector3, "x", &rt.clsSingle->thisType, 0, kFieldPublic);
    AddField(rt.clsVector3, "y", &rt.clsSingle->thisType, 4, kFieldPublic);
    AddField(rt.clsVector3, "z", &rt.clsSingle->thisType, 8, kFieldPublic);

    rt.clsColor32 = MakeClass(&rt.imgUnity, "UnityEngine", "Color32", kTypeValueType, rt.clsValueType, true);
    rt.clsColor32->valueSize = 4;
    rt.clsColor32->arrayElementSize = 4;
    AddField(rt.clsColor32, "r", &rt.clsByte->thisType, kObjHdr + 0u, kFieldPublic);
    AddField(rt.clsColor32, "g", &rt.clsByte->thisType, kObjHdr + 1u, kFieldPublic);
    AddField(rt.clsColor32, "b", &rt.clsByte->thisType, kObjHdr + 2u, kFieldPublic);
    AddField(rt.clsColor32, "a", &rt.clsByte->thisType, kObjHdr + 3u, kFieldPublic);

    rt.clsCollider = MakeClass(&rt.imgUnity, "UnityEngine", "Collider", kTypeClass, rt.clsComponent);
    rt.clsCollider->instanceSize = static_cast<int32_t>(kObjHdr + 2u * kPtrSize);
    {
        auto* colMem = static_cast<uint8_t*>(std::calloc(1, static_cast<size_t>(rt.clsCollider->instanceSize)));
        auto* col    = reinterpret_cast<MockObject*>(colMem);
        col->klass   = rt.clsCollider;
        void* colNat = reinterpret_cast<void*>(static_cast<uintptr_t>(0x2000BEE0u));
        std::memcpy(colMem + kUnityCachedPtrOff, &colNat, sizeof(colNat));
        rt.unityNames[col] = "MockHitCollider";
        rt.mockColliderObj = col;
        rt.heapObjects.push_back(col);
    }

    // RaycastHit (3D) & Physics: value-type fields use real IL2CPP boxed offsets (kObjHdr + structOffset)!
    rt.clsRaycastHit = MakeClass(&rt.imgUnity, "UnityEngine", "RaycastHit", kTypeValueType, rt.clsValueType, true);
    rt.clsRaycastHit->valueSize    = static_cast<int32_t>(sizeof(MockRaycastHit));
    rt.clsRaycastHit->instanceSize = static_cast<int32_t>(kObjHdr + sizeof(MockRaycastHit));
    AddField(rt.clsRaycastHit, "m_Point",    &rt.clsVector3->thisType, kObjHdr + 0u,  kFieldPrivate);
    AddField(rt.clsRaycastHit, "m_Normal",   &rt.clsVector3->thisType, kObjHdr + 12u, kFieldPrivate);
    AddField(rt.clsRaycastHit, "m_Distance", &rt.clsSingle->thisType,  kObjHdr + 24u, kFieldPrivate);
    AddField(rt.clsRaycastHit, "m_UV",       &rt.clsVector2->thisType, kObjHdr + 28u, kFieldPrivate);
    AddField(rt.clsRaycastHit, "m_Collider", &rt.clsInt32->thisType,   kObjHdr + 36u, kFieldPrivate);
    rt.mRaycastHitGetCol = AddMethod(rt.clsRaycastHit, "get_collider", &rt.clsCollider->thisType, {},
                                     kMethodPublic,
                                     reinterpret_cast<void*>(&Mock_RaycastHit_GetCollider),
                                     &Invoke_RaycastHit_GetCollider);

    rt.clsPhysics = MakeClass(&rt.imgUnity, "UnityEngine", "Physics", kTypeClass, rt.clsObject);
    MockType* refRaycastHit = MakeByRefType(rt.clsRaycastHit);
    AddMethod(rt.clsPhysics, "Raycast", &rt.clsBoolean->thisType,
              {{&rt.clsVector3->thisType, "origin"},
               {&rt.clsVector3->thisType, "direction"},
               {refRaycastHit, "hitInfo"},
               {&rt.clsSingle->thisType, "maxDistance"},
               {&rt.clsInt32->thisType, "layerMask"}},
              kMethodPublic | kMethodStatic, nullptr, &Invoke_Physics_Raycast5);

    // RaycastHit2D (2D) & Physics2D: default nativeFn=nullptr exercises boxed il2cpp_runtime_invoke!
    rt.clsRaycastHit2D = MakeClass(&rt.imgUnity, "UnityEngine", "RaycastHit2D", kTypeValueType, rt.clsValueType, true);
    rt.clsRaycastHit2D->valueSize    = static_cast<int32_t>(sizeof(MockRaycastHit2D));
    rt.clsRaycastHit2D->instanceSize = static_cast<int32_t>(kObjHdr + sizeof(MockRaycastHit2D));
    AddField(rt.clsRaycastHit2D, "m_Point",    &rt.clsVector2->thisType, kObjHdr + 0u,  kFieldPrivate);
    AddField(rt.clsRaycastHit2D, "m_Normal",   &rt.clsVector2->thisType, kObjHdr + 8u,  kFieldPrivate);
    AddField(rt.clsRaycastHit2D, "m_Distance", &rt.clsSingle->thisType,  kObjHdr + 16u, kFieldPrivate);
    AddField(rt.clsRaycastHit2D, "m_Fraction", &rt.clsSingle->thisType,  kObjHdr + 20u, kFieldPrivate);
    AddField(rt.clsRaycastHit2D, "m_Collider", &rt.clsInt32->thisType,   kObjHdr + 24u, kFieldPrivate);
    rt.mRaycastHit2DGetCol = AddMethod(rt.clsRaycastHit2D, "get_collider", &rt.clsComponent->thisType, {},
                                       kMethodPublic,
                                       nullptr,
                                       &Invoke_RaycastHit2D_GetCollider);

    rt.clsPhysics2D = MakeClass(&rt.imgUnity, "UnityEngine", "Physics2D", kTypeClass, rt.clsObject);
    AddMethod(rt.clsPhysics2D, "Raycast", &rt.clsRaycastHit2D->thisType,
              {{&rt.clsVector2->thisType, "origin"},
               {&rt.clsVector2->thisType, "direction"},
               {&rt.clsSingle->thisType, "distance"},
               {&rt.clsInt32->thisType, "layerMask"}},
              kMethodPublic | kMethodStatic, nullptr, &Invoke_Physics2D_Raycast4);

    rt.clsApplication = MakeClass(&rt.imgUnity, "UnityEngine", "Application", kTypeClass, rt.clsObject);
    AddMethod(rt.clsApplication, "get_version", &rt.clsString->thisType, {},
              kMethodPublic | kMethodStatic, nullptr, &Invoke_AppVersion);

    // 4. Assembly-CSharp.dll
    rt.clsDamageType = MakeClass(&rt.imgGame, "Game", "DamageType", kTypeValueType, rt.clsEnum, true, true, false,
                                 kTypeAttrPublic | kTypeAttrSealed);
    rt.clsDamageType->enumBaseType = &rt.clsInt32->thisType;
    rt.clsDamageType->valueSize = 4;
    AddField(rt.clsDamageType, "value__",  &rt.clsInt32->thisType,      0, kFieldPublic);
    AddField(rt.clsDamageType, "Physical", &rt.clsDamageType->thisType, 0, kFieldPublic | kFieldStatic | kFieldLiteral, 0);
    AddField(rt.clsDamageType, "Fire",     &rt.clsDamageType->thisType, 0, kFieldPublic | kFieldStatic | kFieldLiteral, 1);
    AddField(rt.clsDamageType, "Ice",      &rt.clsDamageType->thisType, 0, kFieldPublic | kFieldStatic | kFieldLiteral, 2);
    AddField(rt.clsDamageType, "True",     &rt.clsDamageType->thisType, 0, kFieldPublic | kFieldStatic | kFieldLiteral, 99);

    rt.clsIDamageable = MakeClass(&rt.imgGame, "Game", "IDamageable", kTypeClass, nullptr, false, false, true,
                                  kTypeAttrPublic | kTypeAttrInterface | kTypeAttrAbstract);

    rt.clsPlayer = MakeClass(&rt.imgGame, "Game", "Player", kTypeClass, rt.clsMonoBehaviour);
    rt.clsPlayer->instanceSize = static_cast<int32_t>(kPlayerInstSize);
    rt.clsPlayer->hasReferences = true;
    rt.clsPlayer->interfaces.push_back(rt.clsIDamageable);

    AddField(rt.clsPlayer, "health", &rt.clsInt32->thisType, kPlayerHealthOff, kFieldPublic);
    AddField(rt.clsPlayer, "speed", &rt.clsSingle->thisType, kPlayerSpeedOff, kFieldPublic);
    AddField(rt.clsPlayer, "playerName", &rt.clsString->thisType, kPlayerNameOff, kFieldPublic);
    AddField(rt.clsPlayer, "resistance", &rt.clsDamageType->thisType, kPlayerResOff, kFieldPublic);
    // Obfuscated UTF-8 field name (non-ASCII bytes: "\xE3\x81\x82\xE3\x81\x84")
    AddField(rt.clsPlayer, "\xE3\x81\x82\xE3\x81\x84", &rt.clsSingle->thisType, kPlayerObfOff, kFieldPrivate);
    AddField(rt.clsPlayer, "ownerGo", &rt.clsGameObject->thisType, kPlayerOwnerGoOff, kFieldPublic);
    AddField(rt.clsPlayer, "ally", &rt.clsPlayer->thisType, kPlayerAllyOff, kFieldPublic);
    auto* fTotal = AddField(rt.clsPlayer, "totalPlayers", &rt.clsInt32->thisType, 0, kFieldPublic | kFieldStatic);
    int32_t initTotal = 7;
    std::memcpy(fTotal->staticStorage, &initTotal, sizeof(initTotal));
    std::memcpy(rt.clsPlayer->staticData, &initTotal, sizeof(initTotal));

    auto* mTakeDmg = AddMethod(rt.clsPlayer, "TakeDamage", &rt.clsInt32->thisType,
                               {{&rt.clsInt32->thisType, "amount"}},
                               kMethodPublic | kMethodVirtual,
                               reinterpret_cast<void*>(&Mock_Player_TakeDamage),
                               &Invoke_TakeDamage);
    void* computeBonusFn = rt.profile.isPre2021MethodInfo
                               ? reinterpret_cast<void*>(&Mock_Player_ComputeBonus_Mono)
                               : reinterpret_cast<void*>(&Mock_Player_ComputeBonus_Modern);
    AddMethod(rt.clsPlayer, "ComputeBonus", &rt.clsInt32->thisType,
              {{&rt.clsInt32->thisType, "baseVal"}, {&rt.clsInt32->thisType, "mult"}},
              kMethodPublic | kMethodStatic,
              computeBonusFn,
              &Invoke_ComputeBonus);
    auto* mGetName = AddMethod(rt.clsPlayer, "get_Name", &rt.clsString->thisType, {},
                               kMethodPublic, reinterpret_cast<void*>(&Mock_Player_GetName), &Invoke_GetName);
    auto* mSetName = AddMethod(rt.clsPlayer, "set_Name", &rt.clsVoid->thisType,
                               {{&rt.clsString->thisType, "value"}},
                               kMethodPublic, reinterpret_cast<void*>(&Mock_Player_SetName), &Invoke_SetName);
    auto* mAddEv = AddMethod(rt.clsPlayer, "add_OnDamaged", &rt.clsVoid->thisType,
                             {{&rt.clsDelegate->thisType, "value"}},
                             kMethodPublic, reinterpret_cast<void*>(&Mock_Player_AddOnDamaged), &Invoke_AddOnDamaged);
    auto* mRemEv = AddMethod(rt.clsPlayer, "remove_OnDamaged", &rt.clsVoid->thisType,
                             {{&rt.clsDelegate->thisType, "value"}},
                             kMethodPublic, reinterpret_cast<void*>(&Mock_Player_RemoveOnDamaged), &Invoke_RemoveOnDamaged);
    auto* mRaiseEv = AddMethod(rt.clsPlayer, "raise_OnDamaged", &rt.clsVoid->thisType, {},
                               kMethodPublic, reinterpret_cast<void*>(&Mock_Player_RaiseOnDamaged));
    // Obfuscated UTF-8 method name
    AddMethod(rt.clsPlayer, "\xE3\x81\x86\xE3\x81\x88", &rt.clsSingle->thisType,
              {{&rt.clsInt32->thisType, "a"}, {&rt.clsSingle->thisType, "b"}},
              kMethodPublic, reinterpret_cast<void*>(&Mock_Player_ObfMethod), &Invoke_ObfMethod);

    // Populate Player vtable (inherit Object slots 0..3, plus TakeDamage at slot 4)
    rt.clsPlayer->vtable[0] = rt.clsObject->vtable[0];
    rt.clsPlayer->vtable[1] = rt.clsObject->vtable[1];
    rt.clsPlayer->vtable[2] = rt.clsObject->vtable[2];
    rt.clsPlayer->vtable[3] = rt.clsObject->vtable[3];
    rt.clsPlayer->vtable[4] = {mTakeDmg->MethodPointer(), mTakeDmg};

    auto* propName = new MockProperty();
    propName->name = "Name";
    propName->parent = rt.clsPlayer;
    propName->getter = mGetName;
    propName->setter = mSetName;
    rt.clsPlayer->properties.push_back(propName);
    rt.ownedProperties.push_back(propName);

    auto* evDamaged = new MockEvent();
    evDamaged->name = "OnDamaged";
    evDamaged->type = &rt.clsDelegate->thisType;
    evDamaged->parent = rt.clsPlayer;
    evDamaged->add = mAddEv;
    evDamaged->remove = mRemEv;
    evDamaged->raise = mRaiseEv;
    rt.clsPlayer->events.push_back(evDamaged);
    rt.ownedEvents.push_back(evDamaged);

    // Nested class: Game.Player.Stats
    rt.clsPlayerStats = MakeClass(&rt.imgGame, "Game", "Stats", kTypeClass, rt.clsObject,
                                  false, false, false, kTypeAttrNestedPub);
    rt.clsPlayerStats->declaringType = rt.clsPlayer;
    rt.clsPlayer->nestedTypes.push_back(rt.clsPlayerStats);
    AddField(rt.clsPlayerStats, "level", &rt.clsInt32->thisType, kObjHdr, kFieldPublic);

    // Derived class: Game.BossPlayer (inherits Game.Player + TakeDamage vtable slot & IDamageable)
    rt.clsBossPlayer = MakeClass(&rt.imgGame, "Game", "BossPlayer", kTypeClass, rt.clsPlayer);
    rt.clsBossPlayer->instanceSize = static_cast<int32_t>(kBossInstSize);
    rt.clsBossPlayer->hasReferences = true;
    rt.clsBossPlayer->vtable[0] = rt.clsPlayer->vtable[0];
    rt.clsBossPlayer->vtable[1] = rt.clsPlayer->vtable[1];
    rt.clsBossPlayer->vtable[2] = rt.clsPlayer->vtable[2];
    rt.clsBossPlayer->vtable[3] = rt.clsPlayer->vtable[3];
    rt.clsBossPlayer->vtable[4] = rt.clsPlayer->vtable[4];
    AddField(rt.clsBossPlayer, "phase", &rt.clsInt32->thisType, kBossPhaseOff, kFieldPublic);

    // Obfuscated class for ClassQuery structural discovery
    rt.clsObfClass = MakeClass(&rt.imgGame, "", "\xE3\x82\xA2\xE3\x82\xA4", kTypeClass, rt.clsMonoBehaviour);
    AddField(rt.clsObfClass, "\xE3\x82\xA6", &rt.clsInt32->thisType, kPlayerHealthOff, kFieldPrivate);
    AddField(rt.clsObfClass, "\xE3\x82\xA8", &rt.clsDouble->thisType, AlignUpConst(kPlayerHealthOff + 4u, 8u), kFieldPrivate);
    AddMethod(rt.clsObfClass, "\xE3\x82\xAA", &rt.clsBoolean->thisType,
              {{&rt.clsInt32->thisType, "p0"}, {&rt.clsSingle->thisType, "p1"}},
              kMethodPublic, reinterpret_cast<void*>(&Mock_ObfClass_Check));

    // Collision probe class (inherits System.Object) for Pattern Collision Linter verification:
    // 2 colliding obfuscated private Int32 fields + 2 colliding obfuscated public Void(Int32) methods = 4 collisions
    MockClass* clsCollisionProbe = MakeClass(&rt.imgGame, "Game", "CollisionProbe", kTypeClass, rt.clsObject);
    AddField(clsCollisionProbe, "\xE3\x82\xB0", &rt.clsInt32->thisType, kObjHdr, kFieldPrivate);
    AddField(clsCollisionProbe, "\xE3\x82\xB2", &rt.clsInt32->thisType, kObjHdr + 4u, kFieldPrivate);
    AddMethod(clsCollisionProbe, "\xE3\x82\xB4", &rt.clsVoid->thisType,
              {{&rt.clsInt32->thisType, "x"}}, kMethodPublic, nullptr);
    AddMethod(clsCollisionProbe, "\xE3\x82\xB6", &rt.clsVoid->thisType,
              {{&rt.clsInt32->thisType, "y"}}, kMethodPublic, nullptr);

    // Populate raw non-object BoehmGC junk blocks (dereferencing word-0 would AV!)
    const uintptr_t badKlassPtr = (sizeof(void*) == 8)
                                      ? static_cast<uintptr_t>(0x0000DEAD0000BEEFULL)
                                      : static_cast<uintptr_t>(0xDEAD0000u);
    const uintptr_t lowKlassPtr = static_cast<uintptr_t>(0x00000040u);
    std::memcpy(rt.gcJunkBadPtr, &badKlassPtr, sizeof(badKlassPtr));
    std::memcpy(rt.gcJunkLowPtr, &lowKlassPtr, sizeof(lowKlassPtr));
    std::memcpy(rt.gcJunkAscii, "GC_malloc_atomic_raw_block_no_klass_ptr", 40);

    // Large-object & exact-page classes for BoehmGC hblk scanner tests
    rt.clsLargeBuffer = MakeClass(&rt.imgGame, "Game", "LargeBuffer", kTypeClass, rt.clsObject);
    rt.clsLargeBuffer->instanceSize = 3000;
    AddField(rt.clsLargeBuffer, "tag", &rt.clsInt32->thisType, kObjHdr, kFieldPublic);

    rt.clsExactPageBuffer = MakeClass(&rt.imgGame, "Game", "ExactPageBuffer", kTypeClass, rt.clsObject);
    rt.clsExactPageBuffer->instanceSize = 4096;
    AddField(rt.clsExactPageBuffer, "tag", &rt.clsInt32->thisType, kObjHdr, kFieldPublic);

    // Static inspector probe class: normal static, HasFieldRVA static, and OOB static
    rt.clsStaticInspectProbe = MakeClass(&rt.imgGame, "Game", "StaticInspectProbe", kTypeClass, rt.clsObject);
    auto* fStaticNormal = AddField(rt.clsStaticInspectProbe, "validCount", &rt.clsInt32->thisType, 0, kFieldPublic | kFieldStatic);
    const int32_t validStaticVal = 4242;
    std::memcpy(fStaticNormal->staticStorage, &validStaticVal, sizeof(validStaticVal));
    std::memcpy(rt.clsStaticInspectProbe->staticData, &validStaticVal, sizeof(validStaticVal));
    AddField(rt.clsStaticInspectProbe, "rvaBlob", &rt.clsInt32->thisType, 0x007FFF00u, kFieldPublic | kFieldStatic | kFieldHasFieldRVA);
    AddField(rt.clsStaticInspectProbe, "oobStatic", &rt.clsInt32->thisType, 512u, kFieldPublic | kFieldStatic);

    // Phase 2b regression probe hierarchy:
    // - Static reference/value/literal fields
    // - ByRef (int&, String&, Object&) direct & runtime-only methods + IntPtr (void*) + Nullable<Int32>
    // - Virtual ComputeScore with one non-overriding subclass (Phase2bDerivedInherited) and
    //   one overriding subclass (Phase2bDerivedOverride) for VTableHook propagateSubclasses testing!
    rt.clsPhase2bProbe = MakeClass(&rt.imgGame, "Game", "Phase2bProbe", kTypeClass, rt.clsObject);
    rt.clsPhase2bProbe->instanceSize = static_cast<int32_t>(kObjHdr + 2u * kPtrSize);
    AddField(rt.clsPhase2bProbe, "staticLabel",  &rt.clsString->thisType, 0u,             kFieldPublic | kFieldStatic);
    AddField(rt.clsPhase2bProbe, "staticTarget", &rt.clsObject->thisType, kPtrSize,       kFieldPublic | kFieldStatic);
    auto* fProbeCounter = AddField(rt.clsPhase2bProbe, "staticCounter", &rt.clsInt32->thisType, 2u * kPtrSize, kFieldPublic | kFieldStatic);
    const int32_t initProbeCounter = 135;
    std::memcpy(fProbeCounter->staticStorage, &initProbeCounter, sizeof(initProbeCounter));
    std::memcpy(rt.clsPhase2bProbe->staticData + 2u * kPtrSize, &initProbeCounter, sizeof(initProbeCounter));
    AddField(rt.clsPhase2bProbe, "constMagic", &rt.clsInt32->thisType, 0u, kFieldPublic | kFieldStatic | kFieldLiteral, 777);

    MockType* refI4  = MakeByRefType(rt.clsInt32);
    MockType* refStr = MakeByRefType(rt.clsString);
    MockType* refObj = MakeByRefType(rt.clsObject);
    AddMethod(rt.clsPhase2bProbe, "MutateByRef", &rt.clsInt32->thisType,
              {{refI4, "num"}, {refStr, "text"}, {refObj, "objOut"}},
              kMethodPublic,
              reinterpret_cast<void*>(&Mock_Probe_MutateByRef),
              &Invoke_Probe_MutateByRef);
    AddMethod(rt.clsPhase2bProbe, "MutateByRefRuntimeOnly", &rt.clsInt32->thisType,
              {{refI4, "num"}, {refStr, "text"}, {refObj, "objOut"}},
              kMethodPublic,
              nullptr,
              &Invoke_Probe_MutateByRef);
    AddMethod(rt.clsPhase2bProbe, "EchoIntPtr", &rt.clsIntPtr->thisType,
              {{&rt.clsIntPtr->thisType, "rawPtr"}, {&rt.clsInt32->thisType, "byteOffset"}},
              kMethodPublic | kMethodStatic,
              rt.profile.isPre2021MethodInfo
                  ? reinterpret_cast<void*>(&Mock_Probe_EchoIntPtr_Mono)
                  : reinterpret_cast<void*>(&Mock_Probe_EchoIntPtr_Modern),
              &Invoke_Probe_EchoIntPtr);
    AddMethod(rt.clsPhase2bProbe, "AddNullableInt", &rt.clsNullable->thisType,
              {{&rt.clsNullable->thisType, "a"}, {&rt.clsInt32->thisType, "delta"}},
              kMethodPublic | kMethodStatic,
              nullptr,
              &Invoke_Probe_AddNullableInt);
    AddMethod(rt.clsPhase2bProbe, "MutateStringByRefStatic", &rt.clsInt32->thisType,
              {{refStr, "text"}, {&rt.clsString->thisType, "suffix"}, {&rt.clsBoolean->thisType, "shouldThrow"}},
              kMethodPublic | kMethodStatic,
              rt.profile.isPre2021MethodInfo
                  ? reinterpret_cast<void*>(&Mock_Probe_MutateStringByRefStatic_Mono)
                  : reinterpret_cast<void*>(&Mock_Probe_MutateStringByRefStatic_Modern),
              &Invoke_Probe_MutateStringByRefStatic);
    AddMethod(rt.clsPhase2bProbe, "MutateStringByRefRuntimeOnlyStatic", &rt.clsInt32->thisType,
              {{refStr, "text"}, {&rt.clsString->thisType, "suffix"}, {&rt.clsBoolean->thisType, "shouldThrow"}},
              kMethodPublic | kMethodStatic,
              nullptr,
              &Invoke_Probe_MutateStringByRefStatic);
    AddMethod(rt.clsPhase2bProbe, "ReadInStringByRefStatic", &rt.clsInt32->thisType,
              {{refStr, "input"}},
              kMethodPublic | kMethodStatic,
              nullptr,
              &Invoke_Probe_ReadInStringByRefStatic);
    AddMethod(rt.clsPhase2bProbe, "MakeColor32", &rt.clsColor32->thisType,
              {{&rt.clsByte->thisType, "r"},
               {&rt.clsByte->thisType, "g"},
               {&rt.clsByte->thisType, "b"},
               {&rt.clsByte->thisType, "a"}},
              kMethodPublic | kMethodStatic,
              rt.profile.isPre2021MethodInfo
                  ? reinterpret_cast<void*>(&Mock_Probe_MakeColor32_Mono)
                  : reinterpret_cast<void*>(&Mock_Probe_MakeColor32_Modern),
              &Invoke_Probe_MakeColor32);
    AddMethod(rt.clsPhase2bProbe, "TintColor32", &rt.clsColor32->thisType,
              {{&rt.clsByte->thisType, "deltaR"}, {&rt.clsByte->thisType, "deltaG"}},
              kMethodPublic,
              reinterpret_cast<void*>(&Mock_Probe_TintColor32),
              &Invoke_Probe_TintColor32);
    AddMethod(rt.clsPhase2bProbe, "MakeVector2", &rt.clsVector2->thisType,
              {{&rt.clsSingle->thisType, "x"}, {&rt.clsSingle->thisType, "y"}},
              kMethodPublic | kMethodStatic,
              rt.profile.isPre2021MethodInfo
                  ? reinterpret_cast<void*>(&Mock_Probe_MakeVector2_Mono)
                  : reinterpret_cast<void*>(&Mock_Probe_MakeVector2_Modern),
              &Invoke_Probe_MakeVector2);
    AddMethod(rt.clsPhase2bProbe, "OffsetVector2", &rt.clsVector2->thisType,
              {{&rt.clsSingle->thisType, "dx"}, {&rt.clsSingle->thisType, "dy"}},
              kMethodPublic,
              reinterpret_cast<void*>(&Mock_Probe_OffsetVector2),
              &Invoke_Probe_OffsetVector2);
    AddMethod(rt.clsPhase2bProbe, "MakeTimeSpan", &rt.clsTimeSpan->thisType,
              {{&rt.clsInt64->thisType, "ticks"}},
              kMethodPublic | kMethodStatic,
              rt.profile.isPre2021MethodInfo
                  ? reinterpret_cast<void*>(&Mock_Probe_MakeTimeSpan_Mono)
                  : reinterpret_cast<void*>(&Mock_Probe_MakeTimeSpan_Modern),
              &Invoke_Probe_MakeTimeSpan);
    auto* mComputeScoreBase = AddMethod(rt.clsPhase2bProbe, "ComputeScore", &rt.clsInt32->thisType,
                                        {{&rt.clsInt32->thisType, "x"}},
                                        kMethodPublic | kMethodVirtual,
                                        reinterpret_cast<void*>(&Mock_Probe_ComputeScore_Base),
                                        &Invoke_Probe_ComputeScore_Virtual);
    rt.clsPhase2bProbe->vtable[0] = rt.clsObject->vtable[0];
    rt.clsPhase2bProbe->vtable[1] = rt.clsObject->vtable[1];
    rt.clsPhase2bProbe->vtable[2] = rt.clsObject->vtable[2];
    rt.clsPhase2bProbe->vtable[3] = rt.clsObject->vtable[3];
    rt.clsPhase2bProbe->vtable[4] = {mComputeScoreBase->MethodPointer(), mComputeScoreBase};

    rt.clsPhase2bDerivedInherited = MakeClass(&rt.imgGame, "Game", "Phase2bDerivedInherited", kTypeClass, rt.clsPhase2bProbe);
    rt.clsPhase2bDerivedInherited->instanceSize = rt.clsPhase2bProbe->instanceSize;
    for (size_t s = 0; s < 5u; ++s) {
        rt.clsPhase2bDerivedInherited->vtable[s] = rt.clsPhase2bProbe->vtable[s];
    }

    rt.clsPhase2bDerivedOverride = MakeClass(&rt.imgGame, "Game", "Phase2bDerivedOverride", kTypeClass, rt.clsPhase2bProbe);
    rt.clsPhase2bDerivedOverride->instanceSize = rt.clsPhase2bProbe->instanceSize;
    auto* mComputeScoreOverride = AddMethod(rt.clsPhase2bDerivedOverride, "ComputeScore", &rt.clsInt32->thisType,
                                            {{&rt.clsInt32->thisType, "x"}},
                                            kMethodPublic | kMethodVirtual,
                                            reinterpret_cast<void*>(&Mock_Probe_ComputeScore_Override),
                                            &Invoke_Probe_ComputeScore_Virtual);
    for (size_t s = 0; s < 4u; ++s) {
        rt.clsPhase2bDerivedOverride->vtable[s] = rt.clsPhase2bProbe->vtable[s];
    }
    rt.clsPhase2bDerivedOverride->vtable[4] = {mComputeScoreOverride->MethodPointer(), mComputeScoreOverride};

    // Build realistic BoehmGC hblk trap pages:
    // 1. Small-object hblk (slotSize = 64B) with:
    //    - Slot 0 (+0x00): ReflectionField-style object with interior clsPlayer at +0x10!
    //    - Slot 1 (+0x40): Invalid low monitor (0x1234) with clsPlayer at +0x00!
    //    - Slot 2 (+0x80): Unaligned monitor (0x7FFF00001003 / 0x10003) with clsPlayer at +0x00!
    //    - Slot 3 (+0xC0): In-chunk monitor (points inside same hblk) with clsPlayer at +0x00!
    //    - Slot 4 (+0x100): Freed BoehmGC slot (word 0 overwritten with heap link to slot 5)!
    //    - Slot 5 (+0x140): Raw GC_malloc_atomic junk (0xDEAD0000BEEF)!
    //    - Slot 6 (+0x180): Raw GC_malloc_atomic ASCII bytes!
    rt.trapSmallHblk = new MockRuntime::MockHblk{};
    {
        uint8_t* p = rt.trapSmallHblk->bytes;
        // Slot 0: outer System.Object + interior clsPlayer at +kObjHdr (16 on x64, 8 on x86)
        auto* outerObj = reinterpret_cast<MockObject*>(p);
        outerObj->klass   = rt.clsObject;
        outerObj->monitor = nullptr;
        uint8_t* interior = p + kObjHdr;
        std::memcpy(interior, &rt.clsPlayer, sizeof(rt.clsPlayer));
        void* fakeFieldPtr = rt.clsPlayer->fields.empty() ? nullptr : static_cast<void*>(rt.clsPlayer->fields[0]);
        std::memcpy(interior + kPtrSize, &fakeFieldPtr, sizeof(fakeFieldPtr));
        rt.interiorTrapPtr = interior;

        // Slot 1 (+64): clsPlayer + invalid low monitor 0x1234
        auto* lowMonObj = reinterpret_cast<MockObject*>(p + 64u);
        lowMonObj->klass   = rt.clsPlayer;
        lowMonObj->monitor = reinterpret_cast<void*>(static_cast<uintptr_t>(0x1234u));
        rt.invalidMonitorTrapPtr = lowMonObj;

        // Slot 2 (+128): clsPlayer + unaligned monitor
        auto* unalignedMonObj = reinterpret_cast<MockObject*>(p + 128u);
        unalignedMonObj->klass   = rt.clsPlayer;
        unalignedMonObj->monitor = reinterpret_cast<void*>(
            (sizeof(void*) == 8) ? static_cast<uintptr_t>(0x00007FFF00001003ULL)
                                 : static_cast<uintptr_t>(0x00011003u));

        // Slot 3 (+192): clsPlayer + monitor pointing inside this same hblk
        auto* inChunkMonObj = reinterpret_cast<MockObject*>(p + 192u);
        inChunkMonObj->klass   = rt.clsPlayer;
        inChunkMonObj->monitor = p + 256u;

        // Slot 4 (+256): Freed slot (word 0 = free-list link to slot 5)
        void* freeLink = p + 320u;
        std::memcpy(p + 256u, &freeLink, sizeof(freeLink));

        // Slot 5 (+320): Raw bad pointer junk
        std::memcpy(p + 320u, rt.gcJunkBadPtr, sizeof(rt.gcJunkBadPtr));

        // Slot 6 (+384): Raw ASCII junk
        std::memcpy(p + 384u, rt.gcJunkAscii, sizeof(rt.gcJunkAscii));
    }

    // 2. FREE unzeroed hblk (emitted as single unsplit 4096B chunk) containing stale dead Players!
    rt.trapFreeHblk = new MockRuntime::MockHblk{};
    {
        auto* ghost0 = reinterpret_cast<MockObject*>(rt.trapFreeHblk->bytes);
        ghost0->klass   = rt.clsPlayer;
        ghost0->monitor = nullptr;
        auto* ghost1 = reinterpret_cast<MockObject*>(rt.trapFreeHblk->bytes + 64u);
        ghost1->klass   = rt.clsPlayer;
        ghost1->monitor = nullptr;
        rt.freeHblkGhostPtr = ghost0;
    }

    // 3. Large-object hblk (3000B used + 1096B trailing slack) + fake Players in body & slack!
    {
        uint8_t* largeMem = AllocFromMockHeapLocked(rt, 3000u);
        auto* largeObj = reinterpret_cast<MockObject*>(largeMem);
        largeObj->klass   = rt.clsLargeBuffer;
        largeObj->monitor = nullptr;
        int32_t tagVal = 9001;
        std::memcpy(largeMem + kObjHdr, &tagVal, sizeof(tagVal));
        rt.largeBufferObj = largeObj;
        rt.heapObjects.push_back(largeObj);

        // Plant fake Players in large object's interior (+64) and trailing slack (+3008)
        auto* fakeInBody = reinterpret_cast<MockObject*>(largeMem + 64u);
        fakeInBody->klass   = rt.clsPlayer;
        fakeInBody->monitor = nullptr;
        auto* fakeInSlack = reinterpret_cast<MockObject*>(largeMem + 3008u);
        fakeInSlack->klass   = rt.clsPlayer;
        fakeInSlack->monitor = nullptr;
    }

    // 4. Exact-4096-multiple large object (emitted as single unsplit 4096B chunk)
    {
        uint8_t* pageMem = AllocFromMockHeapLocked(rt, 4096u);
        auto* pageObj = reinterpret_cast<MockObject*>(pageMem);
        pageObj->klass   = rt.clsExactPageBuffer;
        pageObj->monitor = nullptr;
        int32_t tagVal = 4096;
        std::memcpy(pageMem + kObjHdr, &tagVal, sizeof(tagVal));
        rt.exactPageBufferObj = pageObj;
        rt.heapObjects.push_back(pageObj);
    }

    // 5. Contiguous 8 KB pair regression block:
    //    - Page 0 [base, base+4096): unzeroed FREE hblk containing a stale 3000B LargeBuffer!
    //    - Page 1 [base+4096, base+8192): live 4096B ExactPageBuffer!
    //    Emitted as two adjacent 4096B chunks; ObjectScanner must NOT mispair them as
    //    (large object, trailing slack) — page 0 ghost must be skipped and page 1 MUST be found!
    {
        void* pairMem = ::operator new(8192u, std::align_val_t{4096u});
        std::memset(pairMem, 0, 8192u);
        auto* bytes = static_cast<uint8_t*>(pairMem);

        auto* ghostLarge = reinterpret_cast<MockObject*>(bytes);
        ghostLarge->klass   = rt.clsLargeBuffer;
        ghostLarge->monitor = nullptr;
        rt.contiguousFreeLargeGhost = ghostLarge;

        auto* livePage = reinterpret_cast<MockObject*>(bytes + 4096u);
        livePage->klass   = rt.clsExactPageBuffer;
        livePage->monitor = nullptr;
        int32_t tagVal = 8192;
        std::memcpy(bytes + 4096u + kObjHdr, &tagVal, sizeof(tagVal));
        rt.contiguousExactPageObj = livePage;
        rt.heapObjects.push_back(livePage);

        rt.contiguous8kPair = pairMem;
    }
}

static bool IsSubclassOfImpl(MockClass* klass, MockClass* klassc, bool checkInterfaces) {
    if (!klass || !klassc) return false;
    for (MockClass* cur = klass; cur != nullptr; cur = cur->parent) {
        if (cur == klassc) return true;
        if (checkInterfaces) {
            for (MockClass* iface : cur->interfaces) {
                if (iface == klassc) return true;
            }
        }
    }
    return false;
}

static bool IsValueTypeField(const MockField* field) noexcept {
    if (!field || !field->type) return false;
    const uint8_t k = field->type->kind;
    if (k == kTypeString || k == kTypeClass || k == kTypeObject ||
        k == kTypeSzArray || k == kTypeArray) {
        return false;
    }
    if (k == kTypeGenericInst) {
        if (field->type->klass) return field->type->klass->isValueType;
        return (field->type->bits & (1u << 31)) != 0u;
    }
    if (field->type->klass) {
        return field->type->klass->isValueType;
    }
    return true;
}

static size_t FieldStorageByteSize(const MockField* field) noexcept {
    if (IsValueTypeField(field) && field->type && field->type->klass && field->type->klass->valueSize > 0) {
        return static_cast<size_t>(field->type->klass->valueSize);
    }
    return kPtrSize;
}

static void FieldGetValueImpl(MockObject* obj, MockField* field, void* value) {
    if (!obj || !field || !value) return;
    const size_t sz = FieldStorageByteSize(field);
    std::memcpy(value, reinterpret_cast<uint8_t*>(obj) + field->offset, sz);
}

static void FieldStaticGetValueImpl(MockField* field, void* value) {
    if (!field || !value) return;
    if ((field->flags & kFieldLiteral) != 0) {
        int32_t v = static_cast<int32_t>(field->literalValue);
        std::memcpy(value, &v, sizeof(v));
        return;
    }
    const size_t sz = (std::min)(FieldStorageByteSize(field), sizeof(field->staticStorage));
    std::memcpy(value, field->staticStorage, sz);
}

} // namespace

// =============================================================================
// Exported IL2CPP C API Functions
// =============================================================================

// Domain & Assemblies
IL2CPP_EXPORT MockDomain* SX_API_FN(il2cpp_domain_get)() {
    EnsureInitialized();
    return &RT().domain;
}

IL2CPP_EXPORT const MockAssembly** SX_API_FN(il2cpp_domain_get_assemblies)(const MockDomain* domain, size_t* size) {
    EnsureInitialized();
    if (!domain) {
        if (size) *size = 0;
        return nullptr;
    }
    if (size) *size = domain->assemblies.size();
    return const_cast<const MockAssembly**>(domain->assemblies.data());
}

IL2CPP_EXPORT const MockAssembly* SX_API_FN(il2cpp_domain_assembly_open)(MockDomain* domain, const char* name) {
    EnsureInitialized();
    if (!domain || !name) return nullptr;
    for (const MockAssembly* a : domain->assemblies) {
        if (a && a->image && a->image->name == name) return a;
    }
    return nullptr;
}

IL2CPP_EXPORT const MockImage* SX_API_FN(il2cpp_assembly_get_image)(const MockAssembly* assembly) {
    return assembly ? assembly->image : nullptr;
}

IL2CPP_EXPORT const MockImage* SX_API_FN(il2cpp_get_corlib)() {
    EnsureInitialized();
    return &RT().imgCorlib;
}

// Image
IL2CPP_EXPORT const char* SX_API_FN(il2cpp_image_get_name)(const MockImage* image) {
    return image ? image->name.c_str() : nullptr;
}

IL2CPP_EXPORT size_t SX_API_FN(il2cpp_image_get_class_count)(const MockImage* image) {
    return image ? image->classes.size() : 0;
}

IL2CPP_EXPORT const MockClass* SX_API_FN(il2cpp_image_get_class)(const MockImage* image, size_t index) {
    if (!image || index >= image->classes.size()) return nullptr;
    return image->classes[index];
}

IL2CPP_EXPORT const MockAssembly* SX_API_FN(il2cpp_image_get_assembly)(const MockImage* image) {
    return image ? image->assembly : nullptr;
}

IL2CPP_EXPORT const char* SX_API_FN(il2cpp_image_get_filename)(const MockImage* image) {
    return image ? image->filename.c_str() : nullptr;
}

IL2CPP_EXPORT const MockMethod* SX_API_FN(il2cpp_image_get_entry_point)(const MockImage*) {
    return nullptr;
}

// Class
IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_class_from_name)(const MockImage* image, const char* namespaze, const char* name) {
    if (!image || !name) return nullptr;
    const char* ns = namespaze ? namespaze : "";
    for (MockClass* c : image->classes) {
        if (c && c->declaringType == nullptr && c->ns == ns && c->name == name) {
            return c;
        }
    }
    return nullptr;
}

IL2CPP_EXPORT const char* SX_API_FN(il2cpp_class_get_name)(MockClass* klass) {
    return klass ? klass->name.c_str() : nullptr;
}

IL2CPP_EXPORT const char* SX_API_FN(il2cpp_class_get_namespace)(MockClass* klass) {
    return klass ? klass->ns.c_str() : nullptr;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_class_get_parent)(MockClass* klass) {
    return klass ? klass->parent : nullptr;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_class_get_declaring_type)(MockClass* klass) {
    return klass ? klass->declaringType : nullptr;
}

IL2CPP_EXPORT const MockImage* SX_API_FN(il2cpp_class_get_image)(MockClass* klass) {
    return klass ? klass->image : nullptr;
}

IL2CPP_EXPORT const MockType* SX_API_FN(il2cpp_class_get_type)(MockClass* klass) {
    return klass ? &klass->thisType : nullptr;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_class_from_type)(const MockType* type) {
    return type ? type->klass : nullptr;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_class_from_il2cpp_type)(const MockType* type) {
    return type ? type->klass : nullptr;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_class_from_system_type)(MockObject* reflType) {
    if (!reflType) return nullptr;
    const MockType* t = nullptr;
    std::memcpy(&t, reinterpret_cast<const uint8_t*>(reflType) + kObjHdr, sizeof(t));
    return t ? t->klass : nullptr;
}

IL2CPP_EXPORT int SX_API_FN(il2cpp_class_get_flags)(const MockClass* klass) {
    return klass ? klass->flags : 0;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_is_valuetype)(const MockClass* klass) {
    return klass ? klass->isValueType : false;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_is_enum)(const MockClass* klass) {
    return klass ? klass->isEnum : false;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_is_interface)(const MockClass* klass) {
    return klass ? klass->isInterface : false;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_is_abstract)(const MockClass* klass) {
    return klass ? klass->isAbstract : false;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_is_generic)(const MockClass* klass) {
    return klass ? klass->isGeneric : false;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_is_inflated)(const MockClass* klass) {
    return klass ? klass->isInflated : false;
}

IL2CPP_EXPORT MockField* SX_API_FN(il2cpp_class_get_fields)(MockClass* klass, void** iter) {
    if (!klass || !iter) return nullptr;
    uintptr_t idx = reinterpret_cast<uintptr_t>(*iter);
    if (idx >= klass->fields.size()) return nullptr;
    *iter = reinterpret_cast<void*>(idx + 1);
    return klass->fields[idx];
}

IL2CPP_EXPORT MockField* SX_API_FN(il2cpp_class_get_field_from_name)(MockClass* klass, const char* name) {
    if (!klass || !name) return nullptr;
    for (MockField* f : klass->fields) {
        if (f && f->name && std::strcmp(f->name, name) == 0) return f;
    }
    return nullptr;
}

IL2CPP_EXPORT const MockMethod* SX_API_FN(il2cpp_class_get_methods)(MockClass* klass, void** iter) {
    if (!klass || !iter) return nullptr;
    uintptr_t idx = reinterpret_cast<uintptr_t>(*iter);
    if (idx >= klass->methods.size()) return nullptr;
    *iter = reinterpret_cast<void*>(idx + 1);
    return klass->methods[idx];
}

IL2CPP_EXPORT const MockMethod* SX_API_FN(il2cpp_class_get_method_from_name)(MockClass* klass, const char* name, int argsCount) {
    if (!klass || !name) return nullptr;
    for (MockMethod* m : klass->methods) {
        const MockMethodMeta* meta = m ? m->Meta() : nullptr;
        if (meta && meta->name && std::strcmp(meta->name, name) == 0) {
            if (argsCount < 0 || static_cast<int>(meta->paramTypes.size()) == argsCount) {
                return m;
            }
        }
    }
    return nullptr;
}

IL2CPP_EXPORT const MockProperty* SX_API_FN(il2cpp_class_get_properties)(MockClass* klass, void** iter) {
    if (!klass || !iter) return nullptr;
    uintptr_t idx = reinterpret_cast<uintptr_t>(*iter);
    if (idx >= klass->properties.size()) return nullptr;
    *iter = reinterpret_cast<void*>(idx + 1);
    return klass->properties[idx];
}

IL2CPP_EXPORT const MockProperty* SX_API_FN(il2cpp_class_get_property_from_name)(MockClass* klass, const char* name) {
    if (!klass || !name) return nullptr;
    for (MockProperty* p : klass->properties) {
        if (p && p->name && std::strcmp(p->name, name) == 0) return p;
    }
    return nullptr;
}

IL2CPP_EXPORT const MockEvent* SX_API_FN(il2cpp_class_get_events)(MockClass* klass, void** iter) {
    if (!klass || !iter) return nullptr;
    uintptr_t idx = reinterpret_cast<uintptr_t>(*iter);
    if (idx >= klass->events.size()) return nullptr;
    *iter = reinterpret_cast<void*>(idx + 1);
    return klass->events[idx];
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_class_get_nested_types)(MockClass* klass, void** iter) {
    if (!klass || !iter) return nullptr;
    uintptr_t idx = reinterpret_cast<uintptr_t>(*iter);
    if (idx >= klass->nestedTypes.size()) return nullptr;
    *iter = reinterpret_cast<void*>(idx + 1);
    return klass->nestedTypes[idx];
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_class_get_interfaces)(MockClass* klass, void** iter) {
    if (!klass || !iter) return nullptr;
    uintptr_t idx = reinterpret_cast<uintptr_t>(*iter);
    if (idx >= klass->interfaces.size()) return nullptr;
    *iter = reinterpret_cast<void*>(idx + 1);
    return klass->interfaces[idx];
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_class_for_each)(void (*klassReportFunc)(MockClass*, void*), void* userData) {
    EnsureInitialized();
    if (!klassReportFunc) return;
    RT().inClassForEach.store(true, std::memory_order_release);
    for (MockClass* c : RT().ownedClasses) {
        klassReportFunc(c, userData);
    }
    RT().inClassForEach.store(false, std::memory_order_release);
}

IL2CPP_EXPORT const MockType* SX_API_FN(il2cpp_class_enum_basetype)(MockClass* klass) {
    return klass ? klass->enumBaseType : nullptr;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_class_get_element_class)(MockClass* klass) {
    return klass ? klass->elementClass : nullptr;
}

IL2CPP_EXPORT int32_t SX_API_FN(il2cpp_class_instance_size)(MockClass* klass) {
    if (RT().inClassForEach.load(std::memory_order_acquire)) {
        RT().reentrantClassForEachCalls.fetch_add(1, std::memory_order_relaxed);
    }
    return klass ? klass->instanceSize : static_cast<int32_t>(kObjHdr);
}

IL2CPP_EXPORT size_t SX_API_FN(il2cpp_class_num_fields)(const MockClass* klass) {
    return klass ? klass->fields.size() : 0;
}

IL2CPP_EXPORT int32_t SX_API_FN(il2cpp_class_value_size)(MockClass* klass, uint32_t* align) {
    if (align) *align = 4;
    return klass ? klass->valueSize : 0;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_is_blittable)(const MockClass* klass) {
    return klass ? klass->isBlittable : false;
}

IL2CPP_EXPORT int SX_API_FN(il2cpp_class_array_element_size)(const MockClass* klass) {
    return klass ? klass->arrayElementSize : static_cast<int>(kPtrSize);
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_class_get_type_token)(MockClass* klass) {
    return klass ? klass->typeToken : 0;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_has_references)(MockClass* klass) {
    return klass ? klass->hasReferences : false;
}

IL2CPP_EXPORT const char* SX_API_FN(il2cpp_class_get_assemblyname)(const MockClass* klass) {
    return (klass && klass->image) ? klass->image->name.c_str() : "";
}

IL2CPP_EXPORT int SX_API_FN(il2cpp_class_get_rank)(const MockClass* klass) {
    return klass ? klass->rank : 0;
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_class_get_data_size)(const MockClass* klass) {
    return klass ? static_cast<uint32_t>(sizeof(klass->staticData)) : 0u;
}

IL2CPP_EXPORT void* SX_API_FN(il2cpp_class_get_static_field_data)(const MockClass* klass) {
    return klass ? const_cast<uint8_t*>(klass->staticData) : nullptr;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_is_subclass_of)(MockClass* klass, MockClass* klassc, bool checkInterfaces) {
    if (RT().inClassForEach.load(std::memory_order_acquire)) {
        RT().reentrantClassForEachCalls.fetch_add(1, std::memory_order_relaxed);
    }
    return IsSubclassOfImpl(klass, klassc, checkInterfaces);
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_is_assignable_from)(MockClass* klass, MockClass* oklass) {
    if (RT().inClassForEach.load(std::memory_order_acquire)) {
        RT().reentrantClassForEachCalls.fetch_add(1, std::memory_order_relaxed);
    }
    return IsSubclassOfImpl(oklass, klass, true);
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_class_has_parent)(MockClass* klass, MockClass* klassc) {
    return IsSubclassOfImpl(klass, klassc, false);
}

// Type
IL2CPP_EXPORT int SX_API_FN(il2cpp_type_get_type)(const MockType* type) {
    return type ? static_cast<int>(type->kind) : 0;
}

IL2CPP_EXPORT char* SX_API_FN(il2cpp_type_get_name)(const MockType* type) {
    if (!type) return nullptr;
    const size_t len = type->fullName.size();
    char* copy = static_cast<char*>(std::malloc(len + 1));
    if (copy) {
        std::memcpy(copy, type->fullName.c_str(), len + 1);
    }
    return copy;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_type_is_byref)(const MockType* type) {
    return type ? type->isByRef : false;
}

IL2CPP_EXPORT MockObject* SX_API_FN(il2cpp_type_get_object)(const MockType* type) {
    return BoxValue(RT().clsType, &type, sizeof(type));
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_type_equals)(const MockType* a, const MockType* b) {
    return a == b;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_type_is_static)(const MockType* type) {
    return type ? type->isStatic : false;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_type_is_pointer_type)(const MockType* type) {
    return type ? type->isPointer : false;
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_type_get_attrs)(const MockType* type) {
    return type ? (type->bits & 0xFFFFu) : 0u;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_type_get_class_or_element_class)(const MockType* type) {
    return type ? type->klass : nullptr;
}

// Field
IL2CPP_EXPORT const char* SX_API_FN(il2cpp_field_get_name)(MockField* field) {
    return field ? field->name : nullptr;
}

IL2CPP_EXPORT const MockType* SX_API_FN(il2cpp_field_get_type)(MockField* field) {
    return field ? field->type : nullptr;
}

IL2CPP_EXPORT size_t SX_API_FN(il2cpp_field_get_offset)(MockField* field) {
    return field ? field->offset : 0;
}

IL2CPP_EXPORT int SX_API_FN(il2cpp_field_get_flags)(MockField* field) {
    return field ? field->flags : 0;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_field_get_parent)(MockField* field) {
    return field ? field->parent : nullptr;
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_field_get_value)(MockObject* obj, MockField* field, void* value) {
    FieldGetValueImpl(obj, field, value);
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_field_set_value)(MockObject* obj, MockField* field, void* value) {
    if (!obj || !field || !value) return;
    const size_t sz = FieldStorageByteSize(field);
    std::memcpy(reinterpret_cast<uint8_t*>(obj) + field->offset, value, sz);
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_field_static_get_value)(MockField* field, void* value) {
    FieldStaticGetValueImpl(field, value);
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_field_static_set_value)(MockField* field, void* value) {
    // Matches real Unity libil2cpp Field::StaticSetValue -> Field::SetValueRaw(..., deref_pointer=false):
    //   - Reference-type fields: `value` IS the Il2CppObject* pointer directly (including nullptr).
    //   - Value-type fields: `value` points to the value bytes (passing nullptr in real Unity crashes!).
    if (!field || (field->flags & (kFieldLiteral | kFieldHasFieldRVA)) != 0) return;
    if (IsValueTypeField(field)) {
        if (!value) {
            RT().staticValueNullSetAttempts.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const size_t sz = (std::min)(FieldStorageByteSize(field), sizeof(field->staticStorage));
        std::memcpy(field->staticStorage, value, sz);
        if (field->parent && field->offset + sz <= sizeof(field->parent->staticData)) {
            std::memcpy(field->parent->staticData + field->offset, value, sz);
        }
    } else {
        std::memcpy(field->staticStorage, &value, kPtrSize);
        if (field->parent && field->offset + kPtrSize <= sizeof(field->parent->staticData)) {
            std::memcpy(field->parent->staticData + field->offset, &value, kPtrSize);
        }
    }
}

IL2CPP_EXPORT MockObject* SX_API_FN(il2cpp_field_get_value_object)(MockField* field, MockObject* obj) {
    if (!field) return nullptr;
    uint8_t buf[64]{};
    if ((field->flags & kFieldStatic) != 0) {
        FieldStaticGetValueImpl(field, buf);
    } else if (obj) {
        FieldGetValueImpl(obj, field, buf);
    }
    if (IsValueTypeField(field) && field->type && field->type->klass) {
        return BoxValue(field->type->klass, buf, FieldStorageByteSize(field));
    }
    MockObject* ref = nullptr;
    std::memcpy(&ref, buf, sizeof(ref));
    return ref;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_field_is_literal)(MockField* field) {
    return field ? ((field->flags & kFieldLiteral) != 0) : false;
}

// Method
IL2CPP_EXPORT const char* SX_API_FN(il2cpp_method_get_name)(const MockMethod* method) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? meta->name : nullptr;
}

IL2CPP_EXPORT const MockType* SX_API_FN(il2cpp_method_get_return_type)(const MockMethod* method) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? meta->returnType : nullptr;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_method_get_declaring_type)(const MockMethod* method) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? meta->declaringType : nullptr;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_method_get_class)(const MockMethod* method) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? meta->declaringType : nullptr;
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_method_get_param_count)(const MockMethod* method) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? static_cast<uint32_t>(meta->paramTypes.size()) : 0u;
}

IL2CPP_EXPORT const MockType* SX_API_FN(il2cpp_method_get_param)(const MockMethod* method, uint32_t index) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    if (!meta || index >= meta->paramTypes.size()) return nullptr;
    return meta->paramTypes[index];
}

IL2CPP_EXPORT const char* SX_API_FN(il2cpp_method_get_param_name)(const MockMethod* method, uint32_t index) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    if (!meta || index >= meta->paramNames.size()) return nullptr;
    return meta->paramNames[index].c_str();
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_method_get_flags)(const MockMethod* method, uint32_t* iflags) {
    if (iflags) *iflags = 0;
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? meta->flags : 0u;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_method_is_generic)(const MockMethod* method) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? meta->isGeneric : false;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_method_is_inflated)(const MockMethod* method) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? meta->isInflated : false;
}

IL2CPP_EXPORT bool SX_API_FN(il2cpp_method_is_instance)(const MockMethod* method) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? meta->isInstance : false;
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_method_get_token)(const MockMethod* method) {
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    return meta ? meta->token : 0u;
}

// Property
IL2CPP_EXPORT const char* SX_API_FN(il2cpp_property_get_name)(MockProperty* prop) {
    return prop ? prop->name : nullptr;
}

IL2CPP_EXPORT const MockMethod* SX_API_FN(il2cpp_property_get_get_method)(MockProperty* prop) {
    return prop ? prop->getter : nullptr;
}

IL2CPP_EXPORT const MockMethod* SX_API_FN(il2cpp_property_get_set_method)(MockProperty* prop) {
    return prop ? prop->setter : nullptr;
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_property_get_flags)(MockProperty* prop) {
    return prop ? prop->flags : 0u;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_property_get_parent)(MockProperty* prop) {
    return prop ? prop->parent : nullptr;
}

// Object & Runtime Invoke
IL2CPP_EXPORT MockObject* SX_API_FN(il2cpp_object_new)(const MockClass* klass) {
    EnsureInitialized();
    if (!klass) return nullptr;
    const size_t sz = (klass->instanceSize > static_cast<int32_t>(kObjHdr))
                          ? static_cast<size_t>(klass->instanceSize)
                          : kPlayerInstSize;
    std::lock_guard lock(RT().mutex);
    uint8_t* mem = AllocFromMockHeapLocked(RT(), sz);
    auto* obj = reinterpret_cast<MockObject*>(mem);
    obj->klass = const_cast<MockClass*>(klass);
    obj->monitor = nullptr;
    RT().heapObjects.push_back(obj);
    return obj;
}

IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_object_get_class)(MockObject* obj) {
    return obj ? obj->klass : nullptr;
}

IL2CPP_EXPORT void* SX_API_FN(il2cpp_object_unbox)(MockObject* obj) {
    return obj ? (reinterpret_cast<uint8_t*>(obj) + kObjHdr) : nullptr;
}

IL2CPP_EXPORT MockObject* SX_API_FN(il2cpp_value_box)(MockClass* klass, void* data) {
    if (!klass) return nullptr;
    return BoxValue(klass, data, static_cast<size_t>(klass->valueSize > 0 ? klass->valueSize : 8));
}

IL2CPP_EXPORT MockObject* SX_API_FN(il2cpp_runtime_invoke)(const MockMethod* method, void* obj, void** params, MockException** exc) {
    if (exc) *exc = nullptr;
    const MockMethodMeta* meta = method ? method->Meta() : nullptr;
    if (!meta || !meta->handler) return nullptr;
    return meta->handler(method, obj, params, exc);
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_object_get_size)(MockObject* obj) {
    return (obj && obj->klass) ? static_cast<uint32_t>(obj->klass->instanceSize) : static_cast<uint32_t>(kObjHdr);
}

IL2CPP_EXPORT const MockMethod* SX_API_FN(il2cpp_object_get_virtual_method)(MockObject* obj, const MockMethod* method) {
    if (!obj || !obj->klass || !method) return method;
    if (const MockMethodMeta* meta = method->Meta()) {
        if (MockClass* decl = meta->declaringType) {
            constexpr size_t kVTableLen = sizeof(decl->vtable) / sizeof(decl->vtable[0]);
            for (size_t i = 0u; i < kVTableLen; ++i) {
                if (decl->vtable[i].method == method) {
                    if (obj->klass->vtable[i].method != nullptr) {
                        return obj->klass->vtable[i].method;
                    }
                    break;
                }
            }
        }
    }
    for (const auto& slot : obj->klass->vtable) {
        if (slot.method == method) return slot.method;
    }
    return method;
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_runtime_class_init)(MockClass*) {}
IL2CPP_EXPORT void SX_API_FN(il2cpp_runtime_object_init)(MockObject*) {}
IL2CPP_EXPORT void SX_API_FN(il2cpp_runtime_object_init_exception)(MockObject*, MockException** exc) {
    if (exc) *exc = nullptr;
}

// String
IL2CPP_EXPORT MockString* SX_API_FN(il2cpp_string_new)(const char* str) {
    EnsureInitialized();
    if (!str) return AllocStringUtf8("", 0);
    return AllocStringUtf8(str, std::strlen(str));
}

IL2CPP_EXPORT MockString* SX_API_FN(il2cpp_string_new_len)(const char* str, uint32_t length) {
    EnsureInitialized();
    return AllocStringUtf8(str, length);
}

IL2CPP_EXPORT MockString* SX_API_FN(il2cpp_string_new_utf16)(const Il2CppChar* text, int32_t len) {
    EnsureInitialized();
    return AllocStringUtf16(text, len);
}

IL2CPP_EXPORT int32_t SX_API_FN(il2cpp_string_length)(MockString* str) {
    return str ? str->length : 0;
}

IL2CPP_EXPORT Il2CppChar* SX_API_FN(il2cpp_string_chars)(MockString* str) {
    return str ? str->chars : nullptr;
}

IL2CPP_EXPORT MockString* SX_API_FN(il2cpp_string_new_wrapper)(const char* str) {
    EnsureInitialized();
    if (!str) return AllocStringUtf8("", 0);
    return AllocStringUtf8(str, std::strlen(str));
}

IL2CPP_EXPORT MockString* SX_API_FN(il2cpp_string_intern)(MockString* str) {
    if (!str) return nullptr;
    const std::string key = Utf16ToUtf8(str->chars, str->length);
    std::lock_guard lock(RT().mutex);
    auto it = RT().internPool.find(key);
    if (it != RT().internPool.end()) return it->second;
    RT().internPool[key] = str;
    return str;
}

// Array
IL2CPP_EXPORT MockClass* SX_API_FN(il2cpp_array_class_get)(MockClass* elementClass, uint32_t rank) {
    EnsureInitialized();
    return GetOrCreateArrayClass(elementClass, rank);
}

IL2CPP_EXPORT MockArray* SX_API_FN(il2cpp_array_new)(MockClass* elementTypeInfo, Il2CppArraySize length) {
    EnsureInitialized();
    return AllocArray(elementTypeInfo, length);
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_array_length)(MockArray* array) {
    return array ? static_cast<uint32_t>(array->maxLength) : 0u;
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_array_get_byte_length)(MockArray* array) {
    if (!array || !array->klass) return 0u;
    return static_cast<uint32_t>(array->maxLength) * static_cast<uint32_t>(array->klass->arrayElementSize);
}

// Thread
IL2CPP_EXPORT MockThread* SX_API_FN(il2cpp_thread_current)() {
    return tls_attachedThread;
}

IL2CPP_EXPORT MockThread* SX_API_FN(il2cpp_thread_attach)(MockDomain*) {
    if (!tls_attachedThread) {
        tls_attachedThread = new MockThread{GetPortableThreadId()};
    }
    return tls_attachedThread;
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_thread_detach)(MockThread* thread) {
    if (thread && thread == tls_attachedThread) {
        delete tls_attachedThread;
        tls_attachedThread = nullptr;
    }
}

// GC & GCHandle (supports Unity 2019-2022 32-bit uint32_t AND Unity 6000.3+ 64-bit pointer handles)
static constexpr Il2CppGCHandle kUnity6HandleHighTag =
    (sizeof(void*) == 8u) ? static_cast<Il2CppGCHandle>(0x00007FFF00000000ULL) : static_cast<Il2CppGCHandle>(0u);

static Il2CppGCHandle EncodeMockGcHandle(size_t oneBasedSlot) noexcept {
    const auto base = static_cast<Il2CppGCHandle>(oneBasedSlot);
    return RT().profile.use64BitGcHandle ? (kUnity6HandleHighTag | base) : base;
}

static size_t DecodeMockGcHandle(Il2CppGCHandle gchandle) noexcept {
    if (gchandle == 0u) return 0u;
    if (RT().profile.use64BitGcHandle) {
        // Catch 32-bit truncation bugs immediately on Unity 6 x64!
        if ((gchandle & kUnity6HandleHighTag) != kUnity6HandleHighTag) {
            return 0u;
        }
        return static_cast<size_t>(gchandle & static_cast<Il2CppGCHandle>(0xFFFFFFFFu));
    }
    return static_cast<size_t>(gchandle);
}

IL2CPP_EXPORT Il2CppGCHandle SX_API_FN(il2cpp_gchandle_new)(MockObject* obj, bool) {
    EnsureInitialized();
    std::lock_guard lock(RT().mutex);
    RT().gcHandles.push_back({obj, false, true});
    return EncodeMockGcHandle(RT().gcHandles.size());
}

IL2CPP_EXPORT Il2CppGCHandle SX_API_FN(il2cpp_gchandle_new_weakref)(MockObject* obj, bool trackResurrection) {
    EnsureInitialized();
    if (trackResurrection) {
        RT().gcWeakTrackResurrectionCalls.fetch_add(1, std::memory_order_relaxed);
    }
    std::lock_guard lock(RT().mutex);
    RT().gcHandles.push_back({obj, true, true});
    return EncodeMockGcHandle(RT().gcHandles.size());
}

IL2CPP_EXPORT MockObject* SX_API_FN(il2cpp_gchandle_get_target)(Il2CppGCHandle gchandle) {
    const size_t slot = DecodeMockGcHandle(gchandle);
    if (slot == 0u) return nullptr;
    std::lock_guard lock(RT().mutex);
    const size_t idx = slot - 1u;
    if (idx >= RT().gcHandles.size() || !RT().gcHandles[idx].alive) return nullptr;
    return RT().gcHandles[idx].target;
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_gchandle_free)(Il2CppGCHandle gchandle) {
    const size_t slot = DecodeMockGcHandle(gchandle);
    if (slot == 0u) return;
    std::lock_guard lock(RT().mutex);
    const size_t idx = slot - 1u;
    if (idx < RT().gcHandles.size()) {
        RT().gcHandles[idx].alive = false;
        RT().gcHandles[idx].target = nullptr;
    }
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_gchandle_foreach_get_target)(void (*func)(void*, void*), void* userData) {
    EnsureInitialized();
    if (!func) return;
    if (RT().gcWorldStopped.load(std::memory_order_acquire) != 0) {
        // Real Unity acquires g_HandlesMutex here — calling while world is stopped can deadlock!
        RT().gcGcHandleForeachWhileStopped.fetch_add(1, std::memory_order_relaxed);
    }
    std::vector<MockObject*> targets;
    {
        std::lock_guard lock(RT().mutex);
        for (const auto& entry : RT().gcHandles) {
            if (entry.alive && !entry.weak && entry.target != nullptr) {
                targets.push_back(entry.target);
            }
        }
    }
    for (MockObject* obj : targets) {
        func(obj, userData);
    }
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_gc_wbarrier_set_field)(MockObject*, void** targetAddress, void* object) {
    RT().gcWriteBarrierCount.fetch_add(1, std::memory_order_relaxed);
    if (targetAddress) {
        *targetAddress = object;
    }
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_gc_disable)() {
    RT().gcDisableCount.fetch_add(1, std::memory_order_relaxed);
    RT().gcDisableDepth.fetch_add(1, std::memory_order_acq_rel);
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_gc_enable)() {
    RT().gcEnableCount.fetch_add(1, std::memory_order_relaxed);
    RT().gcDisableDepth.fetch_sub(1, std::memory_order_acq_rel);
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_stop_gc_world)() {
    RT().gcStopWorldCount.fetch_add(1, std::memory_order_relaxed);
    RT().gcWorldStopped.fetch_add(1, std::memory_order_acq_rel);
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_start_gc_world)() {
    RT().gcWorldStopped.fetch_sub(1, std::memory_order_acq_rel);
    RT().gcStartWorldCount.fetch_add(1, std::memory_order_relaxed);
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_gc_foreach_heap)(void (*func)(void*, void*), void* userData) {
    EnsureInitialized();
    if (!func) return;
    auto& rt = RT();

    // Real Unity BoehmGC asserts I_HOLD_LOCK() (acquired by il2cpp_stop_gc_world)
    // and expects GC to be disabled so matched objects stay alive through GcRoot creation.
    if (rt.gcWorldStopped.load(std::memory_order_acquire) <= 0) {
        rt.gcHeapWalkWithoutStopWorld.fetch_add(1, std::memory_order_relaxed);
    }
    if (rt.gcDisableDepth.load(std::memory_order_acquire) <= 0) {
        rt.gcHeapWalkWithoutDisable.fetch_add(1, std::memory_order_relaxed);
    }

    if (rt.forceEmptyHeapWalk.load(std::memory_order_acquire)) {
        return;
    }

    // Build exact Unity BoehmGC il2cpp_heap_chunk stream (bdwgc/heapsections.c:14-75):
    //   - Small-object hblk: (Chunk A: [base, base+hb_sz), Chunk B: [base+hb_sz, base+4096))
    //   - Large-object hblk: (Chunk A: [base, base+hb_sz), Chunk B: [base+hb_sz, blockEnd))
    //   - FREE / exact-4096 hblk: single unsplit 4096-multiple chunk
    std::vector<MockRuntime::MockHeapChunk> chunks;
    {
        std::lock_guard lock(rt.mutex);
        // 1. Trap small-object hblk (64B slots with interior-klass, bad monitors, freed slot & junk)
        if (rt.trapSmallHblk) {
            uint8_t* p = rt.trapSmallHblk->bytes;
            chunks.push_back({p, 64u});
            chunks.push_back({p + 64u, 4096u - 64u});
        }
        // 2. FREE unzeroed hblk (single unsplit 4096B chunk with stale dead Players!)
        if (rt.trapFreeHblk) {
            chunks.push_back({rt.trapFreeHblk->bytes, 4096u});
        }
        // 3. Live small-object hblks allocated via il2cpp_object_new
        for (const auto& blk : rt.smallHblks) {
            uint8_t* p = blk.page->bytes;
            chunks.push_back({p, blk.slotSize});
            chunks.push_back({p + blk.slotSize, 4096u - blk.slotSize});
        }
        // 4. Live large-object hblks (including 3000B+1096B slack & exact-4096B page object)
        for (const auto& blk : rt.largeHblks) {
            auto* p = static_cast<uint8_t*>(blk.start);
            chunks.push_back({p, blk.usedSize});
            if (blk.totalSize > blk.usedSize) {
                chunks.push_back({p + blk.usedSize, blk.totalSize - blk.usedSize});
            }
        }
        // 5. Contiguous 8 KB pair: [FREE 4KB w/ stale LargeBuffer] immediately followed by [live 4KB ExactPageBuffer]
        if (rt.contiguous8kPair) {
            auto* p = static_cast<uint8_t*>(rt.contiguous8kPair);
            chunks.push_back({p, 4096u});
            chunks.push_back({p + 4096u, 4096u});
        }
    }

    for (MockRuntime::MockHeapChunk& chunk : chunks) {
        func(&chunk, userData);
    }
}

struct MockStackFrameInfo {
    const MockMethod* method = nullptr;
    uintptr_t         rawIp = 0;
    int32_t           lineNumber = 0;
};

IL2CPP_EXPORT void SX_API_FN(il2cpp_current_thread_walk_frame_stack)(void (*func)(const void*, void*), void* userData) {
    EnsureInitialized();
    if (!func) return;
    auto& rt = RT();
    if (rt.clsPlayer && rt.clsPlayer->methods.size() >= 2) {
        MockStackFrameInfo frames[2]{};
        frames[0].method = rt.clsPlayer->methods[0];
        frames[0].rawIp = reinterpret_cast<uintptr_t>(frames[0].method->MethodPointer());
        frames[0].lineNumber = 42;
        frames[1].method = rt.clsPlayer->methods[1];
        frames[1].rawIp = reinterpret_cast<uintptr_t>(frames[1].method->MethodPointer());
        frames[1].lineNumber = 99;
        func(&frames[0], userData);
        func(&frames[1], userData);
    }
}

// VM Header Size / Offset Helpers
IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_object_header_size)() {
    return static_cast<uint32_t>(kObjHdr);
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_array_object_header_size)() {
    return static_cast<uint32_t>(kArrHdr);
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_offset_of_array_bounds_in_array_object_header)() {
    return static_cast<uint32_t>(2u * kPtrSize);
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_offset_of_array_length_in_array_object_header)() {
    return static_cast<uint32_t>(3u * kPtrSize);
}

IL2CPP_EXPORT uint32_t SX_API_FN(il2cpp_allocation_granularity)() {
    return static_cast<uint32_t>(2u * kPtrSize);
}

// Allocator & ICall
IL2CPP_EXPORT void* SX_API_FN(il2cpp_alloc)(size_t size) {
    return std::malloc(size);
}

IL2CPP_EXPORT void SX_API_FN(il2cpp_free)(void* ptr) {
    std::free(ptr);
}

IL2CPP_EXPORT Il2CppMethodPointer SX_API_FN(il2cpp_resolve_icall)(const char* name) {
    EnsureInitialized();
    if (name && std::strcmp(name, "Game.Player::ComputeBonus") == 0) {
        void* fn = RT().profile.isPre2021MethodInfo
                       ? reinterpret_cast<void*>(&Mock_Player_ComputeBonus_Mono)
                       : reinterpret_cast<void*>(&Mock_Player_ComputeBonus_Modern);
        return reinterpret_cast<Il2CppMethodPointer>(fn);
    }
    return nullptr;
}

// =============================================================================
// Plain Test-Spy Helper Exports (Always Unobfuscated for TestRunner)
// =============================================================================
IL2CPP_EXPORT const char* mock_get_profile_name() {
    EnsureInitialized();
    return RT().profile.name.c_str();
}

IL2CPP_EXPORT bool mock_has_obfuscated_exports() {
#if defined(SX_MOCK_OBFUSCATED_EXPORTS) && SX_MOCK_OBFUSCATED_EXPORTS
    return true;
#else
    return false;
#endif
}

IL2CPP_EXPORT int  mock_get_event_subscribe_count()   { return RT().eventSubscribeCount; }
IL2CPP_EXPORT int  mock_get_event_unsubscribe_count() { return RT().eventUnsubscribeCount; }
IL2CPP_EXPORT int  mock_get_gc_wbarrier_count()       { return RT().gcWriteBarrierCount.load(std::memory_order_relaxed); }
IL2CPP_EXPORT void mock_reset_gc_wbarrier_count()     { RT().gcWriteBarrierCount.store(0, std::memory_order_relaxed); }
IL2CPP_EXPORT int  mock_get_gc_disable_count()        { return RT().gcDisableCount.load(std::memory_order_relaxed); }
IL2CPP_EXPORT int  mock_get_gc_enable_count()         { return RT().gcEnableCount.load(std::memory_order_relaxed); }
IL2CPP_EXPORT int  mock_get_gc_stop_world_count()     { return RT().gcStopWorldCount.load(std::memory_order_relaxed); }
IL2CPP_EXPORT int  mock_get_gc_start_world_count()    { return RT().gcStartWorldCount.load(std::memory_order_relaxed); }
IL2CPP_EXPORT int  mock_get_heap_walk_violations() {
    return RT().gcHeapWalkWithoutStopWorld.load(std::memory_order_relaxed) +
           RT().gcHeapWalkWithoutDisable.load(std::memory_order_relaxed) +
           RT().gcGcHandleForeachWhileStopped.load(std::memory_order_relaxed);
}
IL2CPP_EXPORT int  mock_get_reentrant_class_for_each_calls() {
    return RT().reentrantClassForEachCalls.load(std::memory_order_relaxed);
}
IL2CPP_EXPORT int  mock_get_weak_track_resurrection_calls() {
    return RT().gcWeakTrackResurrectionCalls.load(std::memory_order_relaxed);
}
IL2CPP_EXPORT void mock_set_force_empty_heap_walk(bool empty) {
    RT().forceEmptyHeapWalk.store(empty, std::memory_order_release);
}
IL2CPP_EXPORT MockObject* mock_get_large_buffer_obj()           { EnsureInitialized(); return RT().largeBufferObj; }
IL2CPP_EXPORT MockObject* mock_get_exact_page_buffer_obj()      { EnsureInitialized(); return RT().exactPageBufferObj; }
IL2CPP_EXPORT MockObject* mock_get_contiguous_exact_page_obj()  { EnsureInitialized(); return RT().contiguousExactPageObj; }
IL2CPP_EXPORT MockObject* mock_get_contiguous_free_large_ghost() { EnsureInitialized(); return RT().contiguousFreeLargeGhost; }
IL2CPP_EXPORT void mock_get_trap_ptrs(void** outInterior, void** outInvalidMonitor, void** outFreeGhost) {
    EnsureInitialized();
    if (outInterior)       *outInterior       = RT().interiorTrapPtr;
    if (outInvalidMonitor) *outInvalidMonitor = RT().invalidMonitorTrapPtr;
    if (outFreeGhost)      *outFreeGhost      = RT().freeHblkGhostPtr;
}
IL2CPP_EXPORT void mock_attach_valid_monitor(MockObject* obj) {
    EnsureInitialized();
    if (obj) obj->monitor = &RT().dummyMonitorData[0];
}
IL2CPP_EXPORT bool mock_uses_64bit_gchandle() {
    EnsureInitialized();
    return RT().profile.use64BitGcHandle;
}
IL2CPP_EXPORT int  mock_get_wrong_ctor_count()        { return RT().wrongCtorCallCount.load(std::memory_order_relaxed); }
IL2CPP_EXPORT int  mock_get_static_value_null_set_count() {
    return RT().staticValueNullSetAttempts.load(std::memory_order_relaxed);
}
IL2CPP_EXPORT MockObject* mock_get_collider_obj() {
    EnsureInitialized();
    return RT().mockColliderObj;
}
IL2CPP_EXPORT void mock_set_raycasthit_direct_ptr(bool enable) {
    EnsureInitialized();
    std::lock_guard lock(RT().mutex);
    auto& rt = RT();
    if (rt.mRaycastHitGetCol) {
        void* fn = enable ? reinterpret_cast<void*>(&Mock_RaycastHit_GetCollider) : nullptr;
        rt.mRaycastHitGetCol->words[0] = fn;
        if (!rt.profile.isPre2021MethodInfo) rt.mRaycastHitGetCol->words[1] = fn;
    }
    if (rt.mRaycastHit2DGetCol) {
        void* fn2d = enable ? reinterpret_cast<void*>(&Mock_RaycastHit2D_GetCollider) : nullptr;
        rt.mRaycastHit2DGetCol->words[0] = fn2d;
        if (!rt.profile.isPre2021MethodInfo) rt.mRaycastHit2DGetCol->words[1] = fn2d;
    }
}

IL2CPP_EXPORT void mock_set_nullable_mono_layout(bool monoLayout) {
    EnsureInitialized();
    std::lock_guard lock(RT().mutex);
    auto& rt = RT();
    if (!rt.clsNullable || !rt.fNullableHasValue || !rt.fNullableValue) return;
    rt.clsNullable->fields.clear();
    if (monoLayout) {
        rt.fNullableValue->offset = 0;
        rt.fNullableHasValue->offset = 4;
        rt.clsNullable->fields.push_back(rt.fNullableValue);
        rt.clsNullable->fields.push_back(rt.fNullableHasValue);
    } else {
        rt.fNullableHasValue->offset = 0;
        rt.fNullableValue->offset = 4;
        rt.clsNullable->fields.push_back(rt.fNullableHasValue);
        rt.clsNullable->fields.push_back(rt.fNullableValue);
    }
}

#if defined(_WIN32)
BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        EnsureInitialized();
    }
    return TRUE;
}
#else
__attribute__((constructor))
static void MockGameAssembly_OnLoad() {
    EnsureInitialized();
}
#endif
