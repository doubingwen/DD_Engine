#include "dd/vulkan/device.h"
#include "dd/vulkan/instance.h"
#include "dd/vulkan/loader.h"
#include "dd/vulkan/physical_device.h"

#ifdef _WIN32
#include "dd/platform/window.h"
#include "dd/renderer/model_data.h"
#include "dd/renderer/model_renderer.h"
#include "dd/vulkan/win32_surface.h"
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <format>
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
// 将模型的包围中心放到指定世界坐标，并统一其显示半径。
dd_renderer::Matrix4 placement(const dd_renderer::ModelData& data,
                               const glm::vec3& position, float radius) {
    const float scale = radius / data.radius;
    const glm::vec3 translation = position - scale * glm::make_vec3(data.center.data());
    return glm::scale(glm::translate(glm::mat4{1.0f}, translation), glm::vec3{scale});
}

void populateScene(dd_renderer::Scene& scene, const dd_vulkan::Device& device, VkPhysicalDevice physicalDevice) {
    const auto data = dd_renderer::loadGltf(executableDirectory() / "assets/models/flight_helmet/FlightHelmet.gltf");
    const auto helmet = std::make_shared<dd_renderer::Model>(device, physicalDevice, data);
    scene.addObject(helmet, placement(data, {0, 0, 0}, 1.0f));
    scene.directionalLight().setDirection({-0.8f, -0.3f, -1.0f});
    scene.directionalLight().setIntensity(3.0f);
    std::cout << "Flight Helmet: " << helmet->vertexCount() << " vertices, " << helmet->indexCount() / 3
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

int main() {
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
        dd_platform::Window window(windowTitle);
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
        populateScene(scene, device, physicalDevice.handle);
        dd_renderer::ModelRenderer renderer(device, physicalDevice.handle, surface.handle(), scene);
        std::cout << "Camera: hold right mouse and drag to look, WASD to move" << std::endl;
        window.show();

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
                const auto title = std::format(L"{} | {:.1f} FPS", windowTitle, fps);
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
