#pragma once

#include "../../../config.h"
#include "DumperCommon.hpp"

/*
 * SxIL2CPP_v2 standalone runtime dumpers
 *
 *   Sx::Dumper::Normal(path, options)                classic runtime dump.cs format
 *   Sx::Dumper::Advanced(path, options)              patterns, collision lint, indexes, attributes, slots, events
 *   Sx::Dumper::Json(path, options)                  streamed flat JSON schema v1 (zero DOM, iOS Jetsam-safe)
 *   Sx::Dumper::StreamJsonToCallback(cb, ud, opts)   streamed JSON directly to memory/HTTP callback (no disk I/O)
 *   Sx::Dumper::RunPipeline(options)                 single-pass multi-sink pipeline (Normal + Advanced + JSON + Callback)
 *
 * All dumpers are completely independent from Sx::Init() and from Core/ / API/ / System/ wrappers.
 * They resolve il2cpp_* exports directly from the IL2CPP module, stream through fixed flat buffers,
 * hold zero global mutable state, and are safe to call concurrently from any thread.
 */

namespace Sx::Dumper
{
	struct NormalOptions
	{
		const char* ModuleName = SX_GAME_ASSEMBLY_NAME; // IL2CPP module name (nullptr/empty = platform default)
		bool VersionInFileName = true;                  // dump-<Application.version>.cs
		const char* ImageFilter = nullptr; // only dump images whose name contains this ("Assembly-CSharp"), nullptr = all
		bool ParameterDefaults = true;     // Extract(String value = "None", Int32 amount)
		LogCallback Log = nullptr;         // progress / error lines
	};

	struct AdvancedOptions
	{
		const char* ModuleName = SX_GAME_ASSEMBLY_NAME; // IL2CPP module name (nullptr/empty = platform default)
		bool VersionInFileName = true;                  // dump-advanced-<Application.version>.cs
		const char* ImageFilter = nullptr; // only dump images whose name contains this ("Assembly-CSharp"), nullptr = all

		bool Attributes = true;        // [Attribute] lines on classes, fields and methods (constructs them in the game)
		bool AttributeValues = true;   // instance fields of every attribute: [Tooltip(tooltip = "Speed")]
		bool FieldPatterns = true;     // "Pattern: {...}" at the end of every field line
		bool MethodPatterns = true;    // "// SignaturePattern: {...}" above every method
		bool ObfWrapPatterns = false;  // write every pattern as OBF(R"({...})")
		bool CompilerGenerated = true; // also dump compiler-generated classes (<>c, <Start>d__12, ...)
		bool ParameterDefaults = true; // Extract(String value = "None", Int32 amount): read through reflection
		bool LintPatterns = true;      // detect per-class colliding patterns and annotate "// [COLLISION xN]"

		LogCallback Log = nullptr; // progress / error lines
	};

	struct JsonOptions
	{
		const char* ModuleName = SX_GAME_ASSEMBLY_NAME; // IL2CPP module name (nullptr/empty = platform default)
		bool VersionInFileName = true;                  // dump-<Application.version>.json
		const char* ImageFilter = nullptr; // only dump images whose name contains this ("Assembly-CSharp"), nullptr = all

		bool FieldPatterns = true;     // include class fieldPattern and per-field pattern
		bool MethodPatterns = true;    // include per-method signature pattern
		bool CompilerGenerated = true; // also dump compiler-generated classes (<>c, <Start>d__12, ...)
		bool ParameterDefaults = true; // read parameter default values via reflection
		bool LintPatterns = true;      // mark colliding patterns ("unique": false) & tally PatternCollisions
		bool Compact = false;          // true = minified single-line JSON, false = readable indented JSON

		LogCallback Log = nullptr; // progress / error lines
	};

	struct PipelineOptions
	{
		const char* ModuleName = SX_GAME_ASSEMBLY_NAME; // IL2CPP module name (nullptr/empty = platform default)
		bool VersionInFileName = true;                  // append Application.version when path is a directory
		const char* ImageFilter = nullptr; // only dump images whose name contains this ("Assembly-CSharp"), nullptr = all

		// Enabled output sinks (enable any combination of 1..5 simultaneously in a single pass!)
		const char* NormalPath = nullptr;             // directory or file path for Normal dump.cs (nullptr = disabled)
		const char* AdvancedPath = nullptr;           // directory or file path for Advanced dump-advanced.cs (nullptr = disabled)
		const char* JsonPath = nullptr;               // directory or file path for Streamed dump.json (nullptr = disabled)
		ClassSummaryCallback CallbackSink = nullptr;  // zero-alloc per-class summary callback (nullptr = disabled)
		void* CallbackUserData = nullptr;
		StreamWriteCallback JsonStreamCallback = nullptr; // optional chunked JSON stream callback (nullptr = disabled)
		void* JsonStreamUserData = nullptr;

		// Shared feature toggles
		bool Attributes = true;        // Advanced: [Attribute] lines
		bool AttributeValues = true;   // Advanced: attribute field values
		bool FieldPatterns = true;     // Advanced / JSON / CallbackSink: field patterns
		bool MethodPatterns = true;    // Advanced / JSON: method signature patterns
		bool ObfWrapPatterns = false;  // Advanced: wrap patterns as OBF(R"({...})")
		bool CompilerGenerated = true; // include compiler-generated classes (<>c, ...)
		bool ParameterDefaults = true; // read parameter defaults via reflection
		bool LintPatterns = true;      // Pattern Collision & Fragility Linter
		bool CompactJson = false;      // JSON: minified output

		LogCallback Log = nullptr; // progress / error lines
	};

	// outputPath: a folder ("./", "C:/dumps/") or a full file path ("C:/dumps/game.cs" / ".json")
	Result Normal(const char* outputPath = "./", const NormalOptions& options = {});
	Result Advanced(const char* outputPath = "./", const AdvancedOptions& options = {});
	Result Json(const char* outputPath = "./", const JsonOptions& options = {});

	// Streams dump.json directly into `writeChunk` without touching disk (for DevBridge HTTP streaming).
	Result StreamJsonToCallback(StreamWriteCallback writeChunk, void* userData, const JsonOptions& options = {});

	// Single-pass multi-sink pipeline: walks loaded assemblies & classes ONCE and feeds all enabled sinks.
	PipelineResult RunPipeline(const PipelineOptions& options);
}
