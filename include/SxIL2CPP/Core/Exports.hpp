#pragma once

#include "Types.hpp"
#include "../Platform/DynLib.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string_view>
#include <type_traits>
#include <utility>

// -----------------------------------------------------------------------------
// Master X-Macro List of IL2CPP Runtime Exports
// REQ(ret, name, params) — required for Sx::Init() to succeed.
// OPT(ret, name, params) — optional; callers must null-check before calling.
// -----------------------------------------------------------------------------
#define SX_IL2CPP_EXPORTS(REQ, OPT)                                                                                     \
    /* Domain & Assemblies */                                                                                           \
    REQ(Il2CppDomain*,         il2cpp_domain_get,                                  ())                                  \
    REQ(const Il2CppAssembly**,il2cpp_domain_get_assemblies,                       (const Il2CppDomain*, size_t*))      \
    OPT(const Il2CppAssembly*, il2cpp_domain_assembly_open,                        (Il2CppDomain*, const char*))        \
    REQ(const Il2CppImage*,    il2cpp_assembly_get_image,                          (const Il2CppAssembly*))             \
    REQ(const Il2CppImage*,    il2cpp_get_corlib,                                  ())                                  \
                                                                                                                        \
    /* Image */                                                                                                         \
    REQ(const char*,           il2cpp_image_get_name,                              (const Il2CppImage*))                \
    REQ(size_t,                il2cpp_image_get_class_count,                       (const Il2CppImage*))                \
    REQ(const Il2CppClass*,    il2cpp_image_get_class,                             (const Il2CppImage*, size_t))        \
    OPT(const Il2CppAssembly*, il2cpp_image_get_assembly,                          (const Il2CppImage*))                \
    OPT(const char*,           il2cpp_image_get_filename,                          (const Il2CppImage*))                \
    OPT(const MethodInfo*,     il2cpp_image_get_entry_point,                       (const Il2CppImage*))                \
                                                                                                                        \
    /* Class */                                                                                                         \
    REQ(Il2CppClass*,          il2cpp_class_from_name,                             (const Il2CppImage*, const char*, const char*)) \
    REQ(const char*,           il2cpp_class_get_name,                              (Il2CppClass*))                      \
    REQ(const char*,           il2cpp_class_get_namespace,                         (Il2CppClass*))                      \
    REQ(Il2CppClass*,          il2cpp_class_get_parent,                            (Il2CppClass*))                      \
    REQ(Il2CppClass*,          il2cpp_class_get_declaring_type,                    (Il2CppClass*))                      \
    REQ(const Il2CppImage*,    il2cpp_class_get_image,                             (Il2CppClass*))                      \
    REQ(const Il2CppType*,     il2cpp_class_get_type,                              (Il2CppClass*))                      \
    REQ(Il2CppClass*,          il2cpp_class_from_type,                             (const Il2CppType*))                 \
    REQ(int,                   il2cpp_class_get_flags,                             (const Il2CppClass*))                \
    REQ(bool,                  il2cpp_class_is_valuetype,                          (const Il2CppClass*))                \
    REQ(bool,                  il2cpp_class_is_enum,                               (const Il2CppClass*))                \
    REQ(bool,                  il2cpp_class_is_interface,                          (const Il2CppClass*))                \
    REQ(bool,                  il2cpp_class_is_abstract,                           (const Il2CppClass*))                \
    REQ(bool,                  il2cpp_class_is_generic,                            (const Il2CppClass*))                \
    REQ(bool,                  il2cpp_class_is_inflated,                           (const Il2CppClass*))                \
    REQ(FieldInfo*,            il2cpp_class_get_fields,                            (Il2CppClass*, void**))              \
    REQ(FieldInfo*,            il2cpp_class_get_field_from_name,                   (Il2CppClass*, const char*))         \
    REQ(const MethodInfo*,     il2cpp_class_get_methods,                           (Il2CppClass*, void**))              \
    REQ(const MethodInfo*,     il2cpp_class_get_method_from_name,                  (Il2CppClass*, const char*, int))    \
    REQ(const PropertyInfo*,   il2cpp_class_get_properties,                        (Il2CppClass*, void**))              \
    REQ(Il2CppClass*,          il2cpp_class_get_nested_types,                      (Il2CppClass*, void**))              \
    REQ(Il2CppClass*,          il2cpp_class_get_interfaces,                        (Il2CppClass*, void**))              \
    OPT(void,                  il2cpp_class_for_each,                              (void (*)(Il2CppClass*, void*), void*)) \
    OPT(const Il2CppType*,     il2cpp_class_enum_basetype,                         (Il2CppClass*))                      \
    OPT(Il2CppClass*,          il2cpp_class_from_system_type,                      (Il2CppReflectionType*))             \
    OPT(Il2CppClass*,          il2cpp_class_from_il2cpp_type,                      (const Il2CppType*))                 \
    OPT(Il2CppClass*,          il2cpp_class_get_element_class,                     (Il2CppClass*))                      \
    OPT(const EventInfo*,      il2cpp_class_get_events,                            (Il2CppClass*, void**))              \
    OPT(const PropertyInfo*,   il2cpp_class_get_property_from_name,                (Il2CppClass*, const char*))         \
    OPT(int32_t,               il2cpp_class_instance_size,                         (Il2CppClass*))                      \
    OPT(size_t,                il2cpp_class_num_fields,                            (const Il2CppClass*))                \
    OPT(int32_t,               il2cpp_class_value_size,                            (Il2CppClass*, uint32_t*))           \
    OPT(bool,                  il2cpp_class_is_blittable,                          (const Il2CppClass*))                \
    OPT(int,                   il2cpp_class_array_element_size,                    (const Il2CppClass*))                \
    OPT(uint32_t,              il2cpp_class_get_type_token,                        (Il2CppClass*))                      \
    OPT(bool,                  il2cpp_class_has_attribute,                         (Il2CppClass*, Il2CppClass*))        \
    OPT(bool,                  il2cpp_class_has_references,                        (Il2CppClass*))                      \
    OPT(const char*,           il2cpp_class_get_assemblyname,                      (const Il2CppClass*))                \
    OPT(int,                   il2cpp_class_get_rank,                              (const Il2CppClass*))                \
    OPT(uint32_t,              il2cpp_class_get_data_size,                         (const Il2CppClass*))                \
    OPT(void*,                 il2cpp_class_get_static_field_data,                 (const Il2CppClass*))                \
    OPT(bool,                  il2cpp_class_is_assignable_from,                    (Il2CppClass*, Il2CppClass*))        \
    OPT(bool,                  il2cpp_class_is_subclass_of,                        (Il2CppClass*, Il2CppClass*, bool))  \
    OPT(bool,                  il2cpp_class_has_parent,                            (Il2CppClass*, Il2CppClass*))        \
                                                                                                                        \
    /* Type */                                                                                                          \
    REQ(int,                   il2cpp_type_get_type,                               (const Il2CppType*))                 \
    REQ(char*,                 il2cpp_type_get_name,                               (const Il2CppType*))                 \
    REQ(bool,                  il2cpp_type_is_byref,                               (const Il2CppType*))                 \
    REQ(Il2CppObject*,         il2cpp_type_get_object,                             (const Il2CppType*))                 \
    OPT(bool,                  il2cpp_type_equals,                                 (const Il2CppType*, const Il2CppType*)) \
    OPT(bool,                  il2cpp_type_is_static,                              (const Il2CppType*))                 \
    OPT(bool,                  il2cpp_type_is_pointer_type,                        (const Il2CppType*))                 \
    OPT(uint32_t,              il2cpp_type_get_attrs,                              (const Il2CppType*))                 \
    OPT(Il2CppClass*,          il2cpp_type_get_class_or_element_class,             (const Il2CppType*))                 \
    OPT(char*,                 il2cpp_type_get_assembly_qualified_name,            (const Il2CppType*))                 \
                                                                                                                        \
    /* Field */                                                                                                         \
    REQ(const char*,           il2cpp_field_get_name,                              (FieldInfo*))                        \
    REQ(const Il2CppType*,     il2cpp_field_get_type,                              (FieldInfo*))                        \
    REQ(size_t,                il2cpp_field_get_offset,                            (FieldInfo*))                        \
    REQ(int,                   il2cpp_field_get_flags,                             (FieldInfo*))                        \
    REQ(Il2CppClass*,          il2cpp_field_get_parent,                            (FieldInfo*))                        \
    REQ(void,                  il2cpp_field_get_value,                             (Il2CppObject*, FieldInfo*, void*))  \
    REQ(void,                  il2cpp_field_set_value,                             (Il2CppObject*, FieldInfo*, void*))  \
    REQ(void,                  il2cpp_field_static_get_value,                      (FieldInfo*, void*))                 \
    REQ(void,                  il2cpp_field_static_set_value,                      (FieldInfo*, void*))                 \
    REQ(Il2CppObject*,         il2cpp_field_get_value_object,                      (FieldInfo*, Il2CppObject*))         \
    OPT(bool,                  il2cpp_field_has_attribute,                         (FieldInfo*, Il2CppClass*))          \
    OPT(void,                  il2cpp_field_set_value_object,                      (Il2CppObject*, FieldInfo*, Il2CppObject*)) \
    OPT(bool,                  il2cpp_field_is_literal,                            (FieldInfo*))                        \
                                                                                                                        \
    /* Method */                                                                                                        \
    REQ(const char*,           il2cpp_method_get_name,                             (const MethodInfo*))                 \
    REQ(const Il2CppType*,     il2cpp_method_get_return_type,                      (const MethodInfo*))                 \
    REQ(Il2CppClass*,          il2cpp_method_get_declaring_type,                   (const MethodInfo*))                 \
    REQ(uint32_t,              il2cpp_method_get_param_count,                      (const MethodInfo*))                 \
    REQ(const Il2CppType*,     il2cpp_method_get_param,                            (const MethodInfo*, uint32_t))       \
    REQ(uint32_t,              il2cpp_method_get_flags,                            (const MethodInfo*, uint32_t*))      \
    REQ(bool,                  il2cpp_method_is_generic,                           (const MethodInfo*))                 \
    REQ(bool,                  il2cpp_method_is_inflated,                          (const MethodInfo*))                 \
    REQ(bool,                  il2cpp_method_is_instance,                          (const MethodInfo*))                 \
    OPT(const MethodInfo*,     il2cpp_method_get_from_reflection,                  (const Il2CppReflectionMethod*))     \
    OPT(Il2CppReflectionMethod*, il2cpp_method_get_object,                         (const MethodInfo*, Il2CppClass*))   \
    OPT(Il2CppClass*,          il2cpp_method_get_class,                            (const MethodInfo*))                 \
    OPT(bool,                  il2cpp_method_has_attribute,                        (const MethodInfo*, Il2CppClass*))   \
    OPT(uint32_t,              il2cpp_method_get_token,                            (const MethodInfo*))                 \
    OPT(const char*,           il2cpp_method_get_param_name,                       (const MethodInfo*, uint32_t))       \
                                                                                                                        \
    /* Property */                                                                                                      \
    REQ(const char*,           il2cpp_property_get_name,                           (PropertyInfo*))                     \
    REQ(const MethodInfo*,     il2cpp_property_get_get_method,                     (PropertyInfo*))                     \
    REQ(const MethodInfo*,     il2cpp_property_get_set_method,                     (PropertyInfo*))                     \
    REQ(uint32_t,              il2cpp_property_get_flags,                          (PropertyInfo*))                     \
    REQ(Il2CppClass*,          il2cpp_property_get_parent,                         (PropertyInfo*))                     \
                                                                                                                        \
    /* Object & Runtime Invoke */                                                                                       \
    REQ(Il2CppObject*,         il2cpp_object_new,                                  (const Il2CppClass*))                \
    REQ(Il2CppClass*,          il2cpp_object_get_class,                            (Il2CppObject*))                     \
    REQ(void*,                 il2cpp_object_unbox,                                (Il2CppObject*))                     \
    REQ(Il2CppObject*,         il2cpp_value_box,                                   (Il2CppClass*, void*))               \
    REQ(Il2CppObject*,         il2cpp_runtime_invoke,                              (const MethodInfo*, void*, void**, Il2CppException**)) \
    OPT(uint32_t,              il2cpp_object_get_size,                             (Il2CppObject*))                     \
    OPT(const MethodInfo*,     il2cpp_object_get_virtual_method,                   (Il2CppObject*, const MethodInfo*))  \
    OPT(Il2CppObject*,         il2cpp_runtime_invoke_convert_args,                 (const MethodInfo*, void*, Il2CppObject**, int, Il2CppException**)) \
    OPT(void,                  il2cpp_runtime_class_init,                          (Il2CppClass*))                      \
    OPT(void,                  il2cpp_runtime_object_init,                         (Il2CppObject*))                     \
    OPT(void,                  il2cpp_runtime_object_init_exception,               (Il2CppObject*, Il2CppException**))  \
                                                                                                                        \
    /* String */                                                                                                        \
    REQ(Il2CppString*,         il2cpp_string_new,                                  (const char*))                       \
    REQ(Il2CppString*,         il2cpp_string_new_len,                              (const char*, uint32_t))             \
    REQ(Il2CppString*,         il2cpp_string_new_utf16,                            (const Il2CppChar*, int32_t))        \
    REQ(int32_t,               il2cpp_string_length,                               (Il2CppString*))                     \
    REQ(Il2CppChar*,           il2cpp_string_chars,                                (Il2CppString*))                     \
    OPT(Il2CppString*,         il2cpp_string_new_wrapper,                          (const char*))                       \
    OPT(Il2CppString*,         il2cpp_string_intern,                               (Il2CppString*))                     \
    OPT(Il2CppString*,         il2cpp_string_is_interned,                          (Il2CppString*))                     \
                                                                                                                        \
    /* Array */                                                                                                         \
    REQ(Il2CppArray*,          il2cpp_array_new,                                   (Il2CppClass*, Il2CppArraySize))     \
    REQ(uint32_t,              il2cpp_array_length,                                (Il2CppArray*))                      \
    REQ(Il2CppClass*,          il2cpp_array_class_get,                             (Il2CppClass*, uint32_t))            \
    OPT(uint32_t,              il2cpp_array_get_byte_length,                       (Il2CppArray*))                      \
    OPT(Il2CppArray*,          il2cpp_array_new_specific,                          (Il2CppClass*, Il2CppArraySize))     \
    OPT(int,                   il2cpp_array_element_size,                          (const Il2CppClass*))                \
                                                                                                                        \
    /* Thread */                                                                                                        \
    REQ(Il2CppThread*,         il2cpp_thread_current,                              ())                                  \
    REQ(Il2CppThread*,         il2cpp_thread_attach,                               (Il2CppDomain*))                     \
    REQ(void,                  il2cpp_thread_detach,                               (Il2CppThread*))                     \
    OPT(Il2CppThread**,        il2cpp_thread_get_all_attached_threads,             (size_t*))                           \
    OPT(bool,                  il2cpp_is_vm_thread,                                (Il2CppThread*))                     \
    OPT(void,                  il2cpp_current_thread_walk_frame_stack,             (void (*)(const void*, void*), void*)) \
                                                                                                                        \
    /* GC & GCHandle */                                                                                                 \
    REQ(Il2CppGCHandle,        il2cpp_gchandle_new,                                (Il2CppObject*, bool))               \
    REQ(void,                  il2cpp_gchandle_free,                               (Il2CppGCHandle))                    \
    REQ(Il2CppObject*,         il2cpp_gchandle_get_target,                         (Il2CppGCHandle))                    \
    OPT(Il2CppGCHandle,        il2cpp_gchandle_new_weakref,                        (Il2CppObject*, bool))               \
    OPT(void,                  il2cpp_gchandle_foreach_get_target,                 (void (*)(void*, void*), void*))     \
    OPT(void,                  il2cpp_gc_wbarrier_set_field,                       (Il2CppObject*, void**, void*))      \
    OPT(void,                  il2cpp_gc_collect,                                  (int))                               \
    OPT(void,                  il2cpp_gc_disable,                                  ())                                  \
    OPT(void,                  il2cpp_gc_enable,                                   ())                                  \
    OPT(bool,                  il2cpp_gc_is_disabled,                              ())                                  \
    OPT(int64_t,               il2cpp_gc_get_used_size,                            ())                                  \
    OPT(int64_t,               il2cpp_gc_get_heap_size,                            ())                                  \
    OPT(void,                  il2cpp_gc_foreach_heap,                             (void (*)(void*, void*), void*))     \
    OPT(void,                  il2cpp_stop_gc_world,                               ())                                  \
    OPT(void,                  il2cpp_start_gc_world,                              ())                                  \
                                                                                                                        \
    /* VM Header Size / Offset Helpers */                                                                               \
    OPT(uint32_t,              il2cpp_object_header_size,                          ())                                  \
    OPT(uint32_t,              il2cpp_array_object_header_size,                    ())                                  \
    OPT(uint32_t,              il2cpp_offset_of_array_length_in_array_object_header, ())                                \
    OPT(uint32_t,              il2cpp_offset_of_array_bounds_in_array_object_header, ())                                \
    OPT(uint32_t,              il2cpp_allocation_granularity,                      ())                                  \
                                                                                                                        \
    /* Custom Attributes */                                                                                             \
    OPT(Il2CppCustomAttrInfo*, il2cpp_custom_attrs_from_class,                     (Il2CppClass*))                      \
    OPT(Il2CppCustomAttrInfo*, il2cpp_custom_attrs_from_method,                    (const MethodInfo*))                 \
    OPT(Il2CppObject*,         il2cpp_custom_attrs_get_attr,                       (Il2CppCustomAttrInfo*, Il2CppClass*)) \
    OPT(bool,                  il2cpp_custom_attrs_has_attr,                       (Il2CppCustomAttrInfo*, Il2CppClass*)) \
    OPT(Il2CppArray*,          il2cpp_custom_attrs_construct,                      (Il2CppCustomAttrInfo*))             \
    OPT(void,                  il2cpp_custom_attrs_free,                           (Il2CppCustomAttrInfo*))             \
                                                                                                                        \
    /* Exceptions */                                                                                                    \
    OPT(void,                  il2cpp_format_exception,                            (const Il2CppException*, char*, int))\
    OPT(void,                  il2cpp_format_stack_trace,                          (const Il2CppException*, char*, int))\
    OPT(Il2CppException*,      il2cpp_exception_from_name_msg,                     (const Il2CppImage*, const char*, const char*, const char*)) \
    OPT(void,                  il2cpp_raise_exception,                             (Il2CppException*))                  \
                                                                                                                        \
    /* Internal Calls & Allocator */                                                                                    \
    OPT(Il2CppMethodPointer,   il2cpp_resolve_icall,                               (const char*))                       \
    OPT(void,                  il2cpp_add_internal_call,                           (const char*, Il2CppMethodPointer))  \
    OPT(void*,                 il2cpp_alloc,                                       (size_t))                            \
    OPT(void,                  il2cpp_free,                                        (void*))                             \
                                                                                                                        \
    /* Memory Snapshot */                                                                                               \
    OPT(Il2CppManagedMemorySnapshot*, il2cpp_capture_memory_snapshot,              ())                                  \
    OPT(void,                  il2cpp_free_captured_memory_snapshot,               (Il2CppManagedMemorySnapshot*))

