// SPDX-License-Identifier: MIT
// vk_pipeline.cpp - shader modules and the pipeline cache file.
//
// The cache code started from the two programs this module was extracted
// from (identical there), which
// fed any file straight to the driver. Here the file carries its own header
// so a cache from another GPU or driver, a truncated write or an empty file
// never reaches vkCreatePipelineCache, and the save is an atomic replace so a
// crash mid-write cannot leave a half file behind.
#include "vk_internal.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// Vendored copy of the repository's utf8conv module (master: utf8conv\utf8conv.h);
// keep it byte-identical to the master.
#include "utf8conv.h"
#endif

namespace {

// ---------------------------------------------------------------- UTF-8 files

#ifdef _WIN32
// Paths are UTF-8 everywhere in the module; the narrow CRT calls would read
// them in the ANSI code page, so Windows goes through the wide calls.
std::wstring Widen(const char* s)
{
    return utf8conv::Utf8ToWide(s);
}
#endif

FILE* OpenUtf8(const char* path, const char* mode)
{
#ifdef _WIN32
    FILE* f = nullptr;
    if (_wfopen_s(&f, Widen(path).c_str(), Widen(mode).c_str()) != 0)
        return nullptr;
    return f;
#else
    return std::fopen(path, mode);
#endif
}

void RemoveUtf8(const char* path)
{
#ifdef _WIN32
    _wremove(Widen(path).c_str());
#else
    std::remove(path);
#endif
}

// Atomic on both systems: readers see the old file or the new one.
bool ReplaceUtf8(const char* from, const char* to)
{
#ifdef _WIN32
    return MoveFileExW(Widen(from).c_str(), Widen(to).c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return std::rename(from, to) == 0;
#endif
}

enum class ReadResult { Ok, Missing, Error };

ReadResult ReadWholeFile(const char* path, std::vector<uint8_t>& out)
{
    out.clear();
    FILE* f = OpenUtf8(path, "rb");
    if (!f)
        return ReadResult::Missing;
    uint8_t buf[16384];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        out.insert(out.end(), buf, buf + n);
    const bool failed = std::ferror(f) != 0;
    std::fclose(f);
    return failed ? ReadResult::Error : ReadResult::Ok;
}

// ---------------------------------------------------------------- SPIR-V check

// Structural check only, enough to keep garbage and truncated data away
// from the driver (which may crash on it) and from the validation layer: the
// magic, whole instructions to the last word, and the three instructions
// every shader module has.
const char* SpirvProblem(const uint32_t* words, size_t byteCount)
{
    const uint32_t kMagic = 0x07230203u;
    const uint32_t kOpMemoryModel = 14, kOpEntryPoint = 15, kOpCapability = 17;
    if (!words)
        return "no data";
    if (byteCount < 20 || byteCount % 4 != 0)
        return "size is not a whole number of words past the 5-word header";
    if (words[0] != kMagic)
        return "bad magic number";
    const size_t n = byteCount / 4;
    bool capability = false, memoryModel = false, entryPoint = false;
    for (size_t i = 5; i < n;) {
        const uint32_t wordCount = words[i] >> 16;
        const uint32_t opcode = words[i] & 0xFFFFu;
        if (wordCount == 0 || wordCount > n - i)
            return "malformed or truncated instruction";
        capability = capability || opcode == kOpCapability;
        memoryModel = memoryModel || opcode == kOpMemoryModel;
        entryPoint = entryPoint || opcode == kOpEntryPoint;
        i += wordCount;
    }
    if (!capability || !memoryModel || !entryPoint)
        return "no OpCapability, OpMemoryModel or OpEntryPoint";
    return nullptr;
}

// ---------------------------------------------------------------- cache file

// File = this header, then the driver's blob. Little-endian like every
// platform the module runs on.
const size_t kCacheHeaderSize = 32;
const char kCacheMagic[4] = { 'V', 'K', 'P', 'C' };
const uint32_t kCacheVersion = 1;

void MakeCacheHeader(const VkPhysicalDeviceProperties& props, uint8_t out[kCacheHeaderSize])
{
    std::memcpy(out + 0, kCacheMagic, 4);
    std::memcpy(out + 4, &kCacheVersion, 4);
    std::memcpy(out + 8, &props.vendorID, 4);
    std::memcpy(out + 12, &props.deviceID, 4);
    std::memcpy(out + 16, props.pipelineCacheUUID, VK_UUID_SIZE);
}

// Returns the driver blob of a cache file that belongs to this device, or
// an empty vector. Logs exactly one line: info for a missing file or a good
// load, one warning for anything wrong.
std::vector<uint8_t> LoadCacheBlob(const VkContext& ctx, const char* path)
{
    std::vector<uint8_t> file;
    const ReadResult rr = ReadWholeFile(path, file);
    if (rr == ReadResult::Missing) {
        VKC_INFO("VK_Init: no pipeline cache file '%s' yet; starting empty", path);
        return {};
    }

    VkPhysicalDeviceProperties props{};
    ctx.vkGetPhysicalDeviceProperties_(ctx.phys, &props);
    uint8_t expected[kCacheHeaderSize];
    MakeCacheHeader(props, expected);

    const char* problem = nullptr;
    if (rr == ReadResult::Error)
        problem = "could not be read";
    else if (file.empty())
        problem = "is empty";
    else if (file.size() <= kCacheHeaderSize)
        problem = "is too short";
    else if (std::memcmp(file.data(), expected, 8) != 0)
        problem = "is not a vk_core pipeline cache of this version";
    else if (std::memcmp(file.data() + 8, expected + 8, kCacheHeaderSize - 8) != 0)
        problem = "was written for another GPU or driver";

    // The driver's blob starts with its own header (VkPipelineCacheHeaderVersionOne);
    // ours matching while it does not means the data is damaged.
    if (!problem) {
        const uint8_t* blob = file.data() + kCacheHeaderSize;
        const size_t blobSize = file.size() - kCacheHeaderSize;
        uint32_t headerSize = 0, headerVersion = 0, vendor = 0, device = 0;
        if (blobSize >= 32) {
            std::memcpy(&headerSize, blob + 0, 4);
            std::memcpy(&headerVersion, blob + 4, 4);
            std::memcpy(&vendor, blob + 8, 4);
            std::memcpy(&device, blob + 12, 4);
        }
        if (blobSize < 32 || headerSize < 32 || headerSize > blobSize ||
            headerVersion != (uint32_t)VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
            vendor != props.vendorID || device != props.deviceID ||
            std::memcmp(blob + 16, props.pipelineCacheUUID, VK_UUID_SIZE) != 0)
            problem = "holds damaged data";
    }

    if (problem) {
        VKC_WARN("VK_Init: pipeline cache file '%s' %s (%zu bytes); starting empty", path, problem, file.size());
        return {};
    }
    VKC_INFO("VK_Init: pipeline cache loaded from '%s' (%zu bytes)", path, file.size());
    return std::vector<uint8_t>(file.begin() + kCacheHeaderSize, file.end());
}

void SaveCacheFile(VkContext& ctx, const char* path)
{
    size_t size = 0;
    std::vector<uint8_t> blob;
    // The size can change between the two calls while other threads build
    // pipelines; VK_INCOMPLETE then asks again.
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (!VK_CheckResult(ctx, ctx.vkGetPipelineCacheData_(ctx.device, ctx.pipelineCache, &size, nullptr),
                            "VK_Shutdown: vkGetPipelineCacheData"))
            return;
        blob.resize(size);
        const VkResult r = ctx.vkGetPipelineCacheData_(ctx.device, ctx.pipelineCache, &size, blob.data());
        if (r == VK_SUCCESS)
            break;
        if (r != VK_INCOMPLETE) {
            VK_CheckResult(ctx, r, "VK_Shutdown: vkGetPipelineCacheData");
            return;
        }
        size = 0;
    }
    if (size == 0 || size > blob.size()) {
        VKC_WARN("VK_Shutdown: pipeline cache data unavailable; '%s' not written", path);
        return;
    }
    blob.resize(size);

    VkPhysicalDeviceProperties props{};
    ctx.vkGetPhysicalDeviceProperties_(ctx.phys, &props);
    uint8_t header[kCacheHeaderSize];
    MakeCacheHeader(props, header);

    const std::string tmp = std::string(path) + ".tmp";
    FILE* f = OpenUtf8(tmp.c_str(), "wb");
    if (!f) {
        VKC_WARN("VK_Shutdown: cannot write pipeline cache file '%s'", tmp.c_str());
        return;
    }
    bool ok = std::fwrite(header, 1, sizeof(header), f) == sizeof(header) &&
              std::fwrite(blob.data(), 1, blob.size(), f) == blob.size();
    ok = std::fflush(f) == 0 && ok;
    ok = std::fclose(f) == 0 && ok;
    if (!ok || !ReplaceUtf8(tmp.c_str(), path)) {
        RemoveUtf8(tmp.c_str());
        VKC_WARN("VK_Shutdown: writing pipeline cache file '%s' failed; the old file is unchanged", path);
        return;
    }
    VKC_INFO("VK_Shutdown: pipeline cache saved to '%s' (%zu bytes)", path, blob.size() + sizeof(header));
}

} // namespace

