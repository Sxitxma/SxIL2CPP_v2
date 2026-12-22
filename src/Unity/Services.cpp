#include "../../include/SxIL2CPP/Unity/Services.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/System/Array.hpp"
#include "../../include/SxIL2CPP/System/String.hpp"

#include <mutex>
#include <utility>

namespace Sx::Unity {

namespace {

template <typename Ret, typename... Args, typename... CallArgs>
Ret CallFastStatic(const BoundMethod<Ret(Args...)>& bm, CallArgs&&... args) noexcept {
    if (!Sx::IsInitialized()) {
        if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
    }
    const MethodInfo* m = bm.Raw();
    if (!m) {
        if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
    }
    const Il2CppMethodPointer ptr = *reinterpret_cast<const Il2CppMethodPointer*>(m);
    if (ptr) {
        if constexpr (std::is_void_v<Ret>) {
            bm.CallDirectStatic(std::forward<CallArgs>(args)...);
            return;
        } else {
            return bm.CallDirectStatic(std::forward<CallArgs>(args)...);
        }
    }
    if constexpr (std::is_void_v<Ret>) {
        bm.InvokeStatic(std::forward<CallArgs>(args)...);
        return;
    } else {
        return bm.InvokeStatic(std::forward<CallArgs>(args)...);
    }
}

const MethodInfo* FindNonStringKeyMethod(Il2CppClass* clsRaw, std::string_view name) noexcept {
    const Sx::Class cls(clsRaw);
    if (!cls.Valid()) return nullptr;
    for (const Sx::Method& m : cls.Methods()) {
        if (m.Name() == name && !m.IsGeneric() &&
            m.ParamCount() == 1u &&
            m.ParamType(0u).Kind() != TypeEnum::String) {
            return m.Raw();
        }
    }
    return nullptr;
}

struct ServicesBindings {
    ServicesBindings() = default;
    ServicesBindings(const ServicesBindings&)            = delete;
    ServicesBindings& operator=(const ServicesBindings&) = delete;

    // Application
    BoundClass appClass{"UnityEngine", "Application"};
    BoundMethod<Il2CppString*()> appVersion{appClass, "get_version", 0};
    BoundMethod<Il2CppString*()> appUnityVersion{appClass, "get_unityVersion", 0};
    BoundMethod<Il2CppString*()> appProductName{appClass, "get_productName", 0};
    BoundMethod<Il2CppString*()> appIdentifier{appClass, "get_identifier", 0};
    BoundMethod<Il2CppString*()> appPersistentPath{appClass, "get_persistentDataPath", 0};
    BoundMethod<int32_t()>       appGetTargetFps{appClass, "get_targetFrameRate", 0};
    BoundMethod<void(int32_t)>   appSetTargetFps{appClass, "set_targetFrameRate", 1};
    BoundMethod<bool()>          appIsFocused{appClass, "get_isFocused", 0};

    // Input & New Input System probe
    BoundClass inputClass{"UnityEngine", "Input"};
    BoundClass newInputSystemClass{"UnityEngine.InputSystem", "InputSystem"};
    BoundMethod<bool(int32_t)> inputGetKey{
        [this]() { return FindNonStringKeyMethod(inputClass.Raw(), "GetKey"); }};
    BoundMethod<bool(int32_t)> inputGetKeyDown{
        [this]() { return FindNonStringKeyMethod(inputClass.Raw(), "GetKeyDown"); }};
    BoundMethod<bool(int32_t)> inputGetKeyUp{
        [this]() { return FindNonStringKeyMethod(inputClass.Raw(), "GetKeyUp"); }};
    BoundMethod<bool(int32_t)> inputGetMouseBtn{inputClass, "GetMouseButton", 1};
    BoundMethod<bool(int32_t)> inputGetMouseBtnDown{inputClass, "GetMouseButtonDown", 1};
    BoundMethod<Vector3()>     inputMousePos{inputClass, "get_mousePosition", 0};
    BoundMethod<int32_t()>     inputTouchCount{inputClass, "get_touchCount", 0};