namespace Sx {

// <functional>-free copyable callable wrapper for custom symbol resolution.
class CustomExportResolver {
public:
    using PlainFn = void* (*)(std::string_view);

    static constexpr size_t kInlineSize  = 32u;
    static constexpr size_t kInlineAlign = alignof(std::max_align_t);

    constexpr CustomExportResolver() noexcept = default;
    constexpr CustomExportResolver(std::nullptr_t) noexcept {}
    constexpr CustomExportResolver(PlainFn fn) noexcept : plainFn_(fn) {}

    template <typename Fn,
              typename Decayed = std::decay_t<Fn>,
              typename = std::enable_if_t<
                  !std::is_same_v<Decayed, CustomExportResolver> &&
                  !std::is_same_v<Decayed, std::nullptr_t> &&
                  !std::is_same_v<Decayed, PlainFn> &&
                  std::is_copy_constructible_v<Decayed> &&
                  std::is_invocable_r_v<void*, Decayed&, std::string_view>>>
    CustomExportResolver(Fn&& fn) {
        if constexpr (std::is_convertible_v<Decayed, PlainFn>) {
            plainFn_ = static_cast<PlainFn>(fn);
        } else {
            if constexpr (std::is_constructible_v<bool, const Decayed&>) {
                if (!static_cast<bool>(fn)) {
                    return;
                }
            }
            if constexpr (sizeof(Decayed) <= kInlineSize &&
                          alignof(Decayed) <= kInlineAlign &&
                          std::is_nothrow_move_constructible_v<Decayed>) {
                ::new (static_cast<void*>(storage_)) Decayed(std::forward<Fn>(fn));
                ops_ = &InlineOps<Decayed>::kOps;
            } else {
                auto* heapObj = new Decayed(std::forward<Fn>(fn));
                std::memcpy(storage_, &heapObj, sizeof(heapObj));
                ops_ = &HeapOps<Decayed>::kOps;
            }
        }
    }

