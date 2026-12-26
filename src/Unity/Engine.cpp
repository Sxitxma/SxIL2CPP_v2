#include "../../include/SxIL2CPP/Unity/Engine.hpp"
#include "../../include/SxIL2CPP/System/Array.hpp"
#include "../../include/SxIL2CPP/System/String.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"

#include <mutex>
#include <utility>

namespace Sx::Unity {

namespace {

template <typename Ret, typename... Args, typename Obj, typename... CallArgs>
Ret CallFast(const BoundMethod<Ret(Args...)>& bm, const Obj& inst, CallArgs&&... args) noexcept {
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
            bm.CallDirect(inst, std::forward<CallArgs>(args)...);
            return;
        } else {
            return bm.CallDirect(inst, std::forward<CallArgs>(args)...);
        }
    }
    if constexpr (std::is_void_v<Ret>) {
        bm.Invoke(inst, std::forward<CallArgs>(args)...);
        return;
    } else {
        return bm.Invoke(inst, std::forward<CallArgs>(args)...);
    }
}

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

// Safe value-type `Scene` instance method invoker:
// - Direct AOT `methodPointer` expects unboxed `Scene*` (`&h`, zero GC allocation).
// - Fallback `il2cpp_runtime_invoke` ALWAYS expects a BOXED `Il2CppObject*` (`il2cpp_value_box`)!
template <typename Ret>
Ret CallSceneMethod(const BoundMethod<Ret()>& bm, Il2CppClass* sceneCls, int32_t handleVal) noexcept {
    if (!Sx::IsInitialized()) {
        return Ret{};
    }
    const MethodInfo* m = bm.Raw();
    if (!m) {
        return Ret{};
    }
    int32_t h = handleVal;
    const Il2CppMethodPointer ptr = *reinterpret_cast<const Il2CppMethodPointer*>(m);
    if (ptr) {
        return bm.CallDirect(&h);
    }

    const Exports& ex = GetExports();
    if (!sceneCls || !ex.il2cpp_value_box) {
        return Ret{};
    }
    Il2CppObject* boxed = ex.il2cpp_value_box(sceneCls, &h);
    if (!boxed) {
        return Ret{};
    }
    Sx::GcRoot<Il2CppObject> boxGuard(boxed);
    return bm.Invoke(boxGuard.Valid() ? boxGuard.Get() : boxed);
}

template <typename HandleT>
std::vector<HandleT> CollectAliveHandles(Il2CppArray* arr) {
    std::vector<HandleT> out;
    if (!arr) return out;

    const System::Array<Il2CppObject*> managed(arr);
    const size_t len = managed.Length();
    if (len == 0) return out;

    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        if (Il2CppObject* raw = managed.At(i)) {
            HandleT h(raw);
            if (h.IsAlive()) {
                out.push_back(h);
            }
        }
    }
    return out;
}

struct EngineBindings {
    EngineBindings() = default;
    EngineBindings(const EngineBindings&) = delete;
    EngineBindings& operator=(const EngineBindings&) = delete;