    // Cursor
    BoundClass cursorClass{"UnityEngine", "Cursor"};
    BoundMethod<bool()>        curGetVisible{cursorClass, "get_visible", 0};
    BoundMethod<void(bool)>    curSetVisible{cursorClass, "set_visible", 1};
    BoundMethod<int32_t()>     curGetLockState{cursorClass, "get_lockState", 0};
    BoundMethod<void(int32_t)> curSetLockState{cursorClass, "set_lockState", 1};

    // PlayerPrefs
    BoundClass prefsClass{"UnityEngine", "PlayerPrefs"};
    BoundMethod<int32_t(std::string_view, int32_t)>        ppGetInt2{prefsClass, "GetInt", 2};
    BoundMethod<int32_t(std::string_view)>                 ppGetInt1{prefsClass, "GetInt", 1};
    BoundMethod<void(std::string_view, int32_t)>           ppSetInt{prefsClass, "SetInt", 2};
    BoundMethod<float(std::string_view, float)>            ppGetFloat2{prefsClass, "GetFloat", 2};
    BoundMethod<float(std::string_view)>                   ppGetFloat1{prefsClass, "GetFloat", 1};
    BoundMethod<void(std::string_view, float)>             ppSetFloat{prefsClass, "SetFloat", 2};
    BoundMethod<Il2CppString*(std::string_view, std::string_view)> ppGetString2{prefsClass, "GetString", 2};
    BoundMethod<Il2CppString*(std::string_view)>           ppGetString1{prefsClass, "GetString", 1};
    BoundMethod<void(std::string_view, std::string_view)>  ppSetString{prefsClass, "SetString", 2};
    BoundMethod<bool(std::string_view)>                    ppHasKey{prefsClass, "HasKey", 1};
    BoundMethod<void(std::string_view)>                    ppDeleteKey{prefsClass, "DeleteKey", 1};
    BoundMethod<void()>                                    ppSave{prefsClass, "Save", 0};

