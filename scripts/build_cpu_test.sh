#!/bin/bash
set -e
# CPU-backend test build script — native x86_64 compilation with ONNX Runtime.
# Uses a separate build directory (build_cpu/) to avoid conflicts with aarch64 builds.

if [ -z "${PROJECT_ROOT_PATH:-}" ]
then
    PROJECT_ROOT_PATH=$(cd `dirname $0`; pwd)/..
fi

BUILD_DIR=${PROJECT_ROOT_PATH}/build_cpu
BUILD_JOBS="${COSMO_BUILD_JOBS:-$(nproc)}"

if [[ ! "${BUILD_JOBS}" =~ ^[1-9][0-9]*$ ]]; then
    echo "ERROR: COSMO_BUILD_JOBS must be a positive integer; got '${BUILD_JOBS}'" >&2
    exit 1
fi

source "$(dirname -- "${BASH_SOURCE[0]}")/build_cpu_cache.sh"
prepare_cpu_openssl_cache "$BUILD_DIR"
mkdir -p "${BUILD_DIR}"

if [ -d "${BUILD_DIR}/tokenizers_source" ] &&
   [ ! -f "${BUILD_DIR}/thirdparty_install/tokenizers/lib/libtokenizers_c.a" ]; then
    echo "Removing stale tokenizers build cache from CPU build directory"
    clean_cpu_external_project "$BUILD_DIR" tokenizers_external
fi

cd "${BUILD_DIR}"

echo "Configuring with tests enabled (CPU backend)..."
echo "Requires: pkg-config and openh264 development package (for x86 realtime OSD H264 encoding)"
echo "Parallel build jobs: ${BUILD_JOBS}"
cmake   -DCMAKE_BUILD_TYPE=Release \
        -U CMAKE_TOOLCHAIN_FILE \
        -DCOSMO_TARGET_ARCH=x86_64 \
        -DCOSMO_NN_USE_SOPHON_BACKEND=OFF \
        -DCOSMO_NN_USE_CPU_BACKEND=ON \
        -DCOSMO_MEDIA_USE_SOPHON_BACKEND=OFF \
        -DCOSMO_MEDIA_USE_CPU_BACKEND=ON \
        -DBUILD_TESTS=ON \
        ..



# Symlink compile_commands.json to project root for IDE and static analysis tools
ln -sf "${BUILD_DIR}/compile_commands.json" "${PROJECT_ROOT_PATH}/compile_commands.json" 2>/dev/null || true

echo "Building cosmo-tests (CPU backend)..."
cmake --build . --target cosmo-tests -j"${BUILD_JOBS}"

echo ""
echo "Build complete: ${BUILD_DIR}/cosmo-tests"
