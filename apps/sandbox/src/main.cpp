#include "dd/vulkan/device.h"
#include "dd/vulkan/instance.h"
#include "dd/vulkan/loader.h"
#include "dd/vulkan/physical_device.h"

#ifdef _WIN32
#include "dd/platform/window.h"
#include "dd/renderer/model_data.h"
#include "dd/renderer/scene_renderer.h"
#include "dd/vulkan/win32_surface.h"
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <filesystem>
#include <format>
#include <fstream>
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

#ifdef _WIN32
std::filesystem::path executableDirectory() {
    std::wstring path(260, L'\0');
    for (;;) {
        const DWORD count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (count == 0) throw std::runtime_error("Could not locate the Sandbox executable");
        if (count < path.size()) {
            path.resize(count);
            return std::filesystem::path(path).parent_path();
        }
        path.resize(path.size() * 2);
    }
}
std::filesystem::path startupModel() {
    const auto assets = executableDirectory() / "assets";
    std::ifstream config(assets / "startup-scenes.txt");
    for (std::string line; std::getline(config, line);) {
        const auto path = assets / line;
        if (std::filesystem::is_regular_file(path)) return path;
    }
    throw std::runtime_error("No installed model in assets/startup-scenes.txt. Pass a model path to dd_sandbox.");
}

void populateScene(dd_renderer::Scene& scene, const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice,
                   const std::filesystem::path& path) {
    std::cout << "Loading " << path << std::endl;
    const auto data = dd_renderer::loadModel(path);
    const auto model = std::make_shared<dd_renderer::Model>(device, physicalDevice, data);
    scene.addObject(model, dd_renderer::Matrix4{1.0f});
    scene.createSurfelPool(device, physicalDevice);
    if (data.camera) {
        scene.activeCamera().setPose(data.camera->position, data.camera->position + data.camera->forward);
    } else {
        const auto center = glm::make_vec3(data.center.data());
        const auto position = center - scene.activeCamera().forward() * (3.0f * data.radius);
        scene.activeCamera().setPose(position, center);
    }
    scene.directionalLight().setDirection({-0.8f, -0.3f, -1.0f});
    scene.directionalLight().setIntensity(3.0f);
    std::cout << "Model loaded: " << model->vertexCount() << " vertices, " << model->indexCount() / 3
              << " triangles, " << data.primitives.size() << " parts, " << data.materials.size() << " materials\n";
}
#endif

