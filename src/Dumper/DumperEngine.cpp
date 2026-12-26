#include "DumperEngine.hpp"

#if SX_PLATFORM_WINDOWS
	#ifndef WIN32_LEAN_AND_MEAN
		#define WIN32_LEAN_AND_MEAN
	#endif
	#ifndef NOMINMAX
		#define NOMINMAX
	#endif
	#include <windows.h>
#else
	#include <cstdlib>
	#include <dlfcn.h>
	#include <limits.h>
	#include <sys/stat.h>
	#include <unistd.h>
	#if SX_PLATFORM_IOS
		#include <mach/mach.h>
		#include <mach-o/dyld.h>
		#include <mach-o/loader.h>
		#include <mach-o/nlist.h>
		#ifndef LC_DYLD_EXPORTS_TRIE
			#define LC_DYLD_EXPORTS_TRIE (0x33u | LC_REQ_DYLD)
		#endif
	#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
		#include <elf.h>
		#include <errno.h>
		#include <fcntl.h>
		#include <link.h>
		#include <sys/syscall.h>
		#include <sys/uio.h>
	#endif
#endif

#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>

#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L &&                                                    \
    (!defined(__APPLE__) ||                                                                                            \
     (defined(__IPHONE_OS_VERSION_MIN_REQUIRED) && __IPHONE_OS_VERSION_MIN_REQUIRED >= 160300) ||                      \
     (defined(__MAC_OS_X_VERSION_MIN_REQUIRED) && __MAC_OS_X_VERSION_MIN_REQUIRED >= 130300))
	#define SXD_HAS_FLOAT_TO_CHARS 1
#else
	#define SXD_HAS_FLOAT_TO_CHARS 0
#endif

namespace Sx::Dumper::Engine
{
	namespace
	{
		// Standalone kernel-validated non-signaling memory read (zero dependency on SxIL2CPP_Core).
		bool SafeReadDumper(const void* addr, void* out, size_t size) noexcept
		{
			if (!addr || !out)
				return false;
			if (size == 0)
				return true;
#if SX_PLATFORM_WINDOWS
			SIZE_T bytesRead = 0;
			return ::ReadProcessMemory(::GetCurrentProcess(), addr, out, size, &bytesRead) != 0 && bytesRead == size;
#elif SX_PLATFORM_IOS
			vm_size_t outSize = 0;
			const kern_return_t kr = vm_read_overwrite(
			    mach_task_self(),
			    static_cast<vm_address_t>(reinterpret_cast<uintptr_t>(addr)),
			    static_cast<vm_size_t>(size),
			    static_cast<vm_address_t>(reinterpret_cast<uintptr_t>(out)),
			    &outSize);
			return kr == KERN_SUCCESS && static_cast<size_t>(outSize) == size;
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
	#if defined(SYS_process_vm_readv) || defined(__NR_process_vm_readv)
			static std::atomic<bool> s_pvmrUnsupported{false};
			if (!s_pvmrUnsupported.load(std::memory_order_relaxed)) {
				struct iovec localIov{};
				localIov.iov_base = out;
				localIov.iov_len = size;
				struct iovec remoteIov{};
				remoteIov.iov_base = const_cast<void*>(addr);
				remoteIov.iov_len = size;
		#if defined(SYS_process_vm_readv)
				const long nr = SYS_process_vm_readv;
		#else
				const long nr = __NR_process_vm_readv;
		#endif
				ssize_t n = -1;
				do {
					n = syscall(nr, getpid(), &localIov, 1UL, &remoteIov, 1UL, 0UL);
				} while (n < 0 && errno == EINTR);
				if (n == static_cast<ssize_t>(size))
					return true;
				if (n < 0 && (errno == ENOSYS || errno == EPERM))
					s_pvmrUnsupported.store(true, std::memory_order_relaxed);
				else
					return false;
			}
	#endif
			struct ThreadPipeCache
			{
				int fds[2] = {-1, -1};
				~ThreadPipeCache() noexcept
				{
					Close();
				}
				void Close() noexcept
				{
					if (fds[0] >= 0) {
						close(fds[0]);
						fds[0] = -1;
					}
					if (fds[1] >= 0) {
						close(fds[1]);
						fds[1] = -1;
					}
				}
				bool EnsureOpen() noexcept
				{
					if (fds[0] >= 0 && fds[1] >= 0)
						return true;
					Close();
					if (pipe(fds) != 0)
						return false;
					fcntl(fds[0], F_SETFD, FD_CLOEXEC);
					fcntl(fds[1], F_SETFD, FD_CLOEXEC);
					const int rFlags = fcntl(fds[0], F_GETFL, 0);
					if (rFlags >= 0)
						fcntl(fds[0], F_SETFL, rFlags | O_NONBLOCK);
					const int wFlags = fcntl(fds[1], F_GETFL, 0);
					if (wFlags >= 0)
						fcntl(fds[1], F_SETFL, wFlags | O_NONBLOCK);
					return true;
				}
			};
			thread_local ThreadPipeCache tlPipe;
			if (!tlPipe.EnsureOpen())
				return false;

			size_t done = 0;
			while (done < size) {
				const size_t chunk = (size - done > 4096u) ? 4096u : (size - done);
				ssize_t w = -1;
				do {
					w = write(tlPipe.fds[1], static_cast<const char*>(addr) + done, chunk);
				} while (w < 0 && errno == EINTR);
				if (w <= 0) {
					if (errno != EFAULT)
						tlPipe.Close();
					return false;
				}
				const size_t toRead = static_cast<size_t>(w);
				size_t got = 0;
				while (got < toRead) {
					ssize_t r = -1;
					do {
						r = read(tlPipe.fds[0], static_cast<char*>(out) + done + got, toRead - got);
					} while (r < 0 && errno == EINTR);
					if (r <= 0) {
						tlPipe.Close();
						return false;
					}
					got += static_cast<size_t>(r);
				}
				if (toRead != chunk)
					return false;
				done += chunk;
			}
			return true;
#else
			std::memcpy(out, addr, size);
			return true;
#endif
		}

#if SX_PLATFORM_WINDOWS
		// Kernel-validated PE export table scan for renamed exports (e.g. "<random>_wasting_your_life").
		const char* FindExportContaining(HMODULE module, const char* needle) noexcept
		{
			if (!module || !needle || !*needle)
				return nullptr;

			const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(module);
			const auto* base = reinterpret_cast<const uint8_t*>(module);

			IMAGE_DOS_HEADER dos{};
			if (!SafeReadDumper(base, &dos, sizeof(dos)))
				return nullptr;
			if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 0x10000000L)
				return nullptr;
			if (static_cast<uintptr_t>(dos.e_lfanew) > (std::numeric_limits<uintptr_t>::max)() - baseAddr - 256u)
				return nullptr;

			const uint8_t* ntBase = base + static_cast<uintptr_t>(dos.e_lfanew);
			DWORD signature = 0;
			IMAGE_FILE_HEADER fileHdr{};
			if (!SafeReadDumper(ntBase, &signature, sizeof(signature)) || signature != IMAGE_NT_SIGNATURE)
				return nullptr;
			if (!SafeReadDumper(ntBase + sizeof(DWORD), &fileHdr, sizeof(fileHdr)))
				return nullptr;

			const uint8_t* optBase = ntBase + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER);
			WORD optMagic = 0;
			if (!SafeReadDumper(optBase, &optMagic, sizeof(optMagic)))
				return nullptr;

			uint32_t imageSize = 0;
			IMAGE_DATA_DIRECTORY dir{};
			if (optMagic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
				const size_t minOpt = offsetof(IMAGE_OPTIONAL_HEADER64, DataDirectory) +
				                      (IMAGE_DIRECTORY_ENTRY_EXPORT + 1u) * sizeof(IMAGE_DATA_DIRECTORY);
				if (fileHdr.SizeOfOptionalHeader < minOpt)
					return nullptr;
				IMAGE_OPTIONAL_HEADER64 opt64{};
				if (!SafeReadDumper(optBase, &opt64, minOpt))
					return nullptr;
				if (opt64.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT)
					return nullptr;
				imageSize = opt64.SizeOfImage;
				dir = opt64.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
			} else if (optMagic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
				const size_t minOpt = offsetof(IMAGE_OPTIONAL_HEADER32, DataDirectory) +
				                      (IMAGE_DIRECTORY_ENTRY_EXPORT + 1u) * sizeof(IMAGE_DATA_DIRECTORY);
				if (fileHdr.SizeOfOptionalHeader < minOpt)
					return nullptr;
				IMAGE_OPTIONAL_HEADER32 opt32{};
				if (!SafeReadDumper(optBase, &opt32, minOpt))
					return nullptr;
				if (opt32.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT)
					return nullptr;
				imageSize = opt32.SizeOfImage;
				dir = opt32.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
			} else {
				return nullptr;
			}

			if (!imageSize || static_cast<size_t>(imageSize) > (std::numeric_limits<uintptr_t>::max)() - baseAddr)
				return nullptr;
			if (!dir.VirtualAddress || dir.Size < sizeof(IMAGE_EXPORT_DIRECTORY))
				return nullptr;
			if (dir.VirtualAddress >= imageSize || dir.Size > imageSize - dir.VirtualAddress)
				return nullptr;

			IMAGE_EXPORT_DIRECTORY exports{};
			if (!SafeReadDumper(base + dir.VirtualAddress, &exports, sizeof(exports)))
				return nullptr;
			if (!exports.AddressOfNames || !exports.NumberOfNames || exports.NumberOfNames > (1u << 20))
				return nullptr;

			const uint64_t namesBytes = uint64_t(exports.NumberOfNames) * sizeof(DWORD);
			if (exports.AddressOfNames >= imageSize || namesBytes > uint64_t(imageSize - exports.AddressOfNames))
				return nullptr;

			constexpr DWORD kBatch = 256;
			DWORD rvaBatch[kBatch]{};
			char nameBuf[512]{};

			for (DWORD baseIdx = 0; baseIdx < exports.NumberOfNames; baseIdx += kBatch) {
				const DWORD count =
				    (exports.NumberOfNames - baseIdx > kBatch) ? kBatch : (exports.NumberOfNames - baseIdx);
				if (!SafeReadDumper(base + exports.AddressOfNames + size_t(baseIdx) * sizeof(DWORD), rvaBatch,
				                    size_t(count) * sizeof(DWORD))) {
					break;
				}
				for (DWORD j = 0; j < count; ++j) {
					const DWORD nameRva = rvaBatch[j];
					if (!nameRva || nameRva >= imageSize)
						continue;
					const size_t maxAvail = size_t(imageSize - nameRva);
					const size_t probeLen = maxAvail < sizeof(nameBuf) ? maxAvail : sizeof(nameBuf);
					if (SafeReadDumper(base + nameRva, nameBuf, probeLen)) {
						if (!std::memchr(nameBuf, '\0', probeLen))
							continue;
					} else {
						bool gotNul = false;
						for (size_t k = 0; k < probeLen; ++k) {
							if (!SafeReadDumper(base + nameRva + k, &nameBuf[k], 1))
								break;
							if (nameBuf[k] == '\0') {
								gotNul = true;
								break;
							}
						}
						if (!gotNul)
							continue;
					}
					if (std::strstr(nameBuf, needle))
						return reinterpret_cast<const char*>(base + nameRva);
				}
			}
			return nullptr;
		}

		bool ToWide(const char* utf8, wchar_t* out, int outCount)
		{
			if (!utf8 || !out || outCount <= 0)
				return false;
			return MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, outCount) > 0;
		}
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID || SX_PLATFORM_IOS
		bool EqualsInsensitiveStr(const char* a, size_t aLen, const char* b, size_t bLen) noexcept
		{
			if (aLen != bLen)
				return false;
			for (size_t i = 0; i < aLen; ++i) {
				unsigned char ca = static_cast<unsigned char>(a[i]);
				unsigned char cb = static_cast<unsigned char>(b[i]);
				if (ca >= 'A' && ca <= 'Z')
					ca = static_cast<unsigned char>(ca + ('a' - 'A'));
				if (cb >= 'A' && cb <= 'Z')
					cb = static_cast<unsigned char>(cb + ('a' - 'A'));
				if (ca != cb)
					return false;
			}
			return true;
		}

		// Requires exact path match, path-separator suffix match (when query has '/'),
		// or exact basename match after the final '/' (works with Android split-APK paths).
		bool MatchesModulePath(const char* loadedPath, const char* query) noexcept
		{
			if (!loadedPath || !*loadedPath || !query || !*query)
				return false;
			const size_t loadedLen = std::strlen(loadedPath);
			const size_t queryLen = std::strlen(query);
			if (EqualsInsensitiveStr(loadedPath, loadedLen, query, queryLen))
				return true;

			if (std::strchr(query, '/') || std::strchr(query, '\\')) {
				if (queryLen < loadedLen) {
					const size_t off = loadedLen - queryLen;
					const char prev = loadedPath[off - 1];
					if (prev == '/' || prev == '\\')
						return EqualsInsensitiveStr(loadedPath + off, queryLen, query, queryLen);
				}
				return false;
			}

			const char* slash = std::strrchr(loadedPath, '/');
			const char* bslash = std::strrchr(loadedPath, '\\');
			const char* sep = (bslash && (!slash || bslash > slash)) ? bslash : slash;
			const char* base = sep ? (sep + 1) : loadedPath;
			return EqualsInsensitiveStr(base, std::strlen(base), query, queryLen);
		}
#endif

