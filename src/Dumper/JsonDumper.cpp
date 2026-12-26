#include "../../include/SxIL2CPP/Dumper/Dumper.hpp"
#include "DumperEngine.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

namespace Sx::Dumper
{
	namespace Engine
	{
		struct JsonSink::Impl
		{
			SharedContext* sc = nullptr;
			Writer* primary = nullptr;
			Writer* secondary = nullptr;
			bool fieldPatterns = true;
			bool methodPatterns = true;
			bool lintPatterns = true;
			bool compact = false;
			bool parameterDefaults = true;
			bool wroteAnyClass = false;

			// Single-class reusable scratch buffer: guarantees atomic valid JSON emission per class
			// even if IL2CPP throws mid-class, with O(1 class) peak memory (zero DOM!).
			std::vector<char> classBuf;
			Writer cw;

			// Tiny reused scratch buffer for formatted type names / parameter default text
			std::vector<char> tmpBuf;
			Writer tw;

			Impl()
			{
				classBuf.reserve(8192);
				cw.OpenBuffer(&classBuf, 4096);
				tmpBuf.reserve(512);
				tw.OpenBuffer(&tmpBuf, 512);
			}
		};
	}

	namespace
	{
		using namespace Engine;
		using JImpl = Engine::JsonSink::Impl;

		void EmitRaw(JImpl& j, const char* data, size_t len)
		{
			if (j.primary)
				j.primary->Put(data, len);
			if (j.secondary)
				j.secondary->Put(data, len);
		}

		template<size_t N> void EmitLit(JImpl& j, const char (&s)[N])
		{
			EmitRaw(j, s, N - 1);
		}

		bool AnyWriterFailed(const JImpl& j) noexcept
		{
			return (j.primary && j.primary->Failed()) || (j.secondary && j.secondary->Failed());
		}

		// Formats using a lambda into `j.tmpBuf` and writes it as an escaped JSON string into `w`.
		template<typename Fn> void WriteJsonFormatted(JImpl& j, Writer& w, Fn&& fn)
		{
			j.tw.ResetBuffer();
			fn(j.tw);
			j.tw.FlushBuffer();
			w.JsonString(j.tmpBuf.data(), j.tmpBuf.size());
		}

		void WriteJsonLiteralValue(JImpl& j, Writer& w, RtField* field, const RtType* type, uint32_t enumKind)
		{
			if (!type) {
				w.Lit("null");
				return;
			}

			SharedContext& sc = *j.sc;
			const Api& api = sc.api;
			uint32_t kind = TypeKind(type);
			if (kind == Kind::ValueType) {
				if (enumKind) {
					kind = enumKind;
				} else {
					const CachedTypeInfo& info = GetTypeInfo(sc, type);
					if (!info.klass || !info.isEnum) {
						w.Lit("null");
						return;
					}
					kind = EnumBaseKind(api, info.klass);
				}
			}

			if (!CanReadScalarLiteralKind(kind)) {
				w.Lit("null");
				return;
			}

			const uint64_t raw = ReadLiteral(api, field);
			switch (kind) {
			case Kind::Boolean:
				w.Put((raw & 0xFFu) ? "true" : "false");
				return;
			case Kind::Char: {
				const char16_t ch = static_cast<char16_t>(raw & 0xFFFFu);
				w.JsonUtf16String(&ch, 1);
				return;
			}
			case Kind::R4: {
				float val = 0.0f;
				std::memcpy(&val, &raw, sizeof(val));
				w.JsonFloat(static_cast<double>(val), true);
				return;
			}
			case Kind::R8: {
				double val = 0.0;
				std::memcpy(&val, &raw, sizeof(val));
				w.JsonFloat(val, false);
				return;
			}
			case Kind::String: {
				RtString* str = reinterpret_cast<RtString*>(static_cast<uintptr_t>(raw));
				if (!str) {
					w.Lit("null");
					return;
				}
				const char16_t* chars = api.string_chars(str);
				const int32_t rawLen = api.string_length(str);
				if (!chars || rawLen <= 0) {
					w.Lit("\"\"");
					return;
				}
				w.JsonUtf16String(chars, static_cast<size_t>(rawLen));
				return;
			}
			default:
				if (IsSignedKind(kind))
					w.Dec(AsSigned(raw, kind));
				else if (IsIntegerKind(kind))
					w.UDec(AsUnsigned(raw, kind));
				else
					w.Lit("null");
				return;
			}
		}

