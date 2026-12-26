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
			if (const char* primitive = PrimitiveName(kind)) {
				w.Put(primitive);
				return;
			}

			switch (kind) {
			case Kind::SzArray:
				WriteFullType(api, w, static_cast<const RtType*>(TypeData(type)), depth + 1);
				w.Lit("[]");
				return;
			case Kind::Array: {
				const auto* array = static_cast<const ArrayTypeView*>(TypeData(type));
				if (!array) {
					w.Lit("UnknownType[]");
					return;
				}
				WriteFullType(api, w, array->elementType, depth + 1);
				w.Put('[');
				for (uint8_t r = 1; r < array->rank; ++r)
					w.Put(',');
				w.Put(']');
				return;
			}
			case Kind::Ptr: {
				const auto* elem = static_cast<const RtType*>(TypeData(type));
				if (elem) {
					WriteFullType(api, w, elem, depth + 1);
					w.Put('*');
				} else {
					w.Lit("Void*");
				}
				return;
			}
			case Kind::Var:
			case Kind::MVar: {
				RtClass* gpClass = GetTypeClassNoInflate(api, type);
				const char* gpName = gpClass ? api.class_get_name(gpClass) : nullptr;
				if (gpName && *gpName)
					w.Put(gpName);
				else
					w.Put('T');
				return;
			}
			case Kind::GenericInst: {
				const auto* generic = static_cast<const GenericClassView*>(TypeData(type));
				if (!generic) {
					w.Lit("UnknownType");
					return;
				}

				RtClass* klass = GetTypeClassNoInflate(api, type);
				const char* name = klass ? api.class_get_name(klass) : "";
				const size_t rawLen = name ? std::strlen(name) : 0;
				const size_t len = StripGenericArityLen(name, rawLen);

				if (len > 0)
					w.Put(name, len);
				else
					w.Lit("UnknownType");
				w.Put('<');

				const GenericInstView* inst = generic->classInst;
				if (inst && inst->argv) {
					for (uint32_t i = 0; i < inst->argc; ++i) {
						if (i)
							w.Lit(", ");
						WriteFullType(api, w, inst->argv[i], depth + 1);
					}
				}

				w.Put('>');
				return;
			}
			default: {
				if (RtClass* klass = GetTypeClassNoInflate(api, type)) {
					const char* cname = api.class_get_name(klass);
					if (cname && *cname)
						w.Put(cname);
					else
						w.Lit("UnknownType");
				} else {
					w.Lit("UnknownType");
				}
				return;
			}
			}
		}

		void WriteConstant(const Api& api, Writer& w, RtField* field, const RtType* type)
		{
			if (!type)
				return;

			const uint32_t kind = TypeKind(type);
			if (!CanReadScalarLiteralKind(kind))
				return;

			w.Lit(" = ");
			WriteScalar(api, w, kind, ReadLiteral(api, field));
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

						if (CanReadScalarLiteralKind(enumKind)) {
							const uint64_t raw = ReadLiteral(api, field);
							w.Lit(" = ");
							if (IsSignedKind(enumKind))
								w.Dec(AsSigned(raw, enumKind));
							else
								w.UDec(AsUnsigned(raw, enumKind));
						}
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

				if (propType) {
					if (IsByRef(api, propType))
						w.Lit("ref ");
					WriteFullType(api, w, propType);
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
					w.Hex(pointer >= api.base ? (pointer - api.base) : 0u);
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
				SXD_TRY {
					WriteClass(api, w, klass, imageName, defaults, bodyOpen);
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
		Log(options.Log, "[SxDumper] done! %u classes (%u skipped), %.1f MB, dumping took %f seconds!", result.Classes,
		    result.Skipped, static_cast<double>(result.Bytes) / (1024.0 * 1024.0), result.Seconds);
		return result;
	}
}
