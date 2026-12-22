#include "../../include/SxIL2CPP/Dumper/Dumper.hpp"
#include "DumperEngine.hpp"

#include <cstdio>
#include <cstring>

namespace Sx::Dumper
{
	namespace
	{
		using namespace Engine;

		void WriteFullType(const Api& api, Writer& w, const RtType* type, int depth = 0)
		{
			if (!type) {
				w.Lit("UnknownType");
				return;
			}
			if (depth > 32) {
				w.Lit("...");
				return;
			}

			const uint32_t kind = TypeKind(type);

			if (kind != Kind::GenericInst) {
				if (const char* primitive = PrimitiveName(kind))
					w.Put(primitive);
				else if (RtClass* klass = api.class_from_type(type))
					w.Put(api.class_get_name(klass));
				else
					w.Lit("UnknownType");
				return;
			}

			const auto* generic = static_cast<const GenericClassView*>(TypeData(type));
			if (!generic) {
				w.Lit("UnknownType");
				return;
			}

			RtClass* klass = generic->cachedClass ? generic->cachedClass : api.class_from_type(type);
			const char* name = klass ? api.class_get_name(klass) : "";
			const size_t rawLen = name ? std::strlen(name) : 0;
			const size_t len = StripGenericArityLen(name, rawLen);

			w.Put(name, len);
			w.Put('<');

			const GenericInstView* inst = generic->classInst;
			if (inst && inst->argv) {
				for (uint32_t i = 0; i < inst->argc; ++i) {
					const RtType* arg = inst->argv[i];
					if (!arg) {
						w.Lit("UnknownType");
					} else {
						const uint32_t argKind = TypeKind(arg);
						if (const char* primitive = PrimitiveName(argKind)) {
							w.Put(primitive);
						} else if (argKind == Kind::GenericInst) {
							WriteFullType(api, w, arg, depth + 1);
						} else if (RtClass* argClass = api.class_from_type(arg)) {
							w.Put(api.class_get_name(argClass));
						} else {
							w.Lit("UnknownType");
						}
					}

					if (i + 1 < inst->argc)
						w.Lit(", ");
				}
			}

			w.Put('>');
		}

		void WriteFloat(Writer& w, double value)
		{
			char number[64];
			const int n = std::snprintf(number, sizeof(number), "%#.6g", value);
			if (n > 0)
				w.Put(number, static_cast<size_t>(n) < sizeof(number) ? static_cast<size_t>(n) : sizeof(number) - 1);
		}

		void WriteConstant(const Api& api, Writer& w, RtField* field, const RtType* type)
		{
			if (!type)
				return;

			const uint32_t kind = TypeKind(type);

			switch (kind) {
			case Kind::String: {
				w.Lit(" = ");
				RtString* str = reinterpret_cast<RtString*>(static_cast<uintptr_t>(ReadLiteral(api, field)));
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

				const size_t len = static_cast<size_t>(rawLen);
				const char quote = Utf8LengthUntilNul(chars, len) == 1 ? '\'' : '"';
				w.Put(quote);
				w.Utf16Raw(chars, len);
				w.Put(quote);
				return;
			}
			case Kind::Boolean:
				w.Lit(" = ");
				w.Put((ReadLiteral(api, field) & 0xFFu) ? "true" : "false");
				return;
			case Kind::I2:
			case Kind::I4:
			case Kind::I8:
				w.Lit(" = ");
				w.Dec(AsSigned(ReadLiteral(api, field), kind));
				return;
			case Kind::U2:
			case Kind::U4:
			case Kind::U8:
				w.Lit(" = ");
				w.UDec(AsUnsigned(ReadLiteral(api, field), kind));
				return;
			case Kind::R4: {
				w.Lit(" = ");
				const uint64_t raw = ReadLiteral(api, field);
				float value = 0.0f;
				std::memcpy(&value, &raw, sizeof(value));
				WriteFloat(w, value);
				return;
			}
			case Kind::R8: {
				w.Lit(" = ");
				const uint64_t raw = ReadLiteral(api, field);
				double value = 0.0;
				std::memcpy(&value, &raw, sizeof(value));
				WriteFloat(w, value);
				return;
			}
			default:
				return;
			}
		}