		void WriteClassIntoBuffer(JImpl& j)
		{
			SharedContext& sc = *j.sc;
			const Api& api = sc.api;
			const bool compact = j.compact;
			Writer& w = j.cw;

			auto nl = [&](const char* indent) {
				if (!compact) {
					w.Put('\n');
					w.Put(indent);
				}
			};
			auto colon = [&]() {
				if (compact)
					w.Put(':');
				else
					w.Lit(": ");
			};

			j.cw.ResetBuffer();
			w.Put('{');

			// id
			nl("      ");
			w.Lit("\"id\"");
			colon();
			w.UDec(sc.id);

			// classIndex
			w.Put(',');
			nl("      ");
			w.Lit("\"classIndex\"");
			colon();
			w.UDec(sc.classIndex);

			// image
			w.Put(',');
			nl("      ");
			w.Lit("\"image\"");
			colon();
			w.JsonString(sc.imageName);

			// namespace
			w.Put(',');
			nl("      ");
			w.Lit("\"namespace\"");
			colon();
			w.JsonString(api.class_get_namespace(sc.klass));

			// name
			w.Put(',');
			nl("      ");
			w.Lit("\"name\"");
			colon();
			w.JsonString(api.class_get_name(sc.klass));

			// fullName
			w.Put(',');
			nl("      ");
			w.Lit("\"fullName\"");
			colon();
			WriteJsonFormatted(j, w, [&](Writer& tw) { WriteQualifiedClassName(api, tw, sc.klass, false); });

			// declaringType
			w.Put(',');
			nl("      ");
			w.Lit("\"declaringType\"");
			colon();
			if (sc.declaringType)
				WriteJsonFormatted(j, w, [&](Writer& tw) { WriteQualifiedClassName(api, tw, sc.declaringType, false); });
			else
				w.Lit("null");

			// parent
			w.Put(',');
			nl("      ");
			w.Lit("\"parent\"");
			colon();
			if (sc.parent)
				WriteJsonFormatted(j, w, [&](Writer& tw) { WriteQualifiedClassName(api, tw, sc.parent, false); });
			else
				w.Lit("null");

			// interfaces
			w.Put(',');
			nl("      ");
			w.Lit("\"interfaces\"");
			colon();
			w.Put('[');
			for (size_t i = 0; i < sc.interfaces.size(); ++i) {
				if (i)
					w.Put(compact ? "," : ", ");
				WriteJsonFormatted(j, w, [&](Writer& tw) { WriteQualifiedClassName(api, tw, sc.interfaces[i], false); });
			}
			w.Put(']');

			// flags / booleans / sizes / token
			w.Put(',');
			nl("      ");
			w.Lit("\"flags\"");
			colon();
			w.UDec(sc.flags);

			w.Put(',');
			nl("      ");
			w.Lit("\"isEnum\"");
			colon();
			w.Put(sc.isEnum ? "true" : "false");

			w.Put(',');
			nl("      ");
			w.Lit("\"isValueType\"");
			colon();
			w.Put(sc.isValueType ? "true" : "false");

			w.Put(',');
			nl("      ");
			w.Lit("\"isInterface\"");
			colon();
			w.Put(sc.isInterface ? "true" : "false");

			w.Put(',');
			nl("      ");
			w.Lit("\"instanceSize\"");
			colon();
			w.UDec(sc.instanceSize);

			w.Put(',');
			nl("      ");
			w.Lit("\"token\"");
			colon();
			w.UDec(sc.token);

			// fieldPattern
			w.Put(',');
			nl("      ");
			w.Lit("\"fieldPattern\"");
			colon();
			if (j.fieldPatterns && sc.classFieldPattern.length > 0 &&
			    static_cast<size_t>(sc.classFieldPattern.offset) + sc.classFieldPattern.length <=
			        sc.patternArena.size()) {
				w.JsonString(sc.patternArena.data() + sc.classFieldPattern.offset, sc.classFieldPattern.length);
			} else if (j.fieldPatterns) {
				w.Lit("\"{}\"");
			} else {
				w.Lit("\"\"");
			}

			// fields[]
			w.Put(',');
			nl("      ");
			w.Lit("\"fields\"");
			colon();
			w.Put('[');
			const bool hasFieldPats = j.fieldPatterns && sc.fieldPatterns.size() == sc.fields.size();
			for (size_t i = 0; i < sc.fields.size(); ++i) {
				if (i)
					w.Put(',');
				nl("        ");
				const FieldEntry& f = sc.fields[i];
				const bool isStatic = (f.flags & FieldAttr::Static) != 0u;
				const bool isLiteral = (f.flags & FieldAttr::Literal) != 0u;

				w.Put('{');
				w.Lit("\"index\"");
				colon();
				w.UDec(i);

				w.Put(compact ? ",\"name\"" : ", \"name\"");
				colon();
				w.JsonString(f.name);

				w.Put(compact ? ",\"type\"" : ", \"type\"");
				colon();
				WriteJsonFormatted(j, w, [&](Writer& tw) { WriteQualifiedReadableType(sc, tw, f.type); });

				w.Put(compact ? ",\"pattern\"" : ", \"pattern\"");
				colon();
				if (hasFieldPats) {
					const PatternSpan& sp = sc.fieldPatterns[i];
					w.JsonString(sc.patternArena.data() + sp.offset, sp.length);
				} else if (j.fieldPatterns) {
					WriteJsonFormatted(j, w, [&](Writer& tw) { WriteFieldPatternBody(sc, tw, f); });
				} else {
					w.Lit("\"\"");
				}

				w.Put(compact ? ",\"offset\"" : ", \"offset\"");
				colon();
				if (isLiteral) {
					w.Put('0');
				} else {
					const size_t offset = api.field_get_offset(f.field);
					if (offset == SIZE_MAX || static_cast<int32_t>(offset) == -1)
						w.Lit("-1");
					else
						w.UDec(offset);
				}

				w.Put(compact ? ",\"flags\"" : ", \"flags\"");
				colon();
				w.UDec(f.flags);

				w.Put(compact ? ",\"isStatic\"" : ", \"isStatic\"");
				colon();
				w.Put(isStatic ? "true" : "false");

				w.Put(compact ? ",\"isLiteral\"" : ", \"isLiteral\"");
				colon();
				w.Put(isLiteral ? "true" : "false");

				w.Put(compact ? ",\"literalValue\"" : ", \"literalValue\"");
				colon();
				if (isLiteral)
					WriteJsonLiteralValue(j, w, f.field, f.type, sc.enumKind);
				else
					w.Lit("null");

				w.Put(compact ? ",\"unique\"" : ", \"unique\"");
				colon();
				const bool unique = (!j.lintPatterns || !hasFieldPats) ? true : (sc.fieldPatterns[i].count <= 1u);
				w.Put(unique ? "true" : "false");

				w.Put('}');
			}
			if (!sc.fields.empty())
				nl("      ");
			w.Put(']');

			// methods[]
			w.Put(',');
			nl("      ");
			w.Lit("\"methods\"");
			colon();
			w.Put('[');
			const bool hasMethodPats = j.methodPatterns && sc.methodPatterns.size() == sc.methods.size();
			for (size_t i = 0; i < sc.methods.size(); ++i) {
				if (i)
					w.Put(',');
				nl("        ");
				const RtMethod* method = sc.methods[i];
				uint32_t iflags = 0;
				const uint32_t flags = api.method_get_flags(method, &iflags);
				const RtType* returnType = api.method_get_return_type(method);
				const char* methodName = api.method_get_name(method);
				const uint32_t paramCount = api.method_get_param_count(method);
				const bool isStatic = (flags & MethodAttr::Static) != 0u;
				const bool isVirtual = (flags & MethodAttr::Virtual) != 0u;

				sc.paramTypes.clear();
				sc.paramTypes.reserve(paramCount);
				for (uint32_t p = 0; p < paramCount; ++p)
					sc.paramTypes.push_back(api.method_get_param(method, p));

				w.Put('{');
				w.Lit("\"index\"");
				colon();
				w.UDec(i);

				w.Put(compact ? ",\"name\"" : ", \"name\"");
				colon();
				w.JsonString(methodName);

				w.Put(compact ? ",\"returnType\"" : ", \"returnType\"");
				colon();
				WriteJsonFormatted(j, w, [&](Writer& tw) { WriteQualifiedReadableType(sc, tw, returnType); });

				w.Put(compact ? ",\"returnByRef\"" : ", \"returnByRef\"");
				colon();
				w.Put(IsByRef(api, returnType) ? "true" : "false");

				w.Put(compact ? ",\"params\"" : ", \"params\"");
				colon();
				w.Put('[');
				for (uint32_t p = 0; p < paramCount; ++p) {
					if (p)
						w.Put(compact ? "," : ", ");
					const RtType* pType = sc.paramTypes[p];
					const char* pName = api.method_get_param_name(method, p);

					w.Put('{');
					w.Lit("\"name\"");
					colon();
					w.JsonString(pName);

					w.Put(compact ? ",\"type\"" : ", \"type\"");
					colon();
					WriteJsonFormatted(j, w, [&](Writer& tw) { WriteQualifiedReadableType(sc, tw, pType); });

					w.Put(compact ? ",\"byRef\"" : ", \"byRef\"");
					colon();
					w.Put(IsByRef(api, pType) ? "true" : "false");

					w.Put(compact ? ",\"defaultValue\"" : ", \"defaultValue\"");
					colon();
					if (j.parameterDefaults) {
						j.tw.ResetBuffer();
						if (sc.defaults.WriteValueOnly(j.tw, sc.klass, method, p, pType)) {
							j.tw.FlushBuffer();
							w.JsonString(j.tmpBuf.data(), j.tmpBuf.size());
						} else {
							w.Lit("null");
						}
					} else {
						w.Lit("null");
					}
					w.Put('}');
				}
				w.Put(']');

				w.Put(compact ? ",\"pattern\"" : ", \"pattern\"");
				colon();
				if (hasMethodPats) {
					const PatternSpan& sp = sc.methodPatterns[i];
					w.JsonString(sc.patternArena.data() + sp.offset, sp.length);
				} else if (j.methodPatterns) {
					WriteJsonFormatted(j, w, [&](Writer& tw) {
						WriteMethodPatternBody(sc, tw, flags, returnType, methodName, sc.paramTypes.data(),
						                       sc.paramTypes.size());
					});
				} else {
					w.Lit("\"\"");
				}

				const uintptr_t pointer = MethodPointer(method);
				const uint64_t va = static_cast<uint64_t>(pointer);
				const uint64_t rva =
				    (pointer && pointer >= api.base) ? static_cast<uint64_t>(pointer - api.base) : 0ull;

				w.Put(compact ? ",\"rva\"" : ", \"rva\"");
				colon();
				w.UDec(rva);

				w.Put(compact ? ",\"va\"" : ", \"va\"");
				colon();
				w.UDec(va);

				w.Put(compact ? ",\"slot\"" : ", \"slot\"");
				colon();
				uint16_t slot = 0;
				if (isVirtual && ReadSlot(sc, method, slot))
					w.UDec(slot);
				else
					w.Lit("null");

				w.Put(compact ? ",\"flags\"" : ", \"flags\"");
				colon();
				w.UDec(flags);

				w.Put(compact ? ",\"isStatic\"" : ", \"isStatic\"");
				colon();
				w.Put(isStatic ? "true" : "false");

				w.Put(compact ? ",\"isVirtual\"" : ", \"isVirtual\"");
				colon();
				w.Put(isVirtual ? "true" : "false");

				w.Put(compact ? ",\"unique\"" : ", \"unique\"");
				colon();
				const bool unique = (!j.lintPatterns || !hasMethodPats) ? true : (sc.methodPatterns[i].count <= 1u);
				w.Put(unique ? "true" : "false");

				w.Put('}');
			}
			if (!sc.methods.empty())
				nl("      ");
			w.Put(']');

			// properties[]
			w.Put(',');
			nl("      ");
			w.Lit("\"properties\"");
			colon();
			w.Put('[');
			size_t propHint = 0;
			for (size_t i = 0; i < sc.properties.size(); ++i) {
				if (i)
					w.Put(',');
				nl("        ");
				RtProperty* prop = sc.properties[i];
				const RtMethod* get = api.property_get_get_method(prop);
				const RtMethod* set = api.property_get_set_method(prop);
				const char* name = api.property_get_name(prop);
				const uint32_t setParams = set ? api.method_get_param_count(set) : 0;

				const RtType* propType = nullptr;
				uint32_t pFlags = 0;
				uint32_t pIFlags = 0;
				if (get) {
					pFlags = api.method_get_flags(get, &pIFlags);
					propType = api.method_get_return_type(get);
				} else if (set && setParams) {
					pFlags = api.method_get_flags(set, &pIFlags);
					propType = api.method_get_param(set, setParams - 1);
				}

				const size_t getterIdx = get ? FindMethodIndex(sc, get, propHint) : SIZE_MAX;
				const size_t setterIdx = set ? FindMethodIndex(sc, set, propHint) : SIZE_MAX;

				w.Put('{');
				w.Lit("\"name\"");
				colon();
				w.JsonString(name);

				w.Put(compact ? ",\"type\"" : ", \"type\"");
				colon();
				if (propType)
					WriteJsonFormatted(j, w, [&](Writer& tw) { WriteQualifiedReadableType(sc, tw, propType); });
				else
					w.Lit("\"UnknownType\"");

				w.Put(compact ? ",\"hasGetter\"" : ", \"hasGetter\"");
				colon();
				w.Put(get ? "true" : "false");

				w.Put(compact ? ",\"hasSetter\"" : ", \"hasSetter\"");
				colon();
				w.Put(set ? "true" : "false");

				w.Put(compact ? ",\"getterIndex\"" : ", \"getterIndex\"");
				colon();
				if (getterIdx != SIZE_MAX)
					w.UDec(getterIdx);
				else
					w.Lit("null");

				w.Put(compact ? ",\"setterIndex\"" : ", \"setterIndex\"");
				colon();
				if (setterIdx != SIZE_MAX)
					w.UDec(setterIdx);
				else
					w.Lit("null");

				w.Put(compact ? ",\"isStatic\"" : ", \"isStatic\"");
				colon();
				w.Put((pFlags & MethodAttr::Static) ? "true" : "false");
				w.Put('}');
			}
			if (!sc.properties.empty())
				nl("      ");
			w.Put(']');

			// events[]
			w.Put(',');
			nl("      ");
			w.Lit("\"events\"");
			colon();
			w.Put('[');
			size_t evHint = 0;
			bool wroteEvent = false;
			for (const EventView* ev : sc.events) {
				if (!ev)
					continue;
				if (wroteEvent)
					w.Put(',');
				wroteEvent = true;
				nl("        ");

				const size_t addIdx = ev->add ? FindMethodIndex(sc, ev->add, evHint) : SIZE_MAX;
				const size_t remIdx = ev->remove ? FindMethodIndex(sc, ev->remove, evHint) : SIZE_MAX;

				w.Put('{');
				w.Lit("\"name\"");
				colon();
				w.JsonString(ev->name);

				w.Put(compact ? ",\"type\"" : ", \"type\"");
				colon();
				WriteJsonFormatted(j, w, [&](Writer& tw) { WriteQualifiedReadableType(sc, tw, ev->type); });

				w.Put(compact ? ",\"addIndex\"" : ", \"addIndex\"");
				colon();
				if (addIdx != SIZE_MAX)
					w.UDec(addIdx);
				else
					w.Lit("null");

				w.Put(compact ? ",\"removeIndex\"" : ", \"removeIndex\"");
				colon();
				if (remIdx != SIZE_MAX)
					w.UDec(remIdx);
				else
					w.Lit("null");

				w.Put('}');
			}
			if (wroteEvent)
				nl("      ");
			w.Put(']');

			nl("    ");
			w.Put('}');
			j.cw.FlushBuffer();
		}