    // UnityEngine.Object (static FindObjectsByType / FindObjectsOfType)
    BoundClass unityObjectClass{"UnityEngine", "Object"};
    BoundMethod<Il2CppArray*(Il2CppObject*, int32_t, int32_t)> objFindObjectsByType3{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(unityObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "FindObjectsByType" && !m.IsGeneric() &&
                    m.ParamCount() == 3 &&
                    m.ParamType(0).Kind() != TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppArray*(Il2CppObject*, int32_t)> objFindObjectsByType2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(unityObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "FindObjectsByType" && !m.IsGeneric() &&
                    m.ParamCount() == 2 &&
                    m.ParamType(0).Kind() != TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppArray*(Il2CppObject*, bool)> objFindObjectsOfType2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(unityObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "FindObjectsOfType" && !m.IsGeneric() &&
                    m.ParamCount() == 2 &&
                    m.ParamType(0).Kind() != TypeEnum::String &&
                    m.ParamType(1).Kind() == TypeEnum::Boolean) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppArray*(Il2CppObject*)> objFindObjectsOfType1{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(unityObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "FindObjectsOfType" && !m.IsGeneric() &&
                    m.ParamCount() == 1 &&
                    m.ParamType(0).Kind() != TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    // Transform
    BoundClass transformClass{"UnityEngine", "Transform"};
    BoundMethod<Vector3()>                    tGetPos{transformClass, "get_position", 0};
    BoundMethod<void(Vector3)>                tSetPos{transformClass, "set_position", 1};
    BoundMethod<Vector3()>                    tGetLocalPos{transformClass, "get_localPosition", 0};
    BoundMethod<void(Vector3)>                tSetLocalPos{transformClass, "set_localPosition", 1};
    BoundMethod<Quaternion()>                 tGetRot{transformClass, "get_rotation", 0};
    BoundMethod<void(Quaternion)>             tSetRot{transformClass, "set_rotation", 1};
    BoundMethod<Quaternion()>                 tGetLocalRot{transformClass, "get_localRotation", 0};
    BoundMethod<void(Quaternion)>             tSetLocalRot{transformClass, "set_localRotation", 1};
    BoundMethod<Vector3()>                    tGetEuler{transformClass, "get_eulerAngles", 0};
    BoundMethod<void(Vector3)>                tSetEuler{transformClass, "set_eulerAngles", 1};
    BoundMethod<Vector3()>                    tGetLocalScale{transformClass, "get_localScale", 0};
    BoundMethod<void(Vector3)>                tSetLocalScale{transformClass, "set_localScale", 1};
    BoundMethod<Vector3()>                    tGetLossyScale{transformClass, "get_lossyScale", 0};
    BoundMethod<Vector3()>                    tGetForward{transformClass, "get_forward", 0};
    BoundMethod<Vector3()>                    tGetRight{transformClass, "get_right", 0};
    BoundMethod<Vector3()>                    tGetUp{transformClass, "get_up", 0};
    BoundMethod<Il2CppObject*()>              tGetParent{transformClass, "get_parent", 0};
    BoundMethod<void(Il2CppObject*, bool)>    tSetParent2{transformClass, "SetParent", 2};
    BoundMethod<void(Il2CppObject*)>          tSetParent1{transformClass, "SetParent", 1};
    BoundMethod<void(Il2CppObject*)>          tSetParentProp{transformClass, "set_parent", 1};
    BoundMethod<int32_t()>                    tGetChildCount{transformClass, "get_childCount", 0};
    BoundMethod<Il2CppObject*(int32_t)>       tGetChild{transformClass, "GetChild", 1};
    BoundMethod<Il2CppObject*(std::string_view)> tFind{transformClass, "Find", 1};

    // Component
    BoundClass componentClass{"UnityEngine", "Component"};
    BoundMethod<Il2CppObject*()>              cGetTransform{componentClass, "get_transform", 0};
    BoundMethod<Il2CppObject*()>              cGetGameObject{componentClass, "get_gameObject", 0};
    BoundMethod<Il2CppString*()>              cGetTag{componentClass, "get_tag", 0};

    // Behaviour
    BoundClass behaviourClass{"UnityEngine", "Behaviour"};
    BoundMethod<bool()>                       bGetEnabled{behaviourClass, "get_enabled", 0};
    BoundMethod<void(bool)>                   bSetEnabled{behaviourClass, "set_enabled", 1};
    BoundMethod<bool()>                       bIsActiveAndEnabled{behaviourClass, "get_isActiveAndEnabled", 0};

    // GameObject
    BoundClass gameObjectClass{"UnityEngine", "GameObject"};
    BoundMethod<Il2CppObject*()>              goGetTransform{gameObjectClass, "get_transform", 0};
    BoundMethod<bool()>                       goActiveSelf{gameObjectClass, "get_activeSelf", 0};
    BoundMethod<bool()>                       goActiveInHierarchy{gameObjectClass, "get_activeInHierarchy", 0};
    BoundMethod<void(bool)>                   goSetActive{gameObjectClass, "SetActive", 1};
    BoundMethod<int32_t()>                    goGetLayer{gameObjectClass, "get_layer", 0};
    BoundMethod<void(int32_t)>                goSetLayer{gameObjectClass, "set_layer", 1};
    BoundMethod<Il2CppString*()>              goGetTag{gameObjectClass, "get_tag", 0};
    BoundMethod<Il2CppObject*(Il2CppObject*)> goGetComponentByType{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(gameObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "GetComponent" && !m.IsGeneric() &&
                    m.ParamCount() == 1 &&
                    m.ParamType(0).Kind() != TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(std::string_view)> goGetComponentByName{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(gameObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            if (const Sx::Method internal = cls.Method("GetComponentByName", 1); internal.Valid()) {
                return internal.Raw();
            }
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "GetComponent" && !m.IsGeneric() &&
                    m.ParamCount() == 1 &&
                    m.ParamType(0).Kind() == TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppArray*(Il2CppObject*)> goGetComponentsByType{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(gameObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            const MethodInfo* fallback = nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "GetComponents" && !m.IsGeneric() &&
                    m.ParamCount() == 1 &&
                    m.ParamType(0).Kind() != TypeEnum::String &&
                    !m.ReturnType().IsVoid()) {
                    if (m.ReturnType().IsSzArray()) return m.Raw();
                    if (!fallback) fallback = m.Raw();
                }
            }
            return fallback;
        }};
    BoundMethod<Il2CppArray*(Il2CppObject*, bool)> goGetComponentsInChildren2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(gameObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            const MethodInfo* fallback = nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "GetComponentsInChildren" && !m.IsGeneric() &&
                    m.ParamCount() == 2 &&
                    m.ParamType(0).Kind() != TypeEnum::String &&
                    m.ParamType(1).Kind() == TypeEnum::Boolean &&
                    !m.ReturnType().IsVoid()) {
                    if (m.ReturnType().IsSzArray()) return m.Raw();
                    if (!fallback) fallback = m.Raw();
                }
            }
            return fallback;
        }};
    BoundMethod<Il2CppArray*(Il2CppObject*)> goGetComponentsInChildren1{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(gameObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            const MethodInfo* fallback = nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "GetComponentsInChildren" && !m.IsGeneric() &&
                    m.ParamCount() == 1 &&
                    m.ParamType(0).Kind() != TypeEnum::String &&
                    !m.ReturnType().IsVoid()) {
                    if (m.ReturnType().IsSzArray()) return m.Raw();
                    if (!fallback) fallback = m.Raw();
                }
            }
            return fallback;
        }};
    BoundMethod<Il2CppObject*(Il2CppObject*, bool)> goGetComponentInParent2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(gameObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "GetComponentInParent" && !m.IsGeneric() &&
                    m.ParamCount() == 2 &&
                    m.ParamType(0).Kind() != TypeEnum::String &&
                    m.ParamType(1).Kind() == TypeEnum::Boolean) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(Il2CppObject*)> goGetComponentInParent1{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(gameObjectClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "GetComponentInParent" && !m.IsGeneric() &&
                    m.ParamCount() == 1 &&
                    m.ParamType(0).Kind() != TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(std::string_view)> goFind{gameObjectClass, "Find", 1};

    // Camera
    BoundClass cameraClass{"UnityEngine", "Camera"};
    BoundMethod<Il2CppObject*()>              camMain{cameraClass, "get_main", 0};
    BoundMethod<Il2CppObject*()>              camCurrent{cameraClass, "get_current", 0};
    BoundMethod<int32_t()>                    camAllCount{cameraClass, "get_allCamerasCount", 0};
    BoundMethod<Vector3(Vector3)>             camWorldToScreen{cameraClass, "WorldToScreenPoint", 1};
    BoundMethod<Vector3(Vector3, int32_t)>    camWorldToScreen2{cameraClass, "WorldToScreenPoint", 2};
    BoundMethod<Vector3(Vector3)>             camScreenToWorld{cameraClass, "ScreenToWorldPoint", 1};
    BoundMethod<Vector3(Vector3, int32_t)>    camScreenToWorld2{cameraClass, "ScreenToWorldPoint", 2};
    BoundMethod<Matrix4x4()>                  camWorldToCamera{cameraClass, "get_worldToCameraMatrix", 0};
    BoundMethod<Matrix4x4()>                  camProjection{cameraClass, "get_projectionMatrix", 0};
    BoundMethod<Rect()>                       camPixelRect{cameraClass, "get_pixelRect", 0};
    BoundMethod<Rect()>                       camNormalizedRect{cameraClass, "get_rect", 0};
    BoundMethod<Il2CppObject*()>              camTargetTexture{cameraClass, "get_targetTexture", 0};
    BoundMethod<float()>                      camGetFov{cameraClass, "get_fieldOfView", 0};
    BoundMethod<void(float)>                  camSetFov{cameraClass, "set_fieldOfView", 1};
    BoundMethod<float()>                      camNearClip{cameraClass, "get_nearClipPlane", 0};
    BoundMethod<float()>                      camFarClip{cameraClass, "get_farClipPlane", 0};
    BoundMethod<int32_t()>                    camPixelWidth{cameraClass, "get_pixelWidth", 0};
    BoundMethod<int32_t()>                    camPixelHeight{cameraClass, "get_pixelHeight", 0};

    // Time
    BoundClass timeClass{"UnityEngine", "Time"};
    BoundMethod<float()>                      timeDelta{timeClass, "get_deltaTime", 0};
    BoundMethod<float()>                      timeUnscaledDelta{timeClass, "get_unscaledDeltaTime", 0};
    BoundMethod<float()>                      timeFixedDelta{timeClass, "get_fixedDeltaTime", 0};
    BoundMethod<float()>                      timeSinceStart{timeClass, "get_time", 0};
    BoundMethod<float()>                      timeUnscaled{timeClass, "get_unscaledTime", 0};
    BoundMethod<float()>                      timeGetScale{timeClass, "get_timeScale", 0};
    BoundMethod<void(float)>                  timeSetScale{timeClass, "set_timeScale", 1};
    BoundMethod<int32_t()>                    timeFrameCount{timeClass, "get_frameCount", 0};

    // SceneManager & Scene
    BoundClass sceneManagerClass{"UnityEngine.SceneManagement", "SceneManager"};
    BoundMethod<int32_t()>                    smSceneCount{sceneManagerClass, "get_sceneCount", 0};
    BoundMethod<Scene()>                      smGetActiveScene{sceneManagerClass, "GetActiveScene", 0};
    BoundMethod<Scene(int32_t)>               smGetSceneAt{sceneManagerClass, "GetSceneAt", 1};
    BoundMethod<void(std::string_view)>       smLoadSceneByName{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(sceneManagerClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "LoadScene" && m.ParamCount() == 1 &&
                    m.ParamType(0).Kind() == TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<void(int32_t)>                smLoadSceneByIndex{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(sceneManagerClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "LoadScene" && m.ParamCount() == 1 &&
                    m.ParamType(0).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    BoundClass sceneClass{"UnityEngine.SceneManagement", "Scene"};
    BoundMethod<bool()>                       sceneIsValid{sceneClass, "IsValid", 0};
    BoundMethod<Il2CppString*()>              sceneGetName{sceneClass, "get_name", 0};
    BoundMethod<Il2CppString*()>              sceneGetPath{sceneClass, "get_path", 0};
    BoundMethod<int32_t()>                    sceneGetBuildIndex{sceneClass, "get_buildIndex", 0};
    BoundMethod<bool()>                       sceneGetIsLoaded{sceneClass, "get_isLoaded", 0};
    BoundMethod<int32_t()>                    sceneGetRootCount{sceneClass, "get_rootCount", 0};
    BoundMethod<Il2CppArray*()>               sceneGetRootGameObjects{sceneClass, "GetRootGameObjects", 0};

    void Reset() noexcept {
        unityObjectClass.Reset();
        objFindObjectsByType3.Reset(); objFindObjectsByType2.Reset();
        objFindObjectsOfType2.Reset(); objFindObjectsOfType1.Reset();

        transformClass.Reset();
        tGetPos.Reset(); tSetPos.Reset(); tGetLocalPos.Reset(); tSetLocalPos.Reset();
        tGetRot.Reset(); tSetRot.Reset(); tGetLocalRot.Reset(); tSetLocalRot.Reset();
        tGetEuler.Reset(); tSetEuler.Reset(); tGetLocalScale.Reset(); tSetLocalScale.Reset();
        tGetLossyScale.Reset();
        tGetForward.Reset(); tGetRight.Reset(); tGetUp.Reset();
        tGetParent.Reset(); tSetParent2.Reset(); tSetParent1.Reset(); tSetParentProp.Reset();
        tGetChildCount.Reset(); tGetChild.Reset(); tFind.Reset();

        componentClass.Reset();
        cGetTransform.Reset(); cGetGameObject.Reset(); cGetTag.Reset();

        behaviourClass.Reset();
        bGetEnabled.Reset(); bSetEnabled.Reset(); bIsActiveAndEnabled.Reset();

        gameObjectClass.Reset();
        goGetTransform.Reset(); goActiveSelf.Reset(); goActiveInHierarchy.Reset();
        goSetActive.Reset(); goGetLayer.Reset(); goSetLayer.Reset(); goGetTag.Reset();
        goGetComponentByType.Reset(); goGetComponentByName.Reset();
        goGetComponentsByType.Reset();
        goGetComponentsInChildren2.Reset(); goGetComponentsInChildren1.Reset();
        goGetComponentInParent2.Reset(); goGetComponentInParent1.Reset();
        goFind.Reset();

        cameraClass.Reset();
        camMain.Reset(); camCurrent.Reset(); camAllCount.Reset();
        camWorldToScreen.Reset(); camWorldToScreen2.Reset();
        camScreenToWorld.Reset(); camScreenToWorld2.Reset();
        camWorldToCamera.Reset(); camProjection.Reset();
        camPixelRect.Reset(); camNormalizedRect.Reset(); camTargetTexture.Reset();
        camGetFov.Reset(); camSetFov.Reset(); camNearClip.Reset(); camFarClip.Reset();
        camPixelWidth.Reset(); camPixelHeight.Reset();

        timeClass.Reset();
        timeDelta.Reset(); timeUnscaledDelta.Reset(); timeFixedDelta.Reset();
        timeSinceStart.Reset(); timeUnscaled.Reset(); timeGetScale.Reset();
        timeSetScale.Reset(); timeFrameCount.Reset();

        sceneManagerClass.Reset();
        smSceneCount.Reset(); smGetActiveScene.Reset(); smGetSceneAt.Reset();
        smLoadSceneByName.Reset(); smLoadSceneByIndex.Reset();

        sceneClass.Reset();
        sceneIsValid.Reset(); sceneGetName.Reset(); sceneGetPath.Reset();
        sceneGetBuildIndex.Reset(); sceneGetIsLoaded.Reset();
        sceneGetRootCount.Reset(); sceneGetRootGameObjects.Reset();
    }
};

EngineBindings& GetEngineBindings() {
    static EngineBindings bindings;
    static std::once_flag once;
    std::call_once(once, []() {
        RegisterShutdownHook(+[]() { GetEngineBindings().Reset(); });
    });
    return bindings;
}

void CollectRootsInScenes(std::string_view rootName, std::vector<GameObject>& outRoots) {
    if (!Sx::IsInitialized()) return;
    const int32_t count = SceneManager::SceneCount();
    if (count > 0) {
        for (int32_t i = 0; i < count; ++i) {
            const Scene sc = SceneManager::SceneAt(i);
            if (!sc.Valid() || !sc.IsLoaded()) continue;
            for (const GameObject& root : sc.GetRootGameObjects()) {
                if (root.IsAlive() && root.Name() == rootName) {
                    outRoots.push_back(root);
                }
            }
        }
    } else {
        const Scene active = SceneManager::ActiveScene();
        if (active.Valid()) {
            for (const GameObject& root : active.GetRootGameObjects()) {
                if (root.IsAlive() && root.Name() == rootName) {
                    outRoots.push_back(root);
                }
            }
        }
    }
}

GameObject WalkRelativeTransformPath(Transform cur, std::string_view rest) noexcept {
    if (!cur.IsAlive()) return {};
    if (rest.empty()) return cur.GetGameObject();

    // Fast path: Unity Transform::Find natively resolves relative "HUD/HealthBar"
    // paths including inactive children when no duplicate slashes exist.
    if (rest.find("//") == std::string_view::npos) {
        if (const Transform found = cur.Find(rest); found.IsAlive()) {
            return found.GetGameObject();
        }
    }

    // Segment-by-segment walk (handles normalized paths and custom hierarchies).
    std::string_view remaining = rest;
    while (!remaining.empty() && cur.IsAlive()) {
        while (!remaining.empty() && remaining.front() == '/') {
            remaining.remove_prefix(1);
        }
        if (remaining.empty()) break;
        const size_t nextSlash = remaining.find('/');
        const std::string_view seg = (nextSlash == std::string_view::npos)
            ? remaining
            : remaining.substr(0, nextSlash);
        cur = cur.Find(seg);
        if (nextSlash == std::string_view::npos) {
            break;
        }
        remaining.remove_prefix(nextSlash + 1);
    }
    return cur.IsAlive() ? cur.GetGameObject() : GameObject{};
}

} // namespace

// -----------------------------------------------------------------------------
// Transform (Direct-Call Fast Paths — Unity 2018-6000+ Safe)
// -----------------------------------------------------------------------------
Vector3 Transform::Position() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetPos, raw_) : Vector3::Zero();
}
void Transform::SetPosition(const Vector3& pos) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().tSetPos, raw_, pos);
}
Vector3 Transform::LocalPosition() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetLocalPos, raw_) : Vector3::Zero();
}
void Transform::SetLocalPosition(const Vector3& pos) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().tSetLocalPos, raw_, pos);
}
Quaternion Transform::Rotation() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetRot, raw_) : Quaternion::Identity();
}
void Transform::SetRotation(const Quaternion& rot) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().tSetRot, raw_, rot);
}
Quaternion Transform::LocalRotation() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetLocalRot, raw_) : Quaternion::Identity();
}
void Transform::SetLocalRotation(const Quaternion& rot) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().tSetLocalRot, raw_, rot);
}
Vector3 Transform::EulerAngles() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetEuler, raw_) : Vector3::Zero();
}
void Transform::SetEulerAngles(const Vector3& euler) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().tSetEuler, raw_, euler);
}
Vector3 Transform::LocalScale() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetLocalScale, raw_) : Vector3::One();
}
void Transform::SetLocalScale(const Vector3& scale) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().tSetLocalScale, raw_, scale);
}
Vector3 Transform::LossyScale() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetLossyScale, raw_) : Vector3::One();
}
Vector3 Transform::Forward() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetForward, raw_) : Vector3::Forward();
}
Vector3 Transform::Right() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetRight, raw_) : Vector3::Right();
}
Vector3 Transform::Up() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetUp, raw_) : Vector3::Up();
}
Transform Transform::Parent() const noexcept {
    return IsAlive() ? Transform(CallFast(GetEngineBindings().tGetParent, raw_)) : Transform{};
}
void Transform::SetParent(Transform parent, bool worldPositionStays) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive()) return;
    Il2CppObject* parentRaw = parent.IsAlive() ? parent.Raw() : nullptr;
    auto& b = GetEngineBindings();
    if (b.tSetParent2.Valid()) {
        b.tSetParent2.Invoke(raw_, parentRaw, worldPositionStays);
    } else if (b.tSetParent1.Valid()) {
        b.tSetParent1.Invoke(raw_, parentRaw);
    } else if (b.tSetParentProp.Valid()) {
        b.tSetParentProp.Invoke(raw_, parentRaw);
    }
}
int32_t Transform::ChildCount() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().tGetChildCount, raw_) : 0;
}
Transform Transform::GetChild(int32_t index) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive() || index < 0) return {};
    auto& b = GetEngineBindings();
    if (b.tGetChildCount.Valid()) {
        if (index >= CallFast(b.tGetChildCount, raw_)) return {};
        return Transform(CallFast(b.tGetChild, raw_, index));
    }
    return Transform(b.tGetChild.Invoke(raw_, index));
}
Transform Transform::Find(std::string_view name) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive() || name.empty()) return {};
    return Transform(GetEngineBindings().tFind.Invoke(raw_, name));
}
GameObject Transform::GetGameObject() const noexcept {
    return Component(raw_).GetGameObject();
}

