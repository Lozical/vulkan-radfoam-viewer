#include "bonsai_camera.hpp"
#include <chrono>
#include "bonsai_renderer.hpp"
#include <fstream>
#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/window.h>
#include <cstdint>
#include <cmath>
#include <unistd.h>

struct Navigation {
    float yaw = 0;
    float pitch = 0;
    float radius = bonsai::orbitRadius;
    bool autoplay = true;
    bool resumeOnTap = false;
    float x = 0;
    float y = 0;
    float separation = 0;
    bool dirty = true;
};

static int32_t touch(android_app* app, AInputEvent* event) {
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) return 0;
    auto& nav = *static_cast<Navigation*>(app->userData);
    const int action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
    if (action == AMOTION_EVENT_ACTION_DOWN) {
        nav.resumeOnTap = !nav.autoplay;
        nav.autoplay = false;
    } else if (action == AMOTION_EVENT_ACTION_UP && nav.resumeOnTap) {
        nav.autoplay = true;
    }
    const float x = AMotionEvent_getX(event, 0);
    const float y = AMotionEvent_getY(event, 0);
    const bool pinching = AMotionEvent_getPointerCount(event) >= 2;
    const float separation = pinching ? std::hypot(x - AMotionEvent_getX(event, 1),
                                                  y - AMotionEvent_getY(event, 1)) : 0;
    if (action == AMOTION_EVENT_ACTION_MOVE) {
        nav.resumeOnTap = false;
        if (pinching && nav.separation > 1 && separation > 1) {
            nav.radius = glm::clamp(nav.radius * nav.separation / separation, 0.45f, 7.0f);
        } else if (!pinching && nav.separation == 0) {
            nav.yaw -= (x - nav.x) * 0.004f;
            nav.pitch = glm::clamp(nav.pitch + (y - nav.y) * 0.004f, -1.35f, 1.35f);
        }
        nav.dirty = true;
    }
    nav.x = x;
    nav.y = y;
    nav.separation = action == AMOTION_EVENT_ACTION_POINTER_UP ? -1 : separation;
    return 1;
}

static void unpack(android_app* app, const char* name, const std::string& path) {
    using Asset = std::unique_ptr<AAsset, decltype(&AAsset_close)>;
    Asset asset(AAssetManager_open(app->activity->assetManager, name, AASSET_MODE_STREAMING), AAsset_close);
    if (!asset) throw std::runtime_error(std::string("Missing asset ") + name);
    std::ifstream cached(path, std::ios::binary | std::ios::ate);
    if (std::string(name) == "scene.ply" && cached && cached.tellg() == AAsset_getLength64(asset.get())) return;
    const auto pending = path + ".partial";
    std::ofstream output(pending, std::ios::binary);
    std::vector<char> bytes(1024 * 1024);
    int size;
    while ((size = AAsset_read(asset.get(), bytes.data(), bytes.size())) > 0)
        output.write(bytes.data(), size);
    output.close();
    if (size < 0 || !output || std::rename(pending.c_str(), path.c_str()) != 0)
        throw std::runtime_error("Could not extract " + path);
}

static void run(android_app* app) {
    ANativeActivity_setWindowFlags(app->activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
    Navigation nav;
    app->userData = &nav;
    app->onInputEvent = touch;
    app->onAppCmd = [](android_app* app, int32_t cmd) {
        if (cmd == APP_CMD_INIT_WINDOW || cmd == APP_CMD_WINDOW_RESIZED ||
            cmd == APP_CMD_WINDOW_REDRAW_NEEDED) static_cast<Navigation*>(app->userData)->dirty = true;
    };
    const std::string files = app->activity->internalDataPath;
    if (chdir(files.c_str()) != 0) throw std::runtime_error("Could not open app files directory");
    const std::string scene = files + "/bonsai-v1.ply";
    unpack(app, "scene.ply", scene);
    for (const char* name : {"build_leaves.comp.spv", "build_tree.comp.spv", "ray_tracing.comp.spv"})
        unpack(app, name, files + "/" + name);
    auto args = std::make_shared<RadFoamVulkanArgs>();
    args->scenePath = scene;
    auto& ctx = VulkanContext::getContext();
    ctx.setArgs(args);
    ctx.createInstance();
    ctx.getPhysicalDevices();
    ctx.createLogicalDevice();
    ctx.createCommandPool();
    ctx.createDescriptorSetPool();
    ctx.createVMAAllocator();
    auto model = std::make_shared<RadFoam>(args);
    AABBTree tree(model);
    BonsaiRenderer renderer(files + "/ray_tracing.comp.spv", *model, tree);
    bool reported = false;
    using Clock = std::chrono::steady_clock;
    using Seconds = std::chrono::duration<float>;
    constexpr Seconds frameInterval(1.0f / 30.0f);
    constexpr float radiansPerSecond = 6.2831853f / bonsai::orbitDurationSeconds;
    constexpr Seconds maxFrameAdvance(0.10f);
    auto nextFrame = Clock::now();
    ANativeWindow* configuredWindow = nullptr;
    while (!app->destroyRequested) {
        android_poll_source* source = nullptr;
        const auto now = std::chrono::steady_clock::now();
        const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(nextFrame - now).count();
        const int timeout = !app->window ? -1 :
            nav.autoplay ? int(std::max<int64_t>(0, wait)) : nav.dirty ? 0 : -1;
        if (ALooper_pollOnce(timeout, nullptr, nullptr, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(app, source);
            if (!app->window) configuredWindow = nullptr;
            continue;
        }
        if (app->destroyRequested || !app->window || (!nav.autoplay && !nav.dirty)) continue;
        if (app->window != configuredWindow) {
            if (ANativeWindow_setBuffersGeometry(app->window, 0, 0, WINDOW_FORMAT_RGBA_8888) != 0)
                throw std::runtime_error("Could not configure native window buffers");
            configuredWindow = app->window;
        }
        const auto frameStart = Clock::now();
        nextFrame = frameStart + std::chrono::duration_cast<Clock::duration>(frameInterval);
        if (!renderer.render(app->window, nav.yaw, nav.pitch, nav.radius)) continue;
        nav.dirty = false;
        if (nav.autoplay) {
            const auto renderTime = Seconds(Clock::now() - frameStart);
            const auto advance = std::clamp(renderTime, frameInterval, maxFrameAdvance);
            nav.yaw = std::remainder(nav.yaw + radiansPerSecond * advance.count(), 6.2831853f);
        }
        if (!reported) {
            __android_log_print(ANDROID_LOG_INFO, "RadFoam", "Bonsai frame presented");
            reported = true;
        }
    }
}

void android_main(android_app* app) {
    try {
        run(app);
    } catch (const std::exception& e) {
        __android_log_print(ANDROID_LOG_ERROR, "RadFoam", "%s", e.what());
        app->onInputEvent = nullptr;
        app->onAppCmd = nullptr;
        app->userData = nullptr;
        ANativeActivity_finish(app->activity);
        while (!app->destroyRequested) {
            android_poll_source* source = nullptr;
            if (ALooper_pollOnce(-1, nullptr, nullptr, reinterpret_cast<void**>(&source)) >= 0 && source)
                source->process(app, source);
        }
    }
}
