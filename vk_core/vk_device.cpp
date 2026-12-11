// SPDX-License-Identifier: MIT
// vk_device.cpp - instance, validation, device choice, VK_Init/VK_Shutdown
// and VK_CheckResult.
//
// Merged from the Vulkan cores of the two programs this module was extracted
// from: AAE's init sequence and opt-in validation, the other program's device
// scoring and VK_CheckResult. All state is in the context; nothing here is
// file-scope mutable.
#include "vk_internal.h"
#include "sys_window.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace {

const char* const kValidationLayer = "VK_LAYER_KHRONOS_validation";

bool HasExtension(const std::vector<VkExtensionProperties>& exts, const char* name)
{
    for (const VkExtensionProperties& e : exts)
        if (std::strcmp(e.extensionName, name) == 0)
            return true;
    return false;
}

// Instance extensions offered by the loader and implicit layers, or by one
// named layer.
std::vector<VkExtensionProperties> InstanceExtensions(PFN_vkEnumerateInstanceExtensionProperties fn, const char* layer)
{
    std::vector<VkExtensionProperties> out;
    uint32_t n = 0;
    if (!fn || fn(layer, &n, nullptr) != VK_SUCCESS || n == 0)
        return out;
    out.resize(n);
    if (fn(layer, &n, out.data()) != VK_SUCCESS)
        out.clear();
    else
        out.resize(n);
    return out;
}

std::vector<VkExtensionProperties> DeviceExtensions(const VkContext& ctx, VkPhysicalDevice pd)
{
    std::vector<VkExtensionProperties> out;
    uint32_t n = 0;
    if (ctx.vkEnumerateDeviceExtensionProperties_(pd, nullptr, &n, nullptr) != VK_SUCCESS || n == 0)
        return out;
    out.resize(n);
    if (ctx.vkEnumerateDeviceExtensionProperties_(pd, nullptr, &n, out.data()) != VK_SUCCESS)
        out.clear();
    else
        out.resize(n);
    return out;
}

bool HasLayer(PFN_vkEnumerateInstanceLayerProperties fn, const char* name)
{
    uint32_t n = 0;
    if (!fn || fn(&n, nullptr) != VK_SUCCESS || n == 0)
        return false;
    std::vector<VkLayerProperties> layers(n);
    if (fn(&n, layers.data()) != VK_SUCCESS)
        return false;
    for (uint32_t i = 0; i < n; ++i)
        if (std::strcmp(layers[i].layerName, name) == 0)
            return true;
    return false;
}

