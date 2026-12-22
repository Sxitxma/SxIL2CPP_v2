#!/usr/bin/env bash
# =============================================================================
# SxIL2CPP_v2 — Prebuild Static Dobby (libdobby.a) Cache Helper (Bash)
# =============================================================================
# Builds static libdobby.a for Android NDK ABIs and/or Linux architectures and
# places outputs into <out>/<abi_or_arch>/libdobby.a for SX_DOBBY_PREBUILT_DIR.
#
# Usage:
#   ./scripts/prebuild_dobby.sh --target android --abis "arm64-v8a armeabi-v7a x86_64" --out ./dobby_prebuilt
#   ./scripts/prebuild_dobby.sh --target linux   --arches "x86_64 aarch64" --out ./dobby_prebuilt
#   ./scripts/prebuild_dobby.sh --target all     --out ./dobby_prebuilt
#
# Then pass to CMake:
#   cmake -DSX_DOBBY_PREBUILT_DIR="$(pwd)/dobby_prebuilt" ...
# Or to ndk-build (Android.mk):
#   ndk-build SX_DOBBY_PREBUILT_DIR="$(pwd)/dobby_prebuilt"
# =============================================================================

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
DOBBY_SRC="${REPO_ROOT}/third_party/dobby"

TARGET="android"
OUT_DIR="${REPO_ROOT}/dobby_prebuilt"
ANDROID_ABIS="arm64-v8a armeabi-v7a x86_64"
LINUX_ARCHES="$(uname -m)"
ANDROID_API="24"
NDK_DIR="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-${ANDROID_NDK_LATEST_HOME:-}}}"
BUILD_TYPE="Release"
JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"

usage() {
    cat <<EOF
Usage: $(basename "$0") [options]

Options:
  --target <android|linux|all>   Target platform(s) to prebuild (default: android)
  --abis "<abi1 abi2 ...>"       Android ABIs (default: "arm64-v8a armeabi-v7a x86_64")
  --arches "<arch1 arch2 ...>"   Linux arches: x86_64, aarch64 (default: host arch)
  --api <level>                  Android API level (default: 24)
  --ndk <path>                   Android NDK root (default: \$ANDROID_NDK_HOME / \$ANDROID_NDK_ROOT)
  --out <dir>                    Output directory for SX_DOBBY_PREBUILT_DIR (default: ./dobby_prebuilt)
  --build-type <Release|Debug>   CMake build type (default: Release)
  -j, --jobs <N>                 Parallel build jobs (default: ${JOBS})
  -h, --help                     Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --target)     TARGET="$2"; shift 2 ;;
        --abis)       ANDROID_ABIS="$2"; shift 2 ;;
        --arches)     LINUX_ARCHES="$2"; shift 2 ;;
        --api)        ANDROID_API="$2"; shift 2 ;;
        --ndk)        NDK_DIR="$2"; shift 2 ;;
        --out)        OUT_DIR="$2"; shift 2 ;;
        --build-type) BUILD_TYPE="$2"; shift 2 ;;
        -j|--jobs)    JOBS="$2"; shift 2 ;;
        -h|--help)    usage; exit 0 ;;
        *)
            echo "ERROR: Unknown argument: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

if [[ ! -f "${DOBBY_SRC}/CMakeLists.txt" ]]; then
    echo "ERROR: Vendored Dobby not found at ${DOBBY_SRC}" >&2
    exit 1
fi

mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

TMP_ROOT="$(mktemp -d "${TMPDIR:-/tmp}/sx_prebuild_dobby.XXXXXX")"
trap 'rm -rf "${TMP_ROOT}"' EXIT

GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1; then
    GENERATOR_ARGS=(-G Ninja)
fi

