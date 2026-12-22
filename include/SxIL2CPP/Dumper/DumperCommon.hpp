#pragma once

#include <cstddef>
#include <cstdint>

/*
 * SxIL2CPP_v2 runtime dumpers: public types shared by Normal, Advanced, JSON, and Pipeline dumpers.
 *
 * The dumpers are standalone and independent from the rest of SxIL2CPP_v2:
 *   - they work with or without Sx::Init() and never touch Core/, API/, or System/ wrappers
 *   - they resolve their own il2cpp_* exports directly from the loaded IL2CPP module
 *   - all output streams through fixed flat buffers (zero DOM in memory, iOS Jetsam-safe)
 *
 * Include "Dumper/Dumper.hpp" (or top-level dumper.h / include.h) and call
 * Sx::Dumper::Normal(...), Advanced(...), Json(...), StreamJsonToCallback(...), or RunPipeline(...).
 */

namespace Sx::Dumper
{
	// Optional log sink. Receives one finished line at a time, without a trailing newline.
	// Example: options.Log = [](const char* line) { std::printf("%s\n", line); };
	using LogCallback = void (*)(const char* line);

	// Zero-allocation streaming chunk callback (e.g. for DevBridge HTTP transfer without disk I/O).
	using StreamWriteCallback = void (*)(const char* data, size_t len, void* userData);

	// Lightweight, zero-allocation summary of a single class passed to CallbackSink during RunPipeline.
	// All pointer fields remain valid for the duration of the callback invocation.
	struct ClassSummary
	{
		uint32_t Id = 0;               // 0-based sequential class index within the dump
		uint32_t ClassIndex = 0;       // index of the class within its image
		const char* Image = nullptr;   // image/assembly name (e.g. "Assembly-CSharp.dll")
		const char* Namespace = nullptr;
		const char* Name = nullptr;
		const char* FullName = nullptr;      // "Namespace.Outer.Inner" or "Outer.Inner"
		const char* DeclaringType = nullptr; // nullptr if top-level
		const char* Parent = nullptr;        // qualified parent class name, nullptr if none
		uint32_t Flags = 0;
		uint32_t Token = 0;
		uint32_t InstanceSize = 0;
		uint32_t FieldCount = 0;
		uint32_t MethodCount = 0;
		uint32_t PropertyCount = 0;
		uint32_t EventCount = 0;
		uint32_t PatternCollisions = 0; // colliding field/method patterns inside this class
		bool IsEnum = false;
		bool IsValueType = false;
		bool IsInterface = false;
		const char* FieldPattern = nullptr; // class-wide field pattern "{...}" (empty if disabled)
	};

	// Zero-allocation per-class callback sink usable by DevBridge or custom analyzers.
	using ClassSummaryCallback = void (*)(const ClassSummary& cls, void* userData);

	struct Result
	{
		bool Success = false;
		uint32_t Images = 0;            // images (assemblies) whose classes were written
		uint32_t Classes = 0;           // classes written
		uint32_t Skipped = 0;           // classes cut short because IL2CPP threw while reading them
		uint32_t PatternCollisions = 0; // field/method patterns that collide within their class
		uint64_t Bytes = 0;             // size of the written file / stream
		double Seconds = 0.0;           // wall time of the whole dump
		char Path[520] = {};            // absolute path of the written file (UTF-8, empty for callback stream)
		char Error[256] = {};           // why it failed (empty on success)

		explicit operator bool() const noexcept
		{
			return Success;
		}
	};

	struct PipelineResult
	{
		bool Success = false;
		uint32_t Images = 0;            // images (assemblies) walked
		uint32_t Classes = 0;           // classes processed
		uint32_t Skipped = 0;           // classes cut short because IL2CPP threw while reading them
		uint32_t PatternCollisions = 0; // total colliding field/method patterns across all classes
		uint32_t CallbackCount = 0;     // classes delivered to CallbackSink
		double Seconds = 0.0;           // wall time of the single-pass pipeline
		Result Normal{};                // populated when NormalPath was set
		Result Advanced{};              // populated when AdvancedPath was set
		Result Json{};                  // populated when JsonPath or JsonStreamCallback was set
		char Error[256] = {};           // why the pipeline failed (empty on success)

		explicit operator bool() const noexcept
		{
			return Success;
		}
	};
}
