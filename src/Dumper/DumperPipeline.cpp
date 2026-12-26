#include "../../include/SxIL2CPP/Dumper/Dumper.hpp"
#include "DumperEngine.hpp"

#include <cstdio>
#include <cstring>

namespace Sx::Dumper
{
	namespace
	{
		using namespace Engine;

		void FailPipeline(PipelineResult& result, LogCallback log, const char* msg)
		{
			std::snprintf(result.Error, sizeof(result.Error), "%s", msg ? msg : "unknown error");
			result.Success = false;
			Log(log, "[SxDumper] pipeline error: %s", result.Error);
		}
	}

	PipelineResult RunPipeline(const PipelineOptions& options)
	{
		using namespace Engine;

		PipelineResult result;
		const double start = NowSeconds();

		const bool hasNormal = options.NormalPath && *options.NormalPath;
		const bool hasAdvanced = options.AdvancedPath && *options.AdvancedPath;
		const bool hasJsonFile = options.JsonPath && *options.JsonPath;
		const bool hasJsonStream = options.JsonStreamCallback != nullptr;
		const bool hasJson = hasJsonFile || hasJsonStream;
		const bool hasCallback = options.CallbackSink != nullptr;

		if (!hasNormal && !hasAdvanced && !hasJson && !hasCallback) {
			FailPipeline(result, options.Log, "no output sinks enabled in PipelineOptions");
			result.Seconds = NowSeconds() - start;
			return result;
		}

		const char* moduleName =
		    options.ModuleName && *options.ModuleName ? options.ModuleName : SX_GAME_ASSEMBLY_NAME;

		Api api;
		Result apiProbe;
		if (!ResolveApi(api, moduleName, apiProbe)) {
			FailPipeline(result, options.Log, apiProbe.Error);
			result.Seconds = NowSeconds() - start;
			return result;
		}
		Log(options.Log, "[SxDumper] pipeline: %s at 0x%llx", moduleName, static_cast<unsigned long long>(api.base));

		ThreadScope thread(api);

		RtDomain* domain = api.domain_get();
		if (!domain) {
			FailPipeline(result, options.Log, "IL2CPP isn't initialized yet (il2cpp_domain_get returned null)");
			result.Seconds = NowSeconds() - start;
			return result;
		}

		size_t assemblyCount = 0;
		const RtAssembly** assemblies = api.domain_get_assemblies(domain, &assemblyCount);
		if (!assemblies || !assemblyCount) {
			FailPipeline(result, options.Log, "il2cpp_domain_get_assemblies returned no assemblies");
			result.Seconds = NowSeconds() - start;
			return result;
		}

		GameInfo info;
		const bool needFullGameInfo = hasAdvanced || hasJson;
		if (needFullGameInfo || options.VersionInFileName)
			ReadGameInfo(api, assemblies, assemblyCount, info, needFullGameInfo);

		// Size file buffers so peak RSS stays Jetsam-safe (~6 MiB even with all 3 file sinks active).
		const int fileSinkCount = (hasNormal ? 1 : 0) + (hasAdvanced ? 1 : 0) + (hasJsonFile ? 1 : 0);
		const size_t perFileBuf = (fileSinkCount >= 2) ? Writer::kJsonBufferSize : Writer::kBufferSize;

		Writer normalWriter;
		Writer advancedWriter;
		Writer jsonFileWriter;
		Writer jsonStreamWriter;

		// 1. Validate and canonicalize all enabled output paths upfront (and reject duplicate paths)
		//    before opening/truncating any target file on disk.
		if (hasNormal) {
			if (!BuildOutputPath(options.NormalPath, "dump", info.Version, options.VersionInFileName,
			                     result.Normal.Path, sizeof(result.Normal.Path), ".cs")) {
				Fail(result.Normal, options.Log, "invalid normal output path: %s", options.NormalPath);
				FailPipeline(result, options.Log, result.Normal.Error);
				result.Seconds = NowSeconds() - start;
				return result;
			}
		}

		if (hasAdvanced) {
			if (!BuildOutputPath(options.AdvancedPath, "dump-advanced", info.Version, options.VersionInFileName,
			                     result.Advanced.Path, sizeof(result.Advanced.Path), ".cs")) {
				Fail(result.Advanced, options.Log, "invalid advanced output path: %s", options.AdvancedPath);
				FailPipeline(result, options.Log, result.Advanced.Error);
				result.Seconds = NowSeconds() - start;
				return result;
			}
		}

		if (hasJsonFile) {
			if (!BuildOutputPath(options.JsonPath, "dump", info.Version, options.VersionInFileName, result.Json.Path,
			                     sizeof(result.Json.Path), ".json")) {
				Fail(result.Json, options.Log, "invalid json output path: %s", options.JsonPath);
				FailPipeline(result, options.Log, result.Json.Error);
				result.Seconds = NowSeconds() - start;
				return result;
			}
		}

		if ((hasNormal && hasAdvanced && std::strcmp(result.Normal.Path, result.Advanced.Path) == 0) ||
		    (hasNormal && hasJsonFile && std::strcmp(result.Normal.Path, result.Json.Path) == 0) ||
		    (hasAdvanced && hasJsonFile && std::strcmp(result.Advanced.Path, result.Json.Path) == 0)) {
			FailPipeline(result, options.Log, "pipeline output file paths must be distinct");
			result.Seconds = NowSeconds() - start;
			return result;
		}

		// 2. Open validated output writers.
		if (hasNormal) {
			if (!normalWriter.Open(result.Normal.Path, perFileBuf)) {
				Fail(result.Normal, options.Log, "can't create %s", result.Normal.Path);
				FailPipeline(result, options.Log, result.Normal.Error);
				result.Seconds = NowSeconds() - start;
				return result;
			}
			Log(options.Log, "[SxDumper] pipeline Normal -> %s", result.Normal.Path);
		}

		if (hasAdvanced) {
			if (!advancedWriter.Open(result.Advanced.Path, perFileBuf)) {
				if (hasNormal) {
					normalWriter.Close();
					std::remove(result.Normal.Path);
				}
				Fail(result.Advanced, options.Log, "can't create %s", result.Advanced.Path);
				FailPipeline(result, options.Log, result.Advanced.Error);
				result.Seconds = NowSeconds() - start;
				return result;
			}
			Log(options.Log, "[SxDumper] pipeline Advanced -> %s", result.Advanced.Path);
		}

		if (hasJsonFile) {
			if (!jsonFileWriter.Open(result.Json.Path, Writer::kJsonBufferSize)) {
				if (hasNormal) {
					normalWriter.Close();
					std::remove(result.Normal.Path);
				}
				if (hasAdvanced) {
					advancedWriter.Close();
					std::remove(result.Advanced.Path);
				}
				Fail(result.Json, options.Log, "can't create %s", result.Json.Path);
				FailPipeline(result, options.Log, result.Json.Error);
				result.Seconds = NowSeconds() - start;
				return result;
			}
			Log(options.Log, "[SxDumper] pipeline JSON -> %s", result.Json.Path);
		}

		if (hasJsonStream) {
			if (!jsonStreamWriter.OpenCallback(options.JsonStreamCallback, options.JsonStreamUserData,
			                                   Writer::kStreamBufferSize)) {
				if (hasNormal) {
					normalWriter.Close();
					std::remove(result.Normal.Path);
				}
				if (hasAdvanced) {
					advancedWriter.Close();
					std::remove(result.Advanced.Path);
				}
				if (hasJsonFile) {
					jsonFileWriter.Close();
					std::remove(result.Json.Path);
				}
				Fail(result.Json, options.Log, "failed to allocate json stream buffer");
				FailPipeline(result, options.Log, result.Json.Error);
				result.Seconds = NowSeconds() - start;
				return result;
			}
		}

		SharedContext sc(api);
		if (options.ParameterDefaults)
			sc.defaults.Init(api, assemblies, assemblyCount);

		AdvancedSink advSink;
		if (hasAdvanced) {
			AdvancedOptions advOpts{};
			advOpts.ModuleName = moduleName;
			advOpts.VersionInFileName = options.VersionInFileName;
			advOpts.ImageFilter = options.ImageFilter;
			advOpts.Attributes = options.Attributes;
			advOpts.AttributeValues = options.AttributeValues;
			advOpts.FieldPatterns = options.FieldPatterns;
			advOpts.MethodPatterns = options.MethodPatterns;
			advOpts.ObfWrapPatterns = options.ObfWrapPatterns;
			advOpts.CompilerGenerated = options.CompilerGenerated;
			advOpts.ParameterDefaults = options.ParameterDefaults;
			advOpts.LintPatterns = options.LintPatterns;
			advOpts.Log = options.Log;
			advSink.Init(sc, advancedWriter, advOpts, assemblies, assemblyCount);
		}

		JsonSink jsonSink;
		if (hasJson) {
			Writer* primaryJson = hasJsonFile ? &jsonFileWriter : &jsonStreamWriter;
			Writer* secondaryJson = (hasJsonFile && hasJsonStream) ? &jsonStreamWriter : nullptr;
			jsonSink.Init(sc, primaryJson, secondaryJson, options.FieldPatterns, options.MethodPatterns,
			              options.LintPatterns, options.CompactJson, options.ParameterDefaults);
		}

		// Emit headers to all enabled sinks before starting the single class pass.
		if (hasNormal)
			WriteNormalHeader(api, normalWriter, assemblies, assemblyCount);
		if (hasAdvanced)
			advSink.WriteHeader(info, moduleName, assemblies, assemblyCount);
		if (hasJson)
			jsonSink.WriteHeader(info, moduleName, assemblies, assemblyCount);

		const bool needCollect = hasAdvanced || hasJson || hasCallback;
		const bool needFieldPatterns = options.FieldPatterns && (hasAdvanced || hasJson || hasCallback);
		const bool needMethodPatterns = (hasAdvanced && options.MethodPatterns) || (hasJson && options.MethodPatterns);
		const bool lintFields = options.LintPatterns && needFieldPatterns;
		const bool lintMethods = options.LintPatterns && needMethodPatterns;

		auto anyFailed = [&]() noexcept -> bool {
			return (hasNormal && normalWriter.Failed()) || (hasAdvanced && advancedWriter.Failed()) ||
			       (hasJsonFile && jsonFileWriter.Failed()) || (hasJsonStream && jsonStreamWriter.Failed());
		};

		Log(options.Log, "[SxDumper] pipeline single-pass dumping...");

		uint32_t classId = 0;
		ClassSummary summary{};

		for (size_t i = 0; i < assemblyCount && !anyFailed(); ++i) {
			const RtImage* image = assemblies[i] ? api.assembly_get_image(assemblies[i]) : nullptr;
			if (!image)
				continue;

			const char* imageName = api.image_get_name(image);
			if (options.ImageFilter && *options.ImageFilter &&
			    (!imageName || !std::strstr(imageName, options.ImageFilter)))
				continue;

			++result.Images;
			ForEachClass(api, image, [&](RtClass* klass, size_t number) -> bool {
				if (anyFailed())
					return false;

				if (!options.CompilerGenerated) {
					const char* name = api.class_get_name(klass);
					if (name && name[0] == '<')
						return true;
				}

				bool classOk = true;
				bool collected = false;
				const uint32_t currentClassId = classId;

				if (needCollect) {
					SXD_TRY {
						CollectClassData(sc, klass, currentClassId, number, imageName);
						if (needFieldPatterns || needMethodPatterns) {
							BuildAndLintPatterns(sc, needFieldPatterns, needMethodPatterns, lintFields, lintMethods);
						}
						collected = true;
					} SXD_CATCH_ALL {
						classOk = false;
					}
				}

				if (hasNormal) {
					bool normalOpen = false;
					SXD_TRY {
						WriteNormalClass(api, normalWriter, klass, imageName, sc.defaults, normalOpen);
						++result.Normal.Classes;
					} SXD_CATCH_ALL {
						normalWriter.Lit(
						    "\n\t// [SxDumper] IL2CPP threw while reading this class, the rest of it was skipped\n");
						if (normalOpen)
							normalWriter.Lit("}\n");
						++result.Normal.Skipped;
						classOk = false;
					}
				}

				if (hasAdvanced && collected) {
					bool advOpen = false;
					SXD_TRY {
						advSink.WriteClass(advOpen);
						++result.Advanced.Classes;
					} SXD_CATCH_ALL {
						advancedWriter.Lit(
						    "\n\t// [SxDumper] IL2CPP threw while reading this class, the rest of it was skipped\n");
						if (advOpen)
							advancedWriter.Lit("}\n");
						++result.Advanced.Skipped;
						classOk = false;
					}
				} else if (hasAdvanced && !collected) {
					++result.Advanced.Skipped;
				}

				if (hasJson && collected) {
					SXD_TRY {
						jsonSink.WriteClass();
						++result.Json.Classes;
					} SXD_CATCH_ALL {
						++result.Json.Skipped;
						classOk = false;
					}
				} else if (hasJson && !collected) {
					++result.Json.Skipped;
				}

				if (hasCallback && collected) {
					SXD_TRY {
						PopulateClassSummary(sc, summary);
						options.CallbackSink(summary, options.CallbackUserData);
						++result.CallbackCount;
					} SXD_CATCH_ALL {
						classOk = false;
					}
				}

				if (collected)
					result.PatternCollisions += sc.classPatternCollisions;

				// Advance classId monotonically whenever a collected class ID may have been
				// emitted to JSON or CallbackSink, even if a sibling sink threw an exception.
				if (collected || classOk)
					++classId;

				if (classOk) {
					++result.Classes;
				} else {
					++result.Skipped;
				}

				return !anyFailed();
			});
		}

		if (hasJson)
			jsonSink.Finish();

		const double elapsed = NowSeconds() - start;
		result.Seconds = elapsed;

		bool allWritten = true;

		if (hasNormal) {
			const bool ok = normalWriter.Close();
			result.Normal.Images = result.Images;
			result.Normal.Bytes = normalWriter.Written();
			result.Normal.Seconds = elapsed;
			result.Normal.Success = ok;
			if (!ok) {
				Fail(result.Normal, options.Log, "writing %s failed (disk full?)", result.Normal.Path);
				allWritten = false;
			}
		}

		if (hasAdvanced) {
			const bool ok = advancedWriter.Close();
			result.Advanced.Images = result.Images;
			result.Advanced.PatternCollisions = result.PatternCollisions;
			result.Advanced.Bytes = advancedWriter.Written();
			result.Advanced.Seconds = elapsed;
			result.Advanced.Success = ok;
			if (!ok) {
				Fail(result.Advanced, options.Log, "writing %s failed (disk full?)", result.Advanced.Path);
				allWritten = false;
			}
		}

		if (hasJson) {
			bool ok = true;
			uint64_t jsonBytes = 0;
			if (hasJsonFile) {
				if (!jsonFileWriter.Close())
					ok = false;
				jsonBytes = jsonFileWriter.Written();
			}
			if (hasJsonStream) {
				if (!jsonStreamWriter.Close())
					ok = false;
				if (!hasJsonFile)
					jsonBytes = jsonStreamWriter.Written();
			}
			result.Json.Images = result.Images;
			result.Json.PatternCollisions = result.PatternCollisions;
			result.Json.Bytes = jsonBytes;
			result.Json.Seconds = elapsed;
			result.Json.Success = ok;
			if (!ok) {
				Fail(result.Json, options.Log, "writing JSON output failed");
				allWritten = false;
			}
		}

		if (!allWritten) {
			FailPipeline(result, options.Log, "one or more pipeline sinks failed while writing");
			return result;
		}

		result.Success = true;
		Log(options.Log,
		    "[SxDumper] pipeline done! %u classes (%u skipped, %u pattern collisions, %u callbacks) in %f seconds!",
		    result.Classes, result.Skipped, result.PatternCollisions, result.CallbackCount, result.Seconds);
		return result;
	}
}
