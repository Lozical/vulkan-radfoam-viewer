# Vulkan RadFoam Real-Time Ray Tracing Renderer

[![License](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

This project is a partial implementation of the [RadFoam](https://radfoam.github.io/) paper, featuring a real-time ray tracing renderer built with the Vulkan SDK. It supports user navigation and novel view synthesis, with a focus on familiarizing myself with Vulkan and improving rendering performance.

![](./assets/bonsai.png)
---

## Key Features ✨

- **Real-Time Ray Tracing**: Built using Vulkan and GLSL for efficient rendering
- **User Navigation**: Intuitive keyboard controls for 6-DOF scene exploration
- **High Performance**: Optimized for fast rendering speeds (200+ FPS)

---

## Build and Run 🛠️

### Prerequisites
- A Vulkan-capable GPU and its driver
- A RadFoam scene in binary PLY format

### Quick Start

⚠️ Note: The original repository's SH coefficient serialization may cause color artifacts. Use the included conversion tool to fix this issue before rendering.

#### Step 1: Clone and prepare
```bash
git clone https://github.com/Lozical/vulkan-radfoam-viewer.git
cd vulkan-radfoam-viewer
```
#### Step 2: Fix color artifacts
```bash
# Run in your RadFoam environment
python convert.py -c [path/to/checkpoint]/config.yaml
```
▸ Input: RadFoam checkpoint directory config file
▸ Output: `sh_scene.ply` with corrected color data

#### Windows

Install Xmake, Visual Studio with C++ desktop development, and the Vulkan SDK. Run these commands from PowerShell:

```powershell
xmake f -m release -y
xmake -y
xmake run radfoam-vulkan-viewer .\sh_scene.ply
```

#### Linux

Install Xmake, a C++20 compiler, GLFW, GLM, Vulkan headers and loader, and `glslangValidator`. On Debian or Ubuntu:

```bash
sudo apt install build-essential libglfw3-dev libglm-dev libvulkan-dev glslang-tools
bash scripts/build_linux.sh
xmake run radfoam-vulkan-viewer ./sh_scene.ply
```

Xmake compiles the compute shaders before building the desktop executable. Windows and Linux share the GLFW window and Vulkan renderer.

#### Android

Build on a Linux host with the Android NDK and SDK, Java `keytool`, `glslangValidator`, GLM and Vulkan headers, and the Android tools `aapt`, `zipalign`, `apksigner`, and `adb` on `PATH`. Install the SDK's `android-23` platform for packaging. Set `ANDROID_NDK_HOME` and `ANDROID_SDK_ROOT` if these are outside the script's default locations. The APK targets arm64 devices running Android 9 or later with Vulkan 1.1 support.

```bash
bash android/build.sh ./sh_scene.ply
adb install -r build/android/RadFoam-Bonsai.apk
```

The Android app packages the scene and shaders and uses NativeActivity for input and presentation. Scene loading, AABB construction, and the compute shaders share source with the desktop targets.

## User Controls 🎮
| Movement        | Rotation           |
|-----------------|--------------------|
| `W` - Forward   | `J` - Roll Left    |
| `S` - Backward  | `L` - Roll Right   |
| `A` - Left      | `I` - Tilt Up      |
| `D` - Right     | `K` - Tilt Down    |
| `Q` - Ascend    | `U` - Rotate CW    |
| `E` - Descend   | `O` - Rotate CCW   |

---

## Future Roadmap 🚀
1. 🔄 Dynamic swapchain recreation for window resizing
2. 🎛️ Enhanced camera control parameters
3. 📱 macOS support
4. 🧩 Modular architecture refactoring
5. 🎨 Advanced material system integration

---

## Acknowledgments 🙏
- Inspired by [RadFoam](https://radfoam.github.io/) research
- Built with [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator)
- Built with [GLFW](https://www.glfw.org/)

---

## License 📜
This project is licensed under the **MIT License** - see the [LICENSE](LICENSE) file for details.

---

## Contact 📧
For questions/suggestions:  
[lzlcs](mailto:3012386836@qq.com) | [GitHub Issues](https://github.com/Lozical/vulkan-radfoam-viewer/issues)