    // Resources
    BoundClass resourcesClass{"UnityEngine", "Resources"};
    BoundMethod<Il2CppArray*(Il2CppObject*)> resFindAll{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(resourcesClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "FindObjectsOfTypeAll" && !m.IsGeneric() &&
                    m.ParamCount() == 1u) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(std::string_view, Il2CppObject*)> resLoad2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(resourcesClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Load" && !m.IsGeneric() &&
                    m.ParamCount() == 2u &&
                    m.ParamType(0u).Kind() == TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(std::string_view)> resLoad1{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(resourcesClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Load" && !m.IsGeneric() &&
                    m.ParamCount() == 1u &&
                    m.ParamType(0u).Kind() == TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    // AssetBundle
    BoundClass assetBundleClass{"UnityEngine", "AssetBundle"};
    BoundMethod<Il2CppObject*(std::string_view)>                   abLoadFromFile1{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(assetBundleClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "LoadFromFile" && !m.IsGeneric() &&
                    m.ParamCount() == 1u &&
                    m.ParamType(0u).Kind() == TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(std::string_view, uint32_t, uint64_t)> abLoadFromFile3{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(assetBundleClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "LoadFromFile" && !m.IsGeneric() &&
                    m.ParamCount() == 3u &&
                    m.ParamType(0u).Kind() == TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(std::string_view, Il2CppObject*)>    abLoadAsset2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(assetBundleClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "LoadAsset" && !m.IsGeneric() &&
                    m.ParamCount() == 2u &&
                    m.ParamType(0u).Kind() == TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(std::string_view)>                   abLoadAsset1{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(assetBundleClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "LoadAsset" && !m.IsGeneric() &&
                    m.ParamCount() == 1u &&
                    m.ParamType(0u).Kind() == TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<void(bool)>                                        abUnload{assetBundleClass, "Unload", 1};

    // JsonUtility (primary) & Newtonsoft.Json.JsonConvert (fallback)
    BoundClass jsonUtilityClass{"UnityEngine", "JsonUtility"};
    BoundMethod<Il2CppString*(Il2CppObject*, bool)>            juToJson2{jsonUtilityClass, "ToJson", 2};
    BoundMethod<Il2CppString*(Il2CppObject*)>                  juToJson1{jsonUtilityClass, "ToJson", 1};
    BoundMethod<Il2CppObject*(std::string_view, Il2CppObject*)> juFromJson2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(jsonUtilityClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "FromJson" && !m.IsGeneric() &&
                    m.ParamCount() == 2u &&
                    m.ParamType(0u).Kind() == TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    BoundClass jsonConvertClass{"Newtonsoft.Json", "JsonConvert"};
    BoundMethod<Il2CppString*(Il2CppObject*, int32_t)>         njSerialize2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(jsonConvertClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "SerializeObject" && !m.IsGeneric() &&
                    m.ParamCount() == 2u &&
                    m.ParamType(1u).Kind() != TypeEnum::Class) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppString*(Il2CppObject*)>                  njSerialize1{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(jsonConvertClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "SerializeObject" && !m.IsGeneric() &&
                    m.ParamCount() == 1u) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(std::string_view, Il2CppObject*)> njDeserialize2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(jsonConvertClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "DeserializeObject" && !m.IsGeneric() &&
                    m.ParamCount() == 2u &&
                    m.ParamType(0u).Kind() == TypeEnum::String) {
                    const Sx::Class p1 = m.ParamType(1u).GetClass();
                    if (!p1.Valid() || p1.Name() == "Type") {
                        return m.Raw();
                    }
                }
            }
            return nullptr;
        }};

    void Reset() noexcept {
        appClass.Reset();
        appVersion.Reset(); appUnityVersion.Reset(); appProductName.Reset();
        appIdentifier.Reset(); appPersistentPath.Reset();
        appGetTargetFps.Reset(); appSetTargetFps.Reset(); appIsFocused.Reset();

        inputClass.Reset(); newInputSystemClass.Reset();
        inputGetKey.Reset(); inputGetKeyDown.Reset(); inputGetKeyUp.Reset();
        inputGetMouseBtn.Reset(); inputGetMouseBtnDown.Reset();
        inputMousePos.Reset(); inputTouchCount.Reset();

        cursorClass.Reset();
        curGetVisible.Reset(); curSetVisible.Reset();
        curGetLockState.Reset(); curSetLockState.Reset();

        prefsClass.Reset();
        ppGetInt2.Reset(); ppGetInt1.Reset(); ppSetInt.Reset();
        ppGetFloat2.Reset(); ppGetFloat1.Reset(); ppSetFloat.Reset();
        ppGetString2.Reset(); ppGetString1.Reset(); ppSetString.Reset();
        ppHasKey.Reset(); ppDeleteKey.Reset(); ppSave.Reset();

        resourcesClass.Reset();
        resFindAll.Reset(); resLoad2.Reset(); resLoad1.Reset();

        assetBundleClass.Reset();
        abLoadFromFile1.Reset(); abLoadFromFile3.Reset();
        abLoadAsset2.Reset(); abLoadAsset1.Reset(); abUnload.Reset();

        jsonUtilityClass.Reset();
        juToJson2.Reset(); juToJson1.Reset(); juFromJson2.Reset();

        jsonConvertClass.Reset();
        njSerialize2.Reset(); njSerialize1.Reset(); njDeserialize2.Reset();
    }
};

ServicesBindings& GetServicesBindings() {
    static ServicesBindings bindings;
    static std::once_flag once;
    std::call_once(once, []() {
        RegisterShutdownHook(+[]() { GetServicesBindings().Reset(); });
    });
    return bindings;
}

} // namespace

namespace Detail {

Sx::Class ResolveServicesType(const char* className) noexcept {
    if (!className || !Sx::IsInitialized()) return {};
    return Sx::Class(Sx::Detail::FindClassByTwoArgs("UnityEngine", className));
}

} // namespace Detail

// -----------------------------------------------------------------------------
// Application
// -----------------------------------------------------------------------------
std::string Application::Version() {
    return System::String(CallFastStatic(GetServicesBindings().appVersion)).ToUtf8();
}

std::string Application::UnityVersion() {
    return System::String(CallFastStatic(GetServicesBindings().appUnityVersion)).ToUtf8();
}

std::string Application::ProductName() {
    return System::String(CallFastStatic(GetServicesBindings().appProductName)).ToUtf8();
}

std::string Application::Identifier() {
    return System::String(CallFastStatic(GetServicesBindings().appIdentifier)).ToUtf8();
}

std::string Application::PersistentDataPath() {
    return System::String(CallFastStatic(GetServicesBindings().appPersistentPath)).ToUtf8();
}

int32_t Application::TargetFrameRate() noexcept {
    return CallFastStatic(GetServicesBindings().appGetTargetFps);
}

void Application::SetTargetFrameRate(int32_t fps) noexcept {
    CallFastStatic(GetServicesBindings().appSetTargetFps, fps);
}

bool Application::IsFocused() noexcept {
    return CallFastStatic(GetServicesBindings().appIsFocused);
}

// -----------------------------------------------------------------------------
// Input (InvokeStatic safely catches InvalidOperationException when New Input System Only)
// -----------------------------------------------------------------------------
bool Input::GetKey(int32_t keyCode) noexcept {
    if (!Sx::IsInitialized()) return false;
    return GetServicesBindings().inputGetKey.InvokeStatic(keyCode);
}

bool Input::GetKeyDown(int32_t keyCode) noexcept {
    if (!Sx::IsInitialized()) return false;
    return GetServicesBindings().inputGetKeyDown.InvokeStatic(keyCode);
}

bool Input::GetKeyUp(int32_t keyCode) noexcept {
    if (!Sx::IsInitialized()) return false;
    return GetServicesBindings().inputGetKeyUp.InvokeStatic(keyCode);
}

bool Input::GetMouseButton(int32_t button) noexcept {
    if (!Sx::IsInitialized()) return false;
    return GetServicesBindings().inputGetMouseBtn.InvokeStatic(button);
}

bool Input::GetMouseButtonDown(int32_t button) noexcept {
    if (!Sx::IsInitialized()) return false;
    return GetServicesBindings().inputGetMouseBtnDown.InvokeStatic(button);
}

Vector3 Input::MousePosition() noexcept {
    if (!Sx::IsInitialized()) return Vector3::Zero();
    return GetServicesBindings().inputMousePos.InvokeStatic();
}

int32_t Input::TouchCount() noexcept {
    if (!Sx::IsInitialized()) return 0;
    return GetServicesBindings().inputTouchCount.InvokeStatic();
}

bool Input::UsesNewInputSystem() noexcept {
    if (!Sx::IsInitialized()) return false;
    return GetServicesBindings().newInputSystemClass.Valid();
}

// -----------------------------------------------------------------------------
// Cursor
// -----------------------------------------------------------------------------
bool Cursor::Visible() noexcept {
    return CallFastStatic(GetServicesBindings().curGetVisible);
}

void Cursor::SetVisible(bool visible) noexcept {
    CallFastStatic(GetServicesBindings().curSetVisible, visible);
}

CursorLockMode Cursor::LockState() noexcept {
    return static_cast<CursorLockMode>(CallFastStatic(GetServicesBindings().curGetLockState));
}

void Cursor::SetLockState(CursorLockMode mode) noexcept {
    CallFastStatic(GetServicesBindings().curSetLockState, static_cast<int32_t>(mode));
}

// -----------------------------------------------------------------------------
// PlayerPrefs
// -----------------------------------------------------------------------------
int32_t PlayerPrefs::GetInt(std::string_view key, int32_t defaultValue) noexcept {
    if (key.empty() || !Sx::IsInitialized()) return defaultValue;
    auto& b = GetServicesBindings();
    if (b.ppGetInt2.Valid()) {
        return b.ppGetInt2.InvokeStatic(key, defaultValue);
    }
    if (b.ppGetInt1.Valid()) {
        if (b.ppHasKey.Valid() && !b.ppHasKey.InvokeStatic(key)) {
            return defaultValue;
        }
        return b.ppGetInt1.InvokeStatic(key);
    }
    return defaultValue;
}

void PlayerPrefs::SetInt(std::string_view key, int32_t value) noexcept {
    if (key.empty() || !Sx::IsInitialized()) return;
    GetServicesBindings().ppSetInt.InvokeStatic(key, value);
}

float PlayerPrefs::GetFloat(std::string_view key, float defaultValue) noexcept {
    if (key.empty() || !Sx::IsInitialized()) return defaultValue;
    auto& b = GetServicesBindings();
    if (b.ppGetFloat2.Valid()) {
        return b.ppGetFloat2.InvokeStatic(key, defaultValue);
    }
    if (b.ppGetFloat1.Valid()) {
        if (b.ppHasKey.Valid() && !b.ppHasKey.InvokeStatic(key)) {
            return defaultValue;
        }
        return b.ppGetFloat1.InvokeStatic(key);
    }
    return defaultValue;
}

void PlayerPrefs::SetFloat(std::string_view key, float value) noexcept {
    if (key.empty() || !Sx::IsInitialized()) return;
    GetServicesBindings().ppSetFloat.InvokeStatic(key, value);
}

std::string PlayerPrefs::GetString(std::string_view key, std::string_view defaultValue) {
    if (key.empty() || !Sx::IsInitialized()) return std::string(defaultValue);
    auto& b = GetServicesBindings();
    if (b.ppGetString2.Valid()) {
        Il2CppString* s = b.ppGetString2.InvokeStatic(key, defaultValue);
        return s ? System::String(s).ToUtf8() : std::string(defaultValue);
    }
    if (b.ppGetString1.Valid()) {
        if (b.ppHasKey.Valid() && !b.ppHasKey.InvokeStatic(key)) {
            return std::string(defaultValue);
        }
        Il2CppString* s = b.ppGetString1.InvokeStatic(key);
        return s ? System::String(s).ToUtf8() : std::string(defaultValue);
    }
    return std::string(defaultValue);
}

void PlayerPrefs::SetString(std::string_view key, std::string_view value) noexcept {
    if (key.empty() || !Sx::IsInitialized()) return;
    GetServicesBindings().ppSetString.InvokeStatic(key, value);
}

bool PlayerPrefs::HasKey(std::string_view key) noexcept {
    if (key.empty() || !Sx::IsInitialized()) return false;
    return GetServicesBindings().ppHasKey.InvokeStatic(key);
}

void PlayerPrefs::DeleteKey(std::string_view key) noexcept {
    if (key.empty() || !Sx::IsInitialized()) return;
    GetServicesBindings().ppDeleteKey.InvokeStatic(key);
}

void PlayerPrefs::Save() noexcept {
    if (!Sx::IsInitialized()) return;
    GetServicesBindings().ppSave.InvokeStatic();
}

// -----------------------------------------------------------------------------
// Resources
// -----------------------------------------------------------------------------
std::vector<UnityObject> Resources::FindObjectsOfTypeAll(Sx::Class typeClass) {
    std::vector<UnityObject> out;
    if (!typeClass.Valid() || !Sx::IsInitialized()) return out;

    const Sx::Object typeObj = typeClass.GetType().ReflectionObject();
    if (!typeObj.Valid()) return out;

    Il2CppArray* arr = GetServicesBindings().resFindAll.InvokeStatic(typeObj.Raw());
    if (!arr) return out;

    const System::Array<Il2CppObject*> managed(arr);
    const size_t len = managed.Length();
    out.reserve(len);
    for (size_t i = 0u; i < len; ++i) {
        if (Il2CppObject* raw = managed.At(i)) {
            UnityObject obj(raw);
            if (obj.IsAlive()) {
                out.push_back(obj);
            }
        }
    }
    return out;
}

UnityObject Resources::Load(std::string_view path, Sx::Class typeClass) noexcept {
    if (path.empty() || !Sx::IsInitialized()) return {};
    auto& b = GetServicesBindings();

    if (typeClass.Valid() && b.resLoad2.Valid()) {
        const Sx::Object typeObj = typeClass.GetType().ReflectionObject();
        if (typeObj.Valid()) {
            return UnityObject(b.resLoad2.InvokeStatic(path, typeObj.Raw()));
        }
    }
    if (b.resLoad1.Valid()) {
        return UnityObject(b.resLoad1.InvokeStatic(path));
    }
    return {};
}

// -----------------------------------------------------------------------------
// AssetBundle
// -----------------------------------------------------------------------------
AssetBundle AssetBundle::LoadFromFile(std::string_view path) noexcept {
    if (path.empty() || !Sx::IsInitialized()) return {};
    auto& b = GetServicesBindings();
    if (b.abLoadFromFile1.Valid()) {
        return AssetBundle(b.abLoadFromFile1.InvokeStatic(path));
    }
    if (b.abLoadFromFile3.Valid()) {
        return AssetBundle(b.abLoadFromFile3.InvokeStatic(path, 0u, 0ULL));
    }
    return {};
}

UnityObject AssetBundle::LoadAsset(std::string_view name, Sx::Class typeClass) const noexcept {
    if (!IsAlive() || name.empty() || !Sx::IsInitialized()) return {};
    auto& b = GetServicesBindings();

    if (typeClass.Valid() && b.abLoadAsset2.Valid()) {
        const Sx::Object typeObj = typeClass.GetType().ReflectionObject();
        if (typeObj.Valid()) {
            return UnityObject(b.abLoadAsset2.Invoke(raw_, name, typeObj.Raw()));
        }
    }
    if (b.abLoadAsset1.Valid()) {
        return UnityObject(b.abLoadAsset1.Invoke(raw_, name));
    }
    if (b.abLoadAsset2.Valid()) {
        const Sx::Class objCls = Sx::Class(Sx::Detail::FindClassByTwoArgs("UnityEngine", "Object"));
        const Sx::Object typeObj = objCls.Valid() ? objCls.GetType().ReflectionObject() : Sx::Object{};
        if (typeObj.Valid()) {
            return UnityObject(b.abLoadAsset2.Invoke(raw_, name, typeObj.Raw()));
        }
    }
    return {};
}

void AssetBundle::Unload(bool unloadAllLoadedObjects) const noexcept {
    if (!IsAlive() || !Sx::IsInitialized()) return;
    GetServicesBindings().abUnload.Invoke(raw_, unloadAllLoadedObjects);
}

// -----------------------------------------------------------------------------
// Json (UnityEngine.JsonUtility -> automatic fallback Newtonsoft.Json.JsonConvert)
// -----------------------------------------------------------------------------
std::string Json::ToJson(Sx::Object obj, bool pretty) {
    if (!obj.Valid() || !Sx::IsInitialized()) return {};
    auto& b = GetServicesBindings();

    // Primary: UnityEngine.JsonUtility
    if (pretty && b.juToJson2.Valid()) {
        return System::String(b.juToJson2.InvokeStatic(obj.Raw(), true)).ToUtf8();
    }
    if (!pretty && b.juToJson1.Valid()) {
        return System::String(b.juToJson1.InvokeStatic(obj.Raw())).ToUtf8();
    }
    if (b.juToJson2.Valid()) {
        return System::String(b.juToJson2.InvokeStatic(obj.Raw(), pretty)).ToUtf8();
    }
    if (b.juToJson1.Valid()) {
        return System::String(b.juToJson1.InvokeStatic(obj.Raw())).ToUtf8();
    }

    // Automatic fallback: Newtonsoft.Json.JsonConvert (Formatting: None=0, Indented=1)
    if (pretty && b.njSerialize2.Valid()) {
        return System::String(b.njSerialize2.InvokeStatic(obj.Raw(), 1)).ToUtf8();
    }
    if (!pretty && b.njSerialize1.Valid()) {
        return System::String(b.njSerialize1.InvokeStatic(obj.Raw())).ToUtf8();
    }
    if (b.njSerialize2.Valid()) {
        return System::String(b.njSerialize2.InvokeStatic(obj.Raw(), pretty ? 1 : 0)).ToUtf8();
    }
    if (b.njSerialize1.Valid()) {
        return System::String(b.njSerialize1.InvokeStatic(obj.Raw())).ToUtf8();
    }

    return {};
}

Sx::Object Json::FromJson(std::string_view json, Sx::Class typeClass) {
    if (json.empty() || !typeClass.Valid() || !Sx::IsInitialized()) return {};
    const Sx::Object typeObj = typeClass.GetType().ReflectionObject();
    if (!typeObj.Valid()) return {};

    auto& b = GetServicesBindings();
    if (b.juFromJson2.Valid()) {
        return Sx::Object(b.juFromJson2.InvokeStatic(json, typeObj.Raw()));
    }
    if (b.njDeserialize2.Valid()) {
        return Sx::Object(b.njDeserialize2.InvokeStatic(json, typeObj.Raw()));
    }
    return {};
}

} // namespace Sx::Unity