#if SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
		struct ElfModuleMatch
		{
			const char* needle = nullptr;
			uintptr_t base = 0;
			const ElfW(Phdr)* phdr = nullptr;
			ElfW(Half) phnum = 0;
			char path[1024] = {};
			bool found = false;
		};

		int MatchElfModule(struct dl_phdr_info* info, size_t, void* data)
		{
			auto* match = static_cast<ElfModuleMatch*>(data);
			if (!info || !info->dlpi_name || !*info->dlpi_name)
				return 0;
			if (!MatchesModulePath(info->dlpi_name, match->needle))
				return 0;

			match->base = static_cast<uintptr_t>(info->dlpi_addr);
			match->phdr = info->dlpi_phdr;
			match->phnum = info->dlpi_phnum;
			std::snprintf(match->path, sizeof(match->path), "%s", info->dlpi_name);
			match->found = true;
			return 1;
		}

		void* FindElfExport(const ElfModuleMatch& mod, const char* query, bool exactMatch) noexcept
		{
			if (!mod.found || !mod.phdr || !mod.phnum || !query || !*query)
				return nullptr;

			struct LoadSpan
			{
				uintptr_t start = 0;
				size_t size = 0;
			};
			LoadSpan loads[32]{};
			size_t loadCount = 0;

			uintptr_t dynVa = 0;
			size_t dynBytes = 0;
			bool dynWritable = false;

			const ElfW(Half) maxPh = mod.phnum < 128 ? mod.phnum : 128;
			for (ElfW(Half) i = 0; i < maxPh; ++i) {
				ElfW(Phdr) ph{};
				if (!SafeReadDumper(mod.phdr + i, &ph, sizeof(ph)))
					break;
				if (ph.p_type == PT_LOAD && ph.p_memsz > 0u) {
					if (uint64_t(ph.p_vaddr) > uint64_t((std::numeric_limits<uintptr_t>::max)() - mod.base))
						continue;
					const uintptr_t segStart = mod.base + static_cast<uintptr_t>(ph.p_vaddr);
					if (uint64_t(ph.p_memsz) > uint64_t((std::numeric_limits<uintptr_t>::max)() - segStart))
						continue;
					if (loadCount < 32)
						loads[loadCount++] = LoadSpan{segStart, static_cast<size_t>(ph.p_memsz)};
				} else if (ph.p_type == PT_DYNAMIC && ph.p_memsz >= sizeof(ElfW(Dyn))) {
					if (uint64_t(ph.p_vaddr) <= uint64_t((std::numeric_limits<uintptr_t>::max)() - mod.base)) {
						dynVa = mod.base + static_cast<uintptr_t>(ph.p_vaddr);
						dynBytes = static_cast<size_t>(ph.p_memsz);
						dynWritable = (ph.p_flags & PF_W) != 0;
					}
				}
			}
			if (!dynVa || !loadCount)
				return nullptr;

			auto isMappedRange = [&](uintptr_t va, size_t len) noexcept -> bool {
				if (!va || !len)
					return false;
				for (size_t i = 0; i < loadCount; ++i) {
					if (va >= loads[i].start) {
						const size_t rel = va - loads[i].start;
						if (rel < loads[i].size && len <= loads[i].size - rel)
							return true;
					}
				}
				return false;
			};

			auto toPtr = [&](ElfW(Addr) val) noexcept -> uintptr_t {
				if (!val)
					return 0;
				const uintptr_t raw = static_cast<uintptr_t>(val);
				if (dynWritable && isMappedRange(raw, 1))
					return raw;
				if (uint64_t(val) <= uint64_t((std::numeric_limits<uintptr_t>::max)() - mod.base)) {
					const uintptr_t reloc = mod.base + raw;
					if (isMappedRange(reloc, 1))
						return reloc;
				}
				if (isMappedRange(raw, 1))
					return raw;
				return 0;
			};

			uintptr_t symtabVa = 0;
			uintptr_t strtabVa = 0;
			size_t strsz = 0;
			uintptr_t hashVa = 0;
			uintptr_t gnuHashVa = 0;

			const size_t maxDyn = (dynBytes / sizeof(ElfW(Dyn))) < 4096u ? (dynBytes / sizeof(ElfW(Dyn))) : 4096u;
			for (size_t i = 0; i < maxDyn; ++i) {
				const uintptr_t entryVa = dynVa + i * sizeof(ElfW(Dyn));
				if (!isMappedRange(entryVa, sizeof(ElfW(Dyn))))
					break;
				ElfW(Dyn) d{};
				if (!SafeReadDumper(reinterpret_cast<const void*>(entryVa), &d, sizeof(d)))
					break;
				if (d.d_tag == DT_NULL)
					break;
				switch (d.d_tag) {
				case DT_SYMTAB:
					symtabVa = toPtr(d.d_un.d_ptr);
					break;
				case DT_STRTAB:
					strtabVa = toPtr(d.d_un.d_ptr);
					break;
				case DT_STRSZ:
					strsz = static_cast<size_t>(d.d_un.d_val);
					break;
				case DT_HASH:
					hashVa = toPtr(d.d_un.d_ptr);
					break;
				case DT_GNU_HASH:
					gnuHashVa = toPtr(d.d_un.d_ptr);
					break;
				default:
					break;
				}
			}
			if (!symtabVa || !strtabVa)
				return nullptr;

			size_t symCount = 0;
			if (hashVa && isMappedRange(hashVa, 2 * sizeof(uint32_t))) {
				uint32_t sysvHdr[2]{};
				if (SafeReadDumper(reinterpret_cast<const void*>(hashVa), sysvHdr, sizeof(sysvHdr)))
					symCount = sysvHdr[1]; // nchain
			} else if (gnuHashVa && isMappedRange(gnuHashVa, 4 * sizeof(uint32_t))) {
				uint32_t ghdr[4]{};
				if (SafeReadDumper(reinterpret_cast<const void*>(gnuHashVa), ghdr, sizeof(ghdr))) {
					const uint32_t nbuckets = ghdr[0];
					const uint32_t symoffset = ghdr[1];
					const uint32_t bloomSize = ghdr[2];
					if (nbuckets > 0u && nbuckets <= (1u << 20) && bloomSize <= (1u << 20)) {
						const uint64_t bloomBytes = uint64_t(bloomSize) * sizeof(ElfW(Addr));
						const uint64_t bucketBytes = uint64_t(nbuckets) * sizeof(uint32_t);
						if (bloomBytes + 16u <= uint64_t((std::numeric_limits<uintptr_t>::max)() - gnuHashVa)) {
							const uintptr_t bucketsVa = gnuHashVa + 16u + static_cast<uintptr_t>(bloomBytes);
							if (bucketBytes <= uint64_t((std::numeric_limits<uintptr_t>::max)() - bucketsVa) &&
							    isMappedRange(bucketsVa, static_cast<size_t>(bucketBytes))) {
								const uintptr_t chainsVa = bucketsVa + static_cast<uintptr_t>(bucketBytes);
								uint32_t maxSym = 0;
								bool foundAny = false;
								uint32_t bBatch[256]{};
								for (uint32_t b = 0; b < nbuckets; b += 256u) {
									const uint32_t n = (nbuckets - b > 256u) ? 256u : (nbuckets - b);
									if (!SafeReadDumper(
									        reinterpret_cast<const void*>(bucketsVa + size_t(b) * sizeof(uint32_t)),
									        bBatch, size_t(n) * sizeof(uint32_t))) {
										foundAny = false;
										break;
									}
									for (uint32_t k = 0; k < n; ++k) {
										if (bBatch[k] >= symoffset && (!foundAny || bBatch[k] > maxSym)) {
											maxSym = bBatch[k];
											foundAny = true;
										}
									}
								}
								if (foundAny) {
									uint32_t idx = maxSym;
									constexpr uint32_t kMaxChainWalk = 1u << 20;
									uint32_t walked = 0;
									bool chainOk = true;
									while (walked < kMaxChainWalk) {
										const uint64_t cOff = uint64_t(idx - symoffset) * sizeof(uint32_t);
										if (cOff > uint64_t((std::numeric_limits<uintptr_t>::max)() - chainsVa)) {
											chainOk = false;
											break;
										}
										const uintptr_t cVa = chainsVa + static_cast<uintptr_t>(cOff);
										uint32_t cWord = 0;
										if (!isMappedRange(cVa, sizeof(uint32_t)) ||
										    !SafeReadDumper(reinterpret_cast<const void*>(cVa), &cWord, sizeof(cWord))) {
											chainOk = false;
											break;
										}
										if ((cWord & 1u) != 0u)
											break;
										++idx;
										++walked;
									}
									if (chainOk)
										symCount = size_t(idx) + 1;
								}
							}
						}
					}
				}
			}

			if (symCount > (1u << 22))
				symCount = (1u << 22);

			char nameBuf[512]{};
			for (size_t i = 0; i < symCount; ++i) {
				const uint64_t symOff = uint64_t(i) * sizeof(ElfW(Sym));
				if (symOff > uint64_t((std::numeric_limits<uintptr_t>::max)() - symtabVa))
					break;
				const uintptr_t symEntryVa = symtabVa + static_cast<uintptr_t>(symOff);
				if (!isMappedRange(symEntryVa, sizeof(ElfW(Sym))))
					break;
				ElfW(Sym) sym{};
				if (!SafeReadDumper(reinterpret_cast<const void*>(symEntryVa), &sym, sizeof(sym)))
					break;
				if (sym.st_value == 0 || sym.st_shndx == SHN_UNDEF || sym.st_name == 0)
					continue;
				if (strsz > 0 && sym.st_name >= strsz)
					continue;
				if (uint64_t(sym.st_name) > uint64_t((std::numeric_limits<uintptr_t>::max)() - strtabVa))
					continue;

				const uintptr_t nameVa = strtabVa + static_cast<uintptr_t>(sym.st_name);
				const size_t maxRem = strsz > 0 ? (strsz - sym.st_name) : sizeof(nameBuf);
				const size_t probeLen = maxRem < sizeof(nameBuf) ? maxRem : sizeof(nameBuf);
				if (!probeLen)
					continue;

				if (isMappedRange(nameVa, probeLen) &&
				    SafeReadDumper(reinterpret_cast<const void*>(nameVa), nameBuf, probeLen)) {
					if (!std::memchr(nameBuf, '\0', probeLen))
						continue;
				} else {
					bool gotNul = false;
					for (size_t k = 0; k < probeLen; ++k) {
						if (!isMappedRange(nameVa + k, 1) ||
						    !SafeReadDumper(reinterpret_cast<const void*>(nameVa + k), &nameBuf[k], 1)) {
							break;
						}
						if (nameBuf[k] == '\0') {
							gotNul = true;
							break;
						}
					}
					if (!gotNul)
						continue;
				}

				const bool matched =
				    exactMatch ? (std::strcmp(nameBuf, query) == 0) : (std::strstr(nameBuf, query) != nullptr);
				if (matched)
					return reinterpret_cast<void*>(mod.base + static_cast<uintptr_t>(sym.st_value));
			}
			return nullptr;
		}