// -----------------------------------------------------------------------------
// Component
// -----------------------------------------------------------------------------
Transform Component::GetTransform() const noexcept {
    return IsAlive() ? Transform(CallFast(GetEngineBindings().cGetTransform, raw_)) : Transform{};
}
GameObject Component::GetGameObject() const noexcept {
    return IsAlive() ? GameObject(CallFast(GetEngineBindings().cGetGameObject, raw_)) : GameObject{};
}
std::string Component::Tag() const {
    if (!IsAlive()) return {};
    return System::String(CallFast(GetEngineBindings().cGetTag, raw_)).ToUtf8();
}

// -----------------------------------------------------------------------------
// Behaviour
// -----------------------------------------------------------------------------
bool Behaviour::Enabled() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().bGetEnabled, raw_) : false;
}
void Behaviour::SetEnabled(bool enabled) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().bSetEnabled, raw_, enabled);
}
bool Behaviour::IsActiveAndEnabled() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().bIsActiveAndEnabled, raw_) : false;
}

// -----------------------------------------------------------------------------
// Scene
// -----------------------------------------------------------------------------
bool Scene::Valid() const noexcept {
    if (handle == 0 || !Sx::IsInitialized()) return false;
    auto& b = GetEngineBindings();
    if (b.sceneIsValid.Valid()) {
        return CallSceneMethod(b.sceneIsValid, b.sceneClass.Raw(), handle);
    }
    return true;
}
std::string Scene::Name() const {
    if (!Valid()) return {};
    auto& b = GetEngineBindings();
    return System::String(CallSceneMethod(b.sceneGetName, b.sceneClass.Raw(), handle)).ToUtf8();
}
std::string Scene::Path() const {
    if (!Valid()) return {};
    auto& b = GetEngineBindings();
    return System::String(CallSceneMethod(b.sceneGetPath, b.sceneClass.Raw(), handle)).ToUtf8();
}
int32_t Scene::BuildIndex() const noexcept {
    if (!Valid()) return -1;
    auto& b = GetEngineBindings();
    return CallSceneMethod(b.sceneGetBuildIndex, b.sceneClass.Raw(), handle);
}
bool Scene::IsLoaded() const noexcept {
    if (!Valid()) return false;
    auto& b = GetEngineBindings();
    return CallSceneMethod(b.sceneGetIsLoaded, b.sceneClass.Raw(), handle);
}
int32_t Scene::RootCount() const noexcept {
    if (!Valid()) return 0;
    auto& b = GetEngineBindings();
    return CallSceneMethod(b.sceneGetRootCount, b.sceneClass.Raw(), handle);
}
std::vector<GameObject> Scene::GetRootGameObjects() const {
    if (!Valid()) return {};
    auto& b = GetEngineBindings();
    Il2CppArray* arr = CallSceneMethod(b.sceneGetRootGameObjects, b.sceneClass.Raw(), handle);
    return CollectAliveHandles<GameObject>(arr);
}

