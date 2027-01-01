// See context.h.
#include "dream/render/vk/context.h"

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace dream::render::vk {

namespace {

VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                              VkDebugUtilsMessageTypeFlagsEXT,
                                              const VkDebugUtilsMessengerCallbackDataEXT* data,
                                              void*) {
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
        std::fprintf(stderr, "vulkan: %s\n", data->pMessage);
    return VK_FALSE;
}

bool has_extension(const std::vector<VkExtensionProperties>& all, const char* name) {
    for (const auto& e : all)
        if (std::strcmp(e.extensionName, name) == 0)
            return true;
    return false;
}

// Names as graphics_cards() gives them, one per device; empty for a software renderer.
std::vector<std::string> card_names(const std::vector<VkPhysicalDevice>& devices) {
    std::vector<std::string> names;
    std::vector<std::string> seen;
    for (VkPhysicalDevice d : devices) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(d, &props);
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) {
            names.emplace_back();
            continue;
        }
        const std::string name = props.deviceName;
        seen.push_back(name);
        const auto n = std::count(seen.begin(), seen.end(), name);
        names.push_back(n > 1 ? name + " (" + std::to_string(n) + ")" : name);
    }
    return names;
}

std::vector<VkPhysicalDevice> devices_of(VkInstance instance) {
    std::uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance, &count, devices.data());
    devices.resize(count);
    return devices;
}

}  // namespace

const std::vector<std::string>& graphics_cards() {
    static const std::vector<std::string> cards = [] {
        std::vector<std::string> out;
        VkApplicationInfo app{};
        app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        app.pApplicationName = "dream-recomp";
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        ici.pApplicationInfo = &app;
        VkInstance instance = VK_NULL_HANDLE;
        if (vkCreateInstance(&ici, nullptr, &instance) != VK_SUCCESS)
            return out;
        for (auto& name : card_names(devices_of(instance)))
            if (!name.empty())
                out.push_back(std::move(name));
        vkDestroyInstance(instance, nullptr);
        return out;
    }();
    return cards;
}

std::string& preferred_card() {
    static std::string name;
    return name;
}

Context::~Context() {
    destroy();
}