void printPhysicalDevices(const std::vector<dd_vulkan::PhysicalDeviceInfo>& devices) {
    std::cout << "Physical devices: " << devices.size() << '\n';
    for (const auto& device : devices) {
        const auto apiVersion = device.properties.apiVersion;
        std::cout << "  " << device.properties.deviceName << " (Vulkan "
                  << VK_API_VERSION_MAJOR(apiVersion) << '.' << VK_API_VERSION_MINOR(apiVersion)
                  << '.' << VK_API_VERSION_PATCH(apiVersion) << ")\n";

        for (std::size_t index = 0; index < device.queueFamilies.size(); ++index) {
            const auto& family = device.queueFamilies[index];
            const bool graphics = (family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            const bool compute = (family.queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
            // Graphics and compute queues also support transfer operations.
            const bool transfer = graphics || compute || (family.queueFlags & VK_QUEUE_TRANSFER_BIT) != 0;

            std::cout << "    Queue family " << index << " (queue count " << family.queueCount << ")"
                      << " graphics=" << (graphics ? "yes" : "no")
                      << " compute=" << (compute ? "yes" : "no")
                      << " transfer=" << (transfer ? "yes" : "no") << '\n';
        }
    }
}

} // namespace

int main(int argc, char** argv) {
#ifdef NDEBUG
    constexpr bool enableValidation = false;
#else
    constexpr bool enableValidation = true;
#endif

    try {
        const auto version = dd_vulkan::queryLoaderVersion();
        std::cout << "DD_Engine Sandbox\nVulkan loader "
                  << version.major << '.' << version.minor << '.' << version.patch << '\n';

#ifdef _WIN32
        constexpr wchar_t windowTitle[] = L"DD_Engine Sandbox";
        dd_platform::Window window(windowTitle, {2560, 1440});
        const dd_vulkan::Instance instance(
            enableValidation, dd_vulkan::Win32Surface::requiredInstanceExtensions());
#else
        const dd_vulkan::Instance instance(enableValidation);
#endif
        std::cout << "Vulkan instance created (validation "
                  << (enableValidation ? "on" : "off") << ")\n";

#ifdef _WIN32
        const dd_vulkan::Win32Surface surface(instance, window.module(), window.handle());
        std::cout << "Win32 surface created\n";
#endif

        const auto devices = dd_vulkan::enumeratePhysicalDevices(instance);
        if (devices.empty()) {
            throw std::runtime_error("No physical devices were found for the Vulkan instance");
        }
        printPhysicalDevices(devices);

#ifdef _WIN32
        const dd_vulkan::Device device(devices, surface.handle());
#else
        const dd_vulkan::Device device(devices);
#endif
        const auto& physicalDevice = devices[device.physicalDeviceIndex()];
        std::cout << "Logical device created for "
                  << physicalDevice.properties.deviceName << '\n';
        std::cout << "Graphics queue acquired (family " << device.graphicsQueueFamilyIndex()
                  << ", queue 0)\n";

#ifdef _WIN32
        std::cout << "Presentation queue acquired (family " << device.presentQueueFamilyIndex()
                  << ", queue 0)\n";
        dd_renderer::Scene scene;
        if (argc > 2) throw std::runtime_error("Usage: dd_sandbox [model-file]");
        populateScene(scene, device, physicalDevice.handle, argc == 2 ? std::filesystem::path(argv[1]) : startupModel());
        dd_renderer::SceneRenderer renderer(device, physicalDevice.handle, surface.handle(), scene);
        std::cout << "Camera: hold right mouse and drag to look, WASD to move, T to toggle TAA, V to toggle surfels\n"
                  << (device.supportsRayQuery() ? "Sky visibility: R for individual surfels, G for the gathered surface"
                                                : "Ray Query unavailable, R and G views disabled") << '\n'
                  << (device.supportsRayMaterialTextures() ? "Surfel GI: B to isolate diffuse GI, 1/2/3 to set bounce limit"
                                                            : "Ray material textures unavailable. Direct lighting only, B disabled") << std::endl;
        window.show();

        bool taaEnabled = true;
        bool previousT = false;
        using dd_renderer::SurfelView;
        bool previousV = false;
        bool previousR = false;
        bool previousG = false;
        bool previousB = false;
        bool firstFramePresented = false;
        using Clock = std::chrono::steady_clock;
        auto lastFrame = Clock::now();
        auto fpsSampleStart = lastFrame;
        unsigned presentedFrames = 0;
        while (window.pollEvents()) {
            const auto size = window.clientSize();
            if (size.width == 0 || size.height == 0) {
                window.waitForEvents();
                lastFrame = Clock::now();
                fpsSampleStart = lastFrame;
                presentedFrames = 0;
                continue;
            }

            const auto now = Clock::now();
            const std::chrono::duration<float> elapsed = now - lastFrame;
            lastFrame = now;
            const bool tDown = window.keyDown('T');
            if (tDown && !previousT) {
                taaEnabled = !taaEnabled;
                renderer.setTaaEnabled(taaEnabled);
            }
            previousT = tDown;
            const bool vDown = window.keyDown('V');
            if (vDown && !previousV) {
                renderer.setSurfelView(renderer.surfelView() == SurfelView::Id ? SurfelView::Off : SurfelView::Id);
            }
            previousV = vDown;
            const bool rDown = window.keyDown('R');
            if (rDown && !previousR && device.supportsRayQuery()) {
                renderer.setSurfelView(renderer.surfelView() == SurfelView::SkyVisibility
                    ? SurfelView::Off : SurfelView::SkyVisibility);
            }
            previousR = rDown;
            const bool gDown = window.keyDown('G');
            if (gDown && !previousG && device.supportsRayQuery()) {
                renderer.setSurfelView(renderer.surfelView() == SurfelView::GatheredSky
                    ? SurfelView::Off : SurfelView::GatheredSky);
            }
            previousG = gDown;
            const bool bDown = window.keyDown('B');
            if (bDown && !previousB && device.supportsRayMaterialTextures()) {
                renderer.setSurfelView(renderer.surfelView() == SurfelView::DiffuseBounce
                    ? SurfelView::Off : SurfelView::DiffuseBounce);
            }
            previousB = bDown;
            if (device.supportsRayMaterialTextures()) {
                for (unsigned char key = '1'; key <= '3'; ++key) {
                    if (window.keyDown(key)) {
                        renderer.setDiffuseBounceCount(key - '0');
                        break;
                    }
                }
            }
            const auto mouse = window.takeMouseLookDelta();
            auto& camera = scene.activeCamera();
            camera.look(static_cast<float>(mouse.x), static_cast<float>(mouse.y));
            const float right = static_cast<float>(window.keyDown('D') - window.keyDown('A'));
            const float forward = static_cast<float>(window.keyDown('W') - window.keyDown('S'));
            // 拖动窗口或从调试断点继续时，限制单次位移。
            camera.move(right, forward, (std::min)(elapsed.count(), 0.1f));
            const bool presented = renderer.draw({size.width, size.height});
            if (presented) ++presentedFrames;
            const auto sampleEnd = Clock::now();
            const std::chrono::duration<double> sampleDuration = sampleEnd - fpsSampleStart;
            if (sampleDuration >= std::chrono::seconds(1)) {
                const double fps = presentedFrames / sampleDuration.count();
                const wchar_t* mode = taaEnabled ? L"TAA ON" : L"TAA OFF";
                if (renderer.surfelView() == SurfelView::Id) mode = L"Surfel IDs [V]";
                if (renderer.surfelView() == SurfelView::SkyVisibility) mode = L"Sky visibility [R]";
                if (renderer.surfelView() == SurfelView::GatheredSky) mode = L"Gathered sky visibility [G]";
                if (renderer.surfelView() == SurfelView::DiffuseBounce) mode = L"Diffuse bounce [B]";
                auto title = std::format(L"{} | {:.1f} FPS | {}", windowTitle, fps, mode);
                if (device.supportsRayMaterialTextures() &&
                    (renderer.surfelView() == SurfelView::Off || renderer.surfelView() == SurfelView::DiffuseBounce))
                    title += std::format(L" | GI bounce limit {}", renderer.diffuseBounceCount());
                window.setTitle(title.c_str());
                fpsSampleStart = sampleEnd;
                presentedFrames = 0;
            }
            if (presented && !firstFramePresented) {
                std::cout << "First frame submitted for presentation" << std::endl;
                firstFramePresented = true;
            }
        }
#endif
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "DD_Engine Sandbox: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