#elif SX_PLATFORM_IOS
		struct MachOModuleMatch
		{
			const struct mach_header* header = nullptr;
			intptr_t slide = 0;
			const char* path = nullptr;
		};

		struct MachOViews
		{
			uintptr_t base = 0;
			uintptr_t slide = 0;
			const struct segment_command_64* linkeditSeg = nullptr;
			const struct symtab_command* symtabCmd = nullptr;
			uint32_t exportsOff = 0;
			uint32_t exportsSize = 0;
		};

		bool ParseMachOViews(uintptr_t base, MachOViews& out) noexcept
		{
			out = MachOViews{};
			if (!base)
				return false;
			struct mach_header_64 hdrVal{};
			if (!SafeReadDumper(reinterpret_cast<const void*>(base), &hdrVal, sizeof(hdrVal)))
				return false;
			if (hdrVal.magic != MH_MAGIC_64)
				return false;
			if (hdrVal.sizeofcmds == 0u || hdrVal.sizeofcmds > (16u << 20))
				return false;
			if (hdrVal.sizeofcmds > (std::numeric_limits<uintptr_t>::max)() - base - sizeof(hdrVal))
				return false;

			const auto* hdr = reinterpret_cast<const struct mach_header_64*>(base);
			const uint8_t* cmdsStart = reinterpret_cast<const uint8_t*>(hdr + 1);
			uint8_t tailProbe = 0;
			if (!SafeReadDumper(cmdsStart + hdrVal.sizeofcmds - 1u, &tailProbe, 1u))
				return false;

			const uint8_t* cmdsEnd = cmdsStart + hdrVal.sizeofcmds;
			const uint8_t* cmdPtr = cmdsStart;
			const struct segment_command_64* textSeg = nullptr;

			for (uint32_t i = 0; i < hdrVal.ncmds; ++i) {
				if (static_cast<size_t>(cmdsEnd - cmdPtr) < sizeof(struct load_command))
					return false;
				const auto* lc = reinterpret_cast<const struct load_command*>(cmdPtr);
				if (lc->cmdsize < sizeof(struct load_command) || lc->cmdsize > static_cast<size_t>(cmdsEnd - cmdPtr))
					return false;

				if (lc->cmd == LC_SEGMENT_64 && lc->cmdsize >= sizeof(struct segment_command_64)) {
					const auto* seg = reinterpret_cast<const struct segment_command_64*>(cmdPtr);
					if (std::strncmp(seg->segname, "__LINKEDIT", 16) == 0)
						out.linkeditSeg = seg;
					else if (std::strncmp(seg->segname, "__TEXT", 16) == 0)
						textSeg = seg;
				} else if (lc->cmd == LC_DYLD_EXPORTS_TRIE && lc->cmdsize >= sizeof(struct linkedit_data_command)) {
					const auto* ldc = reinterpret_cast<const struct linkedit_data_command*>(cmdPtr);
					if (ldc->datasize > 0u) {
						out.exportsOff = ldc->dataoff;
						out.exportsSize = ldc->datasize;
					}
				} else if ((lc->cmd == LC_DYLD_INFO || lc->cmd == LC_DYLD_INFO_ONLY) &&
				           lc->cmdsize >= sizeof(struct dyld_info_command)) {
					const auto* dic = reinterpret_cast<const struct dyld_info_command*>(cmdPtr);
					if (out.exportsSize == 0u && dic->export_size > 0u) {
						out.exportsOff = dic->export_off;
						out.exportsSize = dic->export_size;
					}
				} else if (lc->cmd == LC_SYMTAB && lc->cmdsize >= sizeof(struct symtab_command)) {
					out.symtabCmd = reinterpret_cast<const struct symtab_command*>(cmdPtr);
				}
				cmdPtr += lc->cmdsize;
			}

			if (!textSeg || !out.linkeditSeg)
				return false;

			out.base = base;
			out.slide = base - static_cast<uintptr_t>(textSeg->vmaddr);
			return true;
		}

		const uint8_t* ResolveMachOLinkedit(const MachOViews& v, uint64_t fileOff, uint64_t byteSize) noexcept
		{
			if (!v.linkeditSeg || byteSize == 0u || fileOff < v.linkeditSeg->fileoff)
				return nullptr;
			const uint64_t relOff = fileOff - v.linkeditSeg->fileoff;
			const uint64_t limit = v.linkeditSeg->filesize > 0u ? v.linkeditSeg->filesize : v.linkeditSeg->vmsize;
			if (relOff > limit || byteSize > limit - relOff)
				return nullptr;
			const uintptr_t vm = static_cast<uintptr_t>(v.linkeditSeg->vmaddr) + v.slide;
			if (relOff > uint64_t((std::numeric_limits<uintptr_t>::max)() - vm))
				return nullptr;
			const uintptr_t startVa = vm + static_cast<uintptr_t>(relOff);
			if (byteSize > uint64_t((std::numeric_limits<uintptr_t>::max)() - startVa))
				return nullptr;
			uint8_t headByte = 0;
			uint8_t tailByte = 0;
			if (!SafeReadDumper(reinterpret_cast<const void*>(startVa), &headByte, 1u) ||
			    !SafeReadDumper(reinterpret_cast<const void*>(startVa + static_cast<uintptr_t>(byteSize) - 1u),
			                    &tailByte, 1u)) {
				return nullptr;
			}
			return reinterpret_cast<const uint8_t*>(startVa);
		}

		bool ReadUleb128(const uint8_t*& p, const uint8_t* end, uint64_t& out) noexcept
		{
			uint64_t res = 0;
			unsigned shift = 0;
			while (p < end) {
				const uint8_t byte = *p++;
				if (shift >= 64u || (shift == 63u && (byte & 0x7Eu) != 0u))
					return false;
				res |= static_cast<uint64_t>(byte & 0x7Fu) << shift;
				if ((byte & 0x80u) == 0u) {
					out = res;
					return true;
				}
				shift += 7u;
			}
			return false;
		}

		void* DecodeExportTerminal(uintptr_t base, const uint8_t* termStart, const uint8_t* termEnd) noexcept
		{
			const uint8_t* p = termStart;
			uint64_t flags = 0;
			if (!ReadUleb128(p, termEnd, flags))
				return nullptr;
			if ((flags & 0x18u) != 0u) // REEXPORT (0x08) or STUB_AND_RESOLVER (0x10)
				return nullptr;
			uint64_t symOff = 0;
			if (!ReadUleb128(p, termEnd, symOff))
				return nullptr;
			const uint64_t kind = flags & 0x03u;
			if (kind == 0x00u)
				return SignPacCodePtr(reinterpret_cast<void*>(base + static_cast<uintptr_t>(symOff)));
			if (kind == 0x02u)
				return SignPacCodePtr(reinterpret_cast<void*>(static_cast<uintptr_t>(symOff)));
			return nullptr;
		}

		void* WalkMachOTrieExact(uintptr_t base, const uint8_t* trieStart, size_t trieSize, const char* target,
		                         size_t targetLen) noexcept
		{
			const uint8_t* trieEnd = trieStart + trieSize;
			const uint8_t* node = trieStart;
			size_t matched = 0;

			for (unsigned step = 0; step < 256u; ++step) {
				if (node < trieStart || node >= trieEnd)
					return nullptr;
				const uint8_t* p = node;
				uint64_t termSize = 0;
				if (!ReadUleb128(p, trieEnd, termSize) || termSize > static_cast<size_t>(trieEnd - p))
					return nullptr;
				const uint8_t* termStart = p;
				const uint8_t* termEnd = p + static_cast<size_t>(termSize);
				if (matched == targetLen)
					return termSize ? DecodeExportTerminal(base, termStart, termEnd) : nullptr;
				p = termEnd;
				if (p >= trieEnd)
					return nullptr;
				const uint8_t childCount = *p++;
				bool found = false;
				for (uint8_t c = 0; c < childCount; ++c) {
					const uint8_t* labelStart = p;
					const void* nul = std::memchr(labelStart, '\0', static_cast<size_t>(trieEnd - labelStart));
					if (!nul)
						return nullptr;
					const auto* labelEnd = static_cast<const uint8_t*>(nul);
					const size_t labelLen = static_cast<size_t>(labelEnd - labelStart);
					p = labelEnd + 1;
					uint64_t childOff = 0;
					if (!ReadUleb128(p, trieEnd, childOff) || childOff >= trieSize)
						return nullptr;
					if (labelLen > 0 && matched + labelLen <= targetLen &&
					    std::memcmp(target + matched, labelStart, labelLen) == 0) {
						const uint8_t* next = trieStart + static_cast<size_t>(childOff);
						if (next == node)
							return nullptr;
						node = next;
						matched += labelLen;
						found = true;
						break;
					}
				}
				if (!found)
					return nullptr;
			}
			return nullptr;
		}

		void* WalkMachOTrieContaining(const MachOViews& v, const char* needle) noexcept
		{
			if (!v.exportsSize || !needle || !*needle)
				return nullptr;
			const uint8_t* trieStart = ResolveMachOLinkedit(v, v.exportsOff, v.exportsSize);
			if (!trieStart)
				return nullptr;
			const uint8_t* trieEnd = trieStart + v.exportsSize;

			struct Frame
			{
				const uint8_t* cursor = nullptr;
				uint8_t remaining = 0;
				size_t prefixLen = 0;
			};

			Frame stack[64]{};
			char nameBuf[1024]{};
			size_t depth = 0;
			size_t visited = 0;

			auto enter = [&](const uint8_t* node, size_t prefixLen) -> void* {
				if (node < trieStart || node >= trieEnd || visited >= 500000u)
					return nullptr;
				++visited;
				const uint8_t* p = node;
				uint64_t termSize = 0;
				if (!ReadUleb128(p, trieEnd, termSize) || termSize > static_cast<size_t>(trieEnd - p))
					return nullptr;
				const uint8_t* termStart = p;
				const uint8_t* termEnd = p + static_cast<size_t>(termSize);
				if (termSize > 0) {
					nameBuf[prefixLen] = '\0';
					const char* check = (prefixLen > 0 && nameBuf[0] == '_') ? (nameBuf + 1) : nameBuf;
					if (std::strstr(check, needle)) {
						if (void* addr = DecodeExportTerminal(v.base, termStart, termEnd))
							return addr;
					}
				}
				p = termEnd;
				if (p < trieEnd && depth < 64u) {
					const uint8_t childCount = *p++;
					if (childCount > 0)
						stack[depth++] = Frame{p, childCount, prefixLen};
				}
				return nullptr;
			};

			if (void* hit = enter(trieStart, 0))
				return hit;

			while (depth > 0) {
				Frame& top = stack[depth - 1];
				if (top.remaining == 0) {
					--depth;
					continue;
				}
				const uint8_t* p = top.cursor;
				const uint8_t* labelStart = p;
				const void* nul = std::memchr(labelStart, '\0', static_cast<size_t>(trieEnd - labelStart));
				if (!nul) {
					--depth;
					continue;
				}
				const auto* labelEnd = static_cast<const uint8_t*>(nul);
				const size_t labelLen = static_cast<size_t>(labelEnd - labelStart);
				p = labelEnd + 1;
				uint64_t childOff = 0;
				if (!ReadUleb128(p, trieEnd, childOff)) {
					--depth;
					continue;
				}
				top.cursor = p;
				--top.remaining;
				if (childOff >= v.exportsSize || top.prefixLen + labelLen >= sizeof(nameBuf))
					continue;
				if (labelLen > 0)
					std::memcpy(nameBuf + top.prefixLen, labelStart, labelLen);
				if (void* hit = enter(trieStart + static_cast<size_t>(childOff), top.prefixLen + labelLen))
					return hit;
			}
			return nullptr;
		}

		void* FindMachOExport(uintptr_t base, const char* query, bool exactMatch) noexcept
		{
			if (!base || !query || !*query)
				return nullptr;
			MachOViews v{};
			if (!ParseMachOViews(base, v))
				return nullptr;

			// 1. Prefer LC_DYLD_EXPORTS_TRIE / LC_DYLD_INFO_ONLY (works on stripped App Store IPAs).
			if (v.exportsSize > 0u) {
				if (exactMatch) {
					const uint8_t* trieStart = ResolveMachOLinkedit(v, v.exportsOff, v.exportsSize);
					if (trieStart) {
						const size_t qLen = std::strlen(query);
						char prefixed[512];
						if (qLen + 2 <= sizeof(prefixed)) {
							prefixed[0] = '_';
							std::memcpy(prefixed + 1, query, qLen + 1);
							if (void* p = WalkMachOTrieExact(v.base, trieStart, v.exportsSize, prefixed, qLen + 1))
								return p;
						}
						if (void* p = WalkMachOTrieExact(v.base, trieStart, v.exportsSize, query, qLen))
							return p;
					}
				} else {
					if (void* p = WalkMachOTrieContaining(v, query))
						return p;
				}
			}

			// 2. Fallback to bounds-validated LC_SYMTAB (with N_SECT check).
			if (!v.symtabCmd || !v.symtabCmd->nsyms || !v.symtabCmd->strsize)
				return nullptr;

			const uint64_t symBytes = uint64_t(v.symtabCmd->nsyms) * sizeof(struct nlist_64);
			const uint8_t* symRaw = ResolveMachOLinkedit(v, v.symtabCmd->symoff, symBytes);
			const uint8_t* strRaw = ResolveMachOLinkedit(v, v.symtabCmd->stroff, v.symtabCmd->strsize);
			if (!symRaw || !strRaw)
				return nullptr;

			const auto* syms = reinterpret_cast<const struct nlist_64*>(symRaw);
			const char* strtab = reinterpret_cast<const char*>(strRaw);

			for (uint32_t i = 0; i < v.symtabCmd->nsyms; ++i) {
				const struct nlist_64& sym = syms[i];
				if ((sym.n_type & N_STAB) != 0)
					continue;
				if ((sym.n_type & N_EXT) == 0)
					continue;
				if ((sym.n_type & N_TYPE) != N_SECT || sym.n_sect == NO_SECT)
					continue;
				if (sym.n_value == 0u)
					continue;
				const uint32_t off = sym.n_un.n_strx;
				if (!off || off >= v.symtabCmd->strsize)
					continue;
				const char* name = strtab + off;
				if (!std::memchr(name, '\0', v.symtabCmd->strsize - off))
					continue;
				const char* check = name[0] == '_' ? (name + 1) : name;
				const bool matched = exactMatch ? (std::strcmp(check, query) == 0) : (std::strstr(check, query) != nullptr);
				if (matched)
					return SignPacCodePtr(reinterpret_cast<void*>(static_cast<uintptr_t>(sym.n_value) + v.slide));
			}
			return nullptr;
		}

		MachOModuleMatch FindMachOModule(const char* needle)
		{
			MachOModuleMatch match{};
			if (!needle || !*needle)
				return match;

			const uint32_t count = _dyld_image_count();
			for (uint32_t i = 0; i < count; ++i) {
				const char* name = _dyld_get_image_name(i);
				if (name && MatchesModulePath(name, needle)) {
					match.header = _dyld_get_image_header(i);
					match.slide = _dyld_get_image_vmaddr_slide(i);
					match.path = name;
					return match;
				}
			}

			// Auto-fallback to main app binary (image 0) for statically linked IL2CPP.
			const size_t nLen = std::strlen(needle);
			if (count > 0 &&
			    (EqualsInsensitiveStr(needle, nLen, "UnityFramework", 14) ||
			     EqualsInsensitiveStr(needle, nLen, SX_GAME_ASSEMBLY_NAME, std::strlen(SX_GAME_ASSEMBLY_NAME)))) {
				const struct mach_header* mainHdr = _dyld_get_image_header(0);
				if (mainHdr) {
					const uintptr_t mainBase = reinterpret_cast<uintptr_t>(mainHdr);
					if (FindMachOExport(mainBase, "il2cpp_domain_get", true) != nullptr ||
					    FindMachOExport(mainBase, "_wasting_your_life", false) != nullptr ||
					    dlsym(RTLD_MAIN_ONLY, "il2cpp_domain_get") != nullptr) {
						match.header = mainHdr;
						match.slide = _dyld_get_image_vmaddr_slide(0);
						match.path = _dyld_get_image_name(0);
					}
				}
			}
			return match;
		}