		void WriteFields(const Api& api, Writer& w, RtClass* klass)
		{
			w.Lit("\n\t// Fields\n");

			const bool isEnum = api.class_is_enum(klass);
			uint32_t enumKind = 0;

			void* iter = nullptr;
			while (RtField* field = api.class_get_fields(klass, &iter)) {
				w.Put('\t');

				const uint32_t attrs = static_cast<uint32_t>(api.field_get_flags(field));
				WriteFieldModifiers(w, attrs, true);

				const RtType* type = api.field_get_type(field);
				WriteFullType(api, w, type);
				w.Put(' ');
				w.Put(api.field_get_name(field));

				if (attrs & FieldAttr::Literal) {
					if (isEnum) {
						if (!enumKind)
							enumKind = EnumBaseKind(api, klass);

						const uint64_t raw = ReadLiteral(api, field);
						w.Lit(" = ");
						if (IsSignedKind(enumKind))
							w.Dec(AsSigned(raw, enumKind));
						else
							w.UDec(AsUnsigned(raw, enumKind));
					} else {
						WriteConstant(api, w, field, type);
					}
				}

				w.Lit("; // 0x");
				w.Hex(api.field_get_offset(field));
				w.Put('\n');
			}
		}

		void WriteProperties(const Api& api, Writer& w, RtClass* klass)
		{
			w.Lit("\n\t// Properties\n");

			void* iter = nullptr;
			while (const RtProperty* constProp = api.class_get_properties(klass, &iter)) {
				RtProperty* prop = const_cast<RtProperty*>(constProp);
				const RtMethod* get = api.property_get_get_method(prop);
				const RtMethod* set = api.property_get_set_method(prop);
				const char* name = api.property_get_name(prop);

				w.Put('\t');

				const RtType* propType = nullptr;
				uint32_t iflags = 0;
				if (get) {
					WriteMethodModifiers(w, api.method_get_flags(get, &iflags), true);
					propType = api.method_get_return_type(get);
				} else if (set) {
					WriteMethodModifiers(w, api.method_get_flags(set, &iflags), true);
					const uint32_t setParams = api.method_get_param_count(set);
					if (setParams > 0)
						propType = api.method_get_param(set, setParams - 1);
				}

				RtClass* propClass = propType ? api.class_from_type(propType) : nullptr;
				if (propClass) {
					WriteFullType(api, w, api.class_get_type(propClass));
					w.Put(' ');
					w.Put(name);
					w.Lit(" { ");
					if (get)
						w.Lit("get; ");
					if (set)
						w.Lit("set; ");
					w.Lit("}\n");
				} else if (name) {
					w.Lit("// unknown property ");
					w.Put(name);
					w.Put('\n');
				} else {
					w.Lit("// unknown property\n");
				}
			}
		}

		void WriteMethods(const Api& api, Writer& w, RtClass* klass, ParamDefaults& defaults)
		{
			w.Lit("\n\t// Methods\n\n");

			void* iter = nullptr;
			while (const RtMethod* method = api.class_get_methods(klass, &iter)) {
				if (const uintptr_t pointer = MethodPointer(method)) {
					w.Lit("\t// RVA: 0x");
					w.Hex(pointer - api.base);
					w.Lit(" VA: 0x");
					w.Hex(pointer);
				} else {
					w.Lit("\t// RVA: 0x VA: 0x0");
				}
				w.Lit("\n\t");

				uint32_t iflags = 0;
				WriteMethodModifiers(w, api.method_get_flags(method, &iflags), true);

				const RtType* returnType = api.method_get_return_type(method);
				if (IsByRef(api, returnType))
					w.Lit("ref ");
				WriteFullType(api, w, returnType);
				w.Put(' ');
				w.Put(api.method_get_name(method));
				w.Put('(');

				const uint32_t paramCount = api.method_get_param_count(method);
				for (uint32_t i = 0; i < paramCount; ++i) {
					if (i)
						w.Lit(", ");

					const RtType* param = api.method_get_param(method, i);
					WriteParamPrefix(api, w, param);
					WriteFullType(api, w, param);
					w.Put(' ');
					w.Put(api.method_get_param_name(method, i));
					defaults.Write(w, klass, method, i, param);
				}

				w.Lit(") { }\n\n");
			}
		}

