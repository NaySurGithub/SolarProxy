set -euo pipefail
version=$(sed -nE 's/^project\(SolarProxy VERSION ([0-9]+\.[0-9]+\.[0-9]+) LANGUAGES.*$/\1/p' CMakeLists.txt)
if [[ -z "$version" || "v$version" != "$GITHUB_REF_NAME" ]]; then
  echo "::error::Release tag must match the version in CMakeLists.txt"
  exit 1
fi

platform_args=(-DZLIB_USE_STATIC_LIBS=ON)
case "$RUNNER_OS" in
  Windows) platform_args+=(-DCMAKE_EXE_LINKER_FLAGS=-static) ;;
  macOS) platform_args=(-DZLIB_USE_STATIC_LIBS=OFF "-DOPENSSL_ROOT_DIR=$(brew --prefix openssl@3)" -DCMAKE_OSX_ARCHITECTURES=arm64) ;;
esac

cmake --preset desktop -DSOLAR_BUILD_HOSTED=OFF -DOPENSSL_USE_STATIC_LIBS=ON "${platform_args[@]}"
cmake --build --preset desktop --target SolarProxy
binary="build/desktop/$BINARY"
actual_version=$("$binary" --version | tr -d '\r')
test "$actual_version" = "$version"
mkdir -p dist
cp "$binary" "dist/$ASSET"