build_android() {
    if [[ -z "${NDK_DIR}" || ! -f "${NDK_DIR}/build/cmake/android.toolchain.cmake" ]]; then
        echo "ERROR: Android NDK toolchain not found. Set ANDROID_NDK_HOME or pass --ndk <path>." >&2
        exit 1
    fi
    local toolchain="${NDK_DIR}/build/cmake/android.toolchain.cmake"

    for abi in ${ANDROID_ABIS}; do
        echo "==> Building static libdobby.a for Android (${abi}, android-${ANDROID_API})..."
        local bdir="${TMP_ROOT}/android-${abi}"
        cmake -S "${DOBBY_SRC}" -B "${bdir}" \
            "${GENERATOR_ARGS[@]}" \
            -DCMAKE_TOOLCHAIN_FILE="${toolchain}" \
            -DANDROID_ABI="${abi}" \
            -DANDROID_PLATFORM="android-${ANDROID_API}" \
            -DANDROID_STL=c++_static \
            -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
            -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
            -DDOBBY_DEBUG=OFF \
            -DDOBBY_BUILD_EXAMPLE=OFF \
            -DDOBBY_BUILD_TEST=OFF
        cmake --build "${bdir}" --target dobby_static -j "${JOBS}"

        local out_abi="${OUT_DIR}/${abi}"
        mkdir -p "${out_abi}"
        cp "${bdir}/libdobby.a" "${out_abi}/libdobby.a"
        echo "    Installed: ${out_abi}/libdobby.a"
    done
}

build_linux() {
    local host_arch
    host_arch="$(uname -m)"

    for arch in ${LINUX_ARCHES}; do
        echo "==> Building static libdobby.a for Linux (${arch})..."
        local bdir="${TMP_ROOT}/linux-${arch}"
        local extra_args=(
            -DCMAKE_SYSTEM_NAME=Linux
            -DCMAKE_SYSTEM_PROCESSOR="${arch}"
            -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"
            -DCMAKE_POSITION_INDEPENDENT_CODE=ON
            -DDOBBY_DEBUG=OFF
            -DDOBBY_BUILD_EXAMPLE=OFF
            -DDOBBY_BUILD_TEST=OFF
        )

        if [[ "${arch}" != "${host_arch}" ]]; then
            case "${arch}" in
                aarch64|arm64)
                    extra_args+=(
                        -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc
                        -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++
                        -DCMAKE_ASM_COMPILER=aarch64-linux-gnu-gcc
                    )
                    ;;
                x86_64|amd64)
                    extra_args+=(
                        -DCMAKE_C_COMPILER=x86_64-linux-gnu-gcc
                        -DCMAKE_CXX_COMPILER=x86_64-linux-gnu-g++
                        -DCMAKE_ASM_COMPILER=x86_64-linux-gnu-gcc
                    )
                    ;;
                *)
                    echo "ERROR: Unsupported Linux cross-compile arch '${arch}'. Configure CC/CXX manually." >&2
                    exit 1
                    ;;
            esac
        fi

        cmake -S "${DOBBY_SRC}" -B "${bdir}" "${GENERATOR_ARGS[@]}" "${extra_args[@]}"
        cmake --build "${bdir}" --target dobby_static -j "${JOBS}"

        local out_arch="${OUT_DIR}/${arch}"
        mkdir -p "${out_arch}"
        cp "${bdir}/libdobby.a" "${out_arch}/libdobby.a"
        echo "    Installed: ${out_arch}/libdobby.a"
    done
}

case "${TARGET}" in
    android) build_android ;;
    linux)   build_linux ;;
    all)     build_android; build_linux ;;
    *)
        echo "ERROR: Invalid --target '${TARGET}' (expected: android, linux, or all)" >&2
        exit 1
        ;;
esac

echo ""
echo "Done! Pass to CMake:"
echo "  -DSX_DOBBY_PREBUILT_DIR=\"${OUT_DIR}\""
echo "Or to ndk-build:"
echo "  SX_DOBBY_PREBUILT_DIR=\"${OUT_DIR}\""
