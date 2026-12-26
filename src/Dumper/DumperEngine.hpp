#pragma once

/*
 * INTERNAL engine shared by NormalDumper, AdvancedDumper, JsonDumper, and DumperPipeline.
 * Only the Dumper .cpp files include this header. It is not part of the public API.
 *
 * Independence
 *   No SxIL2CPP Core/, API/, or System/ wrappers, no types.h, no precompiled header. The engine
 *   resolves its own il2cpp_* exports into a per-dump Api struct (thread-safe for concurrent dumps)
 *   and only reads the few runtime fields whose layout has been stable across IL2CPP versions.
 *
 * Speed / memory
 *   - Every name the runtime hands out is a const char* into metadata. Nothing is copied.
 *   - All output streams through fixed-size flat Writer buffers (file, callback, or reused scratch).
 *   - Zero DOM in memory: per-class scratch vectors and pattern arena are cleared and reused per class.
 *   - Primitive type names come from a switch instead of an export round trip.
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include "../../config.h"
#include "../../include/SxIL2CPP/Dumper/Dumper.hpp"

#if defined(__has_feature)
	#if __has_feature(ptrauth_calls)
		#include <ptrauth.h>
		#define SXD_HAS_PAC 1
	#endif
#endif
#ifndef SXD_HAS_PAC
	#define SXD_HAS_PAC 0
#endif

#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || \
    (defined(_MSC_VER) && defined(_CPPUNWIND) && (!defined(_HAS_EXCEPTIONS) || _HAS_EXCEPTIONS != 0))
	#define SXD_TRY try
	#define SXD_CATCH_ALL catch (...)
#else
	#define SXD_TRY if constexpr (true)
	#define SXD_CATCH_ALL else
#endif

namespace Sx::Dumper::Engine
{
	/************** OPAQUE RUNTIME HANDLES **************/

	struct RtDomain;
	struct RtAssembly;
	struct RtImage;
	struct RtClass;
	struct RtType;
	struct RtMethod;
	struct RtField;
	struct RtProperty;
	struct RtObject;
	struct RtString;
	struct RtArray;
	struct RtThread;
	struct RtAttrInfo;
	struct RtReflectionType;

	/************** STABLE LAYOUT VIEWS **************/

	// Il2CppType: the data union, then attrs:16 | type:8 | num_mods | byref | pinned | valuetype
	struct TypeView
	{
		const void* data;
		uint32_t bits;
	};

	// Il2CppGenericInst
	struct GenericInstView
	{
		uint32_t argc;
		const RtType* const* argv;
	};

	// Il2CppGenericClass. The first member is a type pointer since 2021 and a TypeDefinitionIndex
	// before that. Both are pointer-sized on 64-bit, so the members after it sit at the same offsets.
	struct GenericClassView
	{
		const void* definition;
		const GenericInstView* classInst;
		const GenericInstView* methodInst;
		RtClass* cachedClass; // the inflated class, null until something inflated it
	};

	// Il2CppArrayType
	struct ArrayTypeView
	{
		const RtType* elementType;
		uint8_t rank;
	};

	// EventInfo
	struct EventView
	{
		const char* name;
		const RtType* type;
		RtClass* parent;
		const RtMethod* add;
		const RtMethod* remove;
		const RtMethod* raise;
		uint32_t token;
	};

	static_assert(offsetof(GenericClassView, cachedClass) == 3 * sizeof(void*), "Il2CppGenericClass layout");
	static_assert(offsetof(EventView, add) == 3 * sizeof(void*), "EventInfo layout");

	// Il2CppObject header: klass + monitor
	constexpr size_t kObjectHeaderSize = 2 * sizeof(void*);
	// Il2CppArray: object header (2*ptr), bounds (1*ptr), max_length (1*ptr), then the elements
	constexpr size_t kArrayLengthOffset = 3 * sizeof(void*);
	constexpr size_t kArrayVectorOffset = 4 * sizeof(void*);

	/************** METADATA CONSTANTS (ECMA-335) **************/

	namespace Kind
	{
		enum : uint32_t
		{
			End = 0x00,
			Void = 0x01,
			Boolean = 0x02,
			Char = 0x03,
			I1 = 0x04,
			U1 = 0x05,
			I2 = 0x06,
			U2 = 0x07,
			I4 = 0x08,
			U4 = 0x09,
			I8 = 0x0a,
			U8 = 0x0b,
			R4 = 0x0c,
			R8 = 0x0d,
			String = 0x0e,
			Ptr = 0x0f,
			ByRef = 0x10,
			ValueType = 0x11,
			Class = 0x12,
			Var = 0x13,
			Array = 0x14,
			GenericInst = 0x15,
			TypedByRef = 0x16,
			I = 0x18,
			U = 0x19,
			FnPtr = 0x1b,
			Object = 0x1c,
			SzArray = 0x1d,
			MVar = 0x1e,
		};
	}

	namespace TypeAttr
	{
		enum : uint32_t
		{
			VisibilityMask = 0x7,
			NotPublic = 0x0,
			Public = 0x1,
			NestedPublic = 0x2,
			NestedPrivate = 0x3,
			NestedFamily = 0x4,
			NestedAssembly = 0x5,
			NestedFamAndAssem = 0x6,
			NestedFamOrAssem = 0x7,
			LayoutMask = 0x18,
			ExplicitLayout = 0x10,
			Interface = 0x20,
			Abstract = 0x80,
			Sealed = 0x100,
			Serializable = 0x2000,
		};
	}

	namespace MethodAttr
	{
		enum : uint32_t
		{
			AccessMask = 0x7,
			Private = 0x1,
			FamAndAssem = 0x2,
			Assem = 0x3,
			Family = 0x4,
			FamOrAssem = 0x5,
			Public = 0x6,
			Static = 0x10,
			Final = 0x20,
			Virtual = 0x40,
			VtableLayoutMask = 0x100,
			ReuseSlot = 0x0,
			NewSlot = 0x100,
			Abstract = 0x400,
			PInvokeImpl = 0x2000,
		};
	}

	namespace FieldAttr
	{
		enum : uint32_t
		{
			AccessMask = 0x7,
			Private = 0x1,
			FamAndAssem = 0x2,
			Assembly = 0x3,
			Family = 0x4,
			FamOrAssem = 0x5,
			Public = 0x6,
			Static = 0x10,
			InitOnly = 0x20,
			Literal = 0x40,
			NotSerialized = 0x80,
		};
	}

	namespace ParamAttr
	{
		enum : uint32_t
		{
			In = 0x1,
			Out = 0x2,
			HasDefault = 0x1000, // set together with Optional (0x10) when metadata holds a default value
		};
	}

	inline uint32_t TypeAttrs(const RtType* type) noexcept
	{
		return type ? (reinterpret_cast<const TypeView*>(type)->bits & 0xFFFFu) : 0u;
	}
	inline uint32_t TypeKind(const RtType* type) noexcept
	{
		return type ? ((reinterpret_cast<const TypeView*>(type)->bits >> 16) & 0xFFu) : Kind::End;
	}
	inline const void* TypeData(const RtType* type) noexcept
	{
		return type ? reinterpret_cast<const TypeView*>(type)->data : nullptr;
	}
	// Length of `name` without a trailing "`<digits>" generic arity suffix (e.g. Action`16 -> Action).
	// Leaves embedded backticks intact (Outer`1.Inner stays Outer`1.Inner).
	inline size_t StripGenericArityLen(const char* name, size_t len) noexcept
	{
		if (!name || len == 0)
			return 0;
		size_t i = len;
		while (i > 0 && name[i - 1] >= '0' && name[i - 1] <= '9')
			--i;
		if (i > 0 && i < len && name[i - 1] == '`')
			return i - 1;
		return len;
	}
	inline void* SignPacCodePtr(void* ptr) noexcept
	{
		if (!ptr)
			return nullptr;
#if SXD_HAS_PAC
		return ptrauth_sign_unauthenticated(
		    ptrauth_strip(ptr, ptrauth_key_function_pointer),
		    ptrauth_key_function_pointer,
		    0);
#else
		return ptr;
#endif
	}

	// MethodInfo::methodPointer has been the first member in every IL2CPP version
	inline uintptr_t MethodPointer(const RtMethod* method) noexcept
	{
		if (!method)
			return 0u;
		void* ptr = *reinterpret_cast<void* const*>(method);
		if (!ptr)
			return 0u;
#if SXD_HAS_PAC
		ptr = ptrauth_strip(ptr, ptrauth_key_function_pointer);
#endif
		uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
#if SX_ARCH_ARM32
		addr &= ~static_cast<uintptr_t>(1u);
#endif
		return addr;
	}

	inline const char* PlatformName() noexcept
	{
#if SX_PLATFORM_WINDOWS
		return "windows";
#elif SX_PLATFORM_ANDROID
		return "android";
#elif SX_PLATFORM_IOS
		return "ios";
#elif SX_PLATFORM_LINUX
		return "linux";
#else
		return "unknown";
#endif
	}

	inline const char* ArchName() noexcept
	{
#if SX_ARCH_X64
		return "x64";
#elif SX_ARCH_ARM64
		return "arm64";
#elif SX_ARCH_ARM32
		return "arm32";
#elif SX_ARCH_X86
		return "x86";
#else
		return "unknown";
#endif
	}

	/************** FLAT POINTER HASH MAP **************/

	// Lightweight open-addressed pointer-keyed hash map (zero per-node allocations).
	// Keys must be non-null pointers.
	template<typename Key, typename Value> class FlatPtrMap
	{
	public:
		Value* Find(Key key) noexcept
		{
			if (!key || slots_.empty())
				return nullptr;
			const size_t mask = slots_.size() - 1;
			size_t idx = Hash(key) & mask;
			for (;;) {
				Slot& slot = slots_[idx];
				if (!slot.key)
					return nullptr;
				if (slot.key == key)
					return &slot.value;
				idx = (idx + 1) & mask;
			}
		}

		Value& Insert(Key key, Value&& value)
		{
			if (slots_.empty() || (count_ + 1) * 10 >= slots_.size() * 7)
				Rehash(slots_.empty() ? 256 : slots_.size() * 2);

			const size_t mask = slots_.size() - 1;
			size_t idx = Hash(key) & mask;
			for (;;) {
				Slot& slot = slots_[idx];
				if (!slot.key) {
					slot.key = key;
					slot.value = std::move(value);
					++count_;
					return slot.value;
				}
				if (slot.key == key) {
					slot.value = std::move(value);
					return slot.value;
				}
				idx = (idx + 1) & mask;
			}
		}

		void Clear() noexcept
		{
			if (!count_)
				return;
			for (Slot& slot : slots_)
				slot.key = nullptr;
			count_ = 0;
		}

		void Reserve(size_t expected)
		{
			size_t cap = 64;
			const size_t needed = (expected * 10) / 7 + 1;
			while (cap < needed)
				cap *= 2;
			if (cap > slots_.size())
				Rehash(cap);
		}

	private:
		struct Slot
		{
			Key key = nullptr;
			Value value{};
		};

		static size_t Hash(Key key) noexcept
		{
			uint64_t x = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(key));
			x >>= 3;
			x ^= x >> 30;
			x *= 0xbf58476d1ce4e5b9ull;
			x ^= x >> 27;
			x *= 0x94d049bb133111ebull;
			x ^= x >> 31;
			return static_cast<size_t>(x);
		}

		void Rehash(size_t newCap)
		{
			std::vector<Slot> old = std::move(slots_);
			slots_.assign(newCap, Slot{});
			count_ = 0;
			const size_t mask = newCap - 1;
			for (Slot& s : old) {
				if (!s.key)
					continue;
				size_t idx = Hash(s.key) & mask;
				while (slots_[idx].key)
					idx = (idx + 1) & mask;
				slots_[idx].key = s.key;
				slots_[idx].value = std::move(s.value);
				++count_;
			}
		}

		std::vector<Slot> slots_;
		size_t count_ = 0;
	};

	/************** EXPORTS **************/

	/*
	 * REQ = the dump can't run without it, OPT = the feature that needs it is skipped when the
	 * game doesn't export it. Resolved as "il2cpp_" + name. domain_get_assemblies also looks
	 * for the protected "*_wasting_your_life" export (credits to nullbit).
	 */
