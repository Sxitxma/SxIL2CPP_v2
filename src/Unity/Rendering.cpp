#include "../../include/SxIL2CPP/Unity/Rendering.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"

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

const MethodInfo* FindTypedMethod(Il2CppClass* clsRaw,
                                  std::string_view name,
                                  uint32_t paramCount,
                                  TypeEnum param0Kind) noexcept {
    const Sx::Class cls(clsRaw);
    if (!cls.Valid()) return nullptr;
    for (const Sx::Method& m : cls.Methods()) {
        if (m.Name() == name && !m.IsGeneric() &&
            m.ParamCount() == paramCount &&
            m.ParamType(0u).Kind() == param0Kind) {
            return m.Raw();
        }
    }
    return nullptr;
}

struct RenderingBindings {
    RenderingBindings() = default;
    RenderingBindings(const RenderingBindings&)            = delete;
    RenderingBindings& operator=(const RenderingBindings&) = delete;

    // Shader
    BoundClass shaderClass{"UnityEngine", "Shader"};
    BoundMethod<Il2CppObject*(std::string_view)> shaderFind{shaderClass, "Find", 1};

    // Material
    BoundClass materialClass{"UnityEngine", "Material"};
    BoundMethod<Il2CppObject*()>                     matGetShader{materialClass, "get_shader", 0};
    BoundMethod<void(Il2CppObject*)>                 matSetShader{materialClass, "set_shader", 1};
    BoundMethod<void(std::string_view, Color)>       matSetColorStr{
        [this]() { return FindTypedMethod(materialClass.Raw(), "SetColor", 2u, TypeEnum::String); }};
    BoundMethod<void(int32_t, Color)>                matSetColorId{
        [this]() { return FindTypedMethod(materialClass.Raw(), "SetColor", 2u, TypeEnum::I4); }};
    BoundMethod<void(Color)>                         matSetColorProp{materialClass, "set_color", 1};
    BoundMethod<Color(std::string_view)>             matGetColorStr{
        [this]() { return FindTypedMethod(materialClass.Raw(), "GetColor", 1u, TypeEnum::String); }};
    BoundMethod<Color(int32_t)>                      matGetColorId{
        [this]() { return FindTypedMethod(materialClass.Raw(), "GetColor", 1u, TypeEnum::I4); }};
    BoundMethod<void(std::string_view, float)>       matSetFloatStr{
        [this]() { return FindTypedMethod(materialClass.Raw(), "SetFloat", 2u, TypeEnum::String); }};
    BoundMethod<void(int32_t, float)>                matSetFloatId{
        [this]() { return FindTypedMethod(materialClass.Raw(), "SetFloat", 2u, TypeEnum::I4); }};
    BoundMethod<float(std::string_view)>             matGetFloatStr{
        [this]() { return FindTypedMethod(materialClass.Raw(), "GetFloat", 1u, TypeEnum::String); }};
    BoundMethod<void(std::string_view, int32_t)>     matSetIntStr{
        [this]() -> const MethodInfo* {
            if (const MethodInfo* m = FindTypedMethod(materialClass.Raw(), "SetInt", 2u, TypeEnum::String)) return m;
            return FindTypedMethod(materialClass.Raw(), "SetInteger", 2u, TypeEnum::String);
        }};
    BoundMethod<void(int32_t, int32_t)>              matSetIntId{
        [this]() -> const MethodInfo* {
            if (const MethodInfo* m = FindTypedMethod(materialClass.Raw(), "SetInt", 2u, TypeEnum::I4)) return m;
            return FindTypedMethod(materialClass.Raw(), "SetInteger", 2u, TypeEnum::I4);
        }};
    BoundMethod<int32_t(std::string_view)>           matGetIntStr{
        [this]() -> const MethodInfo* {
            if (const MethodInfo* m = FindTypedMethod(materialClass.Raw(), "GetInt", 1u, TypeEnum::String)) return m;
            return FindTypedMethod(materialClass.Raw(), "GetInteger", 1u, TypeEnum::String);
        }};
    BoundMethod<bool(std::string_view)>              matHasPropStr{
        [this]() { return FindTypedMethod(materialClass.Raw(), "HasProperty", 1u, TypeEnum::String); }};