#endif

		// One UTF-16 code point (surrogate pairs joined, broken surrogates become U+FFFD)
		inline uint32_t NextCodePoint(const char16_t* s, size_t len, size_t& i) noexcept
		{
			const uint32_t c = s[i++];
			if (c >= 0xD800u && c <= 0xDBFFu) {
				if (i < len && s[i] >= 0xDC00u && s[i] <= 0xDFFFu)
					return 0x10000u + ((c - 0xD800u) << 10) + (uint32_t(s[i++]) - 0xDC00u);
				return 0xFFFDu;
			}
			if (c >= 0xDC00u && c <= 0xDFFFu)
				return 0xFFFDu;
			return c;
		}

		inline size_t EncodeUtf8(uint32_t cp, char* out) noexcept
		{
			if (cp < 0x80u) {
				out[0] = char(cp);
				return 1;
			}
			if (cp < 0x800u) {
				out[0] = char(0xC0u | (cp >> 6));
				out[1] = char(0x80u | (cp & 0x3Fu));
				return 2;
			}
			if (cp < 0x10000u) {
				out[0] = char(0xE0u | (cp >> 12));
				out[1] = char(0x80u | ((cp >> 6) & 0x3Fu));
				out[2] = char(0x80u | (cp & 0x3Fu));
				return 3;
			}
			out[0] = char(0xF0u | (cp >> 18));
			out[1] = char(0x80u | ((cp >> 12) & 0x3Fu));
			out[2] = char(0x80u | ((cp >> 6) & 0x3Fu));
			out[3] = char(0x80u | (cp & 0x3Fu));
			return 4;
		}

		void WriteUnicodeEscape4(Writer& w, uint16_t unit)
		{
			static constexpr char kHex[] = "0123456789abcdef";
			const char escape[6] = {
			    '\\', 'u',
			    kHex[(unit >> 12) & 0xFu],
			    kHex[(unit >> 8) & 0xFu],
			    kHex[(unit >> 4) & 0xFu],
			    kHex[unit & 0xFu],
			};
			w.Put(escape, sizeof(escape));
		}

		void ReadStaticString(const Api& api, RtClass* klass, const char* getter, char* out, size_t outSize)
		{
			if (!api.runtime_invoke || !api.class_get_method_from_name || !klass)
				return;

			const RtMethod* method = api.class_get_method_from_name(klass, getter, 0);
			if (!method)
				return;

			RtString* value = nullptr;
			SXD_TRY {
				RtObject* exception = nullptr;
				value = reinterpret_cast<RtString*>(api.runtime_invoke(method, nullptr, nullptr, &exception));
				if (exception)
					value = nullptr;
			} SXD_CATCH_ALL {
				value = nullptr;
			}

			StringToUtf8(api, value, out, outSize);
		}
	}

	/************** API **************/

	bool ResolveApi(Api& api, const char* moduleName, Result& result)
	{
		api = Api{};
		if (!moduleName || !*moduleName)
			moduleName = SX_GAME_ASSEMBLY_NAME;

#if SX_PLATFORM_WINDOWS
		const HMODULE module = GetModuleHandleA(moduleName);
		if (!module) {
			std::snprintf(result.Error, sizeof(result.Error), "%s is not loaded in this process", moduleName);
			return false;
		}
		api.base = reinterpret_cast<uintptr_t>(module);

#define SXD_RESOLVE(r, n, p) \
	api.n = reinterpret_cast<decltype(api.n)>(reinterpret_cast<void*>(GetProcAddress(module, "il2cpp_" #n)));
		SXD_EXPORTS(SXD_RESOLVE, SXD_RESOLVE)
#undef SXD_RESOLVE

		if (!api.domain_get_assemblies) {
			if (const char* protectedName = FindExportContaining(module, "_wasting_your_life")) {
				if (const FARPROC fn = GetProcAddress(module, protectedName))
					api.domain_get_assemblies =
					    reinterpret_cast<decltype(api.domain_get_assemblies)>(reinterpret_cast<void*>(fn));
			}
		}
#else
		void* handle = nullptr;

	#if SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
		ElfModuleMatch elfMatch{};
		elfMatch.needle = moduleName;
		dl_iterate_phdr(MatchElfModule, &elfMatch);
		if (elfMatch.found) {
			api.base = elfMatch.base;
			if (elfMatch.path[0])
				handle = dlopen(elfMatch.path, RTLD_NOLOAD | RTLD_LAZY);
		}
		if (!handle && !elfMatch.found)
			handle = dlopen(moduleName, RTLD_NOLOAD | RTLD_LAZY);

		if (!handle && !elfMatch.found) {
			std::snprintf(result.Error, sizeof(result.Error), "%s is not loaded in this process", moduleName);
			return false;
		}

		auto resolveSym = [&](const char* sym) -> void* {
			if (handle) {
				if (void* p = dlsym(handle, sym))
					return p;
			}
			if (elfMatch.found) {
				if (void* p = FindElfExport(elfMatch, sym, true))
					return p;
			}
			return nullptr;
		};
	#elif SX_PLATFORM_IOS
		const MachOModuleMatch machMatch = FindMachOModule(moduleName);
		if (machMatch.header) {
			api.base = reinterpret_cast<uintptr_t>(machMatch.header);
			if (machMatch.path)
				handle = dlopen(machMatch.path, RTLD_NOLOAD | RTLD_LAZY);
		}
		if (!handle && !machMatch.header)
			handle = dlopen(moduleName, RTLD_NOLOAD | RTLD_LAZY);

		if (!handle && !machMatch.header) {
			std::snprintf(result.Error, sizeof(result.Error), "%s is not loaded in this process", moduleName);
			return false;
		}

		auto resolveSym = [&](const char* sym) -> void* {
			if (handle) {
				if (void* p = dlsym(handle, sym))
					return p;
			}
			if (api.base) {
				if (void* p = FindMachOExport(api.base, sym, true))
					return p;
			}
			return nullptr;
		};
	#endif

#define SXD_RESOLVE(r, n, p) api.n = reinterpret_cast<decltype(api.n)>(resolveSym("il2cpp_" #n));
		SXD_EXPORTS(SXD_RESOLVE, SXD_RESOLVE)
#undef SXD_RESOLVE

		if (!api.domain_get_assemblies) {
			void* protectedFn = nullptr;
	#if SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
			protectedFn = FindElfExport(elfMatch, "_wasting_your_life", false);
	#elif SX_PLATFORM_IOS
			protectedFn = FindMachOExport(api.base, "_wasting_your_life", false);
	#endif
			if (protectedFn)
				api.domain_get_assemblies = reinterpret_cast<decltype(api.domain_get_assemblies)>(protectedFn);
		}

		if (!api.base && api.domain_get) {
			Dl_info dlInfo{};
			if (dladdr(reinterpret_cast<const void*>(api.domain_get), &dlInfo) && dlInfo.dli_fbase)
				api.base = reinterpret_cast<uintptr_t>(dlInfo.dli_fbase);
		}

		if (handle)
			dlclose(handle);
#endif

		const char* missing = nullptr;
#define SXD_REQUIRED(r, n, p)                                                                                          \
	if (!missing && !api.n)                                                                                            \
		missing = "il2cpp_" #n;
#define SXD_OPTIONAL(r, n, p)
		SXD_EXPORTS(SXD_REQUIRED, SXD_OPTIONAL)
#undef SXD_REQUIRED
#undef SXD_OPTIONAL

		if (missing) {
			std::snprintf(result.Error, sizeof(result.Error), "%s doesn't export %s", moduleName, missing);
			return false;
		}
		return true;
	}

	ThreadScope::ThreadScope(const Api& api) : api_(api)
	{
		if (api_.thread_current && api_.thread_current())
			return;

		if (RtDomain* domain = api_.domain_get())
			attached_ = api_.thread_attach(domain);
	}

	ThreadScope::~ThreadScope()
	{
		if (attached_)
			api_.thread_detach(attached_);
	}

	/************** RUNTIME HELPERS **************/

	bool IsByRef(const Api& api, const RtType* type)
	{
		if (!type)
			return false;
		if (api.type_is_byref)
			return api.type_is_byref(type);

		// No export = an old Unity, where num_mods was 6 bits wide, so byref is bit 30
		return ((reinterpret_cast<const TypeView*>(type)->bits >> 30) & 1u) != 0u;
	}

	uint32_t EnumBaseKind(const Api& api, RtClass* enumClass)
	{
		if (enumClass && api.class_enum_basetype) {
			if (const RtType* base = api.class_enum_basetype(enumClass))
				return TypeKind(base);
		}
		return Kind::I4;
	}

	RtClass* GetTypeClassNoInflate(const Api& api, const RtType* type)
	{
		if (!type)
			return nullptr;
		if (TypeKind(type) == Kind::GenericInst) {
			if (const auto* generic = static_cast<const GenericClassView*>(TypeData(type))) {
				if (generic->cachedClass)
					return generic->cachedClass;
			}
			if (api.type_get_class_or_element_class) {
				if (RtClass* def = api.type_get_class_or_element_class(type))
					return def;
			}
		}
		return api.class_from_type(type);
	}

	uint64_t ReadLiteral(const Api& api, RtField* field)
	{
		alignas(16) unsigned char raw[64] = {};
		if (field)
			api.field_static_get_value(field, raw);

		uint64_t value = 0;
		std::memcpy(&value, raw, sizeof(value));
		return value;
	}

	bool IsIntegerKind(uint32_t kind) noexcept
	{
		return (kind >= Kind::Boolean && kind <= Kind::U8) || kind == Kind::I || kind == Kind::U;
	}

	bool IsSignedKind(uint32_t kind) noexcept
	{
		return kind == Kind::I1 || kind == Kind::I2 || kind == Kind::I4 || kind == Kind::I8 || kind == Kind::I;
	}

	bool CanReadScalarLiteralKind(uint32_t kind) noexcept
	{
		return IsIntegerKind(kind) || kind == Kind::R4 || kind == Kind::R8 || kind == Kind::String;
	}

	int64_t AsSigned(uint64_t raw, uint32_t kind) noexcept
	{
		switch (kind) {
		case Kind::I1:
			return static_cast<int8_t>(raw);
		case Kind::I2:
			return static_cast<int16_t>(raw);
		case Kind::I4:
			return static_cast<int32_t>(raw);
		default:
			return static_cast<int64_t>(raw);
		}
	}

	uint64_t AsUnsigned(uint64_t raw, uint32_t kind) noexcept
	{
		switch (kind) {
		case Kind::Boolean:
		case Kind::U1:
		case Kind::I1:
			return static_cast<uint8_t>(raw);
		case Kind::Char:
		case Kind::U2:
		case Kind::I2:
			return static_cast<uint16_t>(raw);
		case Kind::U4:
		case Kind::I4:
			return static_cast<uint32_t>(raw);
		default:
			return raw;
		}
	}

	uint32_t ArrayLength(const Api& api, RtArray* array)
	{
		if (!array)
			return 0;
		if (api.array_length)
			return api.array_length(array);
		return static_cast<uint32_t>(
		    *reinterpret_cast<const uintptr_t*>(reinterpret_cast<const char*>(array) + kArrayLengthOffset));
	}

	RtArray* GetTypesByReflection(const Api& api, const RtImage* image)
	{
		if (!image || !api.get_corlib || !api.class_from_name || !api.string_new || !api.runtime_invoke)
			return nullptr;

		const RtImage* corlib = api.get_corlib();
		if (!corlib)
			return nullptr;

		RtClass* assemblyClass = api.class_from_name(corlib, "System.Reflection", "Assembly");
		if (!assemblyClass)
			return nullptr;

		// Locate Assembly.Load(string) specifically (Assembly has Load(string), Load(AssemblyName), Load(byte[]))
		const RtMethod* load = nullptr;
		const RtMethod* getTypes =
		    api.class_get_method_from_name ? api.class_get_method_from_name(assemblyClass, "GetTypes", 0) : nullptr;

		void* iter = nullptr;
		while (const RtMethod* m = api.class_get_methods(assemblyClass, &iter)) {
			const char* mName = api.method_get_name(m);
			if (!mName)
				continue;
			if (!load && std::strcmp(mName, "Load") == 0 && api.method_get_param_count(m) == 1) {
				const RtType* p0 = api.method_get_param(m, 0);
				if (p0 && TypeKind(p0) == Kind::String)
					load = m;
			} else if (!getTypes && std::strcmp(mName, "GetTypes") == 0 && api.method_get_param_count(m) == 0) {
				getTypes = m;
			}
			if (load && getTypes)
				break;
		}
		if (!load || !getTypes)
			return nullptr;

		const char* imageName = api.image_get_name(image);
		if (!imageName || !*imageName)
			return nullptr;

		// "Assembly-CSharp.dll" -> "Assembly-CSharp"
		char name[256] = {};
		std::snprintf(name, sizeof(name), "%s", imageName);
		if (char* dot = std::strrchr(name, '.'))
			*dot = '\0';

		SXD_TRY {
			RtObject* exception = nullptr;
			void* args[1] = {api.string_new(name)};
			RtObject* assembly = api.runtime_invoke(load, nullptr, args, &exception);
			if (exception || !assembly)
				return nullptr;

			RtObject* types = api.runtime_invoke(getTypes, assembly, nullptr, &exception);
			return exception ? nullptr : reinterpret_cast<RtArray*>(types);
		} SXD_CATCH_ALL {
			return nullptr;
		}
	}

	size_t StringToUtf8(const Api& api, RtString* str, char* out, size_t outSize)
	{
		if (!out || !outSize)
			return 0;
		out[0] = '\0';
		if (!str)
			return 0;

		const char16_t* chars = api.string_chars(str);
		const int32_t rawLen = api.string_length(str);
		if (!chars || rawLen <= 0)
			return 0;

		const size_t len = static_cast<size_t>(rawLen);
		size_t used = 0;

		for (size_t i = 0; i < len;) {
			if (chars[i] == 0)
				break;
			char encoded[4];
			const size_t n = EncodeUtf8(NextCodePoint(chars, len, i), encoded);
			if (used + n >= outSize)
				break;
			std::memcpy(out + used, encoded, n);
			used += n;
		}

		out[used] = '\0';
		return used;
	}

	RtClass* FindClass(const Api& api, const RtAssembly** assemblies, size_t count, const char* ns, const char* name)
	{
		if (!api.class_from_name || !ns || !name)
			return nullptr;

		// Probe corlib first (fast path for System.* / System.Reflection.* types)
		if (api.get_corlib) {
			if (const RtImage* corlib = api.get_corlib()) {
				if (RtClass* klass = api.class_from_name(corlib, ns, name))
					return klass;
			}
		}

		for (size_t i = 0; i < count; ++i) {
			const RtImage* image = assemblies[i] ? api.assembly_get_image(assemblies[i]) : nullptr;
			if (!image)
				continue;
			if (RtClass* klass = api.class_from_name(image, ns, name))
				return klass;
		}
		return nullptr;
	}

	void ReadGameInfo(const Api& api, const RtAssembly** assemblies, size_t count, GameInfo& info, bool everything)
	{
		if (!api.runtime_invoke)
			return;

		RtClass* application = FindClass(api, assemblies, count, "UnityEngine", "Application");
		if (!application)
			return;

		ReadStaticString(api, application, "get_version", info.Version, sizeof(info.Version));
		if (!everything)
			return;

		ReadStaticString(api, application, "get_unityVersion", info.UnityVersion, sizeof(info.UnityVersion));
		ReadStaticString(api, application, "get_productName", info.ProductName, sizeof(info.ProductName));
	}

	/************** OUTPUT **************/

	Writer::~Writer()
	{
		Close();
	}

	bool Writer::Open(const char* utf8Path, size_t bufferSize)
	{
		Close();
		if (!utf8Path || !*utf8Path)
			return false;
		if (bufferSize < 4096)
			bufferSize = 4096;

		std::FILE* f = nullptr;
#if SX_PLATFORM_WINDOWS
		wchar_t wide[1024];
		if (!ToWide(utf8Path, wide, 1024))
			return false;
	#if defined(_MSC_VER)
		if (_wfopen_s(&f, wide, L"wb") != 0)
			f = nullptr;
	#else
		f = _wfopen(wide, L"wb");
	#endif
#else
		f = std::fopen(utf8Path, "wb");
#endif
		if (!f)
			return false;

		// Disable stdio's small internal buffer; we stream through our own flat buffer.
		std::setvbuf(f, nullptr, _IONBF, 0);

		buf_ = new (std::nothrow) char[bufferSize];
		if (!buf_) {
			std::fclose(f);
			return false;
		}

		file_ = f;
		cb_ = nullptr;
		cbUserData_ = nullptr;
		vec_ = nullptr;
		cap_ = bufferSize;
		pos_ = 0;
		flushed_ = 0;
		failed_ = false;
		return true;
	}

	bool Writer::OpenCallback(StreamWriteCallback callback, void* userData, size_t bufferSize)
	{
		Close();
		if (!callback)
			return false;
		if (bufferSize < 1024)
			bufferSize = 1024;

		buf_ = new (std::nothrow) char[bufferSize];
		if (!buf_)
			return false;

		file_ = nullptr;
		cb_ = callback;
		cbUserData_ = userData;
		vec_ = nullptr;
		cap_ = bufferSize;
		pos_ = 0;
		flushed_ = 0;
		failed_ = false;
		return true;
	}

	bool Writer::OpenBuffer(std::vector<char>* target, size_t bufferSize)
	{
		Close();
		if (!target)
			return false;
		if (bufferSize < 256)
			bufferSize = 256;

		buf_ = new (std::nothrow) char[bufferSize];
		if (!buf_)
			return false;

		file_ = nullptr;
		cb_ = nullptr;
		cbUserData_ = nullptr;
		vec_ = target;
		cap_ = bufferSize;
		pos_ = 0;
		flushed_ = 0;
		failed_ = false;
		return true;
	}

	void Writer::FlushBuffer()
	{
		Flush();
	}

	void Writer::ResetBuffer() noexcept
	{
		if (vec_)
			vec_->clear();
		pos_ = 0;
		flushed_ = 0;
		failed_ = false;
	}

	bool Writer::Close()
	{
		if (!file_ && !cb_ && !vec_) {
			delete[] buf_;
			buf_ = nullptr;
			cap_ = 0;
			pos_ = 0;
			return !failed_;
		}

		Flush();
		if (file_) {
			if (std::fclose(file_) != 0)
				failed_ = true;
			file_ = nullptr;
		}
		cb_ = nullptr;
		cbUserData_ = nullptr;
		vec_ = nullptr;

		delete[] buf_;
		buf_ = nullptr;
		cap_ = 0;
		pos_ = 0;
		return !failed_;
	}

	void Writer::Flush()
	{
		const size_t n = pos_;
		pos_ = 0;
		if (!n || failed_)
			return;

		if (file_) {
			const size_t written = std::fwrite(buf_, 1, n, file_);
			if (written != n)
				failed_ = true;
		} else if (cb_) {
			cb_(buf_, n, cbUserData_);
		} else if (vec_) {
			vec_->insert(vec_->end(), buf_, buf_ + n);
		}

		if (!failed_)
			flushed_ += n;
	}

	void Writer::PutSlow(const char* s, size_t n)
	{
		if (!s || !n || !cap_ || !buf_ || failed_)
			return;

		while (n && !failed_) {
			if (pos_ == cap_) {
				Flush();
				if (failed_)
					return;
			}

			size_t chunk = cap_ - pos_;
			if (chunk > n)
				chunk = n;

			std::memcpy(buf_ + pos_, s, chunk);
			pos_ += chunk;
			s += chunk;
			n -= chunk;
		}
	}

	void Writer::Hex(uint64_t value)
	{
		char tmp[16];
		size_t n = sizeof(tmp);
		do {
			tmp[--n] = "0123456789abcdef"[value & 0xFu];
			value >>= 4;
		} while (value);
		Put(tmp + n, sizeof(tmp) - n);
	}

	void Writer::Dec(int64_t value)
	{
		char tmp[24];
		const auto res = std::to_chars(tmp, tmp + sizeof(tmp), value);
		Put(tmp, static_cast<size_t>(res.ptr - tmp));
	}

	void Writer::UDec(uint64_t value)
	{
		char tmp[24];
		const auto res = std::to_chars(tmp, tmp + sizeof(tmp), value);
		Put(tmp, static_cast<size_t>(res.ptr - tmp));
	}

	void Writer::PutCodePoint(uint32_t cp)
	{
		char encoded[4];
		Put(encoded, EncodeUtf8(cp, encoded));
	}

	void Writer::Utf16Raw(const char16_t* s, size_t len)
	{
		if (!s || !len)
			return;
		for (size_t i = 0; i < len;) {
			if (s[i] == 0)
				break;
			PutCodePoint(NextCodePoint(s, len, i));
		}
	}

	void Writer::Utf16Quoted(const char16_t* s, size_t len, char quote)
	{
		Put(quote);
		if (s) {
			for (size_t i = 0; i < len;) {
				const uint16_t unit = static_cast<uint16_t>(s[i++]);

				// Handle surrogates explicitly so unpaired surrogates escape as \uXXXX instead of U+FFFD
				if (unit >= 0xD800u && unit <= 0xDBFFu) {
					if (i < len && s[i] >= 0xDC00u && s[i] <= 0xDFFFu) {
						const uint32_t cp =
						    0x10000u + ((uint32_t(unit) - 0xD800u) << 10) + (uint32_t(s[i++]) - 0xDC00u);
						PutCodePoint(cp);
					} else {
						WriteUnicodeEscape4(*this, unit);
					}
					continue;
				}
				if (unit >= 0xDC00u && unit <= 0xDFFFu) {
					WriteUnicodeEscape4(*this, unit);
					continue;
				}

				const uint32_t cp = unit;
				switch (cp) {
				case '\\':
					Lit("\\\\");
					break;
				case '\n':
					Lit("\\n");
					break;
				case '\r':
					Lit("\\r");
					break;
				case '\t':
					Lit("\\t");
					break;
				case '\0':
					Lit("\\0");
					break;
				default:
					if (cp == uint32_t(uint8_t(quote))) {
						Put('\\');
						Put(quote);
					} else if (cp < 0x20u || cp == 0x7Fu) {
						WriteUnicodeEscape4(*this, unit);
					} else {
						PutCodePoint(cp);
					}
					break;
				}
			}
		}
		Put(quote);
	}

	void Writer::JsonString(const char* s, size_t len)
	{
		Put('"');
		if (s && len) {
			for (size_t i = 0; i < len;) {
				const uint8_t b = static_cast<uint8_t>(s[i]);
				switch (b) {
				case '"':
					Lit("\\\"");
					++i;
					continue;
				case '\\':
					Lit("\\\\");
					++i;
					continue;
				case '\b':
					Lit("\\b");
					++i;
					continue;
				case '\f':
					Lit("\\f");
					++i;
					continue;
				case '\n':
					Lit("\\n");
					++i;
					continue;
				case '\r':
					Lit("\\r");
					++i;
					continue;
				case '\t':
					Lit("\\t");
					++i;
					continue;
				default:
					break;
				}

				if (b < 0x20u || b == 0x7Fu) {
					WriteUnicodeEscape4(*this, static_cast<uint16_t>(b));
					++i;
					continue;
				}
				if (b < 0x80u) {
					Put(static_cast<char>(b));
					++i;
					continue;
				}

				// Validate UTF-8 multi-byte sequence so obfuscated raw bytes never emit invalid UTF-8 JSON.
				if (b >= 0xC2u && b <= 0xDFu && i + 1 < len) {
					const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
					if ((b1 & 0xC0u) == 0x80u) {
						Put(s + i, 2);
						i += 2;
						continue;
					}
				} else if (b >= 0xE0u && b <= 0xEFu && i + 2 < len) {
					const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
					const uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
					const bool contOk = ((b1 & 0xC0u) == 0x80u) && ((b2 & 0xC0u) == 0x80u);
					const bool notOverlong = (b != 0xE0u || b1 >= 0xA0u);
					const bool notSurrogate = (b != 0xEDu || b1 < 0xA0u);
					if (contOk && notOverlong && notSurrogate) {
						Put(s + i, 3);
						i += 3;
						continue;
					}
				} else if (b >= 0xF0u && b <= 0xF4u && i + 3 < len) {
					const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
					const uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
					const uint8_t b3 = static_cast<uint8_t>(s[i + 3]);
					const bool contOk = ((b1 & 0xC0u) == 0x80u) && ((b2 & 0xC0u) == 0x80u) && ((b3 & 0xC0u) == 0x80u);
					const bool notOverlong = (b != 0xF0u || b1 >= 0x90u);
					const bool inRange = (b != 0xF4u || b1 <= 0x8Fu);
					if (contOk && notOverlong && inRange) {
						Put(s + i, 4);
						i += 4;
						continue;
					}
				}

				WriteUnicodeEscape4(*this, static_cast<uint16_t>(b));
				++i;
			}
		}
		Put('"');
	}

	void Writer::JsonUtf16String(const char16_t* s, size_t len)
	{
		Put('"');
		if (s && len) {
			for (size_t i = 0; i < len;) {
				const uint16_t unit = static_cast<uint16_t>(s[i++]);
				if (unit >= 0xD800u && unit <= 0xDBFFu) {
					if (i < len && s[i] >= 0xDC00u && s[i] <= 0xDFFFu) {
						const uint32_t cp =
						    0x10000u + ((uint32_t(unit) - 0xD800u) << 10) + (uint32_t(s[i++]) - 0xDC00u);
						PutCodePoint(cp);
					} else {
						// Emit U+FFFD replacement instead of lone surrogate escape so output is strict RFC 8259 / I-JSON.
						Lit("\\ufffd");
					}
					continue;
				}
				if (unit >= 0xDC00u && unit <= 0xDFFFu) {
					Lit("\\ufffd");
					continue;
				}
				switch (unit) {
				case '"':
					Lit("\\\"");
					break;
				case '\\':
					Lit("\\\\");
					break;
				case '\b':
					Lit("\\b");
					break;
				case '\f':
					Lit("\\f");
					break;
				case '\n':
					Lit("\\n");
					break;
				case '\r':
					Lit("\\r");
					break;
				case '\t':
					Lit("\\t");
					break;
				default:
					if (unit < 0x20u || unit == 0x7Fu)
						WriteUnicodeEscape4(*this, unit);
					else
						PutCodePoint(unit);
					break;
				}
			}
		}
		Put('"');
	}

	void Writer::JsonFloat(double value, bool single)
	{
		if (std::isnan(value)) {
			Lit("\"NaN\"");
			return;
		}
		if (std::isinf(value)) {
			Put(value < 0 ? "\"-Infinity\"" : "\"Infinity\"");
			return;
		}

		char number[64];
#if SXD_HAS_FLOAT_TO_CHARS
		const auto res = single ? std::to_chars(number, number + sizeof(number), static_cast<float>(value))
		                        : std::to_chars(number, number + sizeof(number), value);
		Put(number, static_cast<size_t>(res.ptr - number));
#else
		const int n = single ? std::snprintf(number, sizeof(number), "%.9g", static_cast<double>(static_cast<float>(value)))
		                     : std::snprintf(number, sizeof(number), "%.17g", value);
		if (n > 0) {
			const size_t len = static_cast<size_t>(n) < sizeof(number) ? static_cast<size_t>(n) : sizeof(number) - 1;
			for (size_t i = 0; i < len; ++i) {
				if (number[i] == ',')
					number[i] = '.';
			}
			Put(number, len);
		}
#endif
	}

	size_t Utf8LengthUntilNul(const char16_t* s, size_t len) noexcept
	{
		if (!s || !len)
			return 0;
		size_t total = 0;
		char encoded[4];
		for (size_t i = 0; i < len;) {
			if (s[i] == 0)
				break;
			total += EncodeUtf8(NextCodePoint(s, len, i), encoded);
			if (total > 1)
				return total; // callers only test == 1
		}
		return total;
	}

	/************** SHARED FORMATTING **************/

	namespace
	{
		struct WordWriter
		{
			Writer& w;
			bool trailing;
			bool any = false;

			template<size_t N> void operator()(const char (&word)[N])
			{
				if (!trailing && any)
					w.Put(' ');
				w.Lit(word);
				if (trailing)
					w.Put(' ');
				any = true;
			}
		};
	}

	void WriteMethodModifiers(Writer& w, uint32_t flags, bool trailingSpace)
	{
		WordWriter word{w, trailingSpace};

		switch (flags & MethodAttr::AccessMask) {
		case MethodAttr::Private:
			word("private");
			break;
		case MethodAttr::Public:
			word("public");
			break;
		case MethodAttr::Family:
			word("protected");
			break;
		case MethodAttr::Assem:
		case MethodAttr::FamAndAssem:
			word("internal");
			break;
		case MethodAttr::FamOrAssem:
			word("protected");
			word("internal");
			break;
		default:
			break;
		}

		if (flags & MethodAttr::Static)
			word("static");

		if (flags & MethodAttr::Abstract) {
			word("abstract");
			if ((flags & MethodAttr::VtableLayoutMask) == MethodAttr::ReuseSlot)
				word("override");
		} else if (flags & MethodAttr::Final) {
			if ((flags & MethodAttr::VtableLayoutMask) == MethodAttr::ReuseSlot) {
				word("sealed");
				word("override");
			}
		} else if (flags & MethodAttr::Virtual) {
			if ((flags & MethodAttr::VtableLayoutMask) == MethodAttr::NewSlot)
				word("virtual");
			else
				word("override");
		}

		if (flags & MethodAttr::PInvokeImpl)
			word("extern");
	}

	void WriteFieldModifiers(Writer& w, uint32_t flags, bool trailingSpace)
	{
		WordWriter word{w, trailingSpace};

		switch (flags & FieldAttr::AccessMask) {
		case FieldAttr::Private:
			word("private");
			break;
		case FieldAttr::Public:
			word("public");
			break;
		case FieldAttr::Family:
			word("protected");
			break;
		case FieldAttr::Assembly:
		case FieldAttr::FamAndAssem:
			word("internal");
			break;
		case FieldAttr::FamOrAssem:
			word("protected");
			word("internal");
			break;
		default:
			break;
		}

		if (flags & FieldAttr::Literal) {
			word("const");
		} else {
			if (flags & FieldAttr::Static)
				word("static");
			if (flags & FieldAttr::InitOnly)
				word("readonly");
		}
	}

	void WriteTypeKeywords(Writer& w, uint32_t flags, bool isValueType, bool isEnum)
	{
		switch (flags & TypeAttr::VisibilityMask) {
		case TypeAttr::Public:
		case TypeAttr::NestedPublic:
			w.Lit("public ");
			break;
		case TypeAttr::NotPublic:
		case TypeAttr::NestedFamAndAssem:
		case TypeAttr::NestedAssembly:
			w.Lit("internal ");
			break;
		case TypeAttr::NestedPrivate:
			w.Lit("private ");
			break;
		case TypeAttr::NestedFamily:
			w.Lit("protected ");
			break;
		case TypeAttr::NestedFamOrAssem:
			w.Lit("protected internal ");
			break;
		default:
			break;
		}

		if ((flags & TypeAttr::Abstract) && (flags & TypeAttr::Sealed))
			w.Lit("static ");
		else if (!(flags & TypeAttr::Interface) && (flags & TypeAttr::Abstract))
			w.Lit("abstract ");
		else if (!isValueType && !isEnum && (flags & TypeAttr::Sealed))
			w.Lit("sealed ");

		if (flags & TypeAttr::Interface)
			w.Lit("interface ");
		else if (isEnum)
			w.Lit("enum ");
		else if (isValueType)
			w.Lit("struct ");
		else
			w.Lit("class ");
	}

	void WriteParamPrefix(const Api& api, Writer& w, const RtType* param)
	{
		if (!param)
			return;

		const uint32_t attrs = TypeAttrs(param);
		const bool in = (attrs & ParamAttr::In) != 0u;
		const bool out = (attrs & ParamAttr::Out) != 0u;

		if (IsByRef(api, param)) {
			if (out && !in)
				w.Lit("out ");
			else if (in && !out)
				w.Lit("in ");
			else
				w.Lit("ref ");
			return;
		}

		if (in)
			w.Lit("[In] ");
		if (out)
			w.Lit("[Out] ");
	}

	/************** VALUES **************/

	namespace
	{
		void WriteFloat(Writer& w, double value, bool single)
		{
			if (std::isnan(value) || std::isinf(value)) {
				w.Put(single ? "Single." : "Double.");
				w.Put(std::isnan(value) ? "NaN" : value < 0 ? "NegativeInfinity" : "PositiveInfinity");
				return;
			}

			char number[64];
#if SXD_HAS_FLOAT_TO_CHARS
			const auto res = single ? std::to_chars(number, number + sizeof(number), static_cast<float>(value))
			                        : std::to_chars(number, number + sizeof(number), value);
			w.Put(number, static_cast<size_t>(res.ptr - number));
#else
			const int n = single ? std::snprintf(number, sizeof(number), "%.9g", static_cast<double>(static_cast<float>(value)))
			                     : std::snprintf(number, sizeof(number), "%.17g", value);
			if (n > 0) {
				const size_t len = static_cast<size_t>(n) < sizeof(number) ? static_cast<size_t>(n) : sizeof(number) - 1;
				for (size_t i = 0; i < len; ++i) {
					if (number[i] == ',')
						number[i] = '.';
				}
				w.Put(number, len);
			}
#endif
			if (single)
				w.Put('f');
		}

		size_t ScalarSize(uint32_t kind) noexcept
		{
			switch (kind) {
			case Kind::Boolean:
			case Kind::I1:
			case Kind::U1:
				return 1;
			case Kind::Char:
			case Kind::I2:
			case Kind::U2:
				return 2;
			case Kind::I4:
			case Kind::U4:
			case Kind::R4:
				return 4;
			case Kind::I8:
			case Kind::U8:
			case Kind::R8:
			case Kind::I:
			case Kind::U:
				return 8;
			default:
				return 0;
			}
		}

		bool AcceptsNull(const Api& api, const RtType* type)
		{
			if (!type)
				return false;
			const uint32_t kind = TypeKind(type);
			switch (kind) {
			case Kind::String:
			case Kind::Class:
			case Kind::Object:
			case Kind::SzArray:
			case Kind::Array:
			case Kind::Ptr:
			case Kind::FnPtr:
				return true;
			case Kind::GenericInst: {
				RtClass* klass = GetTypeClassNoInflate(api, type);
				if (!klass || !api.class_is_valuetype(klass))
					return true;
				const char* name = api.class_get_name(klass);
				return name && std::strcmp(name, "Nullable`1") == 0;
			}
			default:
				return false;
			}
		}

		bool IsNoDefaultMarker(const Api& api, RtClass* valueClass, RtClass* dbNull, RtClass* missing)
		{
			if (!valueClass)
				return true;
			if ((dbNull && valueClass == dbNull) || (missing && valueClass == missing))
				return true;
			if (!dbNull || !missing) {
				const char* ns = api.class_get_namespace(valueClass);
				const char* name = api.class_get_name(valueClass);
				if (ns && name) {
					if (!dbNull && std::strcmp(ns, "System") == 0 && std::strcmp(name, "DBNull") == 0)
						return true;
					if (!missing && std::strcmp(ns, "System.Reflection") == 0 && std::strcmp(name, "Missing") == 0)
						return true;
				}
			}
			return false;
		}
	}

	void WriteScalar(const Api& api, Writer& w, uint32_t kind, uint64_t raw)
	{
		switch (kind) {
		case Kind::Boolean:
			w.Put((raw & 0xFFu) ? "true" : "false");
			return;
		case Kind::Char: {
			const char16_t ch = static_cast<char16_t>(raw & 0xFFFFu);
			w.Utf16Quoted(&ch, 1, '\'');
			return;
		}
		case Kind::R4: {
			float value = 0.0f;
			std::memcpy(&value, &raw, sizeof(value));
			WriteFloat(w, value, true);
			return;
		}
		case Kind::R8: {
			double value = 0.0;
			std::memcpy(&value, &raw, sizeof(value));
			WriteFloat(w, value, false);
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
			w.Utf16Quoted(chars, static_cast<size_t>(rawLen), '"');
			return;
		}
		case Kind::I:
		case Kind::U:
			w.Lit("0x");
			w.Hex(raw);
			return;
		default:
			if (IsSignedKind(kind))
				w.Dec(AsSigned(raw, kind));
			else if (IsIntegerKind(kind))
				w.UDec(AsUnsigned(raw, kind));
			else
				w.Put(raw ? "?" : "null");
			return;
		}
	}

	/************** PARAMETER DEFAULT VALUES **************/

	void ParamDefaults::Init(const Api& api, const RtAssembly** assemblies, size_t count)
	{
		api_ = &api;
		enabled_ = api.method_get_object && api.runtime_invoke && api.object_get_class &&
		           api.class_get_method_from_name && api.class_get_field_from_name;
		if (!enabled_)
			return;

		dbNull_ = FindClass(api, assemblies, count, "System", "DBNull");
		missing_ = FindClass(api, assemblies, count, "System.Reflection", "Missing");
	}

	const RtMethod* ParamDefaults::GetParametersOf(RtClass* reflectionClass)
	{
		for (size_t i = 0; i < 4; ++i) {
			if (reflectionClasses_[i] == reflectionClass)
				return getParameters_[i];
			if (!reflectionClasses_[i]) {
				reflectionClasses_[i] = reflectionClass;
				getParameters_[i] = api_->class_get_method_from_name(reflectionClass, "GetParameters", 0);
				return getParameters_[i];
			}
		}
		return api_->class_get_method_from_name(reflectionClass, "GetParameters", 0);
	}

	RtArray* ParamDefaults::Load(RtClass* klass, const RtMethod* method)
	{
		if (method == loadedMethod_)
			return loadedInfos_;

		loadedMethod_ = method;
		loadedInfos_ = nullptr;

		SXD_TRY {
			RtObject* reflection = api_->method_get_object(method, klass);
			RtClass* reflectionClass = reflection ? api_->object_get_class(reflection) : nullptr;
			const RtMethod* getter = reflectionClass ? GetParametersOf(reflectionClass) : nullptr;
			if (!getter)
				return nullptr;

			RtObject* exception = nullptr;
			RtObject* infos = api_->runtime_invoke(getter, reflection, nullptr, &exception);
			if (!exception)
				loadedInfos_ = reinterpret_cast<RtArray*>(infos);
		} SXD_CATCH_ALL {
			loadedInfos_ = nullptr;
		}
		return loadedInfos_;
	}

	bool ParamDefaults::WriteSlow(Writer& w, RtClass* klass, const RtMethod* method, uint32_t index,
	                              const RtType* param, bool includePrefix)
	{
		if (!api_ || !param)
			return false;

		SXD_TRY {
			RtArray* infos = Load(klass, method);
			if (!infos || index >= ArrayLength(*api_, infos))
				return false;

			RtObject* info = reinterpret_cast<RtObject* const*>(reinterpret_cast<const char*>(infos) +
			                                                     kArrayVectorOffset)[index];
			if (!info)
				return false;

			if (!valueOffset_) {
				RtField* field = nullptr;
				for (RtClass* k = api_->object_get_class(info); k && !field; k = api_->class_get_parent(k))
					field = api_->class_get_field_from_name(k, "DefaultValueImpl");

				const RtType* fieldType = field ? api_->field_get_type(field) : nullptr;
				const uint32_t fieldKind = fieldType ? TypeKind(fieldType) : Kind::End;
				const bool isRefSlot = fieldType && !IsByRef(*api_, fieldType) &&
				                       (fieldKind == Kind::Object || fieldKind == Kind::Class);
				const size_t offset = (field && isRefSlot) ? api_->field_get_offset(field) : 0;
				if (offset < kObjectHeaderSize || offset > 0x100) {
					enabled_ = false;
					return false;
				}
				valueOffset_ = offset;
			}

			RtObject* value = nullptr;
			std::memcpy(&value, reinterpret_cast<const char*>(info) + valueOffset_, sizeof(value));

			if (!value) {
				if (includePrefix)
					w.Lit(" = ");
				w.Put(AcceptsNull(*api_, param) ? "null" : "default");
				return true;
			}

			RtClass* valueClass = api_->object_get_class(value);
			if (IsNoDefaultMarker(*api_, valueClass, dbNull_, missing_))
				return false;

			const RtType* valueType = api_->class_get_type(valueClass);
			if (!valueType)
				return false;

			uint32_t kind = TypeKind(valueType);
			uint64_t raw = 0;

			if (kind == Kind::String) {
				raw = reinterpret_cast<uintptr_t>(value);
			} else {
				if (kind == Kind::ValueType && api_->class_is_enum(valueClass))
					kind = EnumBaseKind(*api_, valueClass);

				const size_t size = ScalarSize(kind);
				if (!size) {
					if (includePrefix)
						w.Lit(" = ");
					w.Lit("default");
					return true;
				}

				const void* data = api_->object_unbox ? api_->object_unbox(value)
				                                      : (reinterpret_cast<const char*>(value) + kObjectHeaderSize);
				if (!data)
					return false;
				std::memcpy(&raw, data, size);
			}

			if (includePrefix)
				w.Lit(" = ");
			WriteScalar(*api_, w, kind, raw);
			return true;
		} SXD_CATCH_ALL {
			// Reflection/unbox threw: omit this parameter's default value without aborting the class.
			return false;
		}
	}

	/************** SHARED CLASS INSPECTION & PATTERN COLLISION LINTER **************/

	uint64_t HashFnv1a64(const char* data, size_t len) noexcept
	{
		uint64_t h = 14695981039346656037ull;
		for (size_t i = 0; i < len; ++i) {
			h ^= static_cast<uint8_t>(data[i]);
			h *= 1099511628211ull;
		}
		return h;
	}

	void PatternCollisionTable::Clear() noexcept
	{
		++generation_;
		if (generation_ == 0) {
			for (Slot& s : slots_)
				s.gen = 0;
			generation_ = 1;
		}
		count_ = 0;
	}

	void PatternCollisionTable::Reserve(size_t expected)
	{
		size_t cap = 32;
		const size_t needed = (expected * 10) / 7 + 1;
		while (cap < needed)
			cap *= 2;
		if (cap > slots_.size())
			Rehash(cap);
	}

	void PatternCollisionTable::Rehash(size_t newCap)
	{
		std::vector<Slot> old = std::move(slots_);
		slots_.assign(newCap, Slot{});
		count_ = 0;
		const size_t mask = newCap - 1;
		for (const Slot& s : old) {
			if (s.gen != generation_)
				continue;
			size_t idx = static_cast<size_t>(s.hash) & mask;
			while (slots_[idx].gen == generation_)
				idx = (idx + 1) & mask;
			slots_[idx] = s;
			++count_;
		}
	}

	uint32_t PatternCollisionTable::Add(const char* arenaBase, uint32_t offset, uint32_t length, uint64_t hash)
	{
		if (slots_.empty() || (count_ + 1) * 10 >= slots_.size() * 7)
			Rehash(slots_.empty() ? 64 : slots_.size() * 2);

		const size_t mask = slots_.size() - 1;
		size_t idx = static_cast<size_t>(hash) & mask;
		for (;;) {
			Slot& slot = slots_[idx];
			if (slot.gen != generation_) {
				slot.hash = hash;
				slot.offset = offset;
				slot.length = length;
				slot.count = 1;
				slot.gen = generation_;
				++count_;
				return 1;
			}
			if (slot.hash == hash && slot.length == length &&
			    (length == 0 || std::memcmp(arenaBase + slot.offset, arenaBase + offset, length) == 0)) {
				return ++slot.count;
			}
			idx = (idx + 1) & mask;
		}
	}

	uint32_t PatternCollisionTable::LookupCount(const char* arenaBase, uint32_t offset, uint32_t length,
	                                            uint64_t hash) const noexcept
	{
		if (slots_.empty() || count_ == 0)
			return 1;
		const size_t mask = slots_.size() - 1;
		size_t idx = static_cast<size_t>(hash) & mask;
		for (;;) {
			const Slot& slot = slots_[idx];
			if (slot.gen != generation_)
				return 1;
			if (slot.hash == hash && slot.length == length &&
			    (length == 0 || std::memcmp(arenaBase + slot.offset, arenaBase + offset, length) == 0)) {
				return slot.count;
			}
			idx = (idx + 1) & mask;
		}
	}

	SharedContext::SharedContext(const Api& a) : api(a)
	{
		interfaces.reserve(16);
		fields.reserve(256);
		methods.reserve(512);
		properties.reserve(128);
		events.reserve(16);
		paramTypes.reserve(16);
		fieldPatterns.reserve(256);
		methodPatterns.reserve(512);
		patternArena.reserve(8192);
		patternWriter.OpenBuffer(&patternArena, 4096);
		typeCache.Reserve(4096);
		summaryArena.reserve(2048);
		summaryWriter.OpenBuffer(&summaryArena, 1024);
	}

	bool IsObfuscated(const char* s, size_t len) noexcept
	{
		for (size_t i = 0; i < len; ++i) {
			const unsigned char c = static_cast<unsigned char>(s[i]);
			if (c < 0x20u || c >= 0x7Fu)
				return true;
		}
		return false;
	}

	bool IsObfuscated(const char* s) noexcept
	{
		return s && IsObfuscated(s, std::strlen(s));
	}

	bool IsClassChainObfuscated(const Api& api, RtClass* klass, bool stripArity) noexcept
	{
		if (!klass)
			return true;
		const char* leaf = api.class_get_name(klass);
		if (!leaf || !*leaf)
			return true;
		const size_t rawLen = std::strlen(leaf);
		const size_t leafLen = stripArity ? StripGenericArityLen(leaf, rawLen) : rawLen;
		if (IsObfuscated(leaf, leafLen))
			return true;

		if (api.class_get_declaring_type) {
			RtClass* cur = klass;
			for (int depth = 0; depth < 32; ++depth) {
				RtClass* decl = api.class_get_declaring_type(cur);
				if (!decl || decl == cur)
					break;
				const char* dn = api.class_get_name(decl);
				if (dn && IsObfuscated(dn))
					return true;
				cur = decl;
			}
		}
		return false;
	}

	const CachedTypeInfo& GetTypeInfo(SharedContext& sc, const RtType* type)
	{
		if (CachedTypeInfo* cached = sc.typeCache.Find(type))
			return *cached;

		CachedTypeInfo info{};
		info.klass = GetTypeClassNoInflate(sc.api, type);
		if (info.klass) {
			info.isEnum = sc.api.class_is_enum(info.klass);
			info.name = sc.api.class_get_name(info.klass);
			info.nameLen = info.name ? std::strlen(info.name) : 0;
			const uint32_t kind = TypeKind(type);
			if (kind == Kind::Var || kind == Kind::MVar) {
				info.isObfuscatedPattern = true;
			} else {
				const bool stripArity = (kind == Kind::GenericInst);
				info.isObfuscatedPattern = IsClassChainObfuscated(sc.api, info.klass, stripArity);
			}
		}

		return sc.typeCache.Insert(type, std::move(info));
	}

	void WriteClassName(const Api& api, Writer& w, RtClass* klass, bool stripArity)
	{
		if (!klass) {
			w.Lit("UnknownType");
			return;
		}

		RtClass* chain[32];
		size_t depth = 0;
		if (api.class_get_declaring_type) {
			RtClass* cur = klass;
			while (depth < 32) {
				RtClass* decl = api.class_get_declaring_type(cur);
				if (!decl || decl == cur)
					break;
				chain[depth++] = decl;
				cur = decl;
			}
		}

		while (depth) {
			const char* dn = api.class_get_name(chain[--depth]);
			if (dn && *dn) {
				w.Put(dn);
				w.Put('.');
			}
		}

		const char* name = api.class_get_name(klass);
		if (name) {
			const size_t rawLen = std::strlen(name);
			w.Put(name, stripArity ? StripGenericArityLen(name, rawLen) : rawLen);
		}
	}

	void WriteQualifiedClassName(const Api& api, Writer& w, RtClass* klass, bool stripArity)
	{
		if (!klass) {
			w.Lit("UnknownType");
			return;
		}

		RtClass* chain[32];
		size_t depth = 0;
		RtClass* outer = klass;
		if (api.class_get_declaring_type) {
			RtClass* cur = klass;
			while (depth < 32) {
				RtClass* decl = api.class_get_declaring_type(cur);
				if (!decl || decl == cur)
					break;
				chain[depth++] = decl;
				outer = decl;
				cur = decl;
			}
		}

		const char* ns = api.class_get_namespace(outer);
		if (!ns || !*ns)
			ns = api.class_get_namespace(klass);
		if (ns && *ns) {
			w.Put(ns);
			w.Put('.');
		}

		while (depth) {
			const char* dn = api.class_get_name(chain[--depth]);
			if (dn && *dn) {
				w.Put(dn);
				w.Put('.');
			}
		}

		const char* name = api.class_get_name(klass);
		if (name) {
			const size_t rawLen = std::strlen(name);
			w.Put(name, stripArity ? StripGenericArityLen(name, rawLen) : rawLen);
		}
	}

	namespace
	{
		void WriteReadableTypeImpl(SharedContext& sc, Writer& w, const RtType* type, int depth, bool qualified)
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
				WriteReadableTypeImpl(sc, w, static_cast<const RtType*>(TypeData(type)), depth + 1, qualified);
				w.Lit("[]");
				return;
			case Kind::Array: {
				const auto* array = static_cast<const ArrayTypeView*>(TypeData(type));
				if (!array) {
					w.Lit("UnknownType[]");
					return;
				}
				WriteReadableTypeImpl(sc, w, array->elementType, depth + 1, qualified);
				w.Put('[');
				for (uint8_t r = 1; r < array->rank; ++r)
					w.Put(',');
				w.Put(']');
				return;
			}
			case Kind::Ptr: {
				const auto* elem = static_cast<const RtType*>(TypeData(type));
				if (elem) {
					WriteReadableTypeImpl(sc, w, elem, depth + 1, qualified);
					w.Put('*');
				} else {
					w.Lit("Void*");
				}
				return;
			}
			case Kind::Var:
			case Kind::MVar: {
				const CachedTypeInfo& info = GetTypeInfo(sc, type);
				if (info.name && *info.name)
					w.Put(info.name, info.nameLen);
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
				RtClass* klass = generic->cachedClass ? generic->cachedClass : GetTypeInfo(sc, type).klass;
				if (klass) {
					if (qualified)
						WriteQualifiedClassName(sc.api, w, klass, true);
					else
						WriteClassName(sc.api, w, klass, true);
				} else {
					w.Lit("UnknownType");
				}

				w.Put('<');
				const GenericInstView* inst = generic->classInst;
				if (inst && inst->argv) {
					for (uint32_t i = 0; i < inst->argc; ++i) {
						if (i)
							w.Lit(", ");
						WriteReadableTypeImpl(sc, w, inst->argv[i], depth + 1, qualified);
					}
				}
				w.Put('>');
				return;
			}
			default: {
				const CachedTypeInfo& info = GetTypeInfo(sc, type);
				if (info.klass) {
					if (qualified)
						WriteQualifiedClassName(sc.api, w, info.klass, false);
					else
						WriteClassName(sc.api, w, info.klass, false);
				} else {
					w.Lit("UnknownType");
				}
				return;
			}
			}
		}
	}

	void WriteReadableType(SharedContext& sc, Writer& w, const RtType* type, int depth)
	{
		WriteReadableTypeImpl(sc, w, type, depth, false);
	}

	void WriteQualifiedReadableType(SharedContext& sc, Writer& w, const RtType* type, int depth)
	{
		WriteReadableTypeImpl(sc, w, type, depth, true);
	}

	void WritePatternName(Writer& w, const char* name)
	{
		if (!name || IsObfuscated(name)) {
			w.Lit("nullptr");
			return;
		}
		w.Put(name);
	}

	void WritePatternType(SharedContext& sc, Writer& w, const RtType* type, int depth)
	{
		if (!type || depth > 32) {
			w.Lit("nullptr");
			return;
		}

		const uint32_t kind = TypeKind(type);
		const bool byRef = IsByRef(sc.api, type);

		if (kind == Kind::Var || kind == Kind::MVar) {
			w.Lit("nullptr");
			if (byRef)
				w.Put('&');
			return;
		}

		if (kind == Kind::SzArray) {
			const auto* elem = static_cast<const RtType*>(TypeData(type));
			if (elem)
				WritePatternType(sc, w, elem, depth + 1);
			else
				w.Lit("nullptr");
			w.Lit("[]");
			if (byRef)
				w.Put('&');
			return;
		}

		if (kind == Kind::Array) {
			const auto* array = static_cast<const ArrayTypeView*>(TypeData(type));
			if (array) {
				if (array->elementType)
					WritePatternType(sc, w, array->elementType, depth + 1);
				else
					w.Lit("nullptr");
				const uint8_t rank = array->rank > 0 ? array->rank : 1;
				w.Put('[');
				for (uint8_t r = 1; r < rank; ++r)
					w.Put(',');
				w.Put(']');
			} else {
				w.Lit("nullptr[]");
			}
			if (byRef)
				w.Put('&');
			return;
		}

		if (kind == Kind::Ptr) {
			const auto* elem = static_cast<const RtType*>(TypeData(type));
			if (elem) {
				WritePatternType(sc, w, elem, depth + 1);
				w.Put('*');
			} else {
				w.Lit("void*");
			}
			if (byRef)
				w.Put('&');
			return;
		}

		if (const char* primitive = PrimitiveName(kind)) {
			w.Put(primitive);
			if (byRef)
				w.Put('&');
			return;
		}

		const CachedTypeInfo& info = GetTypeInfo(sc, type);
		if (!info.klass) {
			w.Lit("nullptr");
			if (byRef)
				w.Put('&');
			return;
		}
		if (info.isEnum) {
			w.Lit("ENUM");
			if (byRef)
				w.Put('&');
			return;
		}

		if (info.isObfuscatedPattern) {
			w.Lit("nullptr");
		} else {
			WriteClassName(sc.api, w, info.klass, kind == Kind::GenericInst);
		}

		if (kind == Kind::GenericInst) {
			w.Put('<');
			const auto* generic = static_cast<const GenericClassView*>(TypeData(type));
			const GenericInstView* inst = generic ? generic->classInst : nullptr;
			if (inst && inst->argv && inst->argc > 0 && inst->argc <= 64) {
				for (uint32_t i = 0; i < inst->argc; ++i) {
					if (i)
						w.Lit(", ");
					WritePatternType(sc, w, inst->argv[i], depth + 1);
				}
			}
			w.Put('>');
		}

		if (byRef)
			w.Put('&');
	}

	void WriteFieldPatternBody(SharedContext& sc, Writer& w, const FieldEntry& f)
	{
		w.Put('{');
		WriteFieldModifiers(w, f.flags, false);
		w.Lit(", ");
		WritePatternType(sc, w, f.type);
		w.Lit(", ");
		WritePatternName(w, f.name);
		w.Put('}');
	}

	void WriteMethodPatternBody(SharedContext& sc, Writer& w, uint32_t flags, const RtType* returnType,
	                            const char* methodName, const RtType* const* paramTypes, size_t paramCount)
	{
		w.Put('{');
		WriteMethodModifiers(w, flags, false);
		w.Lit(", ");
		WritePatternType(sc, w, returnType);
		w.Lit(", ");
		WritePatternName(w, methodName);
		w.Lit(", {");
		for (size_t i = 0; i < paramCount; ++i) {
			if (i)
				w.Lit(", ");
			WritePatternType(sc, w, paramTypes[i]);
		}
		w.Lit("}}");
	}

	bool IsProbableMethodDef(const Api& api, const RtMethod* method, uint32_t& outToken)
	{
		if (!method || !api.method_get_token)
			return false;
		if (api.method_is_generic && api.method_is_generic(method))
			return false;
		outToken = api.method_get_token(method);
		return outToken != 0 && (outToken >> 24) == 0x06u;
	}

	size_t FindTokenOffset(const Api& api, const RtMethod* method)
	{
		uint32_t token = 0;
		if (!IsProbableMethodDef(api, method, token))
			return 0;

		uint32_t iflags = 0;
		const uint32_t flags = api.method_get_flags(method, &iflags);
		const auto* bytes = reinterpret_cast<const uint8_t*>(method);

#if SX_ARCH_64BIT
		static constexpr size_t kKnownOffsets[] = {0x40, 0x44, 0x48, 0x38};
#else
		static constexpr size_t kKnownOffsets[] = {0x20, 0x24, 0x28, 0x1C};
#endif

		for (const size_t offset : kKnownOffsets) {
			uint32_t t = 0;
			uint16_t f = 0;
			uint16_t fi = 0;
			std::memcpy(&t, bytes + offset, sizeof(t));
			std::memcpy(&f, bytes + offset + 4, sizeof(f));
			std::memcpy(&fi, bytes + offset + 6, sizeof(fi));
			if (t == token && f == static_cast<uint16_t>(flags) && fi == static_cast<uint16_t>(iflags))
				return offset;
		}
		return 0;
	}

	bool ReadSlot(SharedContext& sc, const RtMethod* method, uint16_t& slot)
	{
		uint32_t token = 0;
		if (!IsProbableMethodDef(sc.api, method, token))
			return false;

		if (!sc.tokenProbed) {
			sc.tokenProbed = true;
			sc.tokenOffset = FindTokenOffset(sc.api, method);
		}
		if (!sc.tokenOffset)
			return false;

		const auto* bytes = reinterpret_cast<const uint8_t*>(method);
		uint32_t stored = 0;
		std::memcpy(&stored, bytes + sc.tokenOffset, sizeof(stored));
		if (stored != token)
			return false;

		std::memcpy(&slot, bytes + sc.tokenOffset + 8, sizeof(slot));
		return slot != 0xFFFFu;
	}

	size_t FindMethodIndex(SharedContext& sc, const RtMethod* method, size_t& hint)
	{
		const size_t count = sc.methods.size();
		if (!method || !count)
			return SIZE_MAX;

		if (count <= 64) {
			const size_t start = hint < count ? hint : 0;
			for (size_t i = start; i < count; ++i) {
				if (sc.methods[i] == method) {
					hint = i + 1;
					return i;
				}
			}
			for (size_t i = 0; i < start; ++i) {
				if (sc.methods[i] == method) {
					hint = i + 1;
					return i;
				}
			}
			return SIZE_MAX;
		}

		if (!sc.methodIndexMapBuilt) {
			sc.methodIndexMap.Clear();
			sc.methodIndexMap.Reserve(count);
			for (size_t i = 0; i < count; ++i)
				sc.methodIndexMap.Insert(sc.methods[i], size_t(i));
			sc.methodIndexMapBuilt = true;
		}

		if (size_t* found = sc.methodIndexMap.Find(method))
			return *found;
		return SIZE_MAX;
	}

	void CollectClassData(SharedContext& sc, RtClass* klass, uint32_t id, size_t classIndex, const char* imageName)
	{
		const Api& api = sc.api;
		sc.klass = klass;
		sc.imageName = imageName ? imageName : "";
		sc.id = id;
		sc.classIndex = classIndex;
		sc.fields.clear();
		sc.methods.clear();
		sc.properties.clear();
		sc.events.clear();
		sc.interfaces.clear();
		sc.methodIndexMapBuilt = false;
		sc.fieldPatterns.clear();
		sc.methodPatterns.clear();
		sc.classFieldPattern = PatternSpan{};
		sc.classPatternCollisions = 0;

		sc.flags = static_cast<uint32_t>(api.class_get_flags(klass));
		sc.isValueType = api.class_is_valuetype(klass);
		sc.isEnum = api.class_is_enum(klass);
		sc.isInterface = (sc.flags & TypeAttr::Interface) != 0u;
		sc.enumKind = sc.isEnum ? EnumBaseKind(api, klass) : 0u;
		sc.parent = api.class_get_parent(klass);
		sc.declaringType = api.class_get_declaring_type ? api.class_get_declaring_type(klass) : nullptr;
		sc.token = api.class_get_type_token ? api.class_get_type_token(klass) : 0u;
		sc.dataSize = api.class_get_data_size ? api.class_get_data_size(klass) : 0u;
		sc.instanceSize =
		    (api.class_instance_size && !sc.isInterface) ? static_cast<uint32_t>(api.class_instance_size(klass)) : 0u;

		void* iter = nullptr;
		while (RtClass* itf = api.class_get_interfaces(klass, &iter))
			sc.interfaces.push_back(itf);

		iter = nullptr;
		while (RtField* field = api.class_get_fields(klass, &iter)) {
			sc.fields.push_back(FieldEntry{
			    field,
			    static_cast<uint32_t>(api.field_get_flags(field)),
			    api.field_get_type(field),
			    api.field_get_name(field),
			});
		}

		iter = nullptr;
		while (const RtMethod* method = api.class_get_methods(klass, &iter))
			sc.methods.push_back(method);

		iter = nullptr;
		while (const RtProperty* prop = api.class_get_properties(klass, &iter))
			sc.properties.push_back(const_cast<RtProperty*>(prop));

		if (api.class_get_events) {
			iter = nullptr;
			while (const EventView* ev = api.class_get_events(klass, &iter))
				sc.events.push_back(ev);
		}
	}

	void BuildAndLintPatterns(SharedContext& sc, bool buildFields, bool buildMethods, bool lintFields, bool lintMethods)
	{
		sc.patternWriter.ResetBuffer();
		sc.fieldPatterns.clear();
		sc.methodPatterns.clear();
		sc.classFieldPattern = PatternSpan{};
		sc.classPatternCollisions = 0;

		if (buildFields) {
			const size_t fc = sc.fields.size();
			sc.fieldPatterns.resize(fc);
			size_t totalFieldBytes = 2; // '{' + '}'
			for (size_t i = 0; i < fc; ++i) {
				const uint32_t start = static_cast<uint32_t>(sc.patternArena.size());
				WriteFieldPatternBody(sc, sc.patternWriter, sc.fields[i]);
				sc.patternWriter.FlushBuffer();
				const uint32_t len = static_cast<uint32_t>(sc.patternArena.size()) - start;
				const uint64_t h = HashFnv1a64(sc.patternArena.data() + start, len);
				sc.fieldPatterns[i] = PatternSpan{start, len, h, 1};
				if (i)
					totalFieldBytes += 2;
				totalFieldBytes += len;
			}

			if (lintFields && fc > 1) {
				sc.collisionTable.Clear();
				sc.collisionTable.Reserve(fc);
				const char* base = sc.patternArena.data();
				for (const PatternSpan& sp : sc.fieldPatterns)
					sc.collisionTable.Add(base, sp.offset, sp.length, sp.hash);
				for (PatternSpan& sp : sc.fieldPatterns) {
					sp.count = sc.collisionTable.LookupCount(base, sp.offset, sp.length, sp.hash);
					if (sp.count > 1)
						++sc.classPatternCollisions;
				}
			}

			// Build class-wide FieldPattern without self-aliasing std::vector::insert UB ([sequence.reqmts]).
			const uint32_t cfpStart = static_cast<uint32_t>(sc.patternArena.size());
			sc.patternArena.resize(static_cast<size_t>(cfpStart) + totalFieldBytes);
			char* const base = sc.patternArena.data();
			char* dst = base + cfpStart;
			*dst++ = '{';
			for (size_t i = 0; i < fc; ++i) {
				if (i) {
					*dst++ = ',';
					*dst++ = ' ';
				}
				const PatternSpan& sp = sc.fieldPatterns[i];
				if (sp.length > 0) {
					std::memcpy(dst, base + sp.offset, sp.length);
					dst += sp.length;
				}
			}
			*dst++ = '}';
			const uint32_t cfpLen = static_cast<uint32_t>(dst - (base + cfpStart));
			sc.classFieldPattern = PatternSpan{cfpStart, cfpLen, HashFnv1a64(base + cfpStart, cfpLen), 1};
		}

		if (buildMethods) {
			const size_t mc = sc.methods.size();
			sc.methodPatterns.resize(mc);
			for (size_t i = 0; i < mc; ++i) {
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

				const uint32_t start = static_cast<uint32_t>(sc.patternArena.size());
				WriteMethodPatternBody(sc, sc.patternWriter, flags, returnType, methodName, sc.paramTypes.data(),
				                       sc.paramTypes.size());
				sc.patternWriter.FlushBuffer();
				const uint32_t len = static_cast<uint32_t>(sc.patternArena.size()) - start;
				const uint64_t h = HashFnv1a64(sc.patternArena.data() + start, len);
				sc.methodPatterns[i] = PatternSpan{start, len, h, 1};
			}

			if (lintMethods && mc > 1) {
				sc.collisionTable.Clear();
				sc.collisionTable.Reserve(mc);
				const char* base = sc.patternArena.data();
				for (const PatternSpan& sp : sc.methodPatterns)
					sc.collisionTable.Add(base, sp.offset, sp.length, sp.hash);
				for (PatternSpan& sp : sc.methodPatterns) {
					sp.count = sc.collisionTable.LookupCount(base, sp.offset, sp.length, sp.hash);
					if (sp.count > 1)
						++sc.classPatternCollisions;
				}
			}
		}
	}

	void PopulateClassSummary(SharedContext& sc, ClassSummary& out)
	{
		sc.summaryWriter.ResetBuffer();

		const size_t fullNameOff = sc.summaryArena.size();
		WriteQualifiedClassName(sc.api, sc.summaryWriter, sc.klass, false);
		sc.summaryWriter.FlushBuffer();
		sc.summaryArena.push_back('\0');

		size_t declOff = SIZE_MAX;
		if (sc.declaringType) {
			declOff = sc.summaryArena.size();
			WriteQualifiedClassName(sc.api, sc.summaryWriter, sc.declaringType, false);
			sc.summaryWriter.FlushBuffer();
			sc.summaryArena.push_back('\0');
		}

		size_t parentOff = SIZE_MAX;
		if (sc.parent) {
			parentOff = sc.summaryArena.size();
			WriteQualifiedClassName(sc.api, sc.summaryWriter, sc.parent, false);
			sc.summaryWriter.FlushBuffer();
			sc.summaryArena.push_back('\0');
		}

		const size_t fpOff = sc.summaryArena.size();
		if (sc.classFieldPattern.length > 0 &&
		    static_cast<size_t>(sc.classFieldPattern.offset) + sc.classFieldPattern.length <= sc.patternArena.size()) {
			const char* src = sc.patternArena.data() + sc.classFieldPattern.offset;
			sc.summaryArena.insert(sc.summaryArena.end(), src, src + sc.classFieldPattern.length);
		}
		sc.summaryArena.push_back('\0');

		const char* base = sc.summaryArena.data();
		const char* ns = sc.api.class_get_namespace(sc.klass);
		const char* name = sc.api.class_get_name(sc.klass);

		out = ClassSummary{};
		out.Id = sc.id;
		out.ClassIndex = static_cast<uint32_t>(sc.classIndex);
		out.Image = sc.imageName ? sc.imageName : "";
		out.Namespace = ns ? ns : "";
		out.Name = name ? name : "";
		out.FullName = base + fullNameOff;
		out.DeclaringType = (declOff != SIZE_MAX) ? (base + declOff) : nullptr;
		out.Parent = (parentOff != SIZE_MAX) ? (base + parentOff) : nullptr;
		out.Flags = sc.flags;
		out.Token = sc.token;
		out.InstanceSize = sc.instanceSize;
		out.FieldCount = static_cast<uint32_t>(sc.fields.size());
		out.MethodCount = static_cast<uint32_t>(sc.methods.size());
		out.PropertyCount = static_cast<uint32_t>(sc.properties.size());
		out.EventCount = static_cast<uint32_t>(sc.events.size());
		out.PatternCollisions = sc.classPatternCollisions;
		out.IsEnum = sc.isEnum;
		out.IsValueType = sc.isValueType;
		out.IsInterface = sc.isInterface;
		out.FieldPattern = base + fpOff;
	}

	/************** FILE / TIME / LOG **************/

	namespace
	{
		void EnsureDirectoryTree(const char* filePath) noexcept
		{
			if (!filePath || !*filePath)
				return;

			char dirBuf[1024];
			const size_t len = std::strlen(filePath);
			if (len == 0 || len >= sizeof(dirBuf))
				return;
			std::memcpy(dirBuf, filePath, len + 1);

			// Strip filename component (create every parent directory up to the final '/' or '\\').
			char* lastSlash = nullptr;
			for (size_t i = 0; i < len; ++i) {
				if (dirBuf[i] == '/' || dirBuf[i] == '\\')
					lastSlash = dirBuf + i;
			}
			if (!lastSlash || lastSlash == dirBuf)
				return;
			*lastSlash = '\0';

			const size_t dirLen = static_cast<size_t>(lastSlash - dirBuf);
			for (size_t i = 1; i <= dirLen; ++i) {
				const char ch = dirBuf[i];
				if (ch == '/' || ch == '\\' || ch == '\0') {
#if SX_PLATFORM_WINDOWS
					if (i == 2 && dirBuf[1] == ':')
						continue;
					dirBuf[i] = '\0';
					wchar_t wdir[1024];
					if (ToWide(dirBuf, wdir, 1024))
						CreateDirectoryW(wdir, nullptr);
					dirBuf[i] = ch;
#else
					dirBuf[i] = '\0';
					mkdir(dirBuf, 0755);
					dirBuf[i] = ch;
#endif
				}
			}
		}
	}

	bool BuildOutputPath(const char* outputPath, const char* baseName, const char* version, bool versionInName,
	                     char* out, size_t outSize, const char* extension)
	{
		if (!out || !outSize || !baseName)
			return false;
		if (!extension || !*extension)
			extension = ".cs";
		if (!outputPath || !*outputPath)
			outputPath = "./";

		char path[1024];
		size_t len = std::strlen(outputPath);
		if (len == 0 || len + 1 >= sizeof(path))
			return false;
		std::memcpy(path, outputPath, len + 1);

		bool isFolder = path[len - 1] == '/' || path[len - 1] == '\\';

#if SX_PLATFORM_WINDOWS
		wchar_t wide[1024];
		if (!isFolder && ToWide(path, wide, 1024)) {
			const DWORD attributes = GetFileAttributesW(wide);
			isFolder = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
			if (isFolder) {
				if (len + 2 >= sizeof(path))
					return false;
				path[len++] = '\\';
				path[len] = '\0';
			}
		}
#else
		if (!isFolder) {
			struct stat st{};
			if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
				isFolder = true;
				if (len + 2 >= sizeof(path))
					return false;
				path[len++] = '/';
				path[len] = '\0';
			}
		}
#endif

		if (isFolder) {
#if SX_PLATFORM_WINDOWS
			if (ToWide(path, wide, 1024))
				CreateDirectoryW(wide, nullptr);
#else
			mkdir(path, 0755);
#endif

			auto append = [&](char c) -> bool {
				if (len + 1 >= sizeof(path))
					return false;
				path[len++] = c;
				path[len] = '\0';
				return true;
			};

			for (const char* p = baseName; *p; ++p) {
				if (!append(*p))
					return false;
			}

			if (versionInName && version && *version) {
				if (!append('-'))
					return false;
				for (const char* p = version; *p; ++p) {
					const unsigned char c = static_cast<unsigned char>(*p);
					const bool invalid = c < 0x20u || std::strchr("\\/:*?\"<>|", c) != nullptr;
					if (!append(invalid ? '_' : char(c)))
						return false;
				}
			}

			for (const char* p = extension; *p; ++p) {
				if (!append(*p))
					return false;
			}
		}

#if SX_PLATFORM_WINDOWS
		wchar_t full[1024];
		if (!ToWide(path, wide, 1024))
			return false;
		const DWORD fullLen = GetFullPathNameW(wide, 1024, full, nullptr);
		if (!fullLen || fullLen >= 1024)
			return false;

		if (WideCharToMultiByte(CP_UTF8, 0, full, -1, out, static_cast<int>(outSize), nullptr, nullptr) <= 0)
			return false;
		EnsureDirectoryTree(out);
		return true;
#else
		EnsureDirectoryTree(path);
		// Resolve absolute path on POSIX without requiring the target file to exist yet.
		const char* slash = std::strrchr(path, '/');
		char resolvedDir[PATH_MAX];
		if (slash) {
			char dirPart[1024];
			const size_t dirLen = (slash == path) ? 1 : static_cast<size_t>(slash - path);
			if (dirLen >= sizeof(dirPart))
				return false;
			std::memcpy(dirPart, path, dirLen);
			dirPart[dirLen] = '\0';

			if (realpath(dirPart, resolvedDir)) {
				const int n = (resolvedDir[0] == '/' && resolvedDir[1] == '\0')
				                  ? std::snprintf(out, outSize, "/%s", slash + 1)
				                  : std::snprintf(out, outSize, "%s/%s", resolvedDir, slash + 1);
				return n > 0 && static_cast<size_t>(n) < outSize;
			}
		}

		if (path[0] == '/') {
			const int n = std::snprintf(out, outSize, "%s", path);
			return n > 0 && static_cast<size_t>(n) < outSize;
		}

		if (getcwd(resolvedDir, sizeof(resolvedDir))) {
			const int n = (resolvedDir[0] == '/' && resolvedDir[1] == '\0')
			                  ? std::snprintf(out, outSize, "/%s", path)
			                  : std::snprintf(out, outSize, "%s/%s", resolvedDir, path);
			return n > 0 && static_cast<size_t>(n) < outSize;
		}

		const int n = std::snprintf(out, outSize, "%s", path);
		return n > 0 && static_cast<size_t>(n) < outSize;
#endif
	}

	double NowSeconds() noexcept
	{
		using Clock = std::chrono::steady_clock;
		return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
	}

	void Log(LogCallback log, const char* format, ...)
	{
		if (!log)
			return;

		char line[1024];
		va_list args;
		va_start(args, format);
		std::vsnprintf(line, sizeof(line), format, args);
		va_end(args);
		log(line);
	}

	void Fail(Result& result, LogCallback log, const char* format, ...)
	{
		va_list args;
		va_start(args, format);
		std::vsnprintf(result.Error, sizeof(result.Error), format, args);
		va_end(args);

		result.Success = false;
		Log(log, "[SxDumper] error: %s", result.Error);
	}
}
