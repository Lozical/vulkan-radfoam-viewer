#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

ndk=${ANDROID_NDK_HOME:-/usr/lib/android-ndk}
sdk=${ANDROID_SDK_ROOT:-/usr/lib/android-sdk}
scene=${1:-sh_scene.ply}
out=build/android
toolchain="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin"
glue="$ndk/sources/android/native_app_glue"

glm_include=${GLM_INCLUDE_DIR:-/usr/include}
vulkan_include=${VULKAN_INCLUDE_DIR:-/usr/include}

mkdir -p "$out"/{assets,include,lib/arm64-v8a}
ln -sfn "$glm_include/glm" "$out/include/glm"
ln -sfn "$vulkan_include/vulkan" "$out/include/vulkan"

for shader in src/shader/*.comp; do
    glslangValidator -V -DANDROID_VERTEX_CHUNKS=1 "$shader" -o "$out/assets/${shader##*/}.spv"
done
cp "$scene" "$out/assets/scene.ply"
"$toolchain/aarch64-linux-android28-clang" -fPIC -c "$glue/android_native_app_glue.c" -o "$out/glue.o"
"$toolchain/aarch64-linux-android28-clang++" -std=c++2a -O2 -fPIC -shared -static-libstdc++ \
    -DANDROID_VERTEX_CHUNKS=1 '-DRADFOAM_SHADER_DIRECTORY="."' -DVMA_VULKAN_VERSION=1001000 -I"$out/include" -Ilib -Isrc -I"$glue" \
    android/main.cpp android/bonsai_renderer.cpp src/{radfoam,buffer,compute_pipeline,vulkan_context,VmaUsage}.cpp "$out/glue.o" \
    -lvulkan -landroid -llog -o "$out/lib/arm64-v8a/libbonsai.so"

aapt package -f -M android/AndroidManifest.xml -A "$out/assets" -0 ply \
    -I "$sdk/platforms/android-23/android.jar" -F "$out/unsigned.apk"
(cd "$out" && zip -q unsigned.apk lib/arm64-v8a/libbonsai.so)
zipalign -f 4 "$out/unsigned.apk" "$out/aligned.apk"
if [[ ! -f "$out/debug.keystore" ]]; then
    keytool -genkeypair -keystore "$out/debug.keystore" -storepass android -keypass android \
        -alias androiddebugkey -keyalg RSA -validity 10000 -dname 'CN=Android Debug'
fi
apksigner sign --ks "$out/debug.keystore" --ks-pass pass:android \
    --out "$out/RadFoam-Bonsai.apk" "$out/aligned.apk"
apksigner verify "$out/RadFoam-Bonsai.apk"