    // Renderer
    BoundClass rendererClass{"UnityEngine", "Renderer"};
    BoundMethod<bool()>              rendGetEnabled{rendererClass, "get_enabled", 0};
    BoundMethod<void(bool)>          rendSetEnabled{rendererClass, "set_enabled", 1};
    BoundMethod<System::Bounds()>    rendGetBounds{rendererClass, "get_bounds", 0};
    BoundMethod<Il2CppObject*()>     rendGetSharedMat{rendererClass, "get_sharedMaterial", 0};
    BoundMethod<Il2CppObject*()>     rendGetMat{rendererClass, "get_material", 0};
    BoundMethod<void(Il2CppObject*)> rendSetMat{rendererClass, "set_material", 1};
    BoundMethod<void(Il2CppObject*)> rendSetSharedMat{rendererClass, "set_sharedMaterial", 1};
    BoundMethod<bool()>              rendIsVisible{rendererClass, "get_isVisible", 0};

    // SkinnedMeshRenderer
    BoundClass skinnedMeshClass{"UnityEngine", "SkinnedMeshRenderer"};
    BoundMethod<Il2CppArray*()>  smrGetBones{skinnedMeshClass, "get_bones", 0};
    BoundMethod<Il2CppObject*()> smrGetRootBone{skinnedMeshClass, "get_rootBone", 0};

    // Animator
    BoundClass animatorClass{"UnityEngine", "Animator"};
    BoundMethod<Il2CppObject*(int32_t)> animGetBoneTransform{animatorClass, "GetBoneTransform", 1};
    BoundMethod<bool()>                 animIsHuman{animatorClass, "get_isHuman", 0};

    // Texture2D / ImageConversion / RenderTexture / Graphics
    BoundClass texture2dClass{"UnityEngine", "Texture2D"};
    BoundClass imageConversionClass{"UnityEngine", "ImageConversion"};
    BoundClass renderTextureClass{"UnityEngine", "RenderTexture"};
    BoundClass graphicsClass{"UnityEngine", "Graphics"};

    BoundMethod<int32_t()>           texGetWidth{texture2dClass, "get_width", 0};
    BoundMethod<int32_t()>           texGetHeight{texture2dClass, "get_height", 0};
    BoundMethod<bool()>              texIsReadable{texture2dClass, "get_isReadable", 0};
    BoundMethod<Il2CppArray*(Il2CppObject*)> imgConvEncodePng{imageConversionClass, "EncodeToPNG", 1};
    BoundMethod<Il2CppArray*()>      texLegacyEncodePng{texture2dClass, "EncodeToPNG", 0};