// ---------------------------------------------------------------- shaders

VkShaderModule VK_CreateShaderModule(VkContext& ctx, const uint32_t* words, size_t byteCount)
{
    if (!ctx.device) {
        VKC_ERROR("VK_CreateShaderModule: context not initialized");
        return VK_NULL_HANDLE;
    }
    if (const char* problem = SpirvProblem(words, byteCount)) {
        VKC_ERROR("VK_CreateShaderModule: not a usable SPIR-V module (%s, %zu bytes)", problem, byteCount);
        return VK_NULL_HANDLE;
    }
    VkShaderModuleCreateInfo ci{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    ci.codeSize = byteCount;
    ci.pCode = words;
    VkShaderModule module = VK_NULL_HANDLE;
    if (!VK_CheckResult(ctx, ctx.vkCreateShaderModule_(ctx.device, &ci, nullptr, &module), "VK_CreateShaderModule"))
        return VK_NULL_HANDLE;
    return module;
}

VkShaderModule VK_CreateShaderModuleFromFile(VkContext& ctx, const char* utf8Path)
{
    if (!utf8Path) {
        VKC_ERROR("VK_CreateShaderModuleFromFile: no path");
        return VK_NULL_HANDLE;
    }
    std::vector<uint8_t> bytes;
    if (ReadWholeFile(utf8Path, bytes) != ReadResult::Ok) {
        VKC_ERROR("VK_CreateShaderModuleFromFile: cannot read '%s'", utf8Path);
        return VK_NULL_HANDLE;
    }
    // Copied into words: vkCreateShaderModule wants uint32_t alignment.
    std::vector<uint32_t> words((bytes.size() + 3) / 4);
    if (!bytes.empty())
        std::memcpy(words.data(), bytes.data(), bytes.size());
    VkShaderModule m = VK_CreateShaderModule(ctx, words.empty() ? nullptr : words.data(), bytes.size());
    if (!m)
        VKC_ERROR("VK_CreateShaderModuleFromFile: '%s' rejected", utf8Path);
    return m;
}

// ---------------------------------------------------------------- pipeline cache

bool VkInternal_CreatePipelineCache(VkContext& ctx)
{
    const std::string& path = ctx.impl->pipelineCachePath;
    std::vector<uint8_t> blob;
    if (!path.empty())
        blob = LoadCacheBlob(ctx, path.c_str());

    VkPipelineCacheCreateInfo ci{ VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
    ci.initialDataSize = blob.size();
    ci.pInitialData = blob.empty() ? nullptr : blob.data();
    VkPipelineCache cache = VK_NULL_HANDLE;
    VkResult r = ctx.vkCreatePipelineCache_(ctx.device, &ci, nullptr, &cache);
    if (r != VK_SUCCESS && !blob.empty()) {
        VKC_WARN("VK_Init: driver rejected the pipeline cache from '%s' (VkResult=%d); starting empty",
                 path.c_str(), (int)r);
        ci.initialDataSize = 0;
        ci.pInitialData = nullptr;
        cache = VK_NULL_HANDLE;
        r = ctx.vkCreatePipelineCache_(ctx.device, &ci, nullptr, &cache);
    }
    if (!VK_CheckResult(ctx, r, "VK_Init: vkCreatePipelineCache"))
        return false;
    ctx.pipelineCache = cache;
    return true;
}

void VkInternal_SaveAndDestroyPipelineCache(VkContext& ctx)
{
    if (!ctx.pipelineCache)
        return;
    // After a device loss the cache contents are not worth trusting.
    if (ctx.impl && !ctx.impl->pipelineCachePath.empty() && !ctx.deviceLost)
        SaveCacheFile(ctx, ctx.impl->pipelineCachePath.c_str());
    ctx.vkDestroyPipelineCache_(ctx.device, ctx.pipelineCache, nullptr);
    ctx.pipelineCache = VK_NULL_HANDLE;
}