// -----------------------------------------------------------------------------
// GameObject
// -----------------------------------------------------------------------------
Transform GameObject::GetTransform() const noexcept {
    return IsAlive() ? Transform(CallFast(GetEngineBindings().goGetTransform, raw_)) : Transform{};
}
bool GameObject::ActiveSelf() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().goActiveSelf, raw_) : false;
}
bool GameObject::ActiveInHierarchy() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().goActiveInHierarchy, raw_) : false;
}
void GameObject::SetActive(bool active) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().goSetActive, raw_, active);
}
int32_t GameObject::Layer() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().goGetLayer, raw_) : 0;
}
void GameObject::SetLayer(int32_t layer) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().goSetLayer, raw_, layer);
}
std::string GameObject::Tag() const {
    if (!IsAlive()) return {};
    return System::String(CallFast(GetEngineBindings().goGetTag, raw_)).ToUtf8();
}
Component GameObject::GetComponent(Sx::Class componentClass) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive() || !componentClass.Valid()) return {};
    const Sx::Object typeObj = componentClass.GetType().ReflectionObject();
    if (!typeObj.Valid()) return {};
    return Component(GetEngineBindings().goGetComponentByType.Invoke(raw_, typeObj.Raw()));
}
Component GameObject::GetComponentByName(std::string_view typeName) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive() || typeName.empty()) return {};
    return Component(GetEngineBindings().goGetComponentByName.Invoke(raw_, typeName));
}
std::vector<Component> GameObject::GetComponents(Sx::Class componentClass) const {
    if (!Sx::IsInitialized() || !IsAlive() || !componentClass.Valid()) return {};
    const Sx::Object typeObj = componentClass.GetType().ReflectionObject();
    if (!typeObj.Valid()) return {};
    Il2CppArray* arr = GetEngineBindings().goGetComponentsByType.Invoke(raw_, typeObj.Raw());
    return CollectAliveHandles<Component>(arr);
}
std::vector<Component> GameObject::GetComponentsInChildren(Sx::Class componentClass,
                                                           bool includeInactive) const {
    if (!Sx::IsInitialized() || !IsAlive() || !componentClass.Valid()) return {};
    const Sx::Object typeObj = componentClass.GetType().ReflectionObject();
    if (!typeObj.Valid()) return {};
    auto& b = GetEngineBindings();
    Il2CppArray* arr = nullptr;
    if (b.goGetComponentsInChildren2.Valid()) {
        arr = b.goGetComponentsInChildren2.Invoke(raw_, typeObj.Raw(), includeInactive);
    } else if (b.goGetComponentsInChildren1.Valid()) {
        arr = b.goGetComponentsInChildren1.Invoke(raw_, typeObj.Raw());
    }
    return CollectAliveHandles<Component>(arr);
}
Component GameObject::GetComponentInParent(Sx::Class componentClass,
                                           bool includeInactive) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive() || !componentClass.Valid()) return {};
    const Sx::Object typeObj = componentClass.GetType().ReflectionObject();
    if (!typeObj.Valid()) return {};
    auto& b = GetEngineBindings();
    if (b.goGetComponentInParent2.Valid()) {
        return Component(b.goGetComponentInParent2.Invoke(raw_, typeObj.Raw(), includeInactive));
    }
    if (b.goGetComponentInParent1.Valid()) {
        return Component(b.goGetComponentInParent1.Invoke(raw_, typeObj.Raw()));
    }
    return {};
}
GameObject GameObject::Find(std::string_view name) noexcept {
    if (name.empty() || !Sx::IsInitialized()) return {};
    return GameObject(GetEngineBindings().goFind.InvokeStatic(name));
}
GameObject GameObject::FindByPath(std::string_view path) noexcept {
    if (!Sx::IsInitialized()) return {};
    SX_TRY {
        const bool anchoredAtRoot = !path.empty() && path.front() == '/';
        while (!path.empty() && path.front() == '/') {
            path.remove_prefix(1);
        }
        while (!path.empty() && path.back() == '/') {
            path.remove_suffix(1);
        }
        if (path.empty()) return {};

        const size_t slash = path.find('/');
        if (slash == std::string_view::npos) {
            std::vector<GameObject> roots;
            if (anchoredAtRoot) {
                CollectRootsInScenes(path, roots);
                if (!roots.empty()) {
                    return roots.front();
                }
            }
            if (const GameObject direct = GameObject::Find(path); direct.IsAlive()) {
                return direct;
            }
            if (!anchoredAtRoot) {
                CollectRootsInScenes(path, roots);
                if (!roots.empty()) {
                    return roots.front();
                }
            }
            return {};
        }

        const std::string_view rootName = path.substr(0, slash);
        std::string_view rest = path.substr(slash + 1);
        while (!rest.empty() && rest.front() == '/') {
            rest.remove_prefix(1);
        }

        // 1. Search all matching scene roots first (handles inactive roots, duplicate root
        //    names across scenes, and prevents unrelated deep active children named `rootName`
        //    from shadowing the real scene root).
        std::vector<GameObject> roots;
        CollectRootsInScenes(rootName, roots);
        for (const GameObject& root : roots) {
            if (!root.IsAlive()) continue;
            if (rest.empty()) {
                return root;
            }
            if (const GameObject hit = WalkRelativeTransformPath(root.GetTransform(), rest); hit.IsAlive()) {
                return hit;
            }
        }

        // 2. If not anchored at '/', fall back to non-root active hierarchy lookup.
        if (!anchoredAtRoot) {
            if (const GameObject nonRoot = GameObject::Find(rootName); nonRoot.IsAlive()) {
                if (rest.empty()) {
                    return nonRoot;
                }
                if (const GameObject hit = WalkRelativeTransformPath(nonRoot.GetTransform(), rest); hit.IsAlive()) {
                    return hit;
                }
            }
        }

        return GameObject::Find(path);
    } SX_CATCH_ALL {
        return {};
    }
}
std::vector<UnityObject> GameObject::FindObjectsByType(Sx::Class typeClass,
                                                       bool includeInactive) {
    if (!Sx::IsInitialized() || !typeClass.Valid()) return {};
    const Sx::Object typeObj = typeClass.GetType().ReflectionObject();
    if (!typeObj.Valid()) return {};

    auto& b = GetEngineBindings();
    Il2CppArray* arr = nullptr;
    bool invoked = false;

    // 1. Unity 2022.2+/2023+/6000+: Object.FindObjectsByType(Type, FindObjectsInactive, FindObjectsSortMode)
    if (Layout().hasFindObjectsByType) {
        if (b.objFindObjectsByType3.Valid()) {
            const int32_t inactiveMode = includeInactive ? 1 : 0; // FindObjectsInactive: Exclude=0, Include=1
            const int32_t sortMode     = 0;                       // FindObjectsSortMode.None = 0
            arr     = b.objFindObjectsByType3.InvokeStatic(typeObj.Raw(), inactiveMode, sortMode);
            invoked = true;
        } else if (!includeInactive && b.objFindObjectsByType2.Valid()) {
            const int32_t sortMode = 0; // FindObjectsSortMode.None = 0
            arr     = b.objFindObjectsByType2.InvokeStatic(typeObj.Raw(), sortMode);
            invoked = true;
        }
    }

    // 2. Unity 2020.1+: Object.FindObjectsOfType(Type, bool includeInactive)
    if (!invoked && b.objFindObjectsOfType2.Valid()) {
        arr     = b.objFindObjectsOfType2.InvokeStatic(typeObj.Raw(), includeInactive);
        invoked = true;
    }

    // 3. Unity 2018-2019 fallback: Object.FindObjectsOfType(Type)
    if (!invoked && b.objFindObjectsOfType1.Valid()) {
        arr = b.objFindObjectsOfType1.InvokeStatic(typeObj.Raw());
    }

    return CollectAliveHandles<UnityObject>(arr);
}

