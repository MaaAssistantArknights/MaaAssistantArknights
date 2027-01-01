#!/bin/bash
set -euo pipefail

source_dir="$(cd "$(dirname "$0")" && pwd)"
build_dir="${BRIDGE_BUILD_DIR:-$PWD/build/ArknightsBridge}"
destination="${BRIDGE_OUTPUT_DIR:-$build_dir}"
mkdir -p "$build_dir" "$destination"
destination="$(cd "$destination" && pwd)"
cd "$build_dir"
stage="$(mktemp -d "$destination/.build.XXXXXX")"
trap 'rm -rf "$stage"' EXIT

download() {
    local filename="$1" digest="$2" url="$3"
    if [[ ! -f "$filename" ]]; then
        curl --fail --silent --show-error --location --retry 2 "$url" -o "$stage/$filename"
        printf '%s  %s\n' "$digest" "$stage/$filename" | shasum -a 256 -c -
        mv "$stage/$filename" "$filename"
        return
    fi
    printf '%s  %s\n' "$digest" "$filename" | shasum -a 256 -c -
}

download MaaFramework-rc.zip caed746cf666b40af3d63a1803824c22c42f426dc0895f65c8550b0a303d507b \
    https://github.com/MaaXYZ/MaaFramework/releases/download/v6.1.0-rc.1/MAA-macos-aarch64-v6.1.0-rc.1.zip
download maadeps.tar.xz 18a6ed056264f64f358dace52d45780ebf1b26943edef6df982d137d62333caf \
    https://github.com/MaaXYZ/MaaDeps/releases/download/v3.0.2/MaaDeps-arm64-osx.tar.xz

unzip -oq MaaFramework-rc.zip 'bin/*.dylib' 'include/*' 'LICENSE.md' 'share/licenses/XDeviceBridge/COPYING.GPLv3' -d "$stage/framework"
tar -xJf maadeps.tar.xz -C "$stage" ./vcpkg/installed/maa-arm64-osx/include/opencv4 ./vcpkg/installed/maa-arm64-osx/share/opencv4/copyright
opencv="$stage/vcpkg/installed/maa-arm64-osx"
contents="$stage/方舟直连.app/Contents"
mkdir -p "$contents/Frameworks" "$contents/MacOS" "$contents/Resources/Licenses"
cp "$source_dir/Info.plist" "$contents/Info.plist"
cp "$stage/framework/LICENSE.md" "$contents/Resources/Licenses/MaaFramework-LGPLv3.md"
cp "$opencv/share/opencv4/copyright" "$contents/Resources/Licenses/OpenCV.txt"
cp "$stage/framework/share/licenses/XDeviceBridge/COPYING.GPLv3" "$contents/Resources/Licenses/GPL-3.0.txt"
mkdir "$stage/Bridge.iconset"
xcrun swift "$source_dir/Tools/Icon.swift" "$stage/Bridge.iconset"
iconutil -c icns "$stage/Bridge.iconset" -o "$contents/Resources/Bridge.icns"
for library in MaaMacOSControlUnit MaaControlUnit MaaUtils opencv_world4.4.12.0; do
    binary="lib${library}.dylib"
    cp "$stage/framework/bin/$binary" "$contents/Frameworks/"
    codesign --force --sign - --timestamp=none "$contents/Frameworks/$binary"
done

cpp_flags=(-g -O0)
swift_flags=(-g -Onone -D DEBUG)
if [[ "${CONFIGURATION:-Debug}" == Release ]]; then
    cpp_flags=(-O2)
    swift_flags=(-O)
fi
xcrun clang++ "${cpp_flags[@]}" -std=c++20 -target arm64-apple-macos14.0 -I"$stage/framework/include" \
    -I"$opencv/include/opencv4" -c "$source_dir/Native.cpp" -o "$stage/Native.o"
xcrun swiftc "${swift_flags[@]}" -swift-version 5 -target arm64-apple-macos14.0 -parse-as-library \
    -import-objc-header "$source_dir/Native.h" "$source_dir/"*.swift "$stage/Native.o" \
    -L"$contents/Frameworks" -lMaaMacOSControlUnit -lMaaControlUnit -lMaaUtils -lopencv_world4.4.12.0 -lc++ \
    -Xlinker -rpath -Xlinker @executable_path/../Frameworks -o "$contents/MacOS/ArknightsBridge"
codesign --force --sign - --timestamp=none "$stage/方舟直连.app"
codesign --verify --deep --strict "$stage/方舟直连.app"
xcrun swift - "$stage/方舟直连.app" "$destination/方舟直连.app" <<'SWIFT'
import Foundation

let built = URL(fileURLWithPath: CommandLine.arguments[1])
let output = URL(fileURLWithPath: CommandLine.arguments[2])
let files = FileManager.default
if files.fileExists(atPath: output.path) {
    guard Bundle(url: output)?.bundleIdentifier == "local.arknights.MaaBridge" else {
        print("同名文件已存在，请指定其他 BRIDGE_OUTPUT_DIR。")
        exit(1)
    }
    _ = try files.replaceItemAt(output, withItemAt: built)
} else {
    try files.moveItem(at: built, to: output)
}
print("已生成 \(output.path)")
SWIFT