std::string ReadEnv(const char* name)
{
#ifdef _MSC_VER
    // getenv draws a deprecation warning under MSVC; _dupenv_s reads the same
    // CRT environment that _putenv_s writes.
    char* v = nullptr;
    size_t n = 0;
    if (_dupenv_s(&v, &n, name) != 0 || !v)
        return std::string();
    std::string s(v);
    std::free(v);
    return s;
#else
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

std::string Lower(std::string s)
{
    for (char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

// Routes WARNING and ERROR messages to the log. pUserData is the context,
// whose address is stable while it is initialized.
//
// Only VALIDATION and PERFORMANCE messages are counted. The loader reports
// through the same messenger with GENERAL type, for example a broken implicit
// layer that some other program registered on the machine; that is the
// environment, not a misuse of the API, and must not fail a test run.
VKAPI_ATTR VkBool32 VKAPI_CALL DebugUtilsCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT types,
    const VkDebugUtilsMessengerCallbackDataEXT* data,
    void* user)
{
    if (!data || !data->pMessage)
        return VK_FALSE;
    const bool counted = (types & (VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                   VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT)) != 0;
    const char* source = counted ? "validation" : "vulkan runtime";
    VkContext* ctx = static_cast<VkContext*>(user);
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if (counted && ctx)
            ctx->validationErrorCount++;
        VKC_ERROR("%s: %s", source, data->pMessage);
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        if (counted && ctx)
            ctx->validationWarningCount++;
        VKC_WARN("%s: %s", source, data->pMessage);
    }
    return VK_FALSE;   // never abort the call
}

void FillMessengerInfo(VkDebugUtilsMessengerCreateInfoEXT& mi, VkContext& ctx)
{
    mi = VkDebugUtilsMessengerCreateInfoEXT{ VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
    mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                     VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                     VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    mi.pfnUserCallback = DebugUtilsCallback;
    mi.pUserData = &ctx;
}

// ---------------------------------------------------------------- instance

bool CreateInstance(VkContext& ctx, const VkInitInfo& info)
{
    VkContextImpl& impl = *ctx.impl;

    impl.loaderModule = VkLoaderOpen();
    if (!impl.loaderModule) {
        VKC_ERROR("VK_Init: Vulkan runtime not found (vulkan-1.dll / libvulkan.so.1)");
        return false;
    }
    ctx.vkGetInstanceProcAddr_ = VkLoaderGetInstanceProcAddr(impl.loaderModule);
    if (!ctx.vkGetInstanceProcAddr_) {
        VKC_ERROR("VK_Init: vkGetInstanceProcAddr not found in the Vulkan runtime");
        return false;
    }
    if (!VkLoadFunctions(ctx, VkFnLevel::Global, kVkFnCore))
        return false;

    // A 1.0 loader has no vkEnumerateInstanceVersion and cannot make a 1.3
    // instance; say so plainly instead of failing later in device choice.
    PFN_vkEnumerateInstanceVersion enumVersion =
        (PFN_vkEnumerateInstanceVersion)ctx.vkGetInstanceProcAddr_(VK_NULL_HANDLE, "vkEnumerateInstanceVersion");
    uint32_t loaderVersion = VK_API_VERSION_1_0;
    if (enumVersion)
        enumVersion(&loaderVersion);
    if (loaderVersion < VK_API_VERSION_1_3) {
        VKC_ERROR("VK_Init: Vulkan 1.3 instance not supported by the runtime (version %u.%u)",
                  VK_API_VERSION_MAJOR(loaderVersion), VK_API_VERSION_MINOR(loaderVersion));
        return false;
    }

    PFN_vkEnumerateInstanceExtensionProperties enumExt =
        (PFN_vkEnumerateInstanceExtensionProperties)ctx.vkGetInstanceProcAddr_(VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties");
    PFN_vkEnumerateInstanceLayerProperties enumLayers =
        (PFN_vkEnumerateInstanceLayerProperties)ctx.vkGetInstanceProcAddr_(VK_NULL_HANDLE, "vkEnumerateInstanceLayerProperties");
    const std::vector<VkExtensionProperties> available = InstanceExtensions(enumExt, nullptr);

    std::vector<const char*> exts;
    std::vector<const char*> layers;
    uint32_t groups = kVkFnCore;

    if (impl.present) {
        // The platform surface pair comes from the window layer, so this
        // file stays platform-neutral.
        uint32_t n = 0;
        const char* const* platform = impl.present->RequiredVkInstanceExtensions(&n);
        for (uint32_t i = 0; platform && i < n; ++i)
            exts.push_back(platform[i]);
        // Exposes the HDR10 surface formats; nothing fails without it.
        if (HasExtension(available, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME)) {
            exts.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
            impl.swapchainColorSpaceEnabled = true;
        }
        groups |= kVkFnSurface;
    }

    // Validation is opt-in and needs both the layer and debug utils: the
    // layer without our messenger would print to stdout instead of the log
    // and nothing would count its errors.
    bool debugUtils = false;
    if (info.validation) {
        const bool haveLayer = HasLayer(enumLayers, kValidationLayer);
        const bool haveDebugUtils = HasExtension(available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) ||
            (haveLayer && HasExtension(InstanceExtensions(enumExt, kValidationLayer), VK_EXT_DEBUG_UTILS_EXTENSION_NAME));
        if (haveLayer && haveDebugUtils) {
            layers.push_back(kValidationLayer);
            exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            debugUtils = true;
            ctx.validationEnabled = true;
            groups |= kVkFnDebugUtils;
            VKC_INFO("VK_Init: validation enabled (%s + %s)", kValidationLayer, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        } else {
            VKC_WARN("VK_Init: validation requested but %s; running without it",
                     haveLayer ? "VK_EXT_debug_utils is not available" : "VK_LAYER_KHRONOS_validation is not installed");
        }
    }

    VkApplicationInfo ai{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
    ai.pApplicationName = info.appName ? info.appName : "vk_core app";
    ai.applicationVersion = 1;
    ai.pEngineName = "vk_core";
    ai.engineVersion = 1;
    ai.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo ici{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ici.pApplicationInfo = &ai;
    ici.enabledExtensionCount = (uint32_t)exts.size();
    ici.ppEnabledExtensionNames = exts.empty() ? nullptr : exts.data();
    ici.enabledLayerCount = (uint32_t)layers.size();
    ici.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();

    // Chained so vkCreateInstance and vkDestroyInstance are validated too;
    // the messenger made below covers everything in between.
    VkDebugUtilsMessengerCreateInfoEXT instanceMessenger{};
    if (debugUtils) {
        FillMessengerInfo(instanceMessenger, ctx);
        ici.pNext = &instanceMessenger;
    }

    // Every create in this file writes into a local and stores it only on
    // success: a failed vkCreate* leaves its output undefined, and VK_Shutdown
    // destroys whatever non-null handle it finds.
    VkInstance instance = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateInstance_(&ici, nullptr, &instance), "VK_Init: vkCreateInstance"))
        return false;
    ctx.instance = instance;

    impl.fnGroups = groups;
    if (!VkLoadFunctions(ctx, VkFnLevel::Instance, groups))
        return false;

    if (debugUtils) {
        VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
        VkDebugUtilsMessengerCreateInfoEXT mi;
        FillMessengerInfo(mi, ctx);
        if (ctx.vkCreateDebugUtilsMessengerEXT_ && ctx.vkDestroyDebugUtilsMessengerEXT_ &&
            ctx.vkCreateDebugUtilsMessengerEXT_(ctx.instance, &mi, nullptr, &messenger) == VK_SUCCESS) {
            impl.debugMessenger = messenger;
        } else {
            // The layer still runs, but nothing would count its errors, so a
            // caller relying on validationEnabled must not be told it is on.
            ctx.validationEnabled = false;
            VKC_WARN("VK_Init: could not create the debug messenger; validation messages are not counted");
        }
    }

    if (impl.present) {
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        if (!impl.present->CreateVkSurface((void*)ctx.instance, (void*)&surface) || surface == VK_NULL_HANDLE) {
            VKC_ERROR("VK_Init: IPresentSurface::CreateVkSurface failed");
            return false;
        }
        ctx.surface = surface;
    }
    return true;
}

// ---------------------------------------------------------------- device choice

// First queue family with graphics (and present, when there is a surface).
bool FindQueueFamily(const VkContext& ctx, VkPhysicalDevice pd, uint32_t& outFamily)
{
    uint32_t n = 0;
    ctx.vkGetPhysicalDeviceQueueFamilyProperties_(pd, &n, nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    if (n)
        ctx.vkGetPhysicalDeviceQueueFamilyProperties_(pd, &n, families.data());
    for (uint32_t q = 0; q < n; ++q) {
        if ((families[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0)
            continue;
        if (ctx.surface) {
            VkBool32 present = VK_FALSE;
            if (ctx.vkGetPhysicalDeviceSurfaceSupportKHR_(pd, q, ctx.surface, &present) != VK_SUCCESS || !present)
                continue;
        }
        outFamily = q;
        return true;
    }
    return false;
}

struct Candidate {
    VkPhysicalDevice dev = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties props{};
    uint32_t family = 0;
    bool usable = false;
    int score = 0;
};

// The scoring: hard requirements first (Vulkan 1.3, a graphics
// queue that can present, the swapchain extension when windowed), then
// discrete over integrated over anything else, so a laptop that enumerates
// its iGPU first still runs on the discrete GPU.
Candidate Evaluate(const VkContext& ctx, VkPhysicalDevice pd)
{
    Candidate c;
    c.dev = pd;
    ctx.vkGetPhysicalDeviceProperties_(pd, &c.props);
    if (c.props.apiVersion < VK_API_VERSION_1_3) {
        VKC_INFO("VK_Init: skipping '%s' (below Vulkan 1.3)", c.props.deviceName);
        return c;
    }
    if (ctx.surface && !HasExtension(DeviceExtensions(ctx, pd), VK_KHR_SWAPCHAIN_EXTENSION_NAME))
        return c;
    if (!FindQueueFamily(ctx, pd, c.family))
        return c;
    c.usable = true;
    c.score = 10;
    if (c.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        c.score = 100;
    else if (c.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)
        c.score = 50;
    return c;
}

// VK_CORE_DEVICE: a decimal index into the enumeration order, or a
// case-insensitive substring of the device name. Returns -1 when unset or
// when it selects nothing usable (after a warning).
int OverrideIndex(const std::vector<Candidate>& cands)
{
    const std::string value = ReadEnv("VK_CORE_DEVICE");
    if (value.empty())
        return -1;

    bool digits = true;
    for (char c : value)
        if (!std::isdigit((unsigned char)c))
            digits = false;

    if (digits) {
        const unsigned long idx = std::strtoul(value.c_str(), nullptr, 10);
        if (idx < cands.size() && cands[idx].usable)
            return (int)idx;
        VKC_WARN("VK_Init: VK_CORE_DEVICE=%s is %s; choosing by score", value.c_str(),
                 idx < cands.size() ? "not a usable device" : "past the last device");
        return -1;
    }

    const std::string needle = Lower(value);
    for (size_t i = 0; i < cands.size(); ++i)
        if (cands[i].usable && Lower(cands[i].props.deviceName).find(needle) != std::string::npos)
            return (int)i;
    VKC_WARN("VK_Init: VK_CORE_DEVICE=%s matches no usable device; choosing by score", value.c_str());
    return -1;
}

bool PickPhysicalDevice(VkContext& ctx)
{
    uint32_t count = 0;
    if (!VK_CheckResult(ctx, ctx.vkEnumeratePhysicalDevices_(ctx.instance, &count, nullptr), "VK_Init: vkEnumeratePhysicalDevices"))
        return false;
    std::vector<VkPhysicalDevice> devs(count);
    if (count) {
        // VK_INCOMPLETE means a device vanished between the two calls (or
        // appeared); what was written is valid, so use it.
        const VkResult r = ctx.vkEnumeratePhysicalDevices_(ctx.instance, &count, devs.data());
        if (r != VK_INCOMPLETE && !VK_CheckResult(ctx, r, "VK_Init: vkEnumeratePhysicalDevices"))
            return false;
    }
    devs.resize(count);

    std::vector<Candidate> cands;
    for (VkPhysicalDevice pd : devs)
        cands.push_back(Evaluate(ctx, pd));

    int chosen = OverrideIndex(cands);
    if (chosen >= 0) {
        VKC_INFO("VK_Init: VK_CORE_DEVICE selects device %d '%s'", chosen, cands[(size_t)chosen].props.deviceName);
    } else {
        int bestScore = -1;
        for (size_t i = 0; i < cands.size(); ++i) {
            if (cands[i].usable && cands[i].score > bestScore) {
                bestScore = cands[i].score;
                chosen = (int)i;
            }
        }
    }

    if (chosen < 0) {
        VKC_ERROR("VK_Init: no Vulkan 1.3 device with a graphics%s queue found (%u devices)",
                  ctx.surface ? "+present" : "", count);
        return false;
    }

    const Candidate& c = cands[(size_t)chosen];
    ctx.phys = c.dev;
    ctx.gfxQueueFamily = c.family;
    VKC_INFO("VK_Init: using '%s' (Vulkan %u.%u.%u, queue family %u%s)", c.props.deviceName,
             VK_API_VERSION_MAJOR(c.props.apiVersion), VK_API_VERSION_MINOR(c.props.apiVersion),
             VK_API_VERSION_PATCH(c.props.apiVersion), c.family, ctx.surface ? "" : ", headless");
    return true;
}

// ---------------------------------------------------------------- device

bool CreateDevice(VkContext& ctx, const VkInitInfo& info)
{
    VkContextImpl& impl = *ctx.impl;

    const std::vector<VkExtensionProperties> offered = DeviceExtensions(ctx, ctx.phys);
    std::vector<const char*> exts;
    uint32_t groups = impl.fnGroups;
    if (ctx.surface) {
        exts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        // HDR10 mastering metadata; optional and only meaningful with a swapchain.
        if (HasExtension(offered, VK_EXT_HDR_METADATA_EXTENSION_NAME)) {
            exts.push_back(VK_EXT_HDR_METADATA_EXTENSION_NAME);
            impl.hdrMetadataEnabled = true;
            groups |= kVkFnHdrMetadata;
        }
    }
    // The module's own come first; everything after them is the program's.
    const size_t moduleExtCount = exts.size();
    // The program's optional extensions: each one the device lists, once.
    for (uint32_t i = 0; info.optionalDeviceExtensions && i < info.optionalDeviceExtensionCount; ++i) {
        const char* name = info.optionalDeviceExtensions[i];
        if (!name || !*name)
            continue;
        bool already = false;
        for (const char* e : exts)
            already = already || std::strcmp(e, name) == 0;
        if (already)
            continue;
        if (HasExtension(offered, name))
            exts.push_back(name);
        else
            VKC_INFO("VK_Init: optional device extension %s is not offered by this device; left off", name);
    }

    // Enable the optional 1.0 features the device has; ctx.features records
    // exactly what was enabled so users never assume one that is off.
    VkPhysicalDeviceFeatures supported{};
    ctx.vkGetPhysicalDeviceFeatures_(ctx.phys, &supported);
    VkPhysicalDeviceFeatures enabled{};
    enabled.samplerAnisotropy = supported.samplerAnisotropy;
    enabled.fillModeNonSolid = supported.fillModeNonSolid;
    enabled.depthClamp = supported.depthClamp;
    enabled.wideLines = supported.wideLines;
    const VkPhysicalDeviceFeatures moduleFeatures = enabled;
    // The program's optional features. VkPhysicalDeviceFeatures is nothing
    // but VkBool32 members, so it is copied into arrays and walked: a feature
    // added to the struct by a newer header is covered without a code change.
    constexpr size_t kFeatureCount = sizeof(VkPhysicalDeviceFeatures) / sizeof(VkBool32);
    static_assert(sizeof(VkPhysicalDeviceFeatures) == kFeatureCount * sizeof(VkBool32),
                  "VkPhysicalDeviceFeatures holds only VkBool32 members");
    VkBool32 want[kFeatureCount], have[kFeatureCount], on[kFeatureCount];
    std::memcpy(want, &info.optionalFeatures, sizeof(want));
    std::memcpy(have, &supported, sizeof(have));
    std::memcpy(on, &enabled, sizeof(on));
    for (size_t i = 0; i < kFeatureCount; ++i)
        if (want[i] && have[i])
            on[i] = VK_TRUE;
    std::memcpy(&enabled, on, sizeof(on));

    // Both are core in 1.3 but still have to be switched on: recording
    // vkCmdPipelineBarrier2 / vkQueueSubmit2 without synchronization2 is
    // invalid even on drivers that accept it.
    VkPhysicalDeviceVulkan13Features v13{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
    v13.synchronization2 = VK_TRUE;
    v13.dynamicRendering = VK_TRUE;
    VkPhysicalDeviceFeatures2 f2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    f2.pNext = &v13;
    f2.features = enabled;

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    qci.queueFamilyIndex = ctx.gfxQueueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;

    VkDeviceCreateInfo dci{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    dci.pNext = &f2;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;

    // The program's items are what can make the create fail where the
    // module's own would not: an extension listed without one it depends on
    // is invalid device creation, and the module does not resolve
    // dependencies. So a failed attempt with any of them is retried once with
    // none of them, all dropped together (which one was at fault is not
    // knowable from the result).
    auto withOptional = [&]() {
        return exts.size() > moduleExtCount || std::memcmp(&enabled, &moduleFeatures, sizeof(enabled)) != 0;
    };
    auto create = [&](VkDevice& out) -> VkResult {
        f2.features = enabled;
        dci.enabledExtensionCount = (uint32_t)exts.size();
        dci.ppEnabledExtensionNames = exts.empty() ? nullptr : exts.data();
        if (impl.testFailDeviceOptional && withOptional()) {
            VKC_INFO("VK_Init: forced vkCreateDevice failure (VK_CORE_TEST_FAIL=device_optional)");
            return VK_ERROR_FEATURE_NOT_PRESENT;
        }
        return ctx.vkCreateDevice_(ctx.phys, &dci, nullptr, &out);
    };

    VkDevice device = VK_NULL_HANDLE;
    VkResult dr = create(device);
    if (dr != VK_SUCCESS && dr != VK_ERROR_DEVICE_LOST && withOptional()) {
        VKC_WARN("VK_Init: vkCreateDevice failed (VkResult=%d) with the program's optional device extensions or "
                 "features; retrying once without any of them", (int)dr);
        exts.resize(moduleExtCount);
        enabled = moduleFeatures;
        device = VK_NULL_HANDLE;
        dr = create(device);
    }
    if (!VK_CheckResult(ctx, dr, "VK_Init: vkCreateDevice"))
        return false;
    ctx.device = device;
    for (const char* e : exts)
        impl.deviceExtensions.emplace_back(e);

    impl.fnGroups = groups;
    if (!VkLoadFunctions(ctx, VkFnLevel::Device, groups)) {
        VKC_ERROR("VK_Init: the device or driver lacks required Vulkan 1.3 entry points");
        return false;
    }
    if (!ctx.vkCreateQueryPool_ || !ctx.vkDestroyQueryPool_ || !ctx.vkCmdWriteTimestamp_ ||
        !ctx.vkCmdResetQueryPool_ || !ctx.vkGetQueryPoolResults_)
        VKC_INFO("VK_Init: timestamp query entry points incomplete; GPU profiling unavailable");

    ctx.vkGetDeviceQueue_(ctx.device, ctx.gfxQueueFamily, 0, &ctx.gfxQueue);
    ctx.presentQueue = ctx.surface ? ctx.gfxQueue : VK_NULL_HANDLE;

    VkPhysicalDeviceProperties props{};
    ctx.vkGetPhysicalDeviceProperties_(ctx.phys, &props);
    const VkSampleCountFlags counts = props.limits.framebufferColorSampleCounts &
                                      props.limits.framebufferDepthSampleCounts;
    ctx.maxSamples = 1;
    for (uint32_t s = 64; s > 1; s >>= 1) {
        if (counts & s) {
            ctx.maxSamples = s;
            break;
        }
    }
    ctx.features = enabled;
    ctx.maxAnisotropy = enabled.samplerAnisotropy ? props.limits.maxSamplerAnisotropy : 1.0f;
    if (ctx.maxAnisotropy < 1.0f)
        ctx.maxAnisotropy = 1.0f;
    return true;
}

// Command pool, per-slot command buffers and sync, upload objects. Made for
// headless contexts too: uploads need them, and the frame code finds the
// slot objects ready.
bool CreateCommandObjects(VkContext& ctx)
{
    VkCommandPoolCreateInfo cp{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    cp.queueFamilyIndex = ctx.gfxQueueFamily;
    cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateCommandPool_(ctx.device, &cp, nullptr, &pool), "VK_Init: vkCreateCommandPool"))
        return false;
    ctx.cmdPool = pool;

    // Command buffers are freed with their pool, so a failed allocation
    // needs no cleanup of its own.
    std::vector<VkCommandBuffer> bufs(VkContext::kFramesInFlight, VK_NULL_HANDLE);
    VkCommandBufferAllocateInfo cba{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    cba.commandPool = ctx.cmdPool;
    cba.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cba.commandBufferCount = VkContext::kFramesInFlight;
    if (!VK_CheckResult(ctx, ctx.vkAllocateCommandBuffers_(ctx.device, &cba, bufs.data()), "VK_Init: vkAllocateCommandBuffers (frame)"))
        return false;
    ctx.cmdBuffers = bufs;

    VkSemaphoreCreateInfo si{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo fi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;   // the first wait on each slot must not block
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i) {
        VkSemaphore sem = VK_NULL_HANDLE;
        if (!VK_CheckResult(ctx, ctx.vkCreateSemaphore_(ctx.device, &si, nullptr, &sem), "VK_Init: vkCreateSemaphore"))
            return false;
        ctx.imageAvailable[i] = sem;
        VkFence fence = VK_NULL_HANDLE;
        if (!VK_CheckResult(ctx, ctx.vkCreateFence_(ctx.device, &fi, nullptr, &fence), "VK_Init: vkCreateFence"))
            return false;
        ctx.inFlight[i] = fence;
    }

    // Test hook: fail with the device, the frame pool and the slot sync
    // objects alive, so the test sees VK_Shutdown clean up a partial init.
    if (ctx.impl->testFailCommandObjects) {
        VKC_ERROR("VK_Init: forced failure (VK_CORE_TEST_FAIL=command_objects)");
        return false;
    }

    VkCommandPoolCreateInfo up{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    up.queueFamilyIndex = ctx.gfxQueueFamily;
    up.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool uploadPool = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateCommandPool_(ctx.device, &up, nullptr, &uploadPool), "VK_Init: vkCreateCommandPool (upload)"))
        return false;
    ctx.uploadPool = uploadPool;

    VkCommandBufferAllocateInfo uba{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    uba.commandPool = ctx.uploadPool;
    uba.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    uba.commandBufferCount = 1;
    VkCommandBuffer uploadCmd = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkAllocateCommandBuffers_(ctx.device, &uba, &uploadCmd), "VK_Init: vkAllocateCommandBuffers (upload)"))
        return false;
    ctx.uploadCmd = uploadCmd;

    VkFenceCreateInfo ufi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };   // unsignalled: reset-free first submit
    VkFence uploadFence = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateFence_(ctx.device, &ufi, nullptr, &uploadFence), "VK_Init: vkCreateFence (upload)"))
        return false;
    ctx.uploadFence = uploadFence;
    return true;
}

} // namespace

// ---------------------------------------------------------------- public API

bool VK_CheckResult(VkContext& ctx, VkResult result, const char* operation)
{
    if (result == VK_SUCCESS)
        return true;
    if (result == VK_ERROR_DEVICE_LOST)
        ctx.deviceLost = true;
    VKC_ERROR("%s: VkResult=%d", operation ? operation : "Vulkan call", (int)result);
    return false;
}

bool VK_DeviceExtensionEnabled(const VkContext& ctx, const char* name)
{
    if (!ctx.impl || !ctx.device || !name)
        return false;
    for (const std::string& e : ctx.impl->deviceExtensions)
        if (e == name)
            return true;
    return false;
}

bool VK_Init(VkContext& ctx, const VkInitInfo& info)
{
    // Checked before the reset below, which would leak the live objects.
    if (ctx.instance != VK_NULL_HANDLE || ctx.impl != nullptr) {
        VKC_ERROR("VK_Init: context is already initialized; call VK_Shutdown first");
        return false;
    }

    // Assignment, never memset: the context holds a std::vector, and
    // assignment also restores every default. Nothing is carried over;
    // settings come from info.
    ctx = VkContext{};
    ctx.impl = new (std::nothrow) VkContextImpl();
    if (!ctx.impl) {
        VKC_ERROR("VK_Init: out of memory");
        return false;
    }

    VkContextImpl& impl = *ctx.impl;
    impl.present = info.surface;
    impl.pipelineCachePath = info.pipelineCachePath ? info.pipelineCachePath : "";
    impl.vsync = info.vsync;
    impl.presentPref = info.presentPref;
    impl.sdrSurface = info.sdrSurface;
    impl.screenDepthFormat = info.screenDepthFormat;
    impl.screenSamples = info.screenSamples;
    ctx.hdrRequest = (info.hdrRequest >= hdr::kModeOff && info.hdrRequest <= hdr::kModeTest) ? info.hdrRequest
                                                                                            : hdr::kModeOff;
    // Through the setters, so the clamp is the one VK_SetHdrLevels applies.
    VK_SetHdrLevels(ctx, info.hdrPaperWhite, info.hdrPeak, info.hdrHeadroom);
    VK_SetHdrSdrTone(ctx, info.hdrSdrTone);
    const std::string testFail = ReadEnv("VK_CORE_TEST_FAIL");
    impl.testFailCommandObjects = testFail == "command_objects";
    impl.testFailDeviceOptional = testFail == "device_optional";
    ctx.headless = info.surface == nullptr;

    VKC_INFO("VK_Init: begin (%s%s)", ctx.headless ? "headless" : "windowed",
             info.validation ? ", validation requested" : "");

    if (!CreateInstance(ctx, info) || !PickPhysicalDevice(ctx) ||
        !CreateDevice(ctx, info) || !VkInternal_CreateAllocator(ctx) ||
        !CreateCommandObjects(ctx) || !VkInternal_CreatePipelineCache(ctx) ||
        (!ctx.headless && !VkInternal_InitSwapchain(ctx))) {
        VKC_ERROR("VK_Init: failed; context reset");
        VK_Shutdown(ctx);
        return false;
    }

    VKC_INFO("VK_Init: ready (maxSamples %u, maxAnisotropy %.1f, screen samples %u, screen depth format %d)",
             ctx.maxSamples, (double)ctx.maxAnisotropy, ctx.screenSamples, (int)ctx.screenDepthFormat);
    return true;
}

void VK_Shutdown(VkContext& ctx)
{
    if (!ctx.impl && ctx.instance == VK_NULL_HANDLE)
        return;   // never initialized, or already shut down

    if (ctx.device) {
        // A frame abandoned after its acquire (a forced or real submit
        // failure, a device loss latched there) left a signal on its
        // imageAvailable semaphore; consume it so the idle below covers it
        // before the semaphore is destroyed. A frame still open (no
        // VK_EndFrame) is the same case: it is abandoned here first, and its
        // signal consumed too. Two calls, so an earlier abandon's signal is
        // never overwritten by the open frame's; each is a no-op without one.
        // Bounded: one submit each, which on a lost device fails at once.
        VkInternal_ConsumeAbandonedAcquire(ctx, false);
        VkInternal_AbandonOpenFrame(ctx);
        VkInternal_ConsumeAbandonedAcquire(ctx, false);
        // The only wait in this function, and it is bounded after a latched
        // device loss too: it waits for submitted queue work, which on a lost
        // device ends at once with VK_ERROR_DEVICE_LOST and on a working one
        // (a forced loss) finishes normally. No fence is waited here: a slot
        // fence reset by an abandoned frame would never signal. The result is
        // ignored on purpose: after a device loss the wait fails, and the
        // objects must still be destroyed.
        if (ctx.vkDeviceWaitIdle_)
            ctx.vkDeviceWaitIdle_(ctx.device);

        // Everything deferred is idle now. The allocator goes after the
        // lists and the swapchain's screen attachments (they free through
        // it) and before the device; the swapchain before the surface.
        if (ctx.impl) {
            VkInternal_ShutdownFrame(ctx);
            VkInternal_DestroySwapchain(ctx);
            VkInternal_DestroyAllDeferred(ctx);
            VkInternal_SaveAndDestroyPipelineCache(ctx);
            VkInternal_DestroyAllocator(ctx);
        }

        for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i) {
            if (ctx.imageAvailable[i] && ctx.vkDestroySemaphore_)
                ctx.vkDestroySemaphore_(ctx.device, ctx.imageAvailable[i], nullptr);
            if (ctx.inFlight[i] && ctx.vkDestroyFence_)
                ctx.vkDestroyFence_(ctx.device, ctx.inFlight[i], nullptr);
        }
        if (ctx.uploadFence && ctx.vkDestroyFence_)
            ctx.vkDestroyFence_(ctx.device, ctx.uploadFence, nullptr);
        // Destroying a pool frees its command buffers, the parked stale
        // frames' ones included (VkContextImpl::parkedCmdBuffers).
        if (ctx.uploadPool && ctx.vkDestroyCommandPool_)
            ctx.vkDestroyCommandPool_(ctx.device, ctx.uploadPool, nullptr);
        if (ctx.cmdPool && ctx.vkDestroyCommandPool_)
            ctx.vkDestroyCommandPool_(ctx.device, ctx.cmdPool, nullptr);
        if (ctx.vkDestroyDevice_)
            ctx.vkDestroyDevice_(ctx.device, nullptr);
    }

    if (ctx.instance) {
        if (ctx.surface && ctx.vkDestroySurfaceKHR_)
            ctx.vkDestroySurfaceKHR_(ctx.instance, ctx.surface, nullptr);
        if (ctx.impl && ctx.impl->debugMessenger && ctx.vkDestroyDebugUtilsMessengerEXT_)
            ctx.vkDestroyDebugUtilsMessengerEXT_(ctx.instance, ctx.impl->debugMessenger, nullptr);
        // Validation messages from this call still reach ctx through the
        // messenger chained at instance creation, so ctx is reset after it.
        if (ctx.vkDestroyInstance_)
            ctx.vkDestroyInstance_(ctx.instance, nullptr);
    }

    void* loaderModule = ctx.impl ? ctx.impl->loaderModule : nullptr;
    delete ctx.impl;

    const uint32_t validationErrors = ctx.validationErrorCount;
    const uint32_t validationWarnings = ctx.validationWarningCount;
    ctx = VkContext{};
    ctx.validationErrorCount = validationErrors;
    ctx.validationWarningCount = validationWarnings;

    // Last: every pointer loaded from the runtime is dead after this.
    VkLoaderClose(loaderModule);
    VKC_INFO("VK_Shutdown: done");
}
