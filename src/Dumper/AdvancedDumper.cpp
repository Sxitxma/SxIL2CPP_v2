#include "../../include/SxIL2CPP/Dumper/Dumper.hpp"
#include "DumperEngine.hpp"

#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace Sx::Dumper
{
	namespace
	{
		using namespace Engine;

		/************** FIELD ATTRIBUTE PROBES **************/

		struct FieldProbe
		{
			const char* ns;
			const char* name;
			const char* display;
		};

		constexpr FieldProbe kFieldProbes[] = {
		    {"UnityEngine", "SerializeField", "SerializeField"},
		    {"UnityEngine", "SerializeReference", "SerializeReference"},
		    {"UnityEngine", "HideInInspector", "HideInInspector"},
		    {"UnityEngine.Serialization", "FormerlySerializedAsAttribute", "FormerlySerializedAs"},
		    {"UnityEngine", "HeaderAttribute", "Header"},
		    {"UnityEngine", "TooltipAttribute", "Tooltip"},
		    {"UnityEngine", "RangeAttribute", "Range"},
		    {"System", "ObsoleteAttribute", "Obsolete"},
		    {"System", "ThreadStaticAttribute", "ThreadStatic"},
		    {"System.Runtime.CompilerServices", "CompilerGeneratedAttribute", "CompilerGenerated"},
		    {"Newtonsoft.Json", "JsonPropertyAttribute", "JsonProperty"},
		    {"Newtonsoft.Json", "JsonIgnoreAttribute", "JsonIgnore"},
		    {"Mirror", "SyncVarAttribute", "SyncVar"},
		};
		constexpr size_t kFieldProbeCount = sizeof(kFieldProbes) / sizeof(kFieldProbes[0]);

		struct AttrFieldDesc
		{
			RtField* field = nullptr;
			const char* name = nullptr;
			uint32_t kind = 0;
			bool isType = false;
		};
	}

	namespace Engine
	{
		struct AdvancedSink::Impl
		{
			SharedContext* sc = nullptr;
			Writer* w = nullptr;
			AdvancedOptions opt{};

			FlatPtrMap<const RtClass*, std::vector<AttrFieldDesc>> attrFieldCache;

			RtClass* systemAttribute = nullptr;
			RtClass* systemType = nullptr;
			RtClass* probeClasses[kFieldProbeCount] = {};

			// Field attributes through il2cpp_custom_attrs_from_method (see InitFieldBridge)
			bool fieldBridge = false;
			size_t bridgeKlassOffset = 0;
			size_t bridgeTokenOffset = 0;
			alignas(void*) unsigned char fakeMethod[0x80] = {};
		};
	}

	namespace
	{
		using AdvImpl = Engine::AdvancedSink::Impl;

		void BeginPattern(AdvImpl& c)
		{
			if (c.opt.ObfWrapPatterns)
				c.w->Lit("OBF(R\"(");
		}
		void EndPattern(AdvImpl& c)
		{
			if (c.opt.ObfWrapPatterns)
				c.w->Lit(")\")");
		}

		void WriteCollisionAnnotation(Writer& w, uint32_t count)
		{
			w.Lit(" // [COLLISION x");
			w.UDec(count);
			w.Put(']');
		}

		/************** VALUES **************/

		void WriteLiteral(AdvImpl& c, RtField* field, const RtType* type, uint32_t enumKind)
		{
			if (!type)
				return;

			SharedContext& sc = *c.sc;
			uint32_t kind = TypeKind(type);
			if (kind == Kind::ValueType) {
				if (enumKind) {
					kind = enumKind;
				} else {
					const CachedTypeInfo& info = GetTypeInfo(sc, type);
					if (!info.klass || !info.isEnum)
						return;
					kind = EnumBaseKind(sc.api, info.klass);
				}
			}

			if (!CanReadScalarLiteralKind(kind))
				return;

			c.w->Lit(" = ");
			WriteScalar(sc.api, *c.w, kind, ReadLiteral(sc.api, field));
		}

		/************** ATTRIBUTES **************/

		void WriteAttributeName(const Api& api, Writer& w, RtClass* klass)
		{
			const char* name = api.class_get_name(klass);
			if (!name) {
				w.Put('?');
				return;
			}
			size_t len = std::strlen(name);
			if (len > 9 && std::memcmp(name + len - 9, "Attribute", 9) == 0)
				len -= 9;
			w.Put(name, len);
		}

		// <StateMachineType>k__BackingField -> StateMachineType
		void WriteMemberName(Writer& w, const char* name)
		{
			if (!name) {
				w.Put('?');
				return;
			}
			if (name[0] == '<') {
				const char* close = std::strchr(name, '>');
				if (close && std::strcmp(close, ">k__BackingField") == 0) {
					w.Put(name + 1, static_cast<size_t>(close - name - 1));
					return;
				}
			}
			w.Put(name);
		}

		bool IsSystemAttribute(const AdvImpl& c, RtClass* klass)
		{
			if (c.systemAttribute)
				return klass == c.systemAttribute;

			const char* ns = c.sc->api.class_get_namespace(klass);
			const char* name = c.sc->api.class_get_name(klass);
			return ns && name && std::strcmp(ns, "System") == 0 && std::strcmp(name, "Attribute") == 0;
		}

		const std::vector<AttrFieldDesc>& GetAttrFields(AdvImpl& c, RtClass* klass)
		{
			if (auto* cached = c.attrFieldCache.Find(klass))
				return *cached;

			SharedContext& sc = *c.sc;
			std::vector<AttrFieldDesc> list;
			int depth = 0;
			for (RtClass* k = klass; k && depth < 8 && !IsSystemAttribute(c, k);
			     k = sc.api.class_get_parent(k), ++depth) {
				void* iter = nullptr;
				while (RtField* field = sc.api.class_get_fields(k, &iter)) {
					if (static_cast<uint32_t>(sc.api.field_get_flags(field)) & (FieldAttr::Static | FieldAttr::Literal))
						continue;

					const RtType* type = sc.api.field_get_type(field);
					if (!type)
						continue;

					uint32_t kind = TypeKind(type);
					bool isType = false;

					if (kind == Kind::ValueType) {
						const CachedTypeInfo& info = GetTypeInfo(sc, type);
						if (!info.klass || !info.isEnum)
							continue;
						kind = EnumBaseKind(sc.api, info.klass);
					} else if (kind == Kind::Class) {
						if (!c.systemType || GetTypeInfo(sc, type).klass != c.systemType)
							continue;
						isType = true;
					} else if (!IsIntegerKind(kind) && kind != Kind::R4 && kind != Kind::R8 && kind != Kind::String) {
						continue;
					}

					list.push_back(AttrFieldDesc{field, sc.api.field_get_name(field), kind, isType});
				}
			}

			return c.attrFieldCache.Insert(klass, std::move(list));
		}

		void WriteAttributeArguments(AdvImpl& c, RtObject* attr, RtClass* klass)
		{
			const std::vector<AttrFieldDesc>& descs = GetAttrFields(c, klass);
			if (descs.empty())
				return;

			const Api& api = c.sc->api;
			Writer& w = *c.w;
			bool open = false;

			SXD_TRY {
				for (const AttrFieldDesc& desc : descs) {
					alignas(16) unsigned char buffer[16] = {};
					api.field_get_value(attr, desc.field, buffer);

					uint64_t raw = 0;
					std::memcpy(&raw, buffer, sizeof(raw));
					if (!raw && (desc.kind == Kind::String || desc.isType))
						continue;

					w.Put(open ? ", " : "(");
					open = true;
					WriteMemberName(w, desc.name);
					w.Lit(" = ");

					if (desc.isType) {
						RtClass* target = api.class_from_system_type
						                      ? api.class_from_system_type(
						                            reinterpret_cast<RtReflectionType*>(static_cast<uintptr_t>(raw)))
						                      : nullptr;
						w.Lit("typeof(");
						if (target)
							WriteClassName(api, w, target, false);
						else
							w.Put('?');
						w.Put(')');
					} else {
						WriteScalar(api, w, desc.kind, raw);
					}
				}
			} SXD_CATCH_ALL {
				// Attribute field read threw: close parens cleanly without aborting the class.
			}

			if (open)
				w.Put(')');
		}

		void WriteAttributes(AdvImpl& c, RtAttrInfo* info, int indent)
		{
			if (!info)
				return;

			const Api& api = c.sc->api;
			Writer& w = *c.w;

			RtArray* attributes = nullptr;
			SXD_TRY {
				attributes = api.custom_attrs_construct ? api.custom_attrs_construct(info) : nullptr;
			} SXD_CATCH_ALL {
				attributes = nullptr;
			}
			if (api.custom_attrs_free)
				api.custom_attrs_free(info);

			if (!attributes || !api.object_get_class)
				return;

			const uint32_t count = ArrayLength(api, attributes);
			for (uint32_t i = 0; i < count; ++i) {
				const auto items = reinterpret_cast<RtObject* const*>(reinterpret_cast<const char*>(attributes) +
				                                                      kArrayVectorOffset);
				RtObject* attr = items[i];
				if (!attr)
					continue;

				RtClass* klass = nullptr;
				SXD_TRY {
					klass = api.object_get_class(attr);
				} SXD_CATCH_ALL {
					klass = nullptr;
				}
				if (!klass)
					continue;

				w.Tabs(indent);
				w.Put('[');
				WriteAttributeName(api, w, klass);
				if (c.opt.AttributeValues && api.field_get_value)
					WriteAttributeArguments(c, attr, klass);
				w.Lit("]\n");
			}
		}

		/************** FIELD ATTRIBUTES BRIDGE **************/

		size_t FindPointerOffset(const RtMethod* method, const void* value, size_t limit)
		{
			const auto* bytes = reinterpret_cast<const uint8_t*>(method);
			for (size_t offset = sizeof(void*); offset + sizeof(void*) <= limit; offset += sizeof(void*)) {
				const void* stored = nullptr;
				std::memcpy(&stored, bytes + offset, sizeof(stored));
				if (stored == value)
					return offset;
			}
			return 0;
		}

		RtAttrInfo* FakeMethodLookup(AdvImpl& c, RtClass* klass, uint32_t token)
		{
			std::memcpy(c.fakeMethod + c.bridgeKlassOffset, &klass, sizeof(klass));
			std::memcpy(c.fakeMethod + c.bridgeTokenOffset, &token, sizeof(token));
			return c.sc->api.custom_attrs_from_method(reinterpret_cast<const RtMethod*>(c.fakeMethod));
		}

		bool InitFieldBridge(AdvImpl& c, const RtAssembly** assemblies, size_t count)
		{
			const Api& api = c.sc->api;
			if (!api.custom_attrs_from_method || !api.method_get_token || !api.image_get_class ||
			    !api.image_get_class_count)
				return false;

			struct Sample
			{
				const RtImage* image = nullptr;
				const RtMethod* method = nullptr;
				RtClass* klass = nullptr;
				RtAttrInfo* info = nullptr;
			};

			Sample with{};
			Sample without{};
			Sample first{};
			size_t budget = 50000;

			auto freeAttr = [&](RtAttrInfo* info) {
				if (api.custom_attrs_free && info)
					api.custom_attrs_free(info);
			};

			bool ok = false;
			SXD_TRY {
				for (size_t a = 0; a < count && !without.method && budget; ++a) {
					const RtImage* image = assemblies[a] ? api.assembly_get_image(assemblies[a]) : nullptr;
					const size_t classCount = image ? api.image_get_class_count(image) : 0;
					if (!image || !classCount)
						continue;

					if (with.method && image == with.image)
						continue;

					bool skipImage = false;
					for (size_t i = 0; i < classCount && !without.method && !skipImage && budget; ++i) {
						RtClass* klass = const_cast<RtClass*>(api.image_get_class(image, i));
						void* iter = nullptr;
						while (const RtMethod* method = klass ? api.class_get_methods(klass, &iter) : nullptr) {
							if (!--budget)
								break;

							uint32_t token = 0;
							if (!IsProbableMethodDef(api, method, token))
								continue;

							RtAttrInfo* info = api.custom_attrs_from_method(method);
							if (!with.method) {
								if (info) {
									with = {image, method, klass, info};
									if (first.method && first.image != image) {
										without = first;
									} else {
										skipImage = true;
									}
									break;
								} else if (!first.method) {
									first = {image, method, klass, info};
								}
							} else if (info != with.info) {
								without = {image, method, klass, info};
								break;
							} else {
								freeAttr(info);
							}
						}
					}
				}

				if (with.method && without.method && with.image != without.image) {
					const size_t tokenOffset = FindTokenOffset(api, without.method);
					if (tokenOffset && FindTokenOffset(api, with.method) == tokenOffset) {
						const size_t klassOffset = FindPointerOffset(without.method, without.klass, tokenOffset);
						if (klassOffset && FindPointerOffset(with.method, with.klass, tokenOffset) == klassOffset) {
							const size_t size = tokenOffset + 12;
							if (size <= sizeof(c.fakeMethod)) {
								std::memcpy(c.fakeMethod, without.method, size);
								c.bridgeKlassOffset = klassOffset;
								c.bridgeTokenOffset = tokenOffset;

								RtAttrInfo* probeWithout =
								    FakeMethodLookup(c, without.klass, api.method_get_token(without.method));
								RtAttrInfo* probeWith =
								    FakeMethodLookup(c, with.klass, api.method_get_token(with.method));

								ok = (probeWithout == without.info && probeWith == with.info);

								if (probeWithout && probeWithout != without.info && probeWithout != with.info)
									freeAttr(probeWithout);
								if (probeWith && probeWith != with.info && probeWith != without.info &&
								    probeWith != probeWithout)
									freeAttr(probeWith);

								if (ok && !c.sc->tokenProbed) {
									c.sc->tokenProbed = true;
									c.sc->tokenOffset = tokenOffset;
								}
							}
						}
					}
				}
			} SXD_CATCH_ALL {
				ok = false;
			}

			freeAttr(with.info);
			if (without.info != with.info)
				freeAttr(without.info);
			return ok;
		}

		RtAttrInfo* FieldAttributeInfo(AdvImpl& c, RtField* field)
		{
			const Api& api = c.sc->api;
			if (api.custom_attrs_from_field)
				return api.custom_attrs_from_field(field);

			constexpr size_t kFieldParentOffset = 2 * sizeof(void*);
			constexpr size_t kFieldTokenOffset = 3 * sizeof(void*) + 4;

			const auto* bytes = reinterpret_cast<const uint8_t*>(field);
			RtClass* parent = nullptr;
			uint32_t token = 0;
			std::memcpy(&parent, bytes + kFieldParentOffset, sizeof(parent));
			std::memcpy(&token, bytes + kFieldTokenOffset, sizeof(token));

			if (parent != c.sc->klass || (token >> 24) != 0x04u)
				return nullptr;

			return FakeMethodLookup(c, parent, token);
		}

		void WriteFieldAttributes(AdvImpl& c, RtField* field, uint32_t flags)
		{
			const Api& api = c.sc->api;
			Writer& w = *c.w;

			if (flags & FieldAttr::NotSerialized)
				w.Lit("\t[NonSerialized]\n");

			if (api.custom_attrs_from_field || c.fieldBridge) {
				WriteAttributes(c, FieldAttributeInfo(c, field), 1);
				return;
			}

			if (!api.field_has_attribute)
				return;

			for (size_t i = 0; i < kFieldProbeCount; ++i) {
				if (c.probeClasses[i] && api.field_has_attribute(field, c.probeClasses[i])) {
					w.Lit("\t[");
					w.Put(kFieldProbes[i].display);
					w.Lit("]\n");
				}
			}
		}

		/************** MEMBERS **************/

		void WriteIndex(Writer& w, size_t index)
		{
			if (index == SIZE_MAX) {
				w.Put('?');
				return;
			}
			w.Lit("0x");
			w.Hex(index);
		}

		void WriteFields(AdvImpl& c)
		{
			SharedContext& sc = *c.sc;
			Writer& w = *c.w;

			w.Lit("\n\t// Fields\n");
			if (c.opt.FieldPatterns) {
				w.Lit("\n\t// FieldPattern: ");
				BeginPattern(c);
				if (sc.classFieldPattern.length > 0 &&
				    static_cast<size_t>(sc.classFieldPattern.offset) + sc.classFieldPattern.length <=
				        sc.patternArena.size()) {
					w.Put(sc.patternArena.data() + sc.classFieldPattern.offset, sc.classFieldPattern.length);
				} else {
					w.Put('{');
					for (size_t i = 0; i < sc.fields.size(); ++i) {
						if (i)
							w.Lit(", ");
						WriteFieldPatternBody(sc, w, sc.fields[i]);
					}
					w.Put('}');
				}
				EndPattern(c);

				if (sc.fields.empty())
					w.Put('\n');
				else
					w.Lit("\n\n");
			} else if (!sc.fields.empty()) {
				w.Put('\n');
			}

			const bool hasPrecomputed = sc.fieldPatterns.size() == sc.fields.size();
			for (size_t i = 0; i < sc.fields.size(); ++i) {
				const FieldEntry& f = sc.fields[i];
				const bool literal = (f.flags & FieldAttr::Literal) != 0u;

				if (c.opt.Attributes)
					WriteFieldAttributes(c, f.field, f.flags);

				w.Put('\t');
				WriteFieldModifiers(w, f.flags, true);
				WriteReadableType(sc, w, f.type);
				w.Put(' ');
				w.Put(f.name);
				if (literal)
					WriteLiteral(c, f.field, f.type, sc.enumKind);

				w.Lit("; // Index: 0x");
				w.Hex(i);

				if (!literal) {
					const size_t offset = sc.api.field_get_offset(f.field);
					if (offset == SIZE_MAX || static_cast<int32_t>(offset) == -1) {
						w.Lit(" Offset: ThreadStatic");
					} else {
						w.Lit(" Offset: 0x");
						w.Hex(offset);
					}
				}

				if (c.opt.FieldPatterns) {
					w.Lit(" Pattern: ");
					BeginPattern(c);
					if (hasPrecomputed) {
						const PatternSpan& sp = sc.fieldPatterns[i];
						w.Put(sc.patternArena.data() + sp.offset, sp.length);
					} else {
						WriteFieldPatternBody(sc, w, f);
					}
					EndPattern(c);
					if (c.opt.LintPatterns && hasPrecomputed && sc.fieldPatterns[i].count > 1)
						WriteCollisionAnnotation(w, sc.fieldPatterns[i].count);
				}
				w.Put('\n');
			}
		}

		void WriteProperties(AdvImpl& c)
		{
			SharedContext& sc = *c.sc;
			Writer& w = *c.w;
			w.Lit("\n\t// Properties\n");

			size_t hint = 0;
			for (RtProperty* prop : sc.properties) {
				const RtMethod* get = sc.api.property_get_get_method(prop);
				const RtMethod* set = sc.api.property_get_set_method(prop);
				const char* name = sc.api.property_get_name(prop);

				const uint32_t getParams = get ? sc.api.method_get_param_count(get) : 0;
				const uint32_t setParams = set ? sc.api.method_get_param_count(set) : 0;

				const RtType* type = nullptr;
				uint32_t flags = 0;
				uint32_t iflags = 0;
				if (get) {
					flags = sc.api.method_get_flags(get, &iflags);
					type = sc.api.method_get_return_type(get);
				} else if (set && setParams) {
					flags = sc.api.method_get_flags(set, &iflags);
					type = sc.api.method_get_param(set, setParams - 1);
				}

				if (!type) {
					w.Lit("\t// unknown property ");
					w.Put(name);
					w.Put('\n');
					continue;
				}

				w.Put('\t');
				WriteMethodModifiers(w, flags, true);
				if (IsByRef(sc.api, type))
					w.Lit("ref ");
				WriteReadableType(sc, w, type);
				w.Put(' ');

				const RtMethod* indexSource = getParams ? get : (setParams > 1 ? set : nullptr);
				if (indexSource) {
					const uint32_t indexCount = indexSource == get ? getParams : setParams - 1;
					w.Lit("this[");
					for (uint32_t i = 0; i < indexCount; ++i) {
						if (i)
							w.Lit(", ");
						WriteReadableType(sc, w, sc.api.method_get_param(indexSource, i));
						w.Put(' ');
						w.Put(sc.api.method_get_param_name(indexSource, i));
					}
					w.Put(']');
				} else {
					w.Put(name);
				}

				w.Lit(" { ");
				if (get)
					w.Lit("get; ");
				if (set)
					w.Lit("set; ");
				w.Lit("} //");

				if (get) {
					w.Lit(" Getter Index: ");
					WriteIndex(w, FindMethodIndex(sc, get, hint));
				}
				if (set) {
					w.Lit(" Setter Index: ");
					WriteIndex(w, FindMethodIndex(sc, set, hint));
				}
				w.Put('\n');
			}
		}

		void WriteEvents(AdvImpl& c)
		{
			SharedContext& sc = *c.sc;
			if (sc.events.empty())
				return;

			Writer& w = *c.w;
			w.Lit("\n\t// Events\n");

			size_t hint = 0;
			for (const EventView* ev : sc.events) {
				if (!ev)
					continue;
				w.Put('\t');
				if (const RtMethod* accessor = ev->add ? ev->add : ev->remove) {
					uint32_t iflags = 0;
					WriteMethodModifiers(w, sc.api.method_get_flags(accessor, &iflags), true);
				}
				w.Lit("event ");
				WriteReadableType(sc, w, ev->type);
				w.Put(' ');
				w.Put(ev->name);
				w.Lit("; //");

				if (ev->add) {
					w.Lit(" Add Index: ");
					WriteIndex(w, FindMethodIndex(sc, ev->add, hint));
				}
				if (ev->remove) {
					w.Lit(" Remove Index: ");
					WriteIndex(w, FindMethodIndex(sc, ev->remove, hint));
				}
				w.Put('\n');
			}
		}

		void WriteMethods(AdvImpl& c)
		{
			SharedContext& sc = *c.sc;
			Writer& w = *c.w;
			w.Lit("\n\t// Methods\n\n");

			const bool hasPrecomputed = sc.methodPatterns.size() == sc.methods.size();
			for (size_t i = 0; i < sc.methods.size(); ++i) {
				const RtMethod* method = sc.methods[i];
				uint32_t iflags = 0;
				const uint32_t flags = sc.api.method_get_flags(method, &iflags);
				const RtType* returnType = sc.api.method_get_return_type(method);
				const char* methodName = sc.api.method_get_name(method);
				const uint32_t paramCount = sc.api.method_get_param_count(method);

				sc.paramTypes.clear();
				sc.paramTypes.reserve(paramCount);
				for (uint32_t p = 0; p < paramCount; ++p)
					sc.paramTypes.push_back(sc.api.method_get_param(method, p));

				if (c.opt.MethodPatterns) {
					w.Put(c.opt.ObfWrapPatterns ? "\t// SignaturePattern (OBF): " : "\t// SignaturePattern: ");
					BeginPattern(c);
					if (hasPrecomputed) {
						const PatternSpan& sp = sc.methodPatterns[i];
						w.Put(sc.patternArena.data() + sp.offset, sp.length);
					} else {
						WriteMethodPatternBody(sc, w, flags, returnType, methodName, sc.paramTypes.data(),
						                       sc.paramTypes.size());
					}
					EndPattern(c);
					if (c.opt.LintPatterns && hasPrecomputed && sc.methodPatterns[i].count > 1)
						WriteCollisionAnnotation(w, sc.methodPatterns[i].count);
					w.Put('\n');
				}

				w.Lit("\t// Index: 0x");
				w.Hex(i);

				if (const uintptr_t pointer = MethodPointer(method)) {
					w.Lit(" Offset: 0x");
					w.Hex(pointer >= sc.api.base ? (pointer - sc.api.base) : 0u);
					w.Lit(" VA: 0x");
					w.Hex(pointer);
				} else {
					w.Lit(" Offset: 0x0 VA: 0x0");
					if (flags & MethodAttr::Abstract)
						w.Lit(" (abstract)");
					else if (sc.api.method_is_generic && sc.api.method_is_generic(method))
						w.Lit(" (generic definition)");
					else
						w.Lit(" (no native code)");
				}

				uint16_t slot = 0;
				if ((flags & MethodAttr::Virtual) && ReadSlot(sc, method, slot)) {
					w.Lit(" Slot: ");
					w.UDec(slot);
				}
				w.Put('\n');

				if (c.opt.Attributes && sc.api.custom_attrs_from_method)
					WriteAttributes(c, sc.api.custom_attrs_from_method(method), 1);

				w.Put('\t');
				WriteMethodModifiers(w, flags, true);

				if (IsByRef(sc.api, returnType))
					w.Lit("ref ");
				WriteReadableType(sc, w, returnType);
				w.Put(' ');
				w.Put(methodName);
				w.Put('(');

				for (uint32_t p = 0; p < paramCount; ++p) {
					if (p)
						w.Lit(", ");

					const RtType* param = sc.paramTypes[p];
					WriteParamPrefix(sc.api, w, param);
					WriteReadableType(sc, w, param);
					w.Put(' ');
					w.Put(sc.api.method_get_param_name(method, p));
					if (c.opt.ParameterDefaults)
						sc.defaults.Write(w, sc.klass, method, p, param);
				}

				w.Lit(") { }\n\n");
			}
		}

		void DumpClassImpl(AdvImpl& c, bool& bodyOpen)
		{
			SharedContext& sc = *c.sc;
			const Api& api = sc.api;
			Writer& w = *c.w;

			w.Lit("\n// Dll : ");
			w.Put(sc.imageName);
			w.Lit("\n// Class Number ");
			w.UDec(sc.classIndex);

			w.Lit("\n// Namespace: ");
			const char* ns = api.class_get_namespace(sc.klass);
			if (ns && *ns)
				w.Put(ns);
			else
				w.Lit("none");

			if (api.class_get_data_size) {
				w.Lit("  ClassDataSize: ");
				w.UDec(sc.dataSize);
			}
			if (api.class_instance_size && !sc.isInterface) {
				w.Lit("  InstanceSize: 0x");
				w.Hex(sc.instanceSize);
			}
			w.Lit("  FieldCount: ");
			w.UDec(sc.fields.size());
			w.Lit("  MethodCount: ");
			w.UDec(sc.methods.size());
			w.Lit("  PropertyCount: ");
			w.UDec(sc.properties.size());
			if (!sc.events.empty()) {
				w.Lit("  EventCount: ");
				w.UDec(sc.events.size());
			}
			if (api.class_get_type_token) {
				w.Lit("  Token: 0x");
				w.Hex(sc.token);
			}
			w.Put('\n');

			if (sc.declaringType) {
				w.Lit("// DeclaringType: ");
				WriteClassName(api, w, sc.declaringType, false);
				w.Put('\n');
			}

			if (sc.flags & TypeAttr::Serializable)
				w.Lit("[Serializable]\n");
			if (sc.isValueType && (sc.flags & TypeAttr::LayoutMask) == TypeAttr::ExplicitLayout)
				w.Lit("[StructLayout(LayoutKind.Explicit)]\n");
			if (c.opt.Attributes && api.custom_attrs_from_class)
				WriteAttributes(c, api.custom_attrs_from_class(sc.klass), 0);

			WriteTypeKeywords(w, sc.flags, sc.isValueType, sc.isEnum);
			w.Put(api.class_get_name(sc.klass));

			if (sc.isEnum) {
				if (sc.enumKind != Kind::I4) {
					if (const char* baseName = PrimitiveName(sc.enumKind)) {
						w.Lit(" : ");
						w.Put(baseName);
					}
				}
			} else {
				const char* separator = " : ";
				if (!sc.isValueType && sc.parent) {
					const RtType* parentType = api.class_get_type(sc.parent);
					if (parentType && TypeKind(parentType) != Kind::Object) {
						w.Put(separator);
						WriteReadableType(sc, w, parentType);
						separator = ", ";
					}
				}

				for (RtClass* itf : sc.interfaces) {
					if (const RtType* itfType = api.class_get_type(itf)) {
						w.Put(separator);
						WriteReadableType(sc, w, itfType);
						separator = ", ";
					}
				}
			}

			w.Lit("\n{");
			bodyOpen = true;

			WriteFields(c);
			WriteProperties(c);
			WriteEvents(c);
			WriteMethods(c);
			w.Lit("}\n");
		}
	}

	namespace Engine
	{
		AdvancedSink::AdvancedSink() : impl_(new Impl()) {}

		AdvancedSink::~AdvancedSink()
		{
			delete impl_;
			impl_ = nullptr;
		}

		void AdvancedSink::Init(SharedContext& sc, Writer& w, const AdvancedOptions& opt,
		                        const RtAssembly** assemblies, size_t assemblyCount)
		{
			impl_->sc = &sc;
			impl_->w = &w;
			impl_->opt = opt;
			impl_->attrFieldCache.Clear();
			impl_->attrFieldCache.Reserve(256);

			const Api& api = sc.api;
			impl_->systemAttribute = FindClass(api, assemblies, assemblyCount, "System", "Attribute");
			impl_->systemType = FindClass(api, assemblies, assemblyCount, "System", "Type");
			impl_->fieldBridge = false;

			if (opt.Attributes) {
				if (!api.custom_attrs_from_field)
					impl_->fieldBridge = InitFieldBridge(*impl_, assemblies, assemblyCount);

				if (!api.custom_attrs_from_field && !impl_->fieldBridge && api.field_has_attribute) {
					for (size_t i = 0; i < kFieldProbeCount; ++i)
						impl_->probeClasses[i] =
						    FindClass(api, assemblies, assemblyCount, kFieldProbes[i].ns, kFieldProbes[i].name);
				}

				const char* fieldAttrMode = api.custom_attrs_from_field
				                                ? "il2cpp_custom_attrs_from_field"
				                            : impl_->fieldBridge
				                                ? "through il2cpp_custom_attrs_from_method (self-check passed)"
				                            : api.field_has_attribute
				                                ? "names only (il2cpp_field_has_attribute probes)"
				                                : "unavailable";
				Log(opt.Log, "[SxDumper] field attributes: %s", fieldAttrMode);
			}
		}

		void AdvancedSink::WriteHeader(const GameInfo& info, const char* moduleName, const RtAssembly** assemblies,
		                               size_t assemblyCount)
		{
			Writer& w = *impl_->w;
			const Api& api = impl_->sc->api;
			auto orUnknown = [](const char* s) { return *s ? s : "unknown"; };

			w.Lit("// ==============================================================================================="
			      "=============\n");
			w.Lit("//  SxIL2CPP Advanced Runtime Dump\n");
			w.Lit("//  Product: ");
			w.Put(orUnknown(info.ProductName));
			w.Lit("    Version: ");
			w.Put(orUnknown(info.Version));
			w.Lit("    Unity: ");
			w.Put(orUnknown(info.UnityVersion));
			w.Lit("\n//  Module: ");
			w.Put(moduleName);
			w.Lit("    Base: 0x");
			w.Hex(api.base);
			w.Lit("\n//\n");
			w.Lit("//  Class Number      index of the class in its image             Sx::Image::Class(number)\n");
			w.Lit("//  FieldPattern      every field pattern, in order               Sx::Class::FieldPattern() / Sx::ClassQuery\n");
			w.Lit("//  Pattern           one field                                   "
			      "Sx::Class::FieldByPattern(\"{...}\")\n");
			w.Lit("//  SignaturePattern  one method                                  "
			      "Sx::Class::MethodByPattern(\"{...}\")\n");
			w.Lit("//  Index             declaration order                           Sx::Class::Field(index) / "
			      "Sx::Class::Method(index)\n");
			w.Lit("//  Offset            fields: offset in the object (static fields: in the static data), methods: "
			      "RVA\n");
			w.Lit("//  VA                absolute address of the method (hook this)\n");
			w.Lit("//  Slot              vtable slot of a virtual method\n");
			w.Lit("//  nullptr           obfuscated (non-ASCII) name or type, ENUM = any enum type\n");
			w.Lit("//  [COLLISION xN]    pattern collides with N members in this class (disambiguate with Query v2)\n");
			w.Lit("// ==============================================================================================="
			      "=============\n\n");

			for (size_t i = 0; i < assemblyCount; ++i) {
				const RtImage* image = assemblies[i] ? api.assembly_get_image(assemblies[i]) : nullptr;
				w.Lit("// Image ");
				w.UDec(i);
				w.Lit(": ");
				w.Put(image ? api.image_get_name(image) : "");
				if (image && api.image_get_class_count) {
					w.Lit(" (Classes: ");
					w.UDec(api.image_get_class_count(image));
					w.Put(')');
				}
				w.Put('\n');
			}
		}

		void AdvancedSink::WriteClass(bool& bodyOpen)
		{
			DumpClassImpl(*impl_, bodyOpen);
		}
	}

	Result Advanced(const char* outputPath, const AdvancedOptions& options)
	{
		using namespace Engine;

		Result result;
		const double start = NowSeconds();
		const char* moduleName =
		    options.ModuleName && *options.ModuleName ? options.ModuleName : SX_GAME_ASSEMBLY_NAME;

		Api api;
		if (!ResolveApi(api, moduleName, result)) {
			Log(options.Log, "[SxDumper] error: %s", result.Error);
			return result;
		}
		Log(options.Log, "[SxDumper] %s at 0x%llx", moduleName, static_cast<unsigned long long>(api.base));

		ThreadScope thread(api);

		RtDomain* domain = api.domain_get();
		if (!domain) {
			Fail(result, options.Log, "IL2CPP isn't initialized yet (il2cpp_domain_get returned null)");
			return result;
		}

		size_t assemblyCount = 0;
		const RtAssembly** assemblies = api.domain_get_assemblies(domain, &assemblyCount);
		if (!assemblies || !assemblyCount) {
			Fail(result, options.Log, "il2cpp_domain_get_assemblies returned no assemblies");
			return result;
		}

		GameInfo info;
		ReadGameInfo(api, assemblies, assemblyCount, info, true);

		if (!BuildOutputPath(outputPath, "dump-advanced", info.Version, options.VersionInFileName, result.Path,
		                     sizeof(result.Path), ".cs")) {
			Fail(result, options.Log, "invalid output path: %s", outputPath ? outputPath : "(null)");
			return result;
		}

		Writer w;
		if (!w.Open(result.Path)) {
			Fail(result, options.Log, "can't create %s", result.Path);
			return result;
		}
		Log(options.Log, "[SxDumper] File Name: %s", result.Path);

		SharedContext sc(api);
		if (options.ParameterDefaults)
			sc.defaults.Init(api, assemblies, assemblyCount);

		AdvancedSink sink;
		sink.Init(sc, w, options, assemblies, assemblyCount);
		sink.WriteHeader(info, moduleName, assemblies, assemblyCount);
		Log(options.Log, "[SxDumper] dumping...");

		uint32_t classId = 0;
		for (size_t i = 0; i < assemblyCount && !w.Failed(); ++i) {
			const RtImage* image = assemblies[i] ? api.assembly_get_image(assemblies[i]) : nullptr;
			if (!image)
				continue;

			const char* imageName = api.image_get_name(image);
			if (options.ImageFilter && *options.ImageFilter &&
			    (!imageName || !std::strstr(imageName, options.ImageFilter)))
				continue;

			++result.Images;
			ForEachClass(api, image, [&](RtClass* klass, size_t number) -> bool {
				if (w.Failed())
					return false;

				if (!options.CompilerGenerated) {
					const char* name = api.class_get_name(klass);
					if (name && name[0] == '<')
						return true;
				}

				bool bodyOpen = false;
				SXD_TRY {
					CollectClassData(sc, klass, classId, number, imageName);
					BuildAndLintPatterns(sc, options.FieldPatterns, options.MethodPatterns,
					                     options.LintPatterns && options.FieldPatterns,
					                     options.LintPatterns && options.MethodPatterns);
					sink.WriteClass(bodyOpen);
					result.PatternCollisions += sc.classPatternCollisions;
					++classId;
					++result.Classes;
				} SXD_CATCH_ALL {
					w.Lit("\n\t// [SxDumper] IL2CPP threw while reading this class, the rest of it was skipped\n");
					if (bodyOpen)
						w.Lit("}\n");
					++result.Skipped;
				}
				return !w.Failed();
			});
		}

		const bool written = w.Close();
		result.Bytes = w.Written();
		result.Seconds = NowSeconds() - start;

		if (!written) {
			Fail(result, options.Log, "writing %s failed (disk full?)", result.Path);
			return result;
		}

		result.Success = true;
		Log(options.Log, "[SxDumper] done! %u classes (%u skipped, %u pattern collisions), %.1f MB, dumping took %f seconds!",
		    result.Classes, result.Skipped, result.PatternCollisions,
		    static_cast<double>(result.Bytes) / (1024.0 * 1024.0), result.Seconds);
		return result;
	}
}
