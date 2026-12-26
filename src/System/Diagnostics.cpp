#include "../../include/SxIL2CPP/System/Diagnostics.hpp"
#include "../../include/SxIL2CPP/System/Array.hpp"
#include "../../include/SxIL2CPP/System/String.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"

#include <cstring>

namespace Sx::System {

namespace {

// IL2CPP ABI for il2cpp_current_thread_walk_frame_stack:
//   struct Il2CppStackFrameInfo { const MethodInfo* method; uintptr_t raw_ip; int sourceCodeLineNumber; ... };
// Across all IL2CPP versions, `const MethodInfo* method` is the first field (offset 0).
struct NativeStackFramePrefix {
    const MethodInfo* method = nullptr;
};

template <typename T>
[[nodiscard]] T ReadOffset(const Il2CppObject* obj, size_t offset) noexcept {
    if (!obj || offset == RuntimeLayout::kInvalidOffset) return T{};
    T value{};
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(obj) + offset, sizeof(T));
    return value;
}

struct WalkBridge {
    FastStackWalk::RawCallback cb       = nullptr;
    void*                      userData = nullptr;
    bool                       stopped  = false;
};

void NativeFrameTrampoline(const void* rawInfo, void* userData) {
    auto* bridge = static_cast<WalkBridge*>(userData);
    const auto* info = static_cast<const NativeStackFramePrefix*>(rawInfo);
    if (!bridge || bridge->stopped || !bridge->cb || !info || !info->method) {
        return;
    }
    if (!bridge->cb(Sx::Method(info->method), bridge->userData)) {
        bridge->stopped = true;
    }
}

} // namespace

void FastStackWalk::WalkRaw(RawCallback cb, void* userData) noexcept {
    if (!cb) return;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_current_thread_walk_frame_stack) return;

    WalkBridge bridge{cb, userData, false};
    ex.il2cpp_current_thread_walk_frame_stack(&NativeFrameTrampoline, &bridge);
}

std::vector<StackFrameInfo> StackTrace::Capture(bool needFileInfo) {
    std::vector<StackFrameInfo> frames;

    const Sx::Image corlib = Sx::Image::Corlib();
    if (!corlib.Valid()) return frames;

    const Sx::Class stCls = corlib.GetClass("System.Diagnostics", "StackTrace");
    if (!stCls.Valid()) return frames;

    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_new) return frames;

    Il2CppObject* stObj = ex.il2cpp_object_new(stCls.Raw());
    if (!stObj) return frames;

    const Sx::GcRoot<Il2CppObject> stRoot(stObj);
    Il2CppObject* liveSt = stRoot.Valid() ? stRoot.Get() : stObj;

    // Disambiguate StackTrace..ctor(Boolean) from .ctor(Int32), .ctor(Exception), .ctor(StackFrame)
    Sx::Method ctorBool{};
    for (const MethodInfo* rawMethod : stCls.MethodsSpan()) {
        const Sx::Method m(rawMethod);
        if (m.Name() == ".ctor" && m.ParamCount() == 1 &&
            m.ParamType(0).Kind() == TypeEnum::Boolean) {
            ctorBool = m;
            break;
        }
    }
    if (ctorBool.Valid()) {
        ctorBool.RuntimeInvoke<void>(liveSt, needFileInfo);
    } else {
        const Sx::Method ctor0 = stCls.Method(".ctor", 0);
        if (!ctor0.Valid()) return frames;
        ctor0.RuntimeInvoke<void>(liveSt);
    }

    const Sx::Method getFrames = stCls.Method("GetFrames", 0);
    if (!getFrames.Valid()) return frames;

    liveSt = stRoot.Valid() ? stRoot.Get() : liveSt;
    Il2CppObject* arrObj = getFrames.RuntimeInvoke<Il2CppObject*>(liveSt);
    if (!arrObj) return frames;

    const Sx::GcRoot<Il2CppArray> arrRoot(reinterpret_cast<Il2CppArray*>(arrObj));
    const Array<Il2CppObject*> rawFrames(
        arrRoot.Valid() ? arrRoot.Get() : reinterpret_cast<Il2CppArray*>(arrObj));
    const size_t count = rawFrames.Length();
    if (count == 0) return frames;

    const auto& sf = Layout().stackFrame;
    frames.reserve(count);

    for (size_t i = 0; i < count; ++i) {
        Il2CppObject* frameObj = rawFrames.At(i);
        if (!frameObj) continue;

        StackFrameInfo info{};
        info.ilOffset     = ReadOffset<int32_t>(frameObj, sf.ilOffset);
        info.nativeOffset = ReadOffset<int32_t>(frameObj, sf.nativeOffset);
        info.lineNumber   = ReadOffset<int32_t>(frameObj, sf.lineNumber);
        info.columnNumber = ReadOffset<int32_t>(frameObj, sf.columnNumber);

        if (Il2CppString* fileStr = ReadOffset<Il2CppString*>(frameObj, sf.fileName)) {
            info.fileName = String(fileStr).ToUtf8();
        }

        if (Il2CppObject* mbObj = ReadOffset<Il2CppObject*>(frameObj, sf.methodBase)) {
            const Sx::Method m = Sx::Method::FromReflection(reinterpret_cast<Il2CppReflectionMethod*>(mbObj));
            if (m.Valid()) {
                info.method     = m;
                info.methodName = std::string(m.Name());
                if (const Sx::Class decl = m.DeclaringClass(); decl.Valid()) {
                    info.className = decl.FullName();
                }
            }
        }

        if (info.methodName.empty()) {
            if (Il2CppString* internalName = ReadOffset<Il2CppString*>(frameObj, sf.internalMethodName)) {
                info.methodName = String(internalName).ToUtf8();
            }
        }

        frames.push_back(std::move(info));
    }

    return frames;
}

} // namespace Sx::System