    CustomExportResolver(const CustomExportResolver& other) {
        plainFn_ = other.plainFn_;
        if (other.ops_) {
            other.ops_->clone(storage_, other.storage_);
            ops_ = other.ops_;
        }
    }

    CustomExportResolver& operator=(const CustomExportResolver& other) {
        if (this != &other) {
            CustomExportResolver tmp(other);
            *this = std::move(tmp);
        }
        return *this;
    }

    CustomExportResolver(CustomExportResolver&& other) noexcept {
        MoveFrom(other);
    }

    CustomExportResolver& operator=(CustomExportResolver&& other) noexcept {
        if (this != &other) {
            Reset();
            MoveFrom(other);
        }
        return *this;
    }

    CustomExportResolver& operator=(std::nullptr_t) noexcept {
        Reset();
        return *this;
    }

    ~CustomExportResolver() noexcept {
        Reset();
    }

    void Reset() noexcept {
        if (ops_) {
            ops_->destroy(storage_);
            ops_ = nullptr;
        }
        plainFn_ = nullptr;
    }

    [[nodiscard]] bool Valid() const noexcept {
        return plainFn_ != nullptr || ops_ != nullptr;
    }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    [[nodiscard]] void* operator()(std::string_view symbolName) const noexcept {
        if (plainFn_) {
            SX_TRY {
                return plainFn_(symbolName);
            } SX_CATCH_ALL {
                return nullptr;
            }
        }
        if (ops_) {
            SX_TRY {
                return ops_->invoke(storage_, symbolName);
            } SX_CATCH_ALL {
                return nullptr;
            }
        }
        return nullptr;
    }

private:
    struct Ops {
        void* (*invoke)(const void* storage, std::string_view sym);
        void  (*destroy)(void* storage) noexcept;
        void  (*move)(void* dst, void* src) noexcept;
        void  (*clone)(void* dst, const void* src);
    };