		Result RunJsonOnWriter(Writer& w, const JsonOptions& options, bool hasFilePath, const char* filePath)
		{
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

			if (hasFilePath) {
				if (!BuildOutputPath(filePath, "dump", info.Version, options.VersionInFileName, result.Path,
				                     sizeof(result.Path), ".json")) {
					Fail(result, options.Log, "invalid output path: %s", filePath ? filePath : "(null)");
					return result;
				}
				if (!w.Open(result.Path, Writer::kJsonBufferSize)) {
					Fail(result, options.Log, "can't create %s", result.Path);
					return result;
				}
				Log(options.Log, "[SxDumper] File Name: %s", result.Path);
			}

			SharedContext sc(api);
			if (options.ParameterDefaults)
				sc.defaults.Init(api, assemblies, assemblyCount);

			JsonSink sink;
			sink.Init(sc, &w, nullptr, options.FieldPatterns, options.MethodPatterns, options.LintPatterns,
			          options.Compact, options.ParameterDefaults);
			sink.WriteHeader(info, moduleName, assemblies, assemblyCount);
			Log(options.Log, "[SxDumper] dumping JSON...");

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

					SXD_TRY {
						CollectClassData(sc, klass, classId, number, imageName);
						if (options.FieldPatterns || options.MethodPatterns) {
							BuildAndLintPatterns(sc, options.FieldPatterns, options.MethodPatterns,
							                     options.LintPatterns && options.FieldPatterns,
							                     options.LintPatterns && options.MethodPatterns);
						}
						sink.WriteClass();
						result.PatternCollisions += sc.classPatternCollisions;
						++classId;
						++result.Classes;
					} SXD_CATCH_ALL {
						++result.Skipped;
					}
					return !w.Failed();
				});
			}

			sink.Finish();
			const bool written = w.Close();
			result.Bytes = w.Written();
			result.Seconds = NowSeconds() - start;

			if (!written) {
				Fail(result, options.Log, "writing JSON output failed");
				return result;
			}

			result.Success = true;
			Log(options.Log,
			    "[SxDumper] JSON done! %u classes (%u skipped, %u pattern collisions), %.2f MB in %f seconds!",
			    result.Classes, result.Skipped, result.PatternCollisions,
			    static_cast<double>(result.Bytes) / (1024.0 * 1024.0), result.Seconds);
			return result;
		}
	}

	namespace Engine
	{
		JsonSink::JsonSink() : impl_(new Impl()) {}

		JsonSink::~JsonSink()
		{
			delete impl_;
			impl_ = nullptr;
		}

		void JsonSink::Init(SharedContext& sc, Writer* primary, Writer* secondary, bool fieldPatterns,
		                    bool methodPatterns, bool lintPatterns, bool compact, bool parameterDefaults)
		{
			impl_->sc = &sc;
			impl_->primary = primary;
			impl_->secondary = secondary;
			impl_->fieldPatterns = fieldPatterns;
			impl_->methodPatterns = methodPatterns;
			impl_->lintPatterns = lintPatterns;
			impl_->compact = compact;
			impl_->parameterDefaults = parameterDefaults;
			impl_->wroteAnyClass = false;
		}

		void JsonSink::WriteHeader(const GameInfo& info, const char* moduleName, const RtAssembly** assemblies,
		                           size_t assemblyCount)
		{
			JImpl& j = *impl_;
			const Api& api = j.sc->api;
			const bool compact = j.compact;

			j.cw.ResetBuffer();
			Writer& w = j.cw;

			auto nl = [&](const char* indent) {
				if (!compact) {
					w.Put('\n');
					w.Put(indent);
				}
			};
			auto colon = [&]() {
				if (compact)
					w.Put(':');
				else
					w.Lit(": ");
			};

			w.Put('{');
			nl("  ");
			w.Lit("\"schemaVersion\"");
			colon();
			w.Put('1');

			w.Put(',');
			nl("  ");
			w.Lit("\"meta\"");
			colon();
			w.Put('{');

			nl("    ");
			w.Lit("\"game\"");
			colon();
			w.JsonString(info.ProductName);

			w.Put(',');
			nl("    ");
			w.Lit("\"version\"");
			colon();
			w.JsonString(info.Version);

			w.Put(',');
			nl("    ");
			w.Lit("\"unityVersion\"");
			colon();
			w.JsonString(info.UnityVersion);

			w.Put(',');
			nl("    ");
			w.Lit("\"platform\"");
			colon();
			w.JsonString(PlatformName());

			w.Put(',');
			nl("    ");
			w.Lit("\"arch\"");
			colon();
			w.JsonString(ArchName());

			w.Put(',');
			nl("    ");
			w.Lit("\"moduleName\"");
			colon();
			w.JsonString(moduleName);

			w.Put(',');
			nl("    ");
			w.Lit("\"moduleBase\"");
			colon();
			w.UDec(static_cast<uint64_t>(api.base));

			nl("  ");
			w.Put('}');

			w.Put(',');
			nl("  ");
			w.Lit("\"images\"");
			colon();
			w.Put('[');
			for (size_t i = 0; i < assemblyCount; ++i) {
				if (i)
					w.Put(',');
				nl("    ");
				const RtImage* image = assemblies[i] ? api.assembly_get_image(assemblies[i]) : nullptr;
				const char* imageName = image ? api.image_get_name(image) : "";
				const size_t classCount = (image && api.image_get_class_count) ? api.image_get_class_count(image) : 0;

				w.Put('{');
				w.Lit("\"index\"");
				colon();
				w.UDec(i);

				w.Put(compact ? ",\"name\"" : ", \"name\"");
				colon();
				w.JsonString(imageName);

				w.Put(compact ? ",\"classCount\"" : ", \"classCount\"");
				colon();
				w.UDec(classCount);
				w.Put('}');
			}
			if (assemblyCount > 0)
				nl("  ");
			w.Put(']');

			w.Put(',');
			nl("  ");
			w.Lit("\"classes\"");
			colon();
			w.Put('[');

			j.cw.FlushBuffer();
			EmitRaw(j, j.classBuf.data(), j.classBuf.size());
		}

		void JsonSink::WriteClass()
		{
			JImpl& j = *impl_;
			if (AnyWriterFailed(j))
				return;

			WriteClassIntoBuffer(j);

			if (j.wroteAnyClass)
				EmitLit(j, ",");
			if (!j.compact)
				EmitLit(j, "\n    ");
			EmitRaw(j, j.classBuf.data(), j.classBuf.size());
			j.wroteAnyClass = true;
		}

		void JsonSink::Finish()
		{
			JImpl& j = *impl_;
			if (j.compact) {
				EmitLit(j, "]}");
			} else if (j.wroteAnyClass) {
				EmitLit(j, "\n  ]\n}\n");
			} else {
				EmitLit(j, "]\n}\n");
			}
		}
	}

	Result Json(const char* outputPath, const JsonOptions& options)
	{
		Engine::Writer w;
		return RunJsonOnWriter(w, options, true, outputPath);
	}

	Result StreamJsonToCallback(StreamWriteCallback writeChunk, void* userData, const JsonOptions& options)
	{
		Result result;
		if (!writeChunk) {
			Engine::Fail(result, options.Log, "writeChunk callback is null");
			return result;
		}

		Engine::Writer w;
		if (!w.OpenCallback(writeChunk, userData, Engine::Writer::kStreamBufferSize)) {
			Engine::Fail(result, options.Log, "failed to allocate stream buffer");
			return result;
		}
		return RunJsonOnWriter(w, options, false, nullptr);
	}
}
