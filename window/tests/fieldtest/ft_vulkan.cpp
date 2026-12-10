// ft_vulkan.cpp - see ft_vulkan.h. Same approach as tests/linux_window_host.cpp's
// vulkan scenario: local types, dlopen, instance, surface, clean up.
#include "ft_vulkan.h"

#include <cstring>
#include <vector>

#include <dlfcn.h>

#include "ft_log.h"

namespace {

struct VkInstanceCreateInfoLocal {
	int sType;                       // VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO = 1
	const void* pNext;
	unsigned flags;
	const void* pApplicationInfo;
	unsigned enabledLayerCount;
	const char* const* ppEnabledLayerNames;
	unsigned enabledExtensionCount;
	const char* const* ppEnabledExtensionNames;
};
struct VkExtensionPropertiesLocal {
	char extensionName[256];
	unsigned specVersion;
};

} // namespace

std::string FtCheckVulkan(ISystemWindow& window)
{
	FtLog& log = FtLog::Get();
	void* loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (!loader) {
		log.Line("vulkan", "libvulkan.so.1 not found: %s", dlerror());
		return "no Vulkan loader (libvulkan.so.1 not found)";
	}
	using PFNVoid = void (*)();
	using PFNGipa = PFNVoid (*)(void*, const char*);
	using PFNEnumExt = int (*)(const char*, unsigned*, VkExtensionPropertiesLocal*);
	using PFNCreateInstance = int (*)(const VkInstanceCreateInfoLocal*, const void*, void**);
	using PFNDestroyInstance = void (*)(void*, const void*);
	using PFNDestroySurface = void (*)(void*, unsigned long long, const void*);

	PFNGipa gipa = reinterpret_cast<PFNGipa>(dlsym(loader, "vkGetInstanceProcAddr"));
	if (!gipa) return "libvulkan.so.1 has no vkGetInstanceProcAddr";
	PFNEnumExt enumExt = reinterpret_cast<PFNEnumExt>(gipa(nullptr, "vkEnumerateInstanceExtensionProperties"));
	PFNCreateInstance createInstance = reinterpret_cast<PFNCreateInstance>(gipa(nullptr, "vkCreateInstance"));
	if (!enumExt || !createInstance) return "the Vulkan loader would not give vkCreateInstance";

	IPresentSurface* surface = window.Presentation();
	if (!surface) return "Presentation() is null: this backend does not present";

	uint32_t count = 0;
	const char* const* exts = surface->RequiredVkInstanceExtensions(&count);
	std::string extList;
	for (uint32_t i = 0; exts && i < count; ++i) { if (i) extList += ", "; extList += exts[i]; }
	log.Line("vulkan", "RequiredVkInstanceExtensions: %u (%s)", count, extList.c_str());

	unsigned have = 0;
	enumExt(nullptr, &have, nullptr);
	std::vector<VkExtensionPropertiesLocal> props(have);
	if (have) enumExt(nullptr, &have, props.data());
	for (uint32_t i = 0; exts && i < count; ++i) {
		bool found = false;
		for (unsigned j = 0; j < have; ++j)
			if (std::strcmp(props[j].extensionName, exts[i]) == 0) found = true;
		if (!found) {
			log.Line("vulkan", "the instance does not offer %s (%u instance extensions)", exts[i], have);
			return std::string("the Vulkan instance does not offer ") + exts[i] + " (no ICD with presentation for this window system)";
		}
	}

	VkInstanceCreateInfoLocal ici{};
	ici.sType = 1;
	ici.enabledExtensionCount = count;
	ici.ppEnabledExtensionNames = exts;
	void* instance = nullptr;
	const int r = createInstance(&ici, nullptr, &instance);
	if (r != 0 || !instance) {
		log.Line("vulkan", "vkCreateInstance failed, VkResult %d", r);
		return "vkCreateInstance failed (VkResult " + std::to_string(r) + "): no usable Vulkan ICD";
	}

	unsigned long long vkSurface = 0;
	const bool ok = surface->CreateVkSurface(instance, &vkSurface);
	int dw = 0, dh = 0;
	surface->GetDrawableSize(&dw, &dh);
	log.Line("vulkan", "CreateVkSurface returned %s, surface handle %s, GetDrawableSize %dx%d (client %dx%d)",
	         ok ? "true" : "false", vkSurface ? "non-null" : "null", dw, dh, window.ClientWidth(), window.ClientHeight());

	PFNDestroySurface destroySurface = reinterpret_cast<PFNDestroySurface>(gipa(instance, "vkDestroySurfaceKHR"));
	if (ok && destroySurface) destroySurface(instance, vkSurface, nullptr);
	PFNDestroyInstance destroyInstance = reinterpret_cast<PFNDestroyInstance>(gipa(instance, "vkDestroyInstance"));
	if (destroyInstance) destroyInstance(instance, nullptr);

	if (ok && vkSurface) return "OK: instance created, surface created and destroyed (" + extList + ")";
	return "FAILED: CreateVkSurface returned " + std::string(ok ? "true" : "false") + (vkSurface ? "" : ", null handle");
}