// -----------------------------------------------------------------------------
// Camera (Direct-Call Fast Paths — Unity 2018-6000+ Safe)
// -----------------------------------------------------------------------------
Camera Camera::Main() noexcept {
    return Camera(CallFastStatic(GetEngineBindings().camMain));
}
Camera Camera::Current() noexcept {
    return Camera(CallFastStatic(GetEngineBindings().camCurrent));
}
int32_t Camera::AllCamerasCount() noexcept {
    return CallFastStatic(GetEngineBindings().camAllCount);
}
Vector3 Camera::WorldToScreenPoint(const Vector3& worldPos) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive()) return Vector3::Zero();
    auto& b = GetEngineBindings();
    if (b.camWorldToScreen.Valid()) {
        return CallFast(b.camWorldToScreen, raw_, worldPos);
    }
    if (b.camWorldToScreen2.Valid()) {
        // MonoOrStereoscopicEye.Mono = 2
        return CallFast(b.camWorldToScreen2, raw_, worldPos, 2);
    }
    return Vector3::Zero();
}
Vector3 Camera::ScreenToWorldPoint(const Vector3& screenPos) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive()) return Vector3::Zero();
    auto& b = GetEngineBindings();
    if (b.camScreenToWorld.Valid()) {
        return CallFast(b.camScreenToWorld, raw_, screenPos);
    }
    if (b.camScreenToWorld2.Valid()) {
        // MonoOrStereoscopicEye.Mono = 2
        return CallFast(b.camScreenToWorld2, raw_, screenPos, 2);
    }
    return Vector3::Zero();
}
Matrix4x4 Camera::WorldToCameraMatrix() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().camWorldToCamera, raw_) : Matrix4x4::Identity();
}
Matrix4x4 Camera::ProjectionMatrix() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().camProjection, raw_) : Matrix4x4::Identity();
}
Matrix4x4 Camera::ViewProjectionMatrix() const noexcept {
    if (!IsAlive()) return Matrix4x4::Identity();
    return ProjectionMatrix() * WorldToCameraMatrix();
}
Rect Camera::PixelRect() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().camPixelRect, raw_) : Rect{};
}
Rect Camera::NormalizedRect() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().camNormalizedRect, raw_) : Rect{};
}
bool Camera::HasTargetTexture() const noexcept {
    if (!IsAlive()) return false;
    Il2CppObject* rt = CallFast(GetEngineBindings().camTargetTexture, raw_);
    return UnityObject(rt).IsAlive();
}
float Camera::FieldOfView() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().camGetFov, raw_) : 0.0f;
}
void Camera::SetFieldOfView(float fov) const noexcept {
    if (IsAlive()) CallFast(GetEngineBindings().camSetFov, raw_, fov);
}
float Camera::NearClipPlane() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().camNearClip, raw_) : 0.0f;
}
float Camera::FarClipPlane() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().camFarClip, raw_) : 0.0f;
}
int32_t Camera::PixelWidth() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().camPixelWidth, raw_) : 0;
}
int32_t Camera::PixelHeight() const noexcept {
    return IsAlive() ? CallFast(GetEngineBindings().camPixelHeight, raw_) : 0;
}
CameraProjection Camera::CaptureProjection(bool originTopLeft, float dpiScale) const noexcept {
    if (!IsAlive()) return {};

    const Matrix4x4 view = WorldToCameraMatrix();
    const Matrix4x4 proj = ProjectionMatrix();
    Rect pr = PixelRect();
    float screenW = static_cast<float>(Screen::Width());
    float screenH = static_cast<float>(Screen::Height());

    if (pr.width <= 0.0f || pr.height <= 0.0f) {
        const int32_t pw = PixelWidth();
        const int32_t ph = PixelHeight();
        if (pw > 0 && ph > 0) {
            pr = Rect{0.0f, 0.0f, static_cast<float>(pw), static_cast<float>(ph)};
        } else if (screenW > 0.0f && screenH > 0.0f) {
            pr = Rect{0.0f, 0.0f, screenW, screenH};
        }
    }

    if (screenW <= 0.0f) screenW = pr.x + pr.width;
    if (screenH <= 0.0f) screenH = pr.y + pr.height;

    return CameraProjection::FromMatrices(view, proj, pr, screenW, screenH, dpiScale, originTopLeft);
}