    BoundMethod<void(int32_t, int32_t)> texCtor2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(texture2dClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == ".ctor" && m.ParamCount() == 2u &&
                    m.ParamType(0u).Kind() == TypeEnum::I4 &&
                    m.ParamType(1u).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<void(int32_t, int32_t, int32_t, bool)> texCtor4{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(texture2dClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == ".ctor" && m.ParamCount() == 4u &&
                    m.ParamType(0u).Kind() == TypeEnum::I4 &&
                    m.ParamType(1u).Kind() == TypeEnum::I4 &&
                    m.ParamType(2u).GetClass().Name() == "TextureFormat" &&
                    m.ParamType(3u).Kind() == TypeEnum::Boolean) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<void(Rect, int32_t, int32_t)>       texReadPixels3{texture2dClass, "ReadPixels", 3};
    BoundMethod<void(Rect, int32_t, int32_t, bool)> texReadPixels4{texture2dClass, "ReadPixels", 4};
    BoundMethod<void()>                             texApply0{texture2dClass, "Apply", 0};
    BoundMethod<void(bool)>                         texApply1{texture2dClass, "Apply", 1};

    BoundMethod<Il2CppObject*(int32_t, int32_t, int32_t, int32_t, int32_t)> rtGetTemporary5{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(renderTextureClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "GetTemporary" && m.ParamCount() == 5u &&
                    m.ParamType(0u).Kind() == TypeEnum::I4 &&
                    m.ParamType(1u).Kind() == TypeEnum::I4 &&
                    m.ParamType(2u).Kind() == TypeEnum::I4 &&
                    m.ParamType(3u).GetClass().Name() == "RenderTextureFormat" &&
                    m.ParamType(4u).GetClass().Name() == "RenderTextureReadWrite") {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*(int32_t, int32_t, int32_t)> rtGetTemporary3{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(renderTextureClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "GetTemporary" && m.ParamCount() == 3u &&
                    m.ParamType(0u).Kind() == TypeEnum::I4 &&
                    m.ParamType(1u).Kind() == TypeEnum::I4 &&
                    m.ParamType(2u).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<void(Il2CppObject*)>                rtReleaseTemporary{renderTextureClass, "ReleaseTemporary", 1};
    BoundMethod<Il2CppObject*()>                    rtGetActive{renderTextureClass, "get_active", 0};
    BoundMethod<void(Il2CppObject*)>                rtSetActive{renderTextureClass, "set_active", 1};
    BoundMethod<void(Il2CppObject*, Il2CppObject*)> gfxBlit2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(graphicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Blit" && m.ParamCount() == 2u &&
                    m.ParamType(0u).Kind() == TypeEnum::Class &&
                    m.ParamType(1u).Kind() == TypeEnum::Class &&
                    m.ParamType(1u).GetClass().Name() == "RenderTexture") {
                    return m.Raw();
                }
            }
            return cls.Method("Blit", 2).Raw();
        }};

    void Reset() noexcept {
        shaderClass.Reset(); shaderFind.Reset();

        materialClass.Reset();
        matGetShader.Reset(); matSetShader.Reset();
        matSetColorStr.Reset(); matSetColorId.Reset(); matSetColorProp.Reset();
        matGetColorStr.Reset(); matGetColorId.Reset();
        matSetFloatStr.Reset(); matSetFloatId.Reset(); matGetFloatStr.Reset();
        matSetIntStr.Reset(); matSetIntId.Reset(); matGetIntStr.Reset();
        matHasPropStr.Reset();

        rendererClass.Reset();
        rendGetEnabled.Reset(); rendSetEnabled.Reset(); rendGetBounds.Reset();
        rendGetSharedMat.Reset(); rendGetMat.Reset(); rendSetMat.Reset();
        rendSetSharedMat.Reset(); rendIsVisible.Reset();

        skinnedMeshClass.Reset();
        smrGetBones.Reset(); smrGetRootBone.Reset();

        animatorClass.Reset();
        animGetBoneTransform.Reset(); animIsHuman.Reset();

        texture2dClass.Reset(); imageConversionClass.Reset();
        renderTextureClass.Reset(); graphicsClass.Reset();
        texGetWidth.Reset(); texGetHeight.Reset(); texIsReadable.Reset();
        imgConvEncodePng.Reset(); texLegacyEncodePng.Reset();
        texCtor2.Reset(); texCtor4.Reset();
        texReadPixels3.Reset(); texReadPixels4.Reset();
        texApply0.Reset(); texApply1.Reset();
        rtGetTemporary5.Reset(); rtGetTemporary3.Reset();
        rtReleaseTemporary.Reset(); rtGetActive.Reset(); rtSetActive.Reset();
        gfxBlit2.Reset();
    }
};

RenderingBindings& GetRenderingBindings() {
    static RenderingBindings bindings;
    static std::once_flag once;
    std::call_once(once, []() {
        RegisterShutdownHook(+[]() { GetRenderingBindings().Reset(); });
    });
    return bindings;
}

} // namespace

namespace Detail {

Sx::Class ResolveRenderingType(const char* className) noexcept {
    if (!className || !Sx::IsInitialized()) return {};
    return Sx::Class(Sx::Detail::FindClassByTwoArgs("UnityEngine", className));
}

} // namespace Detail

// -----------------------------------------------------------------------------
// Shader
// -----------------------------------------------------------------------------
Shader Shader::Find(std::string_view name) noexcept {
    if (name.empty() || !Sx::IsInitialized()) return {};
    return Shader(GetRenderingBindings().shaderFind.InvokeStatic(name));
}

// -----------------------------------------------------------------------------
// Material
// -----------------------------------------------------------------------------
Shader Material::GetShader() const noexcept {
    return IsAlive() ? Shader(CallFast(GetRenderingBindings().matGetShader, raw_)) : Shader{};
}

void Material::SetShader(Shader shader) const noexcept {
    if (!IsAlive()) return;
    Il2CppObject* sRaw = shader.IsAlive() ? shader.Raw() : nullptr;
    CallFast(GetRenderingBindings().matSetShader, raw_, sRaw);
}

void Material::SetColor(std::string_view propName, const Color& color) const noexcept {
    if (!IsAlive() || propName.empty() || !Sx::IsInitialized()) return;
    GetRenderingBindings().matSetColorStr.Invoke(raw_, propName, color);
}

void Material::SetColor(int32_t propId, const Color& color) const noexcept {
    if (!IsAlive()) return;
    CallFast(GetRenderingBindings().matSetColorId, raw_, propId, color);
}

void Material::SetColorAny(const Color& color) const noexcept {
    if (!IsAlive() || !Sx::IsInitialized()) return;
    auto& b = GetRenderingBindings();
    if (b.matSetColorStr.Valid()) {
        // Set both URP/HDRP "_BaseColor" and Built-in "_Color"
        b.matSetColorStr.Invoke(raw_, std::string_view("_BaseColor"), color);
        b.matSetColorStr.Invoke(raw_, std::string_view("_Color"), color);
    } else if (b.matSetColorProp.Valid()) {
        CallFast(b.matSetColorProp, raw_, color);
    }
}

Color Material::GetColor(std::string_view propName) const noexcept {
    if (!IsAlive() || propName.empty() || !Sx::IsInitialized()) return Color::Clear();
    return GetRenderingBindings().matGetColorStr.Invoke(raw_, propName);
}

Color Material::GetColor(int32_t propId) const noexcept {
    if (!IsAlive()) return Color::Clear();
    return CallFast(GetRenderingBindings().matGetColorId, raw_, propId);
}

void Material::SetFloat(std::string_view propName, float value) const noexcept {
    if (!IsAlive() || propName.empty() || !Sx::IsInitialized()) return;
    GetRenderingBindings().matSetFloatStr.Invoke(raw_, propName, value);
}

void Material::SetFloat(int32_t propId, float value) const noexcept {
    if (!IsAlive()) return;
    CallFast(GetRenderingBindings().matSetFloatId, raw_, propId, value);
}

float Material::GetFloat(std::string_view propName) const noexcept {
    if (!IsAlive() || propName.empty() || !Sx::IsInitialized()) return 0.0f;
    return GetRenderingBindings().matGetFloatStr.Invoke(raw_, propName);
}

void Material::SetInt(std::string_view propName, int32_t value) const noexcept {
    if (!IsAlive() || propName.empty() || !Sx::IsInitialized()) return;
    GetRenderingBindings().matSetIntStr.Invoke(raw_, propName, value);
}

void Material::SetInt(int32_t propId, int32_t value) const noexcept {
    if (!IsAlive()) return;
    CallFast(GetRenderingBindings().matSetIntId, raw_, propId, value);
}

int32_t Material::GetInt(std::string_view propName) const noexcept {
    if (!IsAlive() || propName.empty() || !Sx::IsInitialized()) return 0;
    return GetRenderingBindings().matGetIntStr.Invoke(raw_, propName);
}

bool Material::HasProperty(std::string_view propName) const noexcept {
    if (!IsAlive() || propName.empty() || !Sx::IsInitialized()) return false;
    return GetRenderingBindings().matHasPropStr.Invoke(raw_, propName);
}

// -----------------------------------------------------------------------------
// Renderer
// -----------------------------------------------------------------------------
bool Renderer::Enabled() const noexcept {
    return IsAlive() ? CallFast(GetRenderingBindings().rendGetEnabled, raw_) : false;
}

void Renderer::SetEnabled(bool enabled) const noexcept {
    if (IsAlive()) CallFast(GetRenderingBindings().rendSetEnabled, raw_, enabled);
}

System::Bounds Renderer::Bounds() const noexcept {
    return IsAlive() ? CallFast(GetRenderingBindings().rendGetBounds, raw_) : System::Bounds{};
}

Sx::Unity::Material Renderer::SharedMaterial() const noexcept {
    return IsAlive() ? Sx::Unity::Material(CallFast(GetRenderingBindings().rendGetSharedMat, raw_))
                     : Sx::Unity::Material{};
}

Sx::Unity::Material Renderer::Material() const noexcept {
    return IsAlive() ? Sx::Unity::Material(CallFast(GetRenderingBindings().rendGetMat, raw_))
                     : Sx::Unity::Material{};
}

void Renderer::SetMaterial(Sx::Unity::Material mat) const noexcept {
    if (!IsAlive()) return;
    Il2CppObject* mRaw = mat.IsAlive() ? mat.Raw() : nullptr;
    CallFast(GetRenderingBindings().rendSetMat, raw_, mRaw);
}

void Renderer::SetSharedMaterial(Sx::Unity::Material mat) const noexcept {
    if (!IsAlive()) return;
    Il2CppObject* mRaw = mat.IsAlive() ? mat.Raw() : nullptr;
    CallFast(GetRenderingBindings().rendSetSharedMat, raw_, mRaw);
}

bool Renderer::IsVisible() const noexcept {
    return IsAlive() ? CallFast(GetRenderingBindings().rendIsVisible, raw_) : false;
}

// -----------------------------------------------------------------------------
// SkinnedMeshRenderer
// -----------------------------------------------------------------------------
System::Array<Transform> SkinnedMeshRenderer::Bones() const noexcept {
    return IsAlive() ? System::Array<Transform>(CallFast(GetRenderingBindings().smrGetBones, raw_))
                     : System::Array<Transform>{};
}

Transform SkinnedMeshRenderer::RootBone() const noexcept {
    return IsAlive() ? Transform(CallFast(GetRenderingBindings().smrGetRootBone, raw_)) : Transform{};
}

// -----------------------------------------------------------------------------
// Animator
// -----------------------------------------------------------------------------
Transform Animator::GetBoneTransform(int32_t humanBodyBone) const noexcept {
    return IsAlive() ? Transform(CallFast(GetRenderingBindings().animGetBoneTransform, raw_, humanBodyBone))
                     : Transform{};
}

bool Animator::IsHuman() const noexcept {
    return IsAlive() ? CallFast(GetRenderingBindings().animIsHuman, raw_) : false;
}

// -----------------------------------------------------------------------------
// Texture2D
// -----------------------------------------------------------------------------
int32_t Texture2D::Width() const noexcept {
    return IsAlive() ? CallFast(GetRenderingBindings().texGetWidth, raw_) : 0;
}

int32_t Texture2D::Height() const noexcept {
    return IsAlive() ? CallFast(GetRenderingBindings().texGetHeight, raw_) : 0;
}

bool Texture2D::IsReadable() const noexcept {
    return IsAlive() ? CallFast(GetRenderingBindings().texIsReadable, raw_) : false;
}

System::ByteArray Texture2D::EncodeToPNG() const noexcept {
    if (!IsAlive() || !Sx::IsInitialized()) return {};
    auto& b = GetRenderingBindings();
    if (b.imgConvEncodePng.Valid()) {
        return System::ByteArray(b.imgConvEncodePng.InvokeStatic(raw_));
    }
    if (b.texLegacyEncodePng.Valid()) {
        return System::ByteArray(b.texLegacyEncodePng.Invoke(raw_));
    }
    return {};
}

System::ByteArray Texture2D::ReadBackPNG() const noexcept {
    if (!IsAlive() || !Sx::IsInitialized()) return {};

    const int32_t w = Width();
    const int32_t h = Height();
    if (w <= 0 || h <= 0) return {};

    auto& b = GetRenderingBindings();
    const Exports& ex = GetExports();

    const bool hasRt = (b.rtGetTemporary5.Valid() || b.rtGetTemporary3.Valid()) &&
                       b.rtReleaseTemporary.Valid() &&
                       b.rtGetActive.Valid() &&
                       b.rtSetActive.Valid() &&
                       b.gfxBlit2.Valid() &&
                       b.texture2dClass.Valid() &&
                       ex.il2cpp_object_new != nullptr;
    if (!hasRt) {
        return IsReadable() ? EncodeToPNG() : System::ByteArray{};
    }

    // 1. Allocate temporary GPU RenderTexture (prefer 3-arg GetTemporary(w, h, 0) which
    //    uses Unity's default format & antiAliasing = 1; fall back to 5-arg
    //    GetTemporary(w, h, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.Default)).
    Il2CppObject* tempRt = nullptr;
    if (b.rtGetTemporary3.Valid()) {
        tempRt = b.rtGetTemporary3.InvokeStatic(w, h, 0);
    } else if (b.rtGetTemporary5.Valid()) {
        tempRt = b.rtGetTemporary5.InvokeStatic(w, h, 0, 0, 0);
    }
    if (!tempRt) return {};
    Sx::GcRoot<Il2CppObject> rtRoot(tempRt);
    Il2CppObject* rtPtr = rtRoot.Valid() ? rtRoot.Get() : tempRt;

    // 2. Save previous RenderTexture.active and guarantee cleanup on all exit paths
    Il2CppObject* prevActive = b.rtGetActive.InvokeStatic();
    Sx::GcRoot<Il2CppObject> prevRoot(prevActive);

    struct RtScopeGuard {
        RenderingBindings&        bindings;
        Sx::GcRoot<Il2CppObject>& prev;
        Il2CppObject*             prevRaw;
        Il2CppObject*             rt;
        Il2CppObject*             tempTex = nullptr;

        ~RtScopeGuard() noexcept {
            Il2CppObject* restore = prev.Valid() ? prev.Get() : prevRaw;
            bindings.rtSetActive.InvokeStatic(restore);
            if (rt) {
                bindings.rtReleaseTemporary.InvokeStatic(rt);
            }
            if (tempTex) {
                UnityObject(tempTex).DestroyImmediate(false);
            }
        }
    } guard{b, prevRoot, prevActive, rtPtr, nullptr};

    // 3. GPU Blit source texture -> temporary RenderTexture
    b.gfxBlit2.InvokeStatic(raw_, rtPtr);

    // 4. Bind temporary RenderTexture and allocate readable staging Texture2D
    b.rtSetActive.InvokeStatic(rtPtr);

    Il2CppObject* stagingRaw = ex.il2cpp_object_new(b.texture2dClass.Raw());
    if (!stagingRaw) return {};
    Sx::GcRoot<Il2CppObject> stagingRoot(stagingRaw);
    Il2CppObject* stagingPtr = stagingRoot.Valid() ? stagingRoot.Get() : stagingRaw;

    if (b.texCtor4.Valid()) {
        // TextureFormat.RGBA32 = 4, mipChain = false
        b.texCtor4.Invoke(stagingPtr, w, h, 4, false);
    } else if (b.texCtor2.Valid()) {
        b.texCtor2.Invoke(stagingPtr, w, h);
    } else {
        return {};
    }
    guard.tempTex = stagingPtr;

    // 5. Read pixels from active RenderTexture and encode to PNG
    const Rect srcRect(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
    if (b.texReadPixels3.Valid()) {
        b.texReadPixels3.Invoke(stagingPtr, srcRect, 0, 0);
    } else if (b.texReadPixels4.Valid()) {
        b.texReadPixels4.Invoke(stagingPtr, srcRect, 0, 0, false);
    } else {
        return {};
    }

    if (b.texApply0.Valid()) {
        b.texApply0.Invoke(stagingPtr);
    } else if (b.texApply1.Valid()) {
        b.texApply1.Invoke(stagingPtr, false);
    }

    return Texture2D(stagingPtr).EncodeToPNG();
}

} // namespace Sx::Unity