    template <typename F>
    struct InlineOps {
        static void* Invoke(const void* storage, std::string_view sym) {
            return (*std::launder(reinterpret_cast<F*>(const_cast<void*>(storage))))(sym);
        }
        static void Destroy(void* storage) noexcept {
            std::launder(reinterpret_cast<F*>(storage))->~F();
        }
        static void Move(void* dst, void* src) noexcept {
            F* srcObj = std::launder(reinterpret_cast<F*>(src));
            ::new (dst) F(std::move(*srcObj));
            srcObj->~F();
        }
        static void Clone(void* dst, const void* src) {
            const F* srcObj = std::launder(reinterpret_cast<const F*>(src));
            ::new (dst) F(*srcObj);
        }
        static inline constexpr Ops kOps{&Invoke, &Destroy, &Move, &Clone};
    };

    template <typename F>
    struct HeapOps {
        static void* Invoke(const void* storage, std::string_view sym) {
            F* obj = nullptr;
            std::memcpy(&obj, storage, sizeof(obj));
            return (*obj)(sym);
        }
        static void Destroy(void* storage) noexcept {
            F* obj = nullptr;
            std::memcpy(&obj, storage, sizeof(obj));
            delete obj;
        }
        static void Move(void* dst, void* src) noexcept {
            std::memcpy(dst, src, sizeof(F*));
            F* nullObj = nullptr;
            std::memcpy(src, &nullObj, sizeof(F*));
        }
        static void Clone(void* dst, const void* src) {
            const F* srcObj = nullptr;
            std::memcpy(&srcObj, src, sizeof(srcObj));
            auto* copy = new F(*srcObj);
            std::memcpy(dst, &copy, sizeof(copy));
        }
        static inline constexpr Ops kOps{&Invoke, &Destroy, &Move, &Clone};
    };