bool Context::create(const std::vector<const char*>& surface_extensions, bool want_validation) {
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "dream-recomp";
    app.apiVersion = VK_API_VERSION_1_1;

    std::uint32_t count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());

    std::vector<const char*> extensions = surface_extensions;
    VkInstanceCreateFlags flags = 0;
    // MoltenVK is a portability driver: a Vulkan loader from 1.3.216 on will not enumerate it
    // unless the application says it accepts portability drivers.
    if (has_extension(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    if (want_validation && has_extension(available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    else
        want_validation = false;

    const char* kValidation = "VK_LAYER_KHRONOS_validation";
    std::vector<const char*> layers;
    if (want_validation) {
        std::uint32_t layer_count = 0;
        vkEnumerateInstanceLayerProperties(&layer_count, nullptr);
        std::vector<VkLayerProperties> props(layer_count);
        vkEnumerateInstanceLayerProperties(&layer_count, props.data());
        for (const auto& l : props)
            if (std::strcmp(l.layerName, kValidation) == 0)
                layers.push_back(kValidation);
    }

    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.flags = flags;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    ici.ppEnabledExtensionNames = extensions.data();
    ici.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    ici.ppEnabledLayerNames = layers.data();
    if (vkCreateInstance(&ici, nullptr, &instance_) != VK_SUCCESS) {
        error_ = "vkCreateInstance failed (no Vulkan driver?)";
        return false;
    }

    if (want_validation) {
        auto create_messenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
        if (create_messenger) {
            VkDebugUtilsMessengerCreateInfoEXT dci{};
            dci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            dci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                  VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            dci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                              VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            dci.pfnUserCallback = debug_callback;
            create_messenger(instance_, &dci, nullptr, &debug_);
        }
    }

    const std::string wanted = preferred_card();
    if (pick_device(wanted))
        return true;
    if (!wanted.empty()) {
        std::fprintf(stderr, "window: %s cannot be used (%s): choosing a card\n", wanted.c_str(), error_.c_str());
        caps_ = {};
        error_.clear();
        if (pick_device({}))
            return true;
    }
    destroy();
    return false;
}

bool Context::pick_device(const std::string& preferred) {
    const std::vector<VkPhysicalDevice> devices = devices_of(instance_);
    if (devices.empty()) {
        error_ = "no Vulkan device";
        return false;
    }
    const std::vector<std::string> names = card_names(devices);
    if (!preferred.empty() && std::find(names.begin(), names.end(), preferred) == names.end()) {
        error_ = "not found";
        return false;
    }

    // Prefer a device that can do per-pixel transparency, then a discrete one.
    int best_score = -1;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        const VkPhysicalDevice d = devices[i];
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(d, &props);
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(d, &features);
        int score = 0;
        if (features.fragmentStoresAndAtomics)
            score += 4;
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
            score += 2;
        else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)
            score += 1;
        // DREAM_GPU=text (dreamcomp): the card whose name contains it, for measuring on another.
        if (const char* want = std::getenv("DREAM_GPU");
            want && *want && std::strstr(props.deviceName, want))
            score += 1000;
        if (!preferred.empty() && names[i] == preferred)
            score += 100;
        if (score > best_score) {
            best_score = score;
            physical_ = d;
        }
    }

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physical_, &props);
    VkPhysicalDeviceFeatures features{};
    vkGetPhysicalDeviceFeatures(physical_, &features);
    caps_.device_name = props.deviceName;
    caps_.max_texture_size = props.limits.maxImageDimension2D;
    caps_.fragment_stores_and_atomics = features.fragmentStoresAndAtomics;
    caps_.depth_clamp = features.depthClamp && !std::getenv("DREAM_NO_DEPTH_CLAMP");  // (tests: a card without)
    caps_.independent_blend = features.independentBlend;
    caps_.sampler_anisotropy = features.samplerAnisotropy;

    std::uint32_t ext_count = 0;
    vkEnumerateDeviceExtensionProperties(physical_, nullptr, &ext_count, nullptr);
    std::vector<VkExtensionProperties> device_exts(ext_count);
    vkEnumerateDeviceExtensionProperties(physical_, nullptr, &ext_count, device_exts.data());
    caps_.fragment_shader_interlock =
        has_extension(device_exts, "VK_EXT_fragment_shader_interlock");

    std::vector<const char*> enabled{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    // Required by the specification whenever the device is a portability driver (MoltenVK).
    if (has_extension(device_exts, "VK_KHR_portability_subset"))
        enabled.push_back("VK_KHR_portability_subset");
#ifdef _WIN32
    // dreamcomp: sharing images with D3D11, for presenting through DXGI (dxgi_present.h).
    if (has_extension(device_exts, "VK_KHR_external_memory_win32") &&
        has_extension(device_exts, "VK_KHR_win32_keyed_mutex")) {
        enabled.push_back("VK_KHR_external_memory_win32");
        enabled.push_back("VK_KHR_win32_keyed_mutex");
        caps_.win32_interop = true;
    }
#endif

    std::uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &family_count, families.data());
    bool found = false;
    for (std::uint32_t i = 0; i < family_count; ++i) {
        if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            queue_family_ = i;
            found = true;
            break;
        }
    }
    if (!found) {
        error_ = "no graphics queue";
        return false;
    }

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = queue_family_;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;

    VkPhysicalDeviceFeatures wanted{};
    wanted.fragmentStoresAndAtomics = features.fragmentStoresAndAtomics;
    wanted.depthClamp = caps_.depth_clamp;
    wanted.independentBlend = features.independentBlend;
    wanted.samplerAnisotropy = features.samplerAnisotropy;

    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = static_cast<std::uint32_t>(enabled.size());
    dci.ppEnabledExtensionNames = enabled.data();
    dci.pEnabledFeatures = &wanted;
    if (vkCreateDevice(physical_, &dci, nullptr, &device_) != VK_SUCCESS) {
        error_ = "vkCreateDevice failed";
        return false;
    }
    vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    return true;
}

void Context::destroy() {
    if (device_) {
        vkDeviceWaitIdle(device_);
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    if (debug_) {
        auto destroy_messenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroy_messenger)
            destroy_messenger(instance_, debug_, nullptr);
        debug_ = VK_NULL_HANDLE;
    }
    if (instance_) {
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
    physical_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
}

}  // namespace dream::render::vk