// -----------------------------------------------------------------------------
// Time (Direct-Call Fast Paths)
// -----------------------------------------------------------------------------
float Time::DeltaTime() noexcept {
    return CallFastStatic(GetEngineBindings().timeDelta);
}
float Time::UnscaledDeltaTime() noexcept {
    return CallFastStatic(GetEngineBindings().timeUnscaledDelta);
}
float Time::FixedDeltaTime() noexcept {
    return CallFastStatic(GetEngineBindings().timeFixedDelta);
}
float Time::TimeSinceStart() noexcept {
    return CallFastStatic(GetEngineBindings().timeSinceStart);
}
float Time::UnscaledTime() noexcept {
    return CallFastStatic(GetEngineBindings().timeUnscaled);
}
float Time::TimeScale() noexcept {
    return CallFastStatic(GetEngineBindings().timeGetScale);
}
void Time::SetTimeScale(float scale) noexcept {
    CallFastStatic(GetEngineBindings().timeSetScale, scale);
}
int32_t Time::FrameCount() noexcept {
    return CallFastStatic(GetEngineBindings().timeFrameCount);
}

// -----------------------------------------------------------------------------
// SceneManager
// -----------------------------------------------------------------------------
Scene SceneManager::ActiveScene() noexcept {
    return CallFastStatic(GetEngineBindings().smGetActiveScene);
}
int32_t SceneManager::SceneCount() noexcept {
    return CallFastStatic(GetEngineBindings().smSceneCount);
}
Scene SceneManager::SceneAt(int32_t index) noexcept {
    if (index < 0 || !Sx::IsInitialized()) return {};
    auto& b = GetEngineBindings();
    if (b.smSceneCount.Valid()) {
        if (index >= CallFastStatic(b.smSceneCount)) return {};
        return CallFastStatic(b.smGetSceneAt, index);
    }
    return b.smGetSceneAt.InvokeStatic(index);
}
std::string SceneManager::ActiveSceneName() {
    return ActiveScene().Name();
}
void SceneManager::LoadScene(std::string_view sceneName) noexcept {
    if (sceneName.empty() || !Sx::IsInitialized()) return;
    GetEngineBindings().smLoadSceneByName.InvokeStatic(sceneName);
}
void SceneManager::LoadScene(int32_t sceneBuildIndex) noexcept {
    if (sceneBuildIndex < 0 || !Sx::IsInitialized()) return;
    GetEngineBindings().smLoadSceneByIndex.InvokeStatic(sceneBuildIndex);
}

} // namespace Sx::Unity