    void MoveFrom(CustomExportResolver& other) noexcept {
        plainFn_ = std::exchange(other.plainFn_, nullptr);
        if (other.ops_) {
            ops_ = std::exchange(other.ops_, nullptr);
            ops_->move(storage_, other.storage_);
        }
    }

    PlainFn    plainFn_ = nullptr;
    const Ops* ops_     = nullptr;
    alignas(kInlineAlign) unsigned char storage_[kInlineSize]{};
};

struct Exports {
#define SX_DECLARE_EXPORT_FIELD(ret, name, params) ret (*name) params = nullptr;
    SX_IL2CPP_EXPORTS(SX_DECLARE_EXPORT_FIELD, SX_DECLARE_EXPORT_FIELD)
#undef SX_DECLARE_EXPORT_FIELD
};

// Access the resolved export table (populated by Sx::Init()).
[[nodiscard]] const Exports& GetExports() noexcept;

// Monotonic generation counter incremented whenever exports are resolved or reset.
[[nodiscard]] uint32_t GetExportEpoch() noexcept;

// Internal lifecycle helpers invoked by Sx::Init() / Sx::Shutdown().
[[nodiscard]] bool ResolveExports(const Platform::ModuleHandle& mod,
                                  const CustomExportResolver& customResolver,
                                  bool allowObfuscatedFallback) noexcept;
void ResetExports() noexcept;

} // namespace Sx