#define SXD_EXPORTS(REQ, OPT)                                                                                          \
	REQ(RtDomain*, domain_get, ())                                                                                     \
	REQ(const RtAssembly**, domain_get_assemblies, (const RtDomain*, size_t*))                                         \
	REQ(const RtImage*, assembly_get_image, (const RtAssembly*))                                                       \
	REQ(const char*, image_get_name, (const RtImage*))                                                                 \
	REQ(RtThread*, thread_attach, (RtDomain*))                                                                         \
	REQ(void, thread_detach, (RtThread*))                                                                              \
	REQ(const char*, class_get_name, (RtClass*))                                                                       \
	REQ(const char*, class_get_namespace, (RtClass*))                                                                  \
	REQ(int, class_get_flags, (const RtClass*))                                                                        \
	REQ(bool, class_is_valuetype, (const RtClass*))                                                                    \
	REQ(bool, class_is_enum, (const RtClass*))                                                                         \
	REQ(RtClass*, class_get_parent, (RtClass*))                                                                        \
	REQ(RtClass*, class_get_interfaces, (RtClass*, void**))                                                            \
	REQ(const RtType*, class_get_type, (RtClass*))                                                                     \
	REQ(RtClass*, class_from_type, (const RtType*))                                                                    \
	REQ(RtField*, class_get_fields, (RtClass*, void**))                                                                \
	REQ(const RtProperty*, class_get_properties, (RtClass*, void**))                                                   \
	REQ(const RtMethod*, class_get_methods, (RtClass*, void**))                                                        \
	REQ(int, field_get_flags, (RtField*))                                                                              \
	REQ(const char*, field_get_name, (RtField*))                                                                       \
	REQ(size_t, field_get_offset, (RtField*))                                                                          \
	REQ(const RtType*, field_get_type, (RtField*))                                                                     \
	REQ(void, field_static_get_value, (RtField*, void*))                                                               \
	REQ(const char*, method_get_name, (const RtMethod*))                                                               \
	REQ(const RtType*, method_get_return_type, (const RtMethod*))                                                      \
	REQ(uint32_t, method_get_param_count, (const RtMethod*))                                                           \
	REQ(const RtType*, method_get_param, (const RtMethod*, uint32_t))                                                  \
	REQ(const char*, method_get_param_name, (const RtMethod*, uint32_t))                                               \
	REQ(uint32_t, method_get_flags, (const RtMethod*, uint32_t*))                                                      \
	REQ(const RtMethod*, property_get_get_method, (RtProperty*))                                                       \
	REQ(const RtMethod*, property_get_set_method, (RtProperty*))                                                       \
	REQ(const char*, property_get_name, (RtProperty*))                                                                 \
	REQ(int32_t, string_length, (RtString*))                                                                           \
	REQ(char16_t*, string_chars, (RtString*))                                                                          \
	OPT(RtThread*, thread_current, ())                                                                                 \
	OPT(size_t, image_get_class_count, (const RtImage*))                                                               \
	OPT(const RtClass*, image_get_class, (const RtImage*, size_t))                                                     \
	OPT(const RtImage*, get_corlib, ())                                                                                \
	OPT(bool, type_is_byref, (const RtType*))                                                                          \
	OPT(RtClass*, type_get_class_or_element_class, (const RtType*))                                                    \
	OPT(RtClass*, class_get_declaring_type, (RtClass*))                                                                \
	OPT(uint32_t, class_get_data_size, (const RtClass*))                                                               \
	OPT(int32_t, class_instance_size, (RtClass*))                                                                      \
	OPT(uint32_t, class_get_type_token, (RtClass*))                                                                    \
	OPT(const RtType*, class_enum_basetype, (RtClass*))                                                                \
	OPT(const EventView*, class_get_events, (RtClass*, void**))                                                        \
	OPT(RtClass*, class_from_name, (const RtImage*, const char*, const char*))                                         \
	OPT(const RtMethod*, class_get_method_from_name, (RtClass*, const char*, int))                                     \
	OPT(RtClass*, class_from_system_type, (RtReflectionType*))                                                         \
	OPT(bool, method_is_generic, (const RtMethod*))                                                                    \
	OPT(uint32_t, method_get_token, (const RtMethod*))                                                                 \
	OPT(RtObject*, runtime_invoke, (const RtMethod*, void*, void**, RtObject**))                                       \
	OPT(RtClass*, object_get_class, (RtObject*))                                                                       \
	OPT(void, field_get_value, (RtObject*, RtField*, void*))                                                           \
	OPT(bool, field_has_attribute, (RtField*, RtClass*))                                                               \
	OPT(RtAttrInfo*, custom_attrs_from_class, (RtClass*))                                                              \
	OPT(RtAttrInfo*, custom_attrs_from_method, (const RtMethod*))                                                      \
	OPT(RtAttrInfo*, custom_attrs_from_field, (RtField*)) /* newer runtimes only */                                     \
	OPT(RtArray*, custom_attrs_construct, (RtAttrInfo*))                                                               \
	OPT(void, custom_attrs_free, (RtAttrInfo*))                                                                        \
	OPT(uint32_t, array_length, (RtArray*))                                                                            \
	OPT(RtString*, string_new, (const char*))                                                                           \
	OPT(RtObject*, method_get_object, (const RtMethod*, RtClass*))                                                      \
	OPT(RtField*, class_get_field_from_name, (RtClass*, const char*))                                                   \
	OPT(void*, object_unbox, (RtObject*))

	struct Api
	{
#define SXD_API_MEMBER(r, n, p) r(*n) p = nullptr;
		SXD_EXPORTS(SXD_API_MEMBER, SXD_API_MEMBER)
#undef SXD_API_MEMBER

		uintptr_t base = 0; // IL2CPP module base address, for RVAs
	};

	// Resolves every export of `moduleName` into a per-dump `api`. On failure writes into result.Error.
	bool ResolveApi(Api& api, const char* moduleName, Result& result);

	// Attaches the calling thread to IL2CPP for the lifetime of the object, only when not already attached.
	class ThreadScope
	{
	public:
		explicit ThreadScope(const Api& api);
		~ThreadScope();
		ThreadScope(const ThreadScope&) = delete;
		ThreadScope& operator=(const ThreadScope&) = delete;

	private:
		const Api& api_;
		RtThread* attached_ = nullptr;
	};

	/************** RUNTIME HELPERS **************/

	// The name il2cpp_class_get_name returns for primitive / String / Object kinds, nullptr for any other kind
	inline const char* PrimitiveName(uint32_t kind) noexcept
	{
		switch (kind) {
		case Kind::Void:
			return "Void";
		case Kind::Boolean:
			return "Boolean";
		case Kind::Char:
			return "Char";
		case Kind::I1:
			return "SByte";
		case Kind::U1:
			return "Byte";
		case Kind::I2:
			return "Int16";
		case Kind::U2:
			return "UInt16";
		case Kind::I4:
			return "Int32";
		case Kind::U4:
			return "UInt32";
		case Kind::I8:
			return "Int64";
		case Kind::U8:
			return "UInt64";
		case Kind::R4:
			return "Single";
		case Kind::R8:
			return "Double";
		case Kind::String:
			return "String";
		case Kind::TypedByRef:
			return "TypedReference";
		case Kind::I:
			return "IntPtr";
		case Kind::U:
			return "UIntPtr";
		case Kind::Object:
			return "Object";
		default:
			return nullptr;
		}
	}

	bool IsByRef(const Api& api, const RtType* type);

	// Kind of the underlying type of an enum class (I4 when the game doesn't export il2cpp_class_enum_basetype)
	uint32_t EnumBaseKind(const Api& api, RtClass* enumClass);

	// Resolve a type's defining RtClass without forcing runtime Il2CppClass inflation on uninflated GenericInsts.
	RtClass* GetTypeClassNoInflate(const Api& api, const RtType* type);

	// Reads the constant value of a validated scalar/string literal field into an 8-byte result (strings: RtString*)
	uint64_t ReadLiteral(const Api& api, RtField* field);

	// Sign/zero-extends the first bytes of `raw` according to an integer kind (I1..U8, Char, Boolean)
	bool IsIntegerKind(uint32_t kind) noexcept;
	bool IsSignedKind(uint32_t kind) noexcept;
	bool CanReadScalarLiteralKind(uint32_t kind) noexcept;
	int64_t AsSigned(uint64_t raw, uint32_t kind) noexcept;
	uint64_t AsUnsigned(uint64_t raw, uint32_t kind) noexcept;

	// Unity < 2018.3 has no il2cpp_image_get_class: fall back to System.Reflection.Assembly.Load(name).GetTypes()
	RtArray* GetTypesByReflection(const Api& api, const RtImage* image);
	uint32_t ArrayLength(const Api& api, RtArray* array);

	// Calls fn(klass, index) for every class of `image` in metadata order.
	// Return false from fn to stop iteration early (e.g., on Writer I/O failure).
	template<typename Fn> void ForEachClass(const Api& api, const RtImage* image, Fn&& fn)
	{
		if (!image)
			return;

		if (api.image_get_class && api.image_get_class_count) {
			const size_t count = api.image_get_class_count(image);
			for (size_t i = 0; i < count; ++i) {
				if (RtClass* klass = const_cast<RtClass*>(api.image_get_class(image, i))) {
					if (!fn(klass, i))
						return;
				}
			}
			return;
		}

		RtArray* types = GetTypesByReflection(api, image);
		if (!types || !api.class_from_system_type)
			return;

		const uint32_t count = ArrayLength(api, types);
		for (uint32_t i = 0; i < count; ++i) {
			const auto items = reinterpret_cast<RtReflectionType* const*>(reinterpret_cast<const char*>(types) +
			                                                               kArrayVectorOffset);
			if (RtClass* klass = items[i] ? api.class_from_system_type(items[i]) : nullptr) {
				if (!fn(klass, i))
					return;
			}
		}
	}

	// Copies a managed string into `out` as UTF-8 (truncated, always terminated). Returns the length.
	size_t StringToUtf8(const Api& api, RtString* str, char* out, size_t outSize);

	struct GameInfo
	{
		char Version[96] = {};      // UnityEngine.Application.version
		char UnityVersion[64] = {}; // UnityEngine.Application.unityVersion
		char ProductName[128] = {}; // UnityEngine.Application.productName
	};

	// Reads Application.* strings through il2cpp_runtime_invoke. Missing values stay empty.
	void ReadGameInfo(const Api& api, const RtAssembly** assemblies, size_t count, GameInfo& info, bool everything);

	// Finds a class by namespace + name (probes corlib first, then all loaded images).
	RtClass* FindClass(const Api& api, const RtAssembly** assemblies, size_t count, const char* ns, const char* name);

	/************** OUTPUT **************/

	class Writer
	{
	public:
		static constexpr size_t kBufferSize = size_t(4) << 20;      // 4 MiB default for standalone .cs dumps
		static constexpr size_t kJsonBufferSize = size_t(2) << 20;  // 2 MiB flat buffer for streamed dump.json
		static constexpr size_t kStreamBufferSize = size_t(64) << 10; // 64 KiB chunk buffer for HTTP/callback stream

		Writer() = default;
		~Writer();
		Writer(const Writer&) = delete;
		Writer& operator=(const Writer&) = delete;

		bool Open(const char* utf8Path, size_t bufferSize = kBufferSize);
		bool OpenCallback(StreamWriteCallback callback, void* userData, size_t bufferSize = kStreamBufferSize);
		bool OpenBuffer(std::vector<char>* target, size_t bufferSize = 4096);
		bool Close(); // flushes and closes. false if any write failed

		// Buffer-mode helpers (zero reallocation reuse across classes)
		void FlushBuffer();
		void ResetBuffer() noexcept;

		bool IsOpen() const noexcept
		{
			return file_ != nullptr || cb_ != nullptr || vec_ != nullptr;
		}

		bool Failed() const noexcept
		{
			return failed_;
		}

		void Put(char c)
		{
			if (!cap_ || !buf_ || failed_)
				return;
			if (pos_ == cap_) {
				Flush();
				if (failed_)
					return;
			}
			buf_[pos_++] = c;
		}
		void Put(const char* s, size_t n)
		{
			if (!s || !n || !cap_ || !buf_ || failed_)
				return;
			if (n > cap_ - pos_) {
				PutSlow(s, n);
				return;
			}
			std::memcpy(buf_ + pos_, s, n);
			pos_ += n;
		}
		void Put(const char* s)
		{
			if (s)
				Put(s, std::strlen(s));
		}
		template<size_t N> void Lit(const char (&s)[N])
		{
			Put(s, N - 1);
		}
		void Tabs(int count)
		{
			for (int i = 0; i < count; ++i)
				Put('\t');
		}

		void Hex(uint64_t value); // lowercase, no prefix, no padding
		void Dec(int64_t value);
		void UDec(uint64_t value);

		// UTF-16 -> UTF-8 without escaping. Stops at the first NUL character.
		void Utf16Raw(const char16_t* s, size_t len);
		// UTF-16 -> UTF-8 between `quote` characters, with C# escapes (\n, \", \u0001, unpaired surrogates as \uXXXX)
		void Utf16Quoted(const char16_t* s, size_t len, char quote);

		// RFC 8259 JSON string / number emitters (escapes control chars, invalid UTF-8 bytes, unpaired surrogates)
		void JsonString(const char* s, size_t len);
		void JsonString(const char* s)
		{
			JsonString(s ? s : "", s ? std::strlen(s) : 0);
		}
		void JsonUtf16String(const char16_t* s, size_t len);
		void JsonFloat(double value, bool single);

		uint64_t Written() const noexcept
		{
			return flushed_ + pos_;
		}

	private:
		void Flush();
		void PutSlow(const char* s, size_t n);
		void PutCodePoint(uint32_t cp);

		std::FILE* file_ = nullptr;
		StreamWriteCallback cb_ = nullptr;
		void* cbUserData_ = nullptr;
		std::vector<char>* vec_ = nullptr;
		char* buf_ = nullptr;
		size_t pos_ = 0;
		size_t cap_ = 0;
		uint64_t flushed_ = 0;
		bool failed_ = false;
	};

	// Byte length of the UTF-8 form of `s` up to the first NUL, short-circuited once total > 1.
	size_t Utf8LengthUntilNul(const char16_t* s, size_t len) noexcept;

	/************** SHARED FORMATTING **************/

	void WriteMethodModifiers(Writer& w, uint32_t flags, bool trailingSpace);
	void WriteFieldModifiers(Writer& w, uint32_t flags, bool trailingSpace);
	void WriteTypeKeywords(Writer& w, uint32_t flags, bool isValueType, bool isEnum);
	void WriteParamPrefix(const Api& api, Writer& w, const RtType* param);

	// A value as C# source: true, 'x', "a \"b\"\n", 1.5f, 0.1, Single.NaN, -1, 18446744073709551615, null.
	void WriteScalar(const Api& api, Writer& w, uint32_t kind, uint64_t raw);

	// Default values of method parameters: "String value = \"None\"".
	class ParamDefaults
	{
	public:
		void Init(const Api& api, const RtAssembly** assemblies, size_t count);

		void Write(Writer& w, RtClass* klass, const RtMethod* method, uint32_t index, const RtType* param)
		{
			if (enabled_ && param && (TypeAttrs(param) & ParamAttr::HasDefault))
				WriteSlow(w, klass, method, index, param, true);
		}

		// Writes only the default value text (no leading " = "). Returns true iff a default was emitted.
		bool WriteValueOnly(Writer& w, RtClass* klass, const RtMethod* method, uint32_t index, const RtType* param)
		{
			if (enabled_ && param && (TypeAttrs(param) & ParamAttr::HasDefault))
				return WriteSlow(w, klass, method, index, param, false);
			return false;
		}

	private:
		bool WriteSlow(Writer& w, RtClass* klass, const RtMethod* method, uint32_t index, const RtType* param,
		               bool includePrefix);
		RtArray* Load(RtClass* klass, const RtMethod* method);
		const RtMethod* GetParametersOf(RtClass* reflectionClass);

		const Api* api_ = nullptr;
		bool enabled_ = false;
		const RtMethod* loadedMethod_ = nullptr;
		RtArray* loadedInfos_ = nullptr;
		RtClass* reflectionClasses_[4] = {};
		const RtMethod* getParameters_[4] = {};
		size_t valueOffset_ = 0;
		RtClass* dbNull_ = nullptr;
		RtClass* missing_ = nullptr;
	};

	/************** SHARED CLASS INSPECTION & PATTERN COLLISION LINTER **************/

	struct FieldEntry
	{
		RtField* field = nullptr;
		uint32_t flags = 0;
		const RtType* type = nullptr;
		const char* name = nullptr;
	};

	struct CachedTypeInfo
	{
		RtClass* klass = nullptr;
		const char* name = nullptr;
		size_t nameLen = 0;
		bool isEnum = false;
		bool isObfuscatedPattern = false;
	};

	struct PatternSpan
	{
		uint32_t offset = 0;
		uint32_t length = 0;
		uint64_t hash = 0;
		uint32_t count = 1; // 1 = unique within class; >= 2 = collision count
	};

	// Tiny reusable open-addressed hash table for per-class pattern collision detection.
	// Uses a generation counter so Clear() is O(1) with zero per-class heap allocations.
	class PatternCollisionTable
	{
	public:
		void Clear() noexcept;
		void Reserve(size_t expected);
		uint32_t Add(const char* arenaBase, uint32_t offset, uint32_t length, uint64_t hash);
		uint32_t LookupCount(const char* arenaBase, uint32_t offset, uint32_t length, uint64_t hash) const noexcept;

	private:
		struct Slot
		{
			uint64_t hash = 0;
			uint32_t offset = 0;
			uint32_t length = 0;
			uint32_t count = 0;
			uint32_t gen = 0;
		};

		void Rehash(size_t newCap);

		std::vector<Slot> slots_;
		size_t count_ = 0;
		uint32_t generation_ = 1;
	};

	// Dump-scoped shared state + single-class reusable inspection scratch (zero DOM across classes).
	struct SharedContext
	{
		const Api& api;

		// Dump-scoped caches
		FlatPtrMap<const RtType*, CachedTypeInfo> typeCache;
		FlatPtrMap<const RtMethod*, size_t> methodIndexMap;
		bool methodIndexMapBuilt = false;

		size_t tokenOffset = 0; // offset of MethodInfo::token (slot is 8 bytes after it), 0 = unknown
		bool tokenProbed = false;

		ParamDefaults defaults;

		// Current class metadata (populated once per class by CollectClassData)
		RtClass* klass = nullptr;
		const char* imageName = nullptr;
		uint32_t id = 0;
		size_t classIndex = 0;
		uint32_t flags = 0;
		uint32_t token = 0;
		uint32_t instanceSize = 0;
		uint32_t dataSize = 0;
		bool isValueType = false;
		bool isEnum = false;
		bool isInterface = false;
		uint32_t enumKind = 0;
		RtClass* parent = nullptr;
		RtClass* declaringType = nullptr;

		std::vector<RtClass*> interfaces;
		std::vector<FieldEntry> fields;
		std::vector<const RtMethod*> methods;
		std::vector<RtProperty*> properties;
		std::vector<const EventView*> events;
		std::vector<const RtType*> paramTypes;

		// Precomputed patterns & collision linter outputs for the current class
		std::vector<PatternSpan> fieldPatterns;
		std::vector<PatternSpan> methodPatterns;
		PatternSpan classFieldPattern{};
		uint32_t classPatternCollisions = 0;
		std::vector<char> patternArena;
		Writer patternWriter;
		PatternCollisionTable collisionTable;

		// Reused single flat arena for zero-alloc ClassSummary / CallbackSink strings
		std::vector<char> summaryArena;
		Writer summaryWriter;

		explicit SharedContext(const Api& a);
	};

	uint64_t HashFnv1a64(const char* data, size_t len) noexcept;
	bool IsObfuscated(const char* s, size_t len) noexcept;
	bool IsObfuscated(const char* s) noexcept;
	bool IsClassChainObfuscated(const Api& api, RtClass* klass, bool stripArity) noexcept;

	const CachedTypeInfo& GetTypeInfo(SharedContext& sc, const RtType* type);
	void WriteClassName(const Api& api, Writer& w, RtClass* klass, bool stripArity);
	void WriteQualifiedClassName(const Api& api, Writer& w, RtClass* klass, bool stripArity);
	void WriteReadableType(SharedContext& sc, Writer& w, const RtType* type, int depth = 0);
	void WriteQualifiedReadableType(SharedContext& sc, Writer& w, const RtType* type, int depth = 0);

	void WritePatternName(Writer& w, const char* name);
	void WritePatternType(SharedContext& sc, Writer& w, const RtType* type, int depth = 0);
	void WriteFieldPatternBody(SharedContext& sc, Writer& w, const FieldEntry& f);
	void WriteMethodPatternBody(SharedContext& sc, Writer& w, uint32_t flags, const RtType* returnType,
	                            const char* methodName, const RtType* const* paramTypes, size_t paramCount);

	bool IsProbableMethodDef(const Api& api, const RtMethod* method, uint32_t& outToken);
	size_t FindTokenOffset(const Api& api, const RtMethod* method);
	bool ReadSlot(SharedContext& sc, const RtMethod* method, uint16_t& slot);
	size_t FindMethodIndex(SharedContext& sc, const RtMethod* method, size_t& hint);

	// Populates `sc` with all metadata of `klass` in a single IL2CPP walk.
	void CollectClassData(SharedContext& sc, RtClass* klass, uint32_t id, size_t classIndex, const char* imageName);

	// Generates patterns into `sc.patternArena` and optionally runs the Pattern Collision Linter.
	void BuildAndLintPatterns(SharedContext& sc, bool buildFields, bool buildMethods, bool lintFields,
	                          bool lintMethods);

	// Populates a zero-alloc ClassSummary from `sc` (strings point into `sc`'s reused buffers).
	void PopulateClassSummary(SharedContext& sc, ClassSummary& out);

	/************** SINK INTERFACES (USED BY STANDALONE DUMPERS & PIPELINE) **************/

	// NormalDumper.cpp
	void WriteNormalHeader(const Api& api, Writer& w, const RtAssembly** assemblies, size_t assemblyCount);
	void WriteNormalClass(const Api& api, Writer& w, RtClass* klass, const char* imageName, ParamDefaults& defaults,
	                      bool& bodyOpen);

	// AdvancedDumper.cpp
	class AdvancedSink
	{
	public:
		struct Impl;

		AdvancedSink();
		~AdvancedSink();
		AdvancedSink(const AdvancedSink&) = delete;
		AdvancedSink& operator=(const AdvancedSink&) = delete;

		void Init(SharedContext& sc, Writer& w, const AdvancedOptions& opt, const RtAssembly** assemblies,
		          size_t assemblyCount);
		void WriteHeader(const GameInfo& info, const char* moduleName, const RtAssembly** assemblies,
		                 size_t assemblyCount);
		void WriteClass(bool& bodyOpen);

	private:
		Impl* impl_ = nullptr;
	};

	// JsonDumper.cpp
	class JsonSink
	{
	public:
		struct Impl;

		JsonSink();
		~JsonSink();
		JsonSink(const JsonSink&) = delete;
		JsonSink& operator=(const JsonSink&) = delete;

		void Init(SharedContext& sc, Writer* primary, Writer* secondary, bool fieldPatterns, bool methodPatterns,
		          bool lintPatterns, bool compact, bool parameterDefaults);
		void WriteHeader(const GameInfo& info, const char* moduleName, const RtAssembly** assemblies,
		                 size_t assemblyCount);
		void WriteClass();
		void Finish();

	private:
		Impl* impl_ = nullptr;
	};

	/************** FILE / TIME / LOG **************/

	// Builds the absolute UTF-8 file path into `out`.
	bool BuildOutputPath(const char* outputPath, const char* baseName, const char* version, bool versionInName,
	                     char* out, size_t outSize, const char* extension = ".cs");

	double NowSeconds() noexcept;
	void Log(LogCallback log, const char* format, ...);
	void Fail(Result& result, LogCallback log, const char* format, ...);
}