		void WriteClass(const Api& api, Writer& w, RtClass* klass, const char* imageName, ParamDefaults& defaults,
		                bool& bodyOpen)
		{
			w.Lit("\n// Dll : ");
			w.Put(imageName);
			w.Lit("\n// Namespace: ");
			w.Put(api.class_get_namespace(klass));
			w.Put('\n');

			const uint32_t flags = static_cast<uint32_t>(api.class_get_flags(klass));
			if (flags & TypeAttr::Serializable)
				w.Lit("[Serializable]\n");

			const bool isValueType = api.class_is_valuetype(klass);
			const bool isEnum = api.class_is_enum(klass);
			WriteTypeKeywords(w, flags, isValueType, isEnum);
			WriteFullType(api, w, api.class_get_type(klass));

			const char* separator = " : ";
			RtClass* parent = api.class_get_parent(klass);
			if (!isValueType && !isEnum && parent) {
				const RtType* parentType = api.class_get_type(parent);
				if (parentType && TypeKind(parentType) != Kind::Object) {
					w.Put(separator);
					WriteFullType(api, w, parentType);
					separator = ", ";
				}
			}

			void* iter = nullptr;
			while (RtClass* itf = api.class_get_interfaces(klass, &iter)) {
				if (const RtType* itfType = api.class_get_type(itf)) {
					w.Put(separator);
					WriteFullType(api, w, itfType);
					separator = ", ";
				}
			}

			w.Lit("\n{");
			bodyOpen = true;

			WriteFields(api, w, klass);
			WriteProperties(api, w, klass);
			WriteMethods(api, w, klass, defaults);
			w.Lit("}\n");
		}
	}

	namespace Engine
	{
		void WriteNormalHeader(const Api& api, Writer& w, const RtAssembly** assemblies, size_t assemblyCount)
		{
			for (size_t i = 0; i < assemblyCount; ++i) {
				const RtImage* image = assemblies[i] ? api.assembly_get_image(assemblies[i]) : nullptr;
				w.Lit("// Image ");
				w.UDec(i);
				w.Lit(": ");
				w.Put(image ? api.image_get_name(image) : "");
				w.Put('\n');
			}
		}

		void WriteNormalClass(const Api& api, Writer& w, RtClass* klass, const char* imageName,
		                      ParamDefaults& defaults, bool& bodyOpen)
		{
			WriteClass(api, w, klass, imageName, defaults, bodyOpen);
		}
	}

	Result Normal(const char* outputPath, const NormalOptions& options)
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
		if (options.VersionInFileName)
			ReadGameInfo(api, assemblies, assemblyCount, info, false);

		if (!BuildOutputPath(outputPath, "dump", info.Version, options.VersionInFileName, result.Path,
		                     sizeof(result.Path))) {
			Fail(result, options.Log, "invalid output path: %s", outputPath ? outputPath : "(null)");
			return result;
		}

		Writer w;
		if (!w.Open(result.Path)) {
			Fail(result, options.Log, "can't create %s", result.Path);
			return result;
		}

		ParamDefaults defaults;
		if (options.ParameterDefaults)
			defaults.Init(api, assemblies, assemblyCount);

		Log(options.Log, "[SxDumper] File Name: %s", result.Path);
		Log(options.Log, api.image_get_class ? "[SxDumper] Version greater than 2018.3, dumping..."
		                                     : "[SxDumper] Version less than 2018.3, dumping through reflection...");

		WriteNormalHeader(api, w, assemblies, assemblyCount);

		for (size_t i = 0; i < assemblyCount && !w.Failed(); ++i) {
			const RtImage* image = assemblies[i] ? api.assembly_get_image(assemblies[i]) : nullptr;
			if (!image)
				continue;

			const char* imageName = api.image_get_name(image);
			if (options.ImageFilter && *options.ImageFilter &&
			    (!imageName || !std::strstr(imageName, options.ImageFilter)))
				continue;

			++result.Images;
			ForEachClass(api, image, [&](RtClass* klass, size_t) -> bool {
				if (w.Failed())
					return false;

				bool bodyOpen = false;
				try {
					WriteClass(api, w, klass, imageName, defaults, bodyOpen);
					++result.Classes;
				} catch (...) {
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
		Log(options.Log, "[SxDumper] done! %u classes (%u skipped), %.1f MB, dumping took %f seconds!", result.Classes,
		    result.Skipped, static_cast<double>(result.Bytes) / (1024.0 * 1024.0), result.Seconds);
		return result;
	}
}
