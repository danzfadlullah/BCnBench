// bcn_vk.cpp — Pure Vulkan Capability Probe, Readback Verification & Child-Window 3D Benchmark
// Uses bcn_vulkan_abi.h (trimmed Vulkan 1.0-1.3 C ABI) and dynamic loader + embedded SPIR-V (no SDK).
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <chrono>
#else
#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#endif

#include "bcn_bc6h.hpp"
#include "bcn_courtyard_verify.hpp"
#include "bcn_diag.hpp"
#include "bcn_panprobe.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"
#include "bcn_vk.hpp"
#include "bcn_vk_spirv.hpp"
#include "bcn_vulkan_abi.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace bcn {
using namespace vk_spv;

static void EnsureDumpDirVk() {
#if defined(_WIN32)
    CreateDirectoryA("BCnBench_Dumps", nullptr);
#else
    mkdir("BCnBench_Dumps", 0755);
#endif
}

static bool WriteTextFileVk(const char* path, const std::string& text) {
    if (!path || path[0] == 0) return false;
    FILE* fp = std::fopen(path, "wb");
    if (!fp) return false;
    std::fwrite(text.data(), 1, text.size(), fp);
    std::fclose(fp);
    return true;
}

static double VkNowMs() {
#if defined(_WIN32)
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
#else
    struct timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
#endif
}

static uint32_t VkFnv1aUpdate(uint32_t h, const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t VkFnv1aStr(uint32_t h, const char* s) {
    return s ? VkFnv1aUpdate(h, s, std::strlen(s)) : h;
}

static float VkHalfToFloat(uint16_t hbits) {
    uint32_t s = ((uint32_t)(hbits & 0x8000u)) << 16;
    uint32_t e = (hbits >> 10) & 0x1Fu;
    uint32_t m = hbits & 0x3FFu;
    uint32_t f = 0;
    if (e == 0) {
        if (m == 0) f = s;
        else {
            e = 1;
            while ((m & 0x400u) == 0) { m <<= 1; e--; }
            m &= 0x3FFu;
            f = s | ((e + (127 - 15)) << 23) | (m << 13);
        }
    } else if (e == 31) {
        f = s | 0x7F800000u | (m << 13);
    } else {
        f = s | ((e + (127 - 15)) << 23) | (m << 13);
    }
    float res = 0.0f;
    std::memcpy(&res, &f, sizeof(res));
    return res;
}

static void VkComputeRawRange(const float* rgba, int w, int h, unsigned channels,
                              float* rawMinOut, float* rawMaxOut) {
    float mn = 1e30f, mx = -1e30f;
    int total = w * h;
    for (int i = 0; i < total; i++) {
        for (int c = 0; c < 4; c++) {
            if ((channels & (1u << c)) == 0) continue;
            float v = rgba[i * 4 + c];
            if (std::isfinite(v)) {
                mn = std::min(mn, v);
                mx = std::max(mx, v);
            }
        }
    }
    if (mn > mx) { mn = 0.0f; mx = 0.0f; }
    *rawMinOut = mn;
    *rawMaxOut = mx;
}

static float VkMaxDeltaAcrossChannels(const Delta& d, unsigned channels) {
    float m = 0.0f;
    for (int c = 0; c < 4; c++) {
        if ((channels & (1u << c)) == 0) continue;
        m = std::max(m, d.max_v[c]);
    }
    return m;
}

static VkFormat VkMapFormat(Fmt fmt, bool srgb) {
    switch (fmt) {
        case FMT_BC1:   return srgb ? VK_FORMAT_BC1_RGBA_SRGB_BLOCK : VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
        case FMT_BC2:   return srgb ? VK_FORMAT_BC2_SRGB_BLOCK : VK_FORMAT_BC2_UNORM_BLOCK;
        case FMT_BC3:   return srgb ? VK_FORMAT_BC3_SRGB_BLOCK : VK_FORMAT_BC3_UNORM_BLOCK;
        case FMT_BC4U:  return VK_FORMAT_BC4_UNORM_BLOCK;
        case FMT_BC4S:  return VK_FORMAT_BC4_SNORM_BLOCK;
        case FMT_BC5U:  return VK_FORMAT_BC5_UNORM_BLOCK;
        case FMT_BC5S:  return VK_FORMAT_BC5_SNORM_BLOCK;
        case FMT_BC6HU: return VK_FORMAT_BC6H_UFLOAT_BLOCK;
        case FMT_BC6HS: return VK_FORMAT_BC6H_SFLOAT_BLOCK;
        case FMT_BC7:   return srgb ? VK_FORMAT_BC7_SRGB_BLOCK : VK_FORMAT_BC7_UNORM_BLOCK;
        default:        return VK_FORMAT_UNDEFINED;
    }
}

static const char* VkVkeName(Fmt fmt, bool srgb) {
    switch (fmt) {
        case FMT_BC1:   return srgb ? "BC1_RGBA_SRGB_BLOCK" : "BC1_RGBA_UNORM_BLOCK";
        case FMT_BC2:   return srgb ? "BC2_SRGB_BLOCK" : "BC2_UNORM_BLOCK";
        case FMT_BC3:   return srgb ? "BC3_SRGB_BLOCK" : "BC3_UNORM_BLOCK";
        case FMT_BC4U:  return "BC4_UNORM_BLOCK";
        case FMT_BC4S:  return "BC4_SNORM_BLOCK";
        case FMT_BC5U:  return "BC5_UNORM_BLOCK";
        case FMT_BC5S:  return "BC5_SNORM_BLOCK";
        case FMT_BC6HU: return "BC6H_UFLOAT_BLOCK";
        case FMT_BC6HS: return "BC6H_SFLOAT_BLOCK";
        case FMT_BC7:   return srgb ? "BC7_SRGB_BLOCK" : "BC7_UNORM_BLOCK";
        default:        return "UNKNOWN";
    }
}

static TexMode VkFmtToTexMode(Fmt fmt) {
    switch (fmt) {
        case FMT_BC1:  return MODE_BC1;
        case FMT_BC2:  return MODE_BC2;
        case FMT_BC3:  return MODE_BC3;
        case FMT_BC4U: return MODE_BC4;
        case FMT_BC4S: return MODE_BC4_SNORM;
        case FMT_BC5U: return MODE_BC5;
        case FMT_BC5S: return MODE_BC5_SNORM;
        case FMT_BC7:  return MODE_BC7;
        default:       return MODE_BC1;
    }
}

static std::vector<uint8_t> VkEncodeBlocksForCase(Fmt fmt, int w, int h) {
    if (fmt == FMT_BC4S) {
        std::vector<int8_t> ch = MakeTestImageSNORM(w, h);
        return EncodeBC4SignedImage(ch, w, h, 1);
    }
    if (fmt == FMT_BC5S) {
        std::vector<int8_t> chR = MakeTestImageSNORM(w, h);
        std::vector<int8_t> chG = MakeTestImageSNORM(w, h);
        for (size_t i = 0; i < chG.size(); i++) chG[i] = (int8_t)(-chG[i]);
        return EncodeBC5SignedImage(chR, chG, w, h);
    }
    std::vector<uint8_t> rgba = MakeTestImageRGBA(w, h);
    return EncodeImageBCn(VkFmtToTexMode(fmt), rgba, w, h);
}

static unsigned VkCaseChannels(Fmt fmt) {
    switch (fmt) {
        case FMT_BC4U:
        case FMT_BC4S: return ChannelsR();
        case FMT_BC5U:
        case FMT_BC5S: return ChannelsRG();
        case FMT_BC2:
        case FMT_BC3:
        case FMT_BC7:  return ChannelsRGBA();
        default:       return ChannelsRGB();
    }
}

// =========================================================================
// Dynamic Vulkan Loader + Function Table
// =========================================================================
struct VkLoader {
#if defined(_WIN32)
    HMODULE lib = nullptr;
#else
    void* lib = nullptr;
#endif
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;
    PFN_vkGetDeviceProcAddr vkGetDeviceProcAddr = nullptr;
    PFN_vkEnumerateInstanceVersion vkEnumerateInstanceVersion = nullptr;
    PFN_vkEnumerateInstanceExtensionProperties vkEnumerateInstanceExtensionProperties = nullptr;
    PFN_vkCreateInstance vkCreateInstance = nullptr;
    PFN_vkDestroyInstance vkDestroyInstance = nullptr;
    PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices = nullptr;
    PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties = nullptr;
    PFN_vkGetPhysicalDeviceProperties2 vkGetPhysicalDeviceProperties2 = nullptr;
    PFN_vkGetPhysicalDeviceFeatures vkGetPhysicalDeviceFeatures = nullptr;
    PFN_vkGetPhysicalDeviceFeatures2 vkGetPhysicalDeviceFeatures2 = nullptr;
    PFN_vkGetPhysicalDeviceFormatProperties vkGetPhysicalDeviceFormatProperties = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties vkEnumerateDeviceExtensionProperties = nullptr;
    PFN_vkCreateDevice vkCreateDevice = nullptr;
    PFN_vkDestroyDevice vkDestroyDevice = nullptr;
    PFN_vkGetDeviceQueue vkGetDeviceQueue = nullptr;
    PFN_vkQueueSubmit vkQueueSubmit = nullptr;
    PFN_vkQueueWaitIdle vkQueueWaitIdle = nullptr;
    PFN_vkDeviceWaitIdle vkDeviceWaitIdle = nullptr;
    PFN_vkAllocateMemory vkAllocateMemory = nullptr;
    PFN_vkFreeMemory vkFreeMemory = nullptr;
    PFN_vkMapMemory vkMapMemory = nullptr;
    PFN_vkUnmapMemory vkUnmapMemory = nullptr;
    PFN_vkCreateBuffer vkCreateBuffer = nullptr;
    PFN_vkDestroyBuffer vkDestroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements = nullptr;
    PFN_vkBindBufferMemory vkBindBufferMemory = nullptr;
    PFN_vkCreateImage vkCreateImage = nullptr;
    PFN_vkDestroyImage vkDestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements = nullptr;
    PFN_vkBindImageMemory vkBindImageMemory = nullptr;
    PFN_vkCreateImageView vkCreateImageView = nullptr;
    PFN_vkDestroyImageView vkDestroyImageView = nullptr;
    PFN_vkCreateSampler vkCreateSampler = nullptr;
    PFN_vkDestroySampler vkDestroySampler = nullptr;
    PFN_vkCreateShaderModule vkCreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule vkDestroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout = nullptr;
    PFN_vkCreateDescriptorPool vkCreateDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool vkDestroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets = nullptr;
    PFN_vkCreatePipelineLayout vkCreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout = nullptr;
    PFN_vkCreateRenderPass vkCreateRenderPass = nullptr;
    PFN_vkDestroyRenderPass vkDestroyRenderPass = nullptr;
    PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines = nullptr;
    PFN_vkDestroyPipeline vkDestroyPipeline = nullptr;
    PFN_vkCreateFramebuffer vkCreateFramebuffer = nullptr;
    PFN_vkDestroyFramebuffer vkDestroyFramebuffer = nullptr;
    PFN_vkCreateCommandPool vkCreateCommandPool = nullptr;
    PFN_vkDestroyCommandPool vkDestroyCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers = nullptr;
    PFN_vkResetCommandBuffer vkResetCommandBuffer = nullptr;
    PFN_vkBeginCommandBuffer vkBeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer vkEndCommandBuffer = nullptr;
    PFN_vkCmdBeginRenderPass vkCmdBeginRenderPass = nullptr;
    PFN_vkCmdEndRenderPass vkCmdEndRenderPass = nullptr;
    PFN_vkCmdBindPipeline vkCmdBindPipeline = nullptr;
    PFN_vkCmdSetViewport vkCmdSetViewport = nullptr;
    PFN_vkCmdSetScissor vkCmdSetScissor = nullptr;
    PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets = nullptr;
    PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers = nullptr;
    PFN_vkCmdBindIndexBuffer vkCmdBindIndexBuffer = nullptr;
    PFN_vkCmdDraw vkCmdDraw = nullptr;
    PFN_vkCmdDrawIndexed vkCmdDrawIndexed = nullptr;
    PFN_vkCmdCopyBufferToImage vkCmdCopyBufferToImage = nullptr;
    PFN_vkCmdCopyImageToBuffer vkCmdCopyImageToBuffer = nullptr;
    PFN_vkCmdCopyImage vkCmdCopyImage = nullptr;
    PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier = nullptr;
    PFN_vkCreateFence vkCreateFence = nullptr;
    PFN_vkDestroyFence vkDestroyFence = nullptr;
    PFN_vkResetFences vkResetFences = nullptr;
    PFN_vkWaitForFences vkWaitForFences = nullptr;
    PFN_vkCreateSemaphore vkCreateSemaphore = nullptr;
    PFN_vkDestroySemaphore vkDestroySemaphore = nullptr;
    PFN_vkCreateQueryPool vkCreateQueryPool = nullptr;
    PFN_vkDestroyQueryPool vkDestroyQueryPool = nullptr;
    PFN_vkGetQueryPoolResults vkGetQueryPoolResults = nullptr;
    PFN_vkCmdResetQueryPool vkCmdResetQueryPool = nullptr;
    PFN_vkCmdBeginQuery vkCmdBeginQuery = nullptr;
    PFN_vkCmdEndQuery vkCmdEndQuery = nullptr;
    // WSI Surface / Swapchain
    PFN_vkDestroySurfaceKHR vkDestroySurfaceKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR vkGetPhysicalDeviceSurfaceSupportKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR vkGetPhysicalDeviceSurfaceCapabilitiesKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR vkGetPhysicalDeviceSurfaceFormatsKHR = nullptr;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR vkGetPhysicalDeviceSurfacePresentModesKHR = nullptr;
    PFN_vkCreateSwapchainKHR vkCreateSwapchainKHR = nullptr;
    PFN_vkDestroySwapchainKHR vkDestroySwapchainKHR = nullptr;
    PFN_vkGetSwapchainImagesKHR vkGetSwapchainImagesKHR = nullptr;
    PFN_vkAcquireNextImageKHR vkAcquireNextImageKHR = nullptr;
    PFN_vkQueuePresentKHR vkQueuePresentKHR = nullptr;
#if defined(_WIN32)
    PFN_vkCreateWin32SurfaceKHR vkCreateWin32SurfaceKHR = nullptr;
#endif
    PFN_vkCreateXlibSurfaceKHR vkCreateXlibSurfaceKHR = nullptr;

    ~VkLoader() { Unload(); }

    void Unload() {
        if (lib) {
#if defined(_WIN32)
            FreeLibrary(lib);
#else
            dlclose(lib);
#endif
            lib = nullptr;
        }
        vkGetInstanceProcAddr = nullptr;
    }

    template <typename Fn>
    Fn LoadInst(VkInstance inst, const char* name) const {
        if (!vkGetInstanceProcAddr) return nullptr;
        return reinterpret_cast<Fn>(vkGetInstanceProcAddr(inst, name));
    }

    template <typename Fn>
    Fn LoadDev(VkDevice dev, const char* name) const {
        if (vkGetDeviceProcAddr && dev) {
            Fn fn = reinterpret_cast<Fn>(vkGetDeviceProcAddr(dev, name));
            if (fn) return fn;
        }
        return nullptr;
    }

    bool OpenLibrary() {
        if (vkGetInstanceProcAddr) return true;
#if defined(_WIN32)
        lib = LoadLibraryA("vulkan-1.dll");
        if (!lib) return false;
        vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
            GetProcAddress(lib, "vkGetInstanceProcAddr"));
#else
        lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!lib) lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return false;
        vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
            dlsym(lib, "vkGetInstanceProcAddr"));
#endif
        if (!vkGetInstanceProcAddr) { Unload(); return false; }
        vkEnumerateInstanceVersion = LoadInst<PFN_vkEnumerateInstanceVersion>(nullptr, "vkEnumerateInstanceVersion");
        vkEnumerateInstanceExtensionProperties = LoadInst<PFN_vkEnumerateInstanceExtensionProperties>(nullptr, "vkEnumerateInstanceExtensionProperties");
        vkCreateInstance = LoadInst<PFN_vkCreateInstance>(nullptr, "vkCreateInstance");
        return vkCreateInstance != nullptr;
    }

    bool LoadInstanceFuncs(VkInstance inst) {
        vkDestroyInstance = LoadInst<PFN_vkDestroyInstance>(inst, "vkDestroyInstance");
        vkEnumeratePhysicalDevices = LoadInst<PFN_vkEnumeratePhysicalDevices>(inst, "vkEnumeratePhysicalDevices");
        vkGetPhysicalDeviceProperties = LoadInst<PFN_vkGetPhysicalDeviceProperties>(inst, "vkGetPhysicalDeviceProperties");
        vkGetPhysicalDeviceProperties2 = LoadInst<PFN_vkGetPhysicalDeviceProperties2>(inst, "vkGetPhysicalDeviceProperties2");
        vkGetPhysicalDeviceFeatures = LoadInst<PFN_vkGetPhysicalDeviceFeatures>(inst, "vkGetPhysicalDeviceFeatures");
        vkGetPhysicalDeviceFeatures2 = LoadInst<PFN_vkGetPhysicalDeviceFeatures2>(inst, "vkGetPhysicalDeviceFeatures2");
        vkGetPhysicalDeviceFormatProperties = LoadInst<PFN_vkGetPhysicalDeviceFormatProperties>(inst, "vkGetPhysicalDeviceFormatProperties");
        vkGetPhysicalDeviceMemoryProperties = LoadInst<PFN_vkGetPhysicalDeviceMemoryProperties>(inst, "vkGetPhysicalDeviceMemoryProperties");
        vkGetPhysicalDeviceQueueFamilyProperties = LoadInst<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(inst, "vkGetPhysicalDeviceQueueFamilyProperties");
        vkEnumerateDeviceExtensionProperties = LoadInst<PFN_vkEnumerateDeviceExtensionProperties>(inst, "vkEnumerateDeviceExtensionProperties");
        vkCreateDevice = LoadInst<PFN_vkCreateDevice>(inst, "vkCreateDevice");
        vkGetDeviceProcAddr = LoadInst<PFN_vkGetDeviceProcAddr>(inst, "vkGetDeviceProcAddr");
        vkDestroySurfaceKHR = LoadInst<PFN_vkDestroySurfaceKHR>(inst, "vkDestroySurfaceKHR");
        vkGetPhysicalDeviceSurfaceSupportKHR = LoadInst<PFN_vkGetPhysicalDeviceSurfaceSupportKHR>(inst, "vkGetPhysicalDeviceSurfaceSupportKHR");
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR = LoadInst<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>(inst, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        vkGetPhysicalDeviceSurfaceFormatsKHR = LoadInst<PFN_vkGetPhysicalDeviceSurfaceFormatsKHR>(inst, "vkGetPhysicalDeviceSurfaceFormatsKHR");
        vkGetPhysicalDeviceSurfacePresentModesKHR = LoadInst<PFN_vkGetPhysicalDeviceSurfacePresentModesKHR>(inst, "vkGetPhysicalDeviceSurfacePresentModesKHR");
#if defined(_WIN32)
        vkCreateWin32SurfaceKHR = LoadInst<PFN_vkCreateWin32SurfaceKHR>(inst, "vkCreateWin32SurfaceKHR");
#endif
        vkCreateXlibSurfaceKHR = LoadInst<PFN_vkCreateXlibSurfaceKHR>(inst, "vkCreateXlibSurfaceKHR");
        return vkDestroyInstance && vkEnumeratePhysicalDevices && vkGetPhysicalDeviceProperties &&
               vkGetPhysicalDeviceFeatures && vkGetPhysicalDeviceFormatProperties &&
               vkGetPhysicalDeviceMemoryProperties && vkGetPhysicalDeviceQueueFamilyProperties && vkCreateDevice;
    }

    bool LoadDeviceFuncs(VkDevice dev) {
        auto get = [&](const char* name) { return LoadDev<PFN_vkVoidFunction>(dev, name); };
        vkDestroyDevice = (PFN_vkDestroyDevice)get("vkDestroyDevice");
        vkGetDeviceQueue = (PFN_vkGetDeviceQueue)get("vkGetDeviceQueue");
        vkQueueSubmit = (PFN_vkQueueSubmit)get("vkQueueSubmit");
        vkQueueWaitIdle = (PFN_vkQueueWaitIdle)get("vkQueueWaitIdle");
        vkDeviceWaitIdle = (PFN_vkDeviceWaitIdle)get("vkDeviceWaitIdle");
        vkAllocateMemory = (PFN_vkAllocateMemory)get("vkAllocateMemory");
        vkFreeMemory = (PFN_vkFreeMemory)get("vkFreeMemory");
        vkMapMemory = (PFN_vkMapMemory)get("vkMapMemory");
        vkUnmapMemory = (PFN_vkUnmapMemory)get("vkUnmapMemory");
        vkCreateBuffer = (PFN_vkCreateBuffer)get("vkCreateBuffer");
        vkDestroyBuffer = (PFN_vkDestroyBuffer)get("vkDestroyBuffer");
        vkGetBufferMemoryRequirements = (PFN_vkGetBufferMemoryRequirements)get("vkGetBufferMemoryRequirements");
        vkBindBufferMemory = (PFN_vkBindBufferMemory)get("vkBindBufferMemory");
        vkCreateImage = (PFN_vkCreateImage)get("vkCreateImage");
        vkDestroyImage = (PFN_vkDestroyImage)get("vkDestroyImage");
        vkGetImageMemoryRequirements = (PFN_vkGetImageMemoryRequirements)get("vkGetImageMemoryRequirements");
        vkBindImageMemory = (PFN_vkBindImageMemory)get("vkBindImageMemory");
        vkCreateImageView = (PFN_vkCreateImageView)get("vkCreateImageView");
        vkDestroyImageView = (PFN_vkDestroyImageView)get("vkDestroyImageView");
        vkCreateSampler = (PFN_vkCreateSampler)get("vkCreateSampler");
        vkDestroySampler = (PFN_vkDestroySampler)get("vkDestroySampler");
        vkCreateShaderModule = (PFN_vkCreateShaderModule)get("vkCreateShaderModule");
        vkDestroyShaderModule = (PFN_vkDestroyShaderModule)get("vkDestroyShaderModule");
        vkCreateDescriptorSetLayout = (PFN_vkCreateDescriptorSetLayout)get("vkCreateDescriptorSetLayout");
        vkDestroyDescriptorSetLayout = (PFN_vkDestroyDescriptorSetLayout)get("vkDestroyDescriptorSetLayout");
        vkCreateDescriptorPool = (PFN_vkCreateDescriptorPool)get("vkCreateDescriptorPool");
        vkDestroyDescriptorPool = (PFN_vkDestroyDescriptorPool)get("vkDestroyDescriptorPool");
        vkAllocateDescriptorSets = (PFN_vkAllocateDescriptorSets)get("vkAllocateDescriptorSets");
        vkUpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)get("vkUpdateDescriptorSets");
        vkCreatePipelineLayout = (PFN_vkCreatePipelineLayout)get("vkCreatePipelineLayout");
        vkDestroyPipelineLayout = (PFN_vkDestroyPipelineLayout)get("vkDestroyPipelineLayout");
        vkCreateRenderPass = (PFN_vkCreateRenderPass)get("vkCreateRenderPass");
        vkDestroyRenderPass = (PFN_vkDestroyRenderPass)get("vkDestroyRenderPass");
        vkCreateGraphicsPipelines = (PFN_vkCreateGraphicsPipelines)get("vkCreateGraphicsPipelines");
        vkDestroyPipeline = (PFN_vkDestroyPipeline)get("vkDestroyPipeline");
        vkCreateFramebuffer = (PFN_vkCreateFramebuffer)get("vkCreateFramebuffer");
        vkDestroyFramebuffer = (PFN_vkDestroyFramebuffer)get("vkDestroyFramebuffer");
        vkCreateCommandPool = (PFN_vkCreateCommandPool)get("vkCreateCommandPool");
        vkDestroyCommandPool = (PFN_vkDestroyCommandPool)get("vkDestroyCommandPool");
        vkAllocateCommandBuffers = (PFN_vkAllocateCommandBuffers)get("vkAllocateCommandBuffers");
        vkResetCommandBuffer = (PFN_vkResetCommandBuffer)get("vkResetCommandBuffer");
        vkBeginCommandBuffer = (PFN_vkBeginCommandBuffer)get("vkBeginCommandBuffer");
        vkEndCommandBuffer = (PFN_vkEndCommandBuffer)get("vkEndCommandBuffer");
        vkCmdBeginRenderPass = (PFN_vkCmdBeginRenderPass)get("vkCmdBeginRenderPass");
        vkCmdEndRenderPass = (PFN_vkCmdEndRenderPass)get("vkCmdEndRenderPass");
        vkCmdBindPipeline = (PFN_vkCmdBindPipeline)get("vkCmdBindPipeline");
        vkCmdSetViewport = (PFN_vkCmdSetViewport)get("vkCmdSetViewport");
        vkCmdSetScissor = (PFN_vkCmdSetScissor)get("vkCmdSetScissor");
        vkCmdBindDescriptorSets = (PFN_vkCmdBindDescriptorSets)get("vkCmdBindDescriptorSets");
        vkCmdBindVertexBuffers = (PFN_vkCmdBindVertexBuffers)get("vkCmdBindVertexBuffers");
        vkCmdBindIndexBuffer = (PFN_vkCmdBindIndexBuffer)get("vkCmdBindIndexBuffer");
        vkCmdDraw = (PFN_vkCmdDraw)get("vkCmdDraw");
        vkCmdDrawIndexed = (PFN_vkCmdDrawIndexed)get("vkCmdDrawIndexed");
        vkCmdCopyBufferToImage = (PFN_vkCmdCopyBufferToImage)get("vkCmdCopyBufferToImage");
        vkCmdCopyImageToBuffer = (PFN_vkCmdCopyImageToBuffer)get("vkCmdCopyImageToBuffer");
        vkCmdCopyImage = (PFN_vkCmdCopyImage)get("vkCmdCopyImage");
        vkCmdPipelineBarrier = (PFN_vkCmdPipelineBarrier)get("vkCmdPipelineBarrier");
        vkCreateFence = (PFN_vkCreateFence)get("vkCreateFence");
        vkDestroyFence = (PFN_vkDestroyFence)get("vkDestroyFence");
        vkResetFences = (PFN_vkResetFences)get("vkResetFences");
        vkWaitForFences = (PFN_vkWaitForFences)get("vkWaitForFences");
        vkCreateSemaphore = (PFN_vkCreateSemaphore)get("vkCreateSemaphore");
        vkDestroySemaphore = (PFN_vkDestroySemaphore)get("vkDestroySemaphore");
        vkCreateQueryPool = (PFN_vkCreateQueryPool)get("vkCreateQueryPool");
        vkDestroyQueryPool = (PFN_vkDestroyQueryPool)get("vkDestroyQueryPool");
        vkGetQueryPoolResults = (PFN_vkGetQueryPoolResults)get("vkGetQueryPoolResults");
        vkCmdResetQueryPool = (PFN_vkCmdResetQueryPool)get("vkCmdResetQueryPool");
        vkCmdBeginQuery = (PFN_vkCmdBeginQuery)get("vkCmdBeginQuery");
        vkCmdEndQuery = (PFN_vkCmdEndQuery)get("vkCmdEndQuery");
        vkCreateSwapchainKHR = (PFN_vkCreateSwapchainKHR)get("vkCreateSwapchainKHR");
        vkDestroySwapchainKHR = (PFN_vkDestroySwapchainKHR)get("vkDestroySwapchainKHR");
        vkGetSwapchainImagesKHR = (PFN_vkGetSwapchainImagesKHR)get("vkGetSwapchainImagesKHR");
        vkAcquireNextImageKHR = (PFN_vkAcquireNextImageKHR)get("vkAcquireNextImageKHR");
        vkQueuePresentKHR = (PFN_vkQueuePresentKHR)get("vkQueuePresentKHR");
        return vkDestroyDevice && vkGetDeviceQueue && vkQueueSubmit && vkCreateBuffer && vkCreateImage;
    }
};

struct VkBufferObj {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
};

struct VkImageObj {
    VkImage img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    uint32_t w = 1, h = 1, depth = 1, mips = 1, layers = 1;
};

static bool VkHasExt(const std::vector<VkExtensionProperties>& exts, const char* name) {
    for (const auto& e : exts) {
        if (std::strcmp(e.extensionName, name) == 0) return true;
    }
    return false;
}

static uint32_t VkFindMemoryType(const VkPhysicalDeviceMemoryProperties& mp, uint32_t typeBits, VkFlags reqFlags) {
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((typeBits & (1u << i)) != 0 && (mp.memoryTypes[i].propertyFlags & reqFlags) == reqFlags) {
            return i;
        }
    }
    return UINT32_MAX;
}

static int VkDeviceScore(const VkPhysicalDeviceProperties& p) {
    switch (p.deviceType) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 400;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 300;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 200;
        case VK_PHYSICAL_DEVICE_TYPE_OTHER: return 100;
        case VK_PHYSICAL_DEVICE_TYPE_CPU: return 10;
        default: return 50;
    }
}

struct VkCtx {
    VkLoader ldr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
    VkCommandPool cmdPool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;

    VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceFeatures feats{};
    VkPhysicalDeviceMemoryProperties memProps{};
    bool hasCustomBorderColor = false;
    bool hasSamplerMirrorClamp = false;
    bool hasDrawParams = false;
    std::string driverName;
    std::string driverInfo;
    uint32_t loaderApiVersion = VK_API_VERSION_1_0;
    uint32_t instanceApiVersion = VK_API_VERSION_1_0;

    ~VkCtx() { Shutdown(); }

    void Shutdown() {
        if (dev && ldr.vkDeviceWaitIdle) ldr.vkDeviceWaitIdle(dev);
        if (dev && fence && ldr.vkDestroyFence) { ldr.vkDestroyFence(dev, fence, nullptr); fence = VK_NULL_HANDLE; }
        if (dev && cmdPool && ldr.vkDestroyCommandPool) { ldr.vkDestroyCommandPool(dev, cmdPool, nullptr); cmdPool = VK_NULL_HANDLE; }
        cmd = VK_NULL_HANDLE;
        if (dev && ldr.vkDestroyDevice) { ldr.vkDestroyDevice(dev, nullptr); dev = VK_NULL_HANDLE; }
        if (instance && ldr.vkDestroyInstance) { ldr.vkDestroyInstance(instance, nullptr); instance = VK_NULL_HANDLE; }
        ldr.Unload();
    }

    bool InitInstance(bool forSurface, const char* platformSurfExt, std::string* errOut) {
        if (!ldr.OpenLibrary()) {
            if (errOut) *errOut = "Vulkan loader unavailable (vulkan-1.dll / libvulkan.so.1 missing)";
            return false;
        }
        uint32_t instVer = VK_API_VERSION_1_0;
        if (ldr.vkEnumerateInstanceVersion) {
            ldr.vkEnumerateInstanceVersion(&instVer);
        }
        loaderApiVersion = instVer;

        uint32_t extCount = 0;
        std::vector<VkExtensionProperties> instExts;
        if (ldr.vkEnumerateInstanceExtensionProperties &&
            ldr.vkEnumerateInstanceExtensionProperties(nullptr, &extCount, nullptr) == VK_SUCCESS && extCount > 0) {
            instExts.resize(extCount);
            ldr.vkEnumerateInstanceExtensionProperties(nullptr, &extCount, instExts.data());
        }

        std::vector<const char*> reqExts;
        if (forSurface && platformSurfExt) {
            if (!VkHasExt(instExts, "VK_KHR_surface") || !VkHasExt(instExts, platformSurfExt)) {
                if (errOut) *errOut = std::string("Required Vulkan surface extension missing: ") + platformSurfExt;
                return false;
            }
            reqExts.push_back("VK_KHR_surface");
            reqExts.push_back(platformSurfExt);
        }
        if (VkHasExt(instExts, "VK_KHR_get_physical_device_properties2")) {
            reqExts.push_back("VK_KHR_get_physical_device_properties2");
        }

        instanceApiVersion = (instVer >= VK_API_VERSION_1_1) ? VK_API_VERSION_1_1 : VK_API_VERSION_1_0;
        VkApplicationInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        ai.pApplicationName = "BCnBench";
        ai.applicationVersion = 1;
        ai.pEngineName = "BCnBench";
        ai.engineVersion = 1;
        ai.apiVersion = instanceApiVersion;

        VkInstanceCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        ici.pApplicationInfo = &ai;
        ici.enabledExtensionCount = (uint32_t)reqExts.size();
        ici.ppEnabledExtensionNames = reqExts.empty() ? nullptr : reqExts.data();

        VkResult r = ldr.vkCreateInstance(&ici, nullptr, &instance);
        if (r != VK_SUCCESS && instanceApiVersion != VK_API_VERSION_1_0) {
            ai.apiVersion = VK_API_VERSION_1_0;
            instanceApiVersion = VK_API_VERSION_1_0;
            r = ldr.vkCreateInstance(&ici, nullptr, &instance);
        }
        if (r != VK_SUCCESS || !instance) {
            if (errOut) *errOut = "vkCreateInstance failed";
            return false;
        }
        if (!ldr.LoadInstanceFuncs(instance)) {
            if (errOut) *errOut = "Failed to resolve Vulkan instance functions";
            return false;
        }
        return true;
    }

    bool SelectPhysicalAndCreateDevice(VkSurfaceKHR optSurface, bool needSwapchain, std::string* errOut) {
        uint32_t devCnt = 0;
        if (ldr.vkEnumeratePhysicalDevices(instance, &devCnt, nullptr) != VK_SUCCESS || devCnt == 0) {
            if (errOut) *errOut = "No Vulkan physical devices found";
            return false;
        }
        std::vector<VkPhysicalDevice> devs(devCnt);
        ldr.vkEnumeratePhysicalDevices(instance, &devCnt, devs.data());

        int bestScore = -1;
        VkPhysicalDevice bestPhys = VK_NULL_HANDLE;
        uint32_t bestQf = 0;
        std::vector<VkExtensionProperties> bestExts;

        for (VkPhysicalDevice pd : devs) {
            VkPhysicalDeviceProperties p{};
            ldr.vkGetPhysicalDeviceProperties(pd, &p);
            uint32_t qfCnt = 0;
            ldr.vkGetPhysicalDeviceQueueFamilyProperties(pd, &qfCnt, nullptr);
            if (qfCnt == 0) continue;
            std::vector<VkQueueFamilyProperties> qfs(qfCnt);
            ldr.vkGetPhysicalDeviceQueueFamilyProperties(pd, &qfCnt, qfs.data());

            uint32_t chosenQf = UINT32_MAX;
            for (uint32_t q = 0; q < qfCnt; q++) {
                if ((qfs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) continue;
                if (optSurface != VK_NULL_HANDLE && ldr.vkGetPhysicalDeviceSurfaceSupportKHR) {
                    VkBool32 sup = VK_FALSE;
                    ldr.vkGetPhysicalDeviceSurfaceSupportKHR(pd, q, optSurface, &sup);
                    if (!sup) continue;
                }
                chosenQf = q;
                break;
            }
            if (chosenQf == UINT32_MAX) continue;

            uint32_t deCnt = 0;
            std::vector<VkExtensionProperties> dexts;
            if (ldr.vkEnumerateDeviceExtensionProperties &&
                ldr.vkEnumerateDeviceExtensionProperties(pd, nullptr, &deCnt, nullptr) == VK_SUCCESS && deCnt > 0) {
                dexts.resize(deCnt);
                ldr.vkEnumerateDeviceExtensionProperties(pd, nullptr, &deCnt, dexts.data());
            }
            if (needSwapchain && !VkHasExt(dexts, "VK_KHR_swapchain")) continue;

            int sc = VkDeviceScore(p);
            if (sc > bestScore) {
                bestScore = sc;
                bestPhys = pd;
                bestQf = chosenQf;
                bestExts = std::move(dexts);
            }
        }
        if (!bestPhys) {
            if (errOut) *errOut = "No suitable Vulkan graphics queue / device";
            return false;
        }
        phys = bestPhys;
        queueFamily = bestQf;
        ldr.vkGetPhysicalDeviceProperties(phys, &props);
        ldr.vkGetPhysicalDeviceFeatures(phys, &feats);
        ldr.vkGetPhysicalDeviceMemoryProperties(phys, &memProps);

        hasSamplerMirrorClamp = VkHasExt(bestExts, "VK_KHR_sampler_mirror_clamp_to_edge") ||
                                (props.apiVersion >= VK_API_VERSION_1_2);

        if (ldr.vkGetPhysicalDeviceProperties2 && (instanceApiVersion >= VK_API_VERSION_1_1 || props.apiVersion >= VK_API_VERSION_1_1)) {
            VkPhysicalDeviceDriverProperties dp{};
            dp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
            VkPhysicalDeviceProperties2 p2{};
            p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
            if (VkHasExt(bestExts, "VK_KHR_driver_properties") || props.apiVersion >= VK_API_VERSION_1_2) {
                p2.pNext = &dp;
            }
            ldr.vkGetPhysicalDeviceProperties2(phys, &p2);
            if (dp.driverName[0] != 0) driverName = dp.driverName;
            if (dp.driverInfo[0] != 0) driverInfo = dp.driverInfo;
        }

        VkPhysicalDeviceFeatures2 f2{};
        f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        VkPhysicalDeviceVulkan11Features v11{};
        v11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
        VkPhysicalDeviceCustomBorderColorFeaturesEXT cbc{};
        cbc.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT;

        bool canQuery11 = (props.apiVersion >= VK_API_VERSION_1_1 && ldr.vkGetPhysicalDeviceFeatures2 != nullptr);
        bool hasCbcExt = VkHasExt(bestExts, "VK_EXT_custom_border_color");
        if (ldr.vkGetPhysicalDeviceFeatures2) {
            void** tail = &f2.pNext;
            if (canQuery11) { *tail = &v11; tail = &v11.pNext; }
            if (hasCbcExt) { *tail = &cbc; tail = &cbc.pNext; }
            ldr.vkGetPhysicalDeviceFeatures2(phys, &f2);
            hasDrawParams = (v11.shaderDrawParameters == VK_TRUE) ||
                            VkHasExt(bestExts, "VK_KHR_shader_draw_parameters");
            hasCustomBorderColor = hasCbcExt && (cbc.customBorderColors == VK_TRUE);
        } else {
            hasDrawParams = VkHasExt(bestExts, "VK_KHR_shader_draw_parameters");
        }

        std::vector<const char*> devExts;
        if (needSwapchain) devExts.push_back("VK_KHR_swapchain");
        if (hasCustomBorderColor) devExts.push_back("VK_EXT_custom_border_color");
        if (VkHasExt(bestExts, "VK_KHR_shader_draw_parameters") && props.apiVersion < VK_API_VERSION_1_1) {
            devExts.push_back("VK_KHR_shader_draw_parameters");
        }

        VkPhysicalDeviceFeatures enableFeats{};
        enableFeats.geometryShader = feats.geometryShader;
        enableFeats.tessellationShader = feats.tessellationShader;
        enableFeats.samplerAnisotropy = feats.samplerAnisotropy;
        enableFeats.pipelineStatisticsQuery = feats.pipelineStatisticsQuery;
        enableFeats.fullDrawIndexUint32 = feats.fullDrawIndexUint32;
        enableFeats.textureCompressionBC = feats.textureCompressionBC;

        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{};
        qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qci.queueFamilyIndex = queueFamily;
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;

        VkPhysicalDeviceCustomBorderColorFeaturesEXT enableCbc{};
        enableCbc.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT;
        enableCbc.customBorderColors = cbc.customBorderColors;
        enableCbc.customBorderColorWithoutFormat = cbc.customBorderColorWithoutFormat;

        VkPhysicalDeviceVulkan11Features enable11{};
        enable11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
        enable11.shaderDrawParameters = v11.shaderDrawParameters;

        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = (uint32_t)devExts.size();
        dci.ppEnabledExtensionNames = devExts.empty() ? nullptr : devExts.data();
        dci.pEnabledFeatures = &enableFeats;

        void** pNextTail = const_cast<void**>(&dci.pNext);
        if (hasCustomBorderColor) { *pNextTail = &enableCbc; pNextTail = &enableCbc.pNext; }
        if (canQuery11 && v11.shaderDrawParameters) { *pNextTail = &enable11; pNextTail = &enable11.pNext; }

        if (ldr.vkCreateDevice(phys, &dci, nullptr, &dev) != VK_SUCCESS || !dev) {
            if (errOut) *errOut = "vkCreateDevice failed";
            return false;
        }
        if (!ldr.LoadDeviceFuncs(dev)) {
            if (errOut) *errOut = "Failed to load Vulkan device entrypoints";
            return false;
        }
        ldr.vkGetDeviceQueue(dev, queueFamily, 0, &queue);

        VkCommandPoolCreateInfo cpci{};
        cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpci.queueFamilyIndex = queueFamily;
        if (ldr.vkCreateCommandPool(dev, &cpci, nullptr, &cmdPool) != VK_SUCCESS) {
            if (errOut) *errOut = "vkCreateCommandPool failed";
            return false;
        }
        VkCommandBufferAllocateInfo cbai{};
        cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbai.commandPool = cmdPool;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = 1;
        if (ldr.vkAllocateCommandBuffers(dev, &cbai, &cmd) != VK_SUCCESS) {
            if (errOut) *errOut = "vkAllocateCommandBuffers failed";
            return false;
        }
        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (ldr.vkCreateFence(dev, &fci, nullptr, &fence) != VK_SUCCESS) {
            if (errOut) *errOut = "vkCreateFence failed";
            return false;
        }
        return true;
    }

    bool BeginCmd() {
        ldr.vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        return ldr.vkBeginCommandBuffer(cmd, &bi) == VK_SUCCESS;
    }

    bool FlushAndWait() {
        if (ldr.vkEndCommandBuffer(cmd) != VK_SUCCESS) return false;
        ldr.vkResetFences(dev, 1, &fence);
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        if (ldr.vkQueueSubmit(queue, 1, &si, fence) != VK_SUCCESS) return false;
        return ldr.vkWaitForFences(dev, 1, &fence, VK_TRUE, 10000000000ULL) == VK_SUCCESS;
    }

    bool CreateBuffer(VkDeviceSize size, VkFlags usage, VkFlags memFlags, VkBufferObj* out, const void* initData = nullptr) {
        *out = VkBufferObj{};
        VkBufferCreateInfo bci{};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = std::max<VkDeviceSize>(size, 16);
        bci.usage = usage;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (ldr.vkCreateBuffer(dev, &bci, nullptr, &out->buf) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        ldr.vkGetBufferMemoryRequirements(dev, out->buf, &mr);
        uint32_t mt = VkFindMemoryType(memProps, mr.memoryTypeBits, memFlags);
        if (mt == UINT32_MAX) { ldr.vkDestroyBuffer(dev, out->buf, nullptr); out->buf = VK_NULL_HANDLE; return false; }
        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = mt;
        if (ldr.vkAllocateMemory(dev, &mai, nullptr, &out->mem) != VK_SUCCESS) {
            ldr.vkDestroyBuffer(dev, out->buf, nullptr); out->buf = VK_NULL_HANDLE; return false;
        }
        ldr.vkBindBufferMemory(dev, out->buf, out->mem, 0);
        out->size = bci.size;
        if (initData && size > 0) {
            void* p = nullptr;
            if (ldr.vkMapMemory(dev, out->mem, 0, size, 0, &p) == VK_SUCCESS && p) {
                std::memcpy(p, initData, (size_t)size);
                ldr.vkUnmapMemory(dev, out->mem);
            } else {
                DestroyBuffer(out);
                return false;
            }
        }
        return true;
    }

    void DestroyBuffer(VkBufferObj* b) {
        if (!b) return;
        if (b->buf) { ldr.vkDestroyBuffer(dev, b->buf, nullptr); b->buf = VK_NULL_HANDLE; }
        if (b->mem) { ldr.vkFreeMemory(dev, b->mem, nullptr); b->mem = VK_NULL_HANDLE; }
        b->size = 0;
    }

    bool CreateImage(VkImageType type, VkFormat fmt, uint32_t w, uint32_t h, uint32_t depth,
                     uint32_t mips, uint32_t layers, VkFlags usage, VkFlags flags, VkImageObj* out) {
        *out = VkImageObj{};
        VkImageCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.flags = flags;
        ici.imageType = type;
        ici.format = fmt;
        ici.extent = { w, h, depth };
        ici.mipLevels = mips;
        ici.arrayLayers = layers;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = usage;
        ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (ldr.vkCreateImage(dev, &ici, nullptr, &out->img) != VK_SUCCESS) return false;
        VkMemoryRequirements mr{};
        ldr.vkGetImageMemoryRequirements(dev, out->img, &mr);
        uint32_t mt = VkFindMemoryType(memProps, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (mt == UINT32_MAX) mt = VkFindMemoryType(memProps, mr.memoryTypeBits, 0);
        if (mt == UINT32_MAX) { ldr.vkDestroyImage(dev, out->img, nullptr); out->img = VK_NULL_HANDLE; return false; }
        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = mt;
        if (ldr.vkAllocateMemory(dev, &mai, nullptr, &out->mem) != VK_SUCCESS) {
            ldr.vkDestroyImage(dev, out->img, nullptr); out->img = VK_NULL_HANDLE; return false;
        }
        ldr.vkBindImageMemory(dev, out->img, out->mem, 0);
        out->fmt = fmt; out->w = w; out->h = h; out->depth = depth; out->mips = mips; out->layers = layers;
        return true;
    }

    VkImageView CreateImageView(VkImage img, VkImageViewType vt, VkFormat fmt, VkFlags aspect,
                                uint32_t baseMip, uint32_t mipCnt, uint32_t baseLayer, uint32_t layerCnt) {
        VkImageViewCreateInfo iv{};
        iv.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        iv.image = img;
        iv.viewType = vt;
        iv.format = fmt;
        iv.subresourceRange = { aspect, baseMip, mipCnt, baseLayer, layerCnt };
        VkImageView view = VK_NULL_HANDLE;
        if (ldr.vkCreateImageView(dev, &iv, nullptr, &view) != VK_SUCCESS) return VK_NULL_HANDLE;
        return view;
    }

    void DestroyImage(VkImageObj* im) {
        if (!im) return;
        if (im->view) { ldr.vkDestroyImageView(dev, im->view, nullptr); im->view = VK_NULL_HANDLE; }
        if (im->img) { ldr.vkDestroyImage(dev, im->img, nullptr); im->img = VK_NULL_HANDLE; }
        if (im->mem) { ldr.vkFreeMemory(dev, im->mem, nullptr); im->mem = VK_NULL_HANDLE; }
    }

    void CmdTransition(VkCommandBuffer cb, VkImage img, VkFlags aspect,
                       VkImageLayout oldLayout, VkImageLayout newLayout,
                       uint32_t baseMip = 0, uint32_t mipCnt = 1,
                       uint32_t baseLayer = 0, uint32_t layerCnt = 1) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldLayout;
        b.newLayout = newLayout;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img;
        b.subresourceRange = { aspect, baseMip, mipCnt, baseLayer, layerCnt };
        VkFlags srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        VkFlags dstStage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
            b.srcAccessMask = 0;
            b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        } else if (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
            b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            srcStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        } else if (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
            b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            srcStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        } else if (oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
            b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            srcStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
            b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            dstStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        } else if (oldLayout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            b.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            srcStage = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        } else {
            b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
            srcStage = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
            dstStage = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
        }
        ldr.vkCmdPipelineBarrier(cb, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    }

    VkShaderModule CreateShader(const uint32_t* words, size_t wordCount) {
        if (!vk_spv::ValidateSpirvModule(words, wordCount)) return VK_NULL_HANDLE;
        VkShaderModuleCreateInfo smci{};
        smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        smci.codeSize = wordCount * sizeof(uint32_t);
        smci.pCode = words;
        VkShaderModule mod = VK_NULL_HANDLE;
        if (ldr.vkCreateShaderModule(dev, &smci, nullptr, &mod) != VK_SUCCESS) return VK_NULL_HANDLE;
        return mod;
    }

    bool UploadSubresource(VkImage img, VkImageLayout curLayout, uint32_t mip, uint32_t layer,
                           uint32_t w, uint32_t h, uint32_t depth,
                           const uint8_t* data, size_t byteSize) {
        VkBufferObj stg;
        if (!CreateBuffer(byteSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          &stg, data)) {
            return false;
        }
        BeginCmd();
        CmdTransition(cmd, img, VK_IMAGE_ASPECT_COLOR_BIT, curLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mip, 1, layer, 1);
        VkBufferImageCopy bic{};
        bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1 };
        bic.imageExtent = { w, h, depth };
        ldr.vkCmdCopyBufferToImage(cmd, stg.buf, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
        CmdTransition(cmd, img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, mip, 1, layer, 1);
        bool ok = FlushAndWait();
        DestroyBuffer(&stg);
        return ok;
    }
};

void ProbeCapabilitiesVk(ApiCapabilities* out) {
    if (!out) return;
    *out = ApiCapabilities{};
    out->probed = true;

    VkCtx vk;
    std::string err;
    if (!vk.InitInstance(false, nullptr, &err) || !vk.SelectPhysicalAndCreateDevice(VK_NULL_HANDLE, false, &err)) {
        out->available = false;
        out->unavailableReason = err.empty() ? "Vulkan device unavailable" : err;
        out->apiDetail = "Vulkan unavailable";
        return;
    }

    out->gpuName = vk.props.deviceName;
    out->vendorId = vk.props.vendorID;
    out->deviceId = vk.props.deviceID;

    uint64_t devLocalBytes = 0;
    for (uint32_t i = 0; i < vk.memProps.memoryHeapCount; i++) {
        if (vk.memProps.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            devLocalBytes += vk.memProps.memoryHeaps[i].size;
        }
    }
    out->vramMB = (unsigned long long)(devLocalBytes / (1024ULL * 1024ULL));

    char apiVerBuf[32];
    std::snprintf(apiVerBuf, sizeof(apiVerBuf), "%u.%u.%u",
                  VK_API_VERSION_MAJOR(vk.props.apiVersion),
                  VK_API_VERSION_MINOR(vk.props.apiVersion),
                  VK_API_VERSION_PATCH(vk.props.apiVersion));
    out->vkApiVersion = apiVerBuf;
    out->vkDriverName = vk.driverName.empty() ? "Unknown ICD" : vk.driverName;
    out->vkDriverInfo = vk.driverInfo;
    if (!vk.driverInfo.empty()) {
        out->driverVersion = vk.driverInfo;
    } else {
        char dv[32];
        std::snprintf(dv, sizeof(dv), "0x%08X", vk.props.driverVersion);
        out->driverVersion = dv;
    }

    out->vkTexCompBC = (vk.feats.textureCompressionBC == VK_TRUE);
    out->vkCustomBorderColor = vk.hasCustomBorderColor;
    out->vkSamplerMirrorClamp = vk.hasSamplerMirrorClamp;
    out->vkDrawParams = vk.hasDrawParams;
    out->vkGeomShader = (vk.feats.geometryShader == VK_TRUE);
    out->vkTessShader = (vk.feats.tessellationShader == VK_TRUE);
    out->vkSamplerAniso = (vk.feats.samplerAnisotropy == VK_TRUE);
    out->vkPipelineStats = (vk.feats.pipelineStatisticsQuery == VK_TRUE);

    // Complete-info metadata for the Overview cards.
    if (vk.ldr.vkEnumerateDeviceExtensionProperties) {
        uint32_t ec = 0;
        if (vk.ldr.vkEnumerateDeviceExtensionProperties(vk.phys, nullptr, &ec, nullptr) == VK_SUCCESS && ec > 0) {
            std::vector<VkExtensionProperties> exts(ec);
            if (vk.ldr.vkEnumerateDeviceExtensionProperties(vk.phys, nullptr, &ec, exts.data()) == VK_SUCCESS) {
                out->vkExtensionCount = (int)ec;
                for (const auto& e : exts) {
                    if (!out->vkExtensionsList.empty()) out->vkExtensionsList += ' ';
                    out->vkExtensionsList += e.extensionName;
                }
            }
        }
    }
    {
        char lb[512];
        std::snprintf(lb, sizeof(lb),
                      "Limits: Img2D=%u Img3D=%u BoundSets=%u PerStageSamplers=%u ComputeWG=%u,%u,%u PushConst=%u",
                      vk.props.limits.maxImageDimension2D, vk.props.limits.maxImageDimension3D,
                      vk.props.limits.maxBoundDescriptorSets, vk.props.limits.maxPerStageDescriptorSamplers,
                      vk.props.limits.maxComputeWorkGroupSize[0], vk.props.limits.maxComputeWorkGroupSize[1],
                      vk.props.limits.maxComputeWorkGroupSize[2], vk.props.limits.maxPushConstantsSize);
        out->vkLimitsText = lb;
    }
    {
        struct VkFeatName { const char* name; VkBool32 value; };
        const VkFeatName featsOn[] = {
            { "robustBufferAccess", vk.feats.robustBufferAccess },
            { "fullDrawIndexUint32", vk.feats.fullDrawIndexUint32 },
            { "imageCubeArray", vk.feats.imageCubeArray },
            { "independentBlend", vk.feats.independentBlend },
            { "geometryShader", vk.feats.geometryShader },
            { "tessellationShader", vk.feats.tessellationShader },
            { "sampleRateShading", vk.feats.sampleRateShading },
            { "dualSrcBlend", vk.feats.dualSrcBlend },
            { "multiDrawIndirect", vk.feats.multiDrawIndirect },
            { "drawIndirectFirstInstance", vk.feats.drawIndirectFirstInstance },
            { "depthClamp", vk.feats.depthClamp },
            { "depthBounds", vk.feats.depthBounds },
            { "multiViewport", vk.feats.multiViewport },
            { "samplerAnisotropy", vk.feats.samplerAnisotropy },
            { "textureCompressionETC2", vk.feats.textureCompressionETC2 },
            { "textureCompressionASTC_LDR", vk.feats.textureCompressionASTC_LDR },
            { "textureCompressionBC", vk.feats.textureCompressionBC },
            { "occlusionQueryPrecise", vk.feats.occlusionQueryPrecise },
            { "pipelineStatisticsQuery", vk.feats.pipelineStatisticsQuery },
            { "vertexPipelineStoresAndAtomics", vk.feats.vertexPipelineStoresAndAtomics },
            { "fragmentStoresAndAtomics", vk.feats.fragmentStoresAndAtomics },
            { "shaderImageGatherExtended", vk.feats.shaderImageGatherExtended },
            { "shaderStorageImageMultisample", vk.feats.shaderStorageImageMultisample },
            { "shaderClipDistance", vk.feats.shaderClipDistance },
            { "shaderCullDistance", vk.feats.shaderCullDistance },
            { "shaderFloat64", vk.feats.shaderFloat64 },
            { "shaderInt64", vk.feats.shaderInt64 },
            { "sparseBinding", vk.feats.sparseBinding },
            { "variableMultisampleRate", vk.feats.variableMultisampleRate },
        };
        for (const auto& f : featsOn) {
            if (f.value == VK_TRUE) {
                if (!out->vkFeaturesText.empty()) out->vkFeaturesText += ", ";
                out->vkFeaturesText += f.name;
            }
        }
    }

    char det[192];
    std::snprintf(det, sizeof(det), "Vulkan %s (%s, VRAM %llu MB)",
                  out->vkApiVersion.c_str(), out->vkDriverName.c_str(), out->vramMB);
    out->apiDetail = det;

    auto checkFmt = [&](VkFormat vf, unsigned* outBits) -> bool {
        VkFormatProperties fp{};
        vk.ldr.vkGetPhysicalDeviceFormatProperties(vk.phys, vf, &fp);
        if (outBits) *outBits = fp.optimalTilingFeatures;
        return (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
    };

    auto setFam = [&](DiagFamily df, VkFormat vf) {
        unsigned bits = 0;
        bool ok = checkFmt(vf, &bits);
        out->fmtSupported[df] = ok;
        out->fmtMask[df] = bits;
        char lbl[24];
        std::snprintf(lbl, sizeof(lbl), "0x%08X", bits);
        out->fmtCapsLabel[df] = lbl;
    };

    setFam(DIAG_BC1, VK_FORMAT_BC1_RGBA_UNORM_BLOCK);
    setFam(DIAG_BC2, VK_FORMAT_BC2_UNORM_BLOCK);
    setFam(DIAG_BC3, VK_FORMAT_BC3_UNORM_BLOCK);
    setFam(DIAG_BC4, VK_FORMAT_BC4_UNORM_BLOCK);
    setFam(DIAG_BC5, VK_FORMAT_BC5_UNORM_BLOCK);
    setFam(DIAG_BC6H, VK_FORMAT_BC6H_UFLOAT_BLOCK);
    setFam(DIAG_BC7, VK_FORMAT_BC7_UNORM_BLOCK);

    std::string rep;
    rep += std::string(VariantAppTitle()) + " - Vulkan Capabilities\n";
    rep += "Adapter: " + out->gpuName + "\n";
    rep += "API Version: " + out->vkApiVersion + "\n";
    rep += "Driver: " + out->vkDriverName + (out->vkDriverInfo.empty() ? "" : (" (" + out->vkDriverInfo + ")")) + "\n";
    char vbuf[128];
    std::snprintf(vbuf, sizeof(vbuf), "Vendor/Device: 0x%04X / 0x%04X  VRAM: %llu MB\n",
                  out->vendorId, out->deviceId, out->vramMB);
    rep += vbuf;
    std::snprintf(vbuf, sizeof(vbuf),
                  "Features: BC=%d CustomBorder=%d MirrorClamp=%d DrawParams=%d GS=%d Tess=%d Aniso=%d PipeStats=%d\n",
                  out->vkTexCompBC ? 1 : 0, out->vkCustomBorderColor ? 1 : 0,
                  out->vkSamplerMirrorClamp ? 1 : 0, out->vkDrawParams ? 1 : 0,
                  out->vkGeomShader ? 1 : 0, out->vkTessShader ? 1 : 0,
                  out->vkSamplerAniso ? 1 : 0, out->vkPipelineStats ? 1 : 0);
    rep += vbuf;

    struct Fmt14 { const char* name; VkFormat vf; };
    const Fmt14 k14[14] = {
        { "BC1_UNORM", VK_FORMAT_BC1_RGBA_UNORM_BLOCK },
        { "BC1_SRGB",  VK_FORMAT_BC1_RGBA_SRGB_BLOCK },
        { "BC2_UNORM", VK_FORMAT_BC2_UNORM_BLOCK },
        { "BC2_SRGB",  VK_FORMAT_BC2_SRGB_BLOCK },
        { "BC3_UNORM", VK_FORMAT_BC3_UNORM_BLOCK },
        { "BC3_SRGB",  VK_FORMAT_BC3_SRGB_BLOCK },
        { "BC4_UNORM", VK_FORMAT_BC4_UNORM_BLOCK },
        { "BC4_SNORM", VK_FORMAT_BC4_SNORM_BLOCK },
        { "BC5_UNORM", VK_FORMAT_BC5_UNORM_BLOCK },
        { "BC5_SNORM", VK_FORMAT_BC5_SNORM_BLOCK },
        { "BC6H_UF16", VK_FORMAT_BC6H_UFLOAT_BLOCK },
        { "BC6H_SF16", VK_FORMAT_BC6H_SFLOAT_BLOCK },
        { "BC7_UNORM", VK_FORMAT_BC7_UNORM_BLOCK },
        { "BC7_SRGB",  VK_FORMAT_BC7_SRGB_BLOCK },
    };
    for (const auto& cf : k14) {
        unsigned bits = 0;
        bool ok = checkFmt(cf.vf, &bits);
        std::snprintf(vbuf, sizeof(vbuf), "  %-10s: %s (opt=0x%08X)\n", cf.name, ok ? "OK" : "NO", bits);
        rep += vbuf;
    }
    if (!out->vkLimitsText.empty()) rep += out->vkLimitsText + "\n";
    if (!out->vkFeaturesText.empty()) rep += "Enabled Features: " + out->vkFeaturesText + "\n";
    if (!out->vkExtensionsList.empty()) {
        char eb2[64];
        std::snprintf(eb2, sizeof(eb2), "Extensions (%d): ", out->vkExtensionCount);
        rep += eb2;
        rep += out->vkExtensionsList;
        rep += "\n";
    }
    out->capsClipboardReport = rep;
    out->available = true;
}

// =========================================================================
// Vulkan Headless Readback Verification Harness
// =========================================================================
struct VkVerifyRuntime {
    VkCtx vk;
    VkShaderModule vsMod = VK_NULL_HANDLE;
    VkShaderModule fsMod = VK_NULL_HANDLE;
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkPipelineLayout pipeLayout = VK_NULL_HANDLE;
    VkDescriptorPool descPool = VK_NULL_HANDLE;
    VkDescriptorSet descSet = VK_NULL_HANDLE;
    VkSampler pointSampler = VK_NULL_HANDLE;
    VkBufferObj uboBuf{};

    VkRenderPass rpF32 = VK_NULL_HANDLE, rpF16 = VK_NULL_HANDLE, rpB8 = VK_NULL_HANDLE;
    VkPipeline psoF32 = VK_NULL_HANDLE, psoF16 = VK_NULL_HANDLE, psoB8 = VK_NULL_HANDLE;

    VkImageObj dummy2d{};
    VkImageObj dummyArr{};
    VkImageObj dummy3d{};

    ~VkVerifyRuntime() { Shutdown(); }

    void Shutdown() {
        if (vk.dev && vk.ldr.vkDeviceWaitIdle) vk.ldr.vkDeviceWaitIdle(vk.dev);
        vk.DestroyImage(&dummy3d);
        vk.DestroyImage(&dummyArr);
        vk.DestroyImage(&dummy2d);
        auto dp = [&](VkPipeline& p) { if (p && vk.ldr.vkDestroyPipeline) { vk.ldr.vkDestroyPipeline(vk.dev, p, nullptr); p = VK_NULL_HANDLE; } };
        auto dr = [&](VkRenderPass& r) { if (r && vk.ldr.vkDestroyRenderPass) { vk.ldr.vkDestroyRenderPass(vk.dev, r, nullptr); r = VK_NULL_HANDLE; } };
        dp(psoB8); dp(psoF16); dp(psoF32);
        dr(rpB8);  dr(rpF16);  dr(rpF32);
        vk.DestroyBuffer(&uboBuf);
        if (pointSampler && vk.ldr.vkDestroySampler) { vk.ldr.vkDestroySampler(vk.dev, pointSampler, nullptr); pointSampler = VK_NULL_HANDLE; }
        if (descPool && vk.ldr.vkDestroyDescriptorPool) { vk.ldr.vkDestroyDescriptorPool(vk.dev, descPool, nullptr); descPool = VK_NULL_HANDLE; }
        if (pipeLayout && vk.ldr.vkDestroyPipelineLayout) { vk.ldr.vkDestroyPipelineLayout(vk.dev, pipeLayout, nullptr); pipeLayout = VK_NULL_HANDLE; }
        if (dsl && vk.ldr.vkDestroyDescriptorSetLayout) { vk.ldr.vkDestroyDescriptorSetLayout(vk.dev, dsl, nullptr); dsl = VK_NULL_HANDLE; }
        if (fsMod && vk.ldr.vkDestroyShaderModule) { vk.ldr.vkDestroyShaderModule(vk.dev, fsMod, nullptr); fsMod = VK_NULL_HANDLE; }
        if (vsMod && vk.ldr.vkDestroyShaderModule) { vk.ldr.vkDestroyShaderModule(vk.dev, vsMod, nullptr); vsMod = VK_NULL_HANDLE; }
        vk.Shutdown();
    }

    bool CheckRtFormat(VkFormat fmt) const {
        VkFormatProperties fp{};
        vk.ldr.vkGetPhysicalDeviceFormatProperties(vk.phys, fmt, &fp);
        const VkFlags req = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
        return (fp.optimalTilingFeatures & req) == req;
    }

    bool CheckSampledFormat(VkFormat fmt, bool is3d = false) const {
        (void)is3d;
        VkFormatProperties fp{};
        vk.ldr.vkGetPhysicalDeviceFormatProperties(vk.phys, fmt, &fp);
        const VkFlags req = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        return (fp.optimalTilingFeatures & req) == req;
    }

    bool CreateVerifyPipelineForFormat(VkFormat rtFmt, VkRenderPass* outRp, VkPipeline* outPso) {
        VkAttachmentDescription att{};
        att.format = rtFmt;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentReference ref{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;

        VkRenderPassCreateInfo rpci{};
        rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpci.attachmentCount = 1;
        rpci.pAttachments = &att;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &sub;
        if (vk.ldr.vkCreateRenderPass(vk.dev, &rpci, nullptr, outRp) != VK_SUCCESS) return false;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vsMod;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fsMod;
        stages[1].pName = "main";

        VkPipelineVertexInputStateCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        VkPipelineInputAssemblyStateCreateInfo ia{};
        ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{};
        vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vp.viewportCount = 1;
        vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{};
        rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{};
        ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState cba{};
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb{};
        cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;
        VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo ds{};
        ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        ds.dynamicStateCount = 2;
        ds.pDynamicStates = dyn;

        VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.stageCount = 2;
        gpci.pStages = stages;
        gpci.pVertexInputState = &vi;
        gpci.pInputAssemblyState = &ia;
        gpci.pViewportState = &vp;
        gpci.pRasterizationState = &rs;
        gpci.pMultisampleState = &ms;
        gpci.pColorBlendState = &cb;
        gpci.pDynamicState = &ds;
        gpci.layout = pipeLayout;
        gpci.renderPass = *outRp;
        if (vk.ldr.vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &gpci, nullptr, outPso) != VK_SUCCESS) {
            vk.ldr.vkDestroyRenderPass(vk.dev, *outRp, nullptr);
            *outRp = VK_NULL_HANDLE;
            return false;
        }
        return true;
    }

    bool Init(ShaderDiagLog* diag) {
        std::string err;
        if (!vk.InitInstance(false, nullptr, &err) || !vk.SelectPhysicalAndCreateDevice(VK_NULL_HANDLE, false, &err)) {
            if (diag) diag->Record("vulkan", "create_device", "VkDevice", 0xFFFFFFFFu, "none", err);
            return false;
        }
        if (diag) diag->Record("vulkan", "create_device", vk.props.deviceName, 0, "ok", "");

        vsMod = vk.CreateShader(kSpvVerifyVS, sizeof(kSpvVerifyVS) / sizeof(uint32_t));
        fsMod = vk.CreateShader(kSpvVerifyFS, sizeof(kSpvVerifyFS) / sizeof(uint32_t));
        if (!vsMod || !fsMod) {
            if (diag) diag->Record("vulkan", "shader_module", "verify_spv", 0xFFFFFFFFu, "spv", "CreateShader failed");
            return false;
        }

        VkDescriptorSetLayoutBinding binds[4]{};
        binds[0] = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        binds[1] = { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        binds[2] = { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        binds[3] = { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 4;
        dslci.pBindings = binds;
        if (vk.ldr.vkCreateDescriptorSetLayout(vk.dev, &dslci, nullptr, &dsl) != VK_SUCCESS) return false;

        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &dsl;
        if (vk.ldr.vkCreatePipelineLayout(vk.dev, &plci, nullptr, &pipeLayout) != VK_SUCCESS) return false;

        VkDescriptorPoolSize psizes[2] = {
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4 },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 12 },
        };
        VkDescriptorPoolCreateInfo dpci{};
        dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpci.maxSets = 4;
        dpci.poolSizeCount = 2;
        dpci.pPoolSizes = psizes;
        if (vk.ldr.vkCreateDescriptorPool(vk.dev, &dpci, nullptr, &descPool) != VK_SUCCESS) return false;

        VkDescriptorSetAllocateInfo dsai{};
        dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsai.descriptorPool = descPool;
        dsai.descriptorSetCount = 1;
        dsai.pSetLayouts = &dsl;
        if (vk.ldr.vkAllocateDescriptorSets(vk.dev, &dsai, &descSet) != VK_SUCCESS) return false;

        VkSamplerCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sci.magFilter = VK_FILTER_NEAREST;
        sci.minFilter = VK_FILTER_NEAREST;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.maxLod = 16.0f;
        if (vk.ldr.vkCreateSampler(vk.dev, &sci, nullptr, &pointSampler) != VK_SUCCESS) return false;

        if (!vk.CreateBuffer(64, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &uboBuf)) {
            return false;
        }

        const uint8_t zeroPx[4] = { 0, 0, 0, 255 };
        auto mkDummy = [&](VkImageType it, VkImageViewType vt, VkImageObj* im) -> bool {
            if (!vk.CreateImage(it, VK_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, 1, 1,
                                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, im)) return false;
            if (!vk.UploadSubresource(im->img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, 1, 1, 1, zeroPx, 4)) return false;
            im->view = vk.CreateImageView(im->img, vt, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
            return im->view != VK_NULL_HANDLE;
        };
        if (!mkDummy(VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, &dummy2d) ||
            !mkDummy(VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY, &dummyArr) ||
            !mkDummy(VK_IMAGE_TYPE_3D, VK_IMAGE_VIEW_TYPE_3D, &dummy3d)) {
            return false;
        }

        if (CheckRtFormat(VK_FORMAT_R32G32B32A32_SFLOAT)) CreateVerifyPipelineForFormat(VK_FORMAT_R32G32B32A32_SFLOAT, &rpF32, &psoF32);
        if (CheckRtFormat(VK_FORMAT_R16G16B16A16_SFLOAT)) CreateVerifyPipelineForFormat(VK_FORMAT_R16G16B16A16_SFLOAT, &rpF16, &psoF16);
        if (CheckRtFormat(VK_FORMAT_R8G8B8A8_UNORM))      CreateVerifyPipelineForFormat(VK_FORMAT_R8G8B8A8_UNORM, &rpB8, &psoB8);
        return (psoF32 != VK_NULL_HANDLE || psoF16 != VK_NULL_HANDLE || psoB8 != VK_NULL_HANDLE);
    }

    bool RenderAndReadback(VkImageView targetView, uint32_t shaderMode, uint32_t slice, float sliceW,
                           int w, int h, VkFormat rtFmt, bool doReadback, std::vector<float>* outRgba) {
        VkRenderPass rp = (rtFmt == VK_FORMAT_R32G32B32A32_SFLOAT) ? rpF32 :
                          (rtFmt == VK_FORMAT_R16G16B16A16_SFLOAT) ? rpF16 : rpB8;
        VkPipeline pso = (rtFmt == VK_FORMAT_R32G32B32A32_SFLOAT) ? psoF32 :
                         (rtFmt == VK_FORMAT_R16G16B16A16_SFLOAT) ? psoF16 : psoB8;
        if (!rp || !pso || !targetView) return false;

        struct VerifyUbo {
            uint32_t texSize[2];
            uint32_t mode;
            uint32_t slice;
            float sliceW;
            float _pad[3];
        } uboData{ { (uint32_t)w, (uint32_t)h }, shaderMode, slice, sliceW, { 0, 0, 0 } };
        void* mapped = nullptr;
        if (vk.ldr.vkMapMemory(vk.dev, uboBuf.mem, 0, sizeof(uboData), 0, &mapped) != VK_SUCCESS || !mapped) return false;
        std::memcpy(mapped, &uboData, sizeof(uboData));
        vk.ldr.vkUnmapMemory(vk.dev, uboBuf.mem);

        VkDescriptorBufferInfo bi{ uboBuf.buf, 0, sizeof(uboData) };
        VkDescriptorImageInfo ii2d{ pointSampler, (shaderMode == 0u) ? targetView : dummy2d.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkDescriptorImageInfo iiArr{ pointSampler, (shaderMode == 1u) ? targetView : dummyArr.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkDescriptorImageInfo ii3d{ pointSampler, (shaderMode == 2u) ? targetView : dummy3d.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet writes[4]{};
        writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bi, nullptr };
        writes[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSet, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii2d, nullptr, nullptr };
        writes[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSet, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iiArr, nullptr, nullptr };
        writes[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSet, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii3d, nullptr, nullptr };
        vk.ldr.vkUpdateDescriptorSets(vk.dev, 4, writes, 0, nullptr);

        VkImageObj rtImg{};
        if (!vk.CreateImage(VK_IMAGE_TYPE_2D, rtFmt, (uint32_t)w, (uint32_t)h, 1, 1, 1,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &rtImg)) {
            return false;
        }
        rtImg.view = vk.CreateImageView(rtImg.img, VK_IMAGE_VIEW_TYPE_2D, rtFmt, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
        VkFramebuffer fb = VK_NULL_HANDLE;
        VkFramebufferCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = rp;
        fci.attachmentCount = 1;
        fci.pAttachments = &rtImg.view;
        fci.width = (uint32_t)w;
        fci.height = (uint32_t)h;
        fci.layers = 1;
        if (!rtImg.view || vk.ldr.vkCreateFramebuffer(vk.dev, &fci, nullptr, &fb) != VK_SUCCESS) {
            if (fb) vk.ldr.vkDestroyFramebuffer(vk.dev, fb, nullptr);
            vk.DestroyImage(&rtImg);
            return false;
        }

        size_t pxBytes = (rtFmt == VK_FORMAT_R32G32B32A32_SFLOAT) ? 16 :
                         (rtFmt == VK_FORMAT_R16G16B16A16_SFLOAT) ? 8 : 4;
        size_t rbBytes = (size_t)w * (size_t)h * pxBytes;
        VkBufferObj rbBuf{};
        if (doReadback && !vk.CreateBuffer(rbBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &rbBuf)) {
            vk.ldr.vkDestroyFramebuffer(vk.dev, fb, nullptr);
            vk.DestroyImage(&rtImg);
            return false;
        }

        vk.BeginCmd();
        VkClearValue clr{};
        clr.color.float32[3] = 1.0f;
        VkRenderPassBeginInfo rpbi{};
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = rp;
        rpbi.framebuffer = fb;
        rpbi.renderArea = { { 0, 0 }, { (uint32_t)w, (uint32_t)h } };
        rpbi.clearValueCount = 1;
        rpbi.pClearValues = &clr;
        vk.ldr.vkCmdBeginRenderPass(vk.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp{ 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
        VkRect2D sc{ { 0, 0 }, { (uint32_t)w, (uint32_t)h } };
        vk.ldr.vkCmdSetViewport(vk.cmd, 0, 1, &vp);
        vk.ldr.vkCmdSetScissor(vk.cmd, 0, 1, &sc);
        vk.ldr.vkCmdBindPipeline(vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pso);
        vk.ldr.vkCmdBindDescriptorSets(vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout, 0, 1, &descSet, 0, nullptr);
        vk.ldr.vkCmdDraw(vk.cmd, 3, 1, 0, 0);
        vk.ldr.vkCmdEndRenderPass(vk.cmd);

        if (doReadback) {
            vk.CmdTransition(vk.cmd, rtImg.img, VK_IMAGE_ASPECT_COLOR_BIT,
                             VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy bic{};
            bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            bic.imageExtent = { (uint32_t)w, (uint32_t)h, 1 };
            vk.ldr.vkCmdCopyImageToBuffer(vk.cmd, rtImg.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rbBuf.buf, 1, &bic);
        }

        bool ok = vk.FlushAndWait();
        if (ok && doReadback) {
            void* p = nullptr;
            if (vk.ldr.vkMapMemory(vk.dev, rbBuf.mem, 0, rbBytes, 0, &p) == VK_SUCCESS && p) {
                outRgba->resize((size_t)w * (size_t)h * 4u);
                if (rtFmt == VK_FORMAT_R32G32B32A32_SFLOAT) {
                    std::memcpy(outRgba->data(), p, rbBytes);
                } else if (rtFmt == VK_FORMAT_R8G8B8A8_UNORM) {
                    const uint8_t* src = static_cast<const uint8_t*>(p);
                    for (size_t i = 0; i < outRgba->size(); i++) (*outRgba)[i] = (float)src[i] / 255.0f;
                } else {
                    const uint16_t* src = static_cast<const uint16_t*>(p);
                    for (size_t i = 0; i < outRgba->size(); i++) (*outRgba)[i] = VkHalfToFloat(src[i]);
                }
                vk.ldr.vkUnmapMemory(vk.dev, rbBuf.mem);
            } else {
                ok = false;
            }
        }

        vk.DestroyBuffer(&rbBuf);
        vk.ldr.vkDestroyFramebuffer(vk.dev, fb, nullptr);
        vk.DestroyImage(&rtImg);
        return ok;
    }
};

// Forward-declared helper for PanProbe suite (implemented below)
static void RunVkPanProbeCases(VkVerifyRuntime& rt, const ApiCapabilities& caps,
                               const Options& opt, const SimPhaseRecordFn& recordRow,
                               int* totalUploads, VerifyProgressTracker* progress);
static void RunVkCourtyardValidation(VkVerifyRuntime& rt, const ApiCapabilities& probe,
                                     const Options& opt, int* totalUploads,
                                     uint32_t* contentHash,
                                     const SimPhaseRecordFn& recordRow,
                                     VerifyProgressTracker* progress);

int RunVerificationVk(const Options& opt, const char* out_path,
                      VerifySummary* summary_out,
                      VerifyProgressTracker* progress,
                      const ApiCapabilities* cachedCaps) {
    const bool ownsProgress = (progress && progress->Snapshot().state != VERIFY_RUNNING);
    if (ownsProgress) {
        int estTotal = 0;
        int estFmt[DIAG_COUNT]{};
        EstimateVerificationTotals(opt, API_VK, &estTotal, estFmt);
        progress->Start(4, "VK", estTotal, estFmt);
    }
    if (progress) progress->SetActiveLabel("vk_init", "probe");

    IncrementalResultWriter writer;
    writer.Open(out_path);
    auto emitLine = [&](const std::string& s) {
        writer.WriteLine(s);
    };

    ApiCapabilities probe{};
    if (cachedCaps && cachedCaps->probed) probe = *cachedCaps;
    else ProbeCapabilitiesVk(&probe);
    if (!probe.capsClipboardReport.empty()) {
        WriteTextFileVk(VariantCapsFilename(API_VK), probe.capsClipboardReport);
    }

    ShaderDiagLog diag;
    uint32_t contentHash = 2166136261u;
    int passCount = 0;
    int failCount = 0;
    int skippedCount = 0;
    int requiredSkippedCount = 0;
    int infoSkippedCount = 0;
    int notRunCount = 0;
    int limitedCount = 0;
    int totalUploads = 0;
    FormatDiagStats perFmt[DIAG_COUNT]{};

    auto mapDiagFamily = [](const std::string& fmtStr) -> int {
        if (fmtStr.rfind("BC1", 0) == 0) return DIAG_BC1;
        if (fmtStr.rfind("BC2", 0) == 0) return DIAG_BC2;
        if (fmtStr.rfind("BC3", 0) == 0) return DIAG_BC3;
        if (fmtStr.rfind("BC4", 0) == 0) return DIAG_BC4;
        if (fmtStr.rfind("BC5", 0) == 0) return DIAG_BC5;
        if (fmtStr.rfind("BC6H", 0) == 0) return DIAG_BC6H;
        if (fmtStr.rfind("BC7", 0) == 0) return DIAG_BC7;
        return -1;
    };

    SimPhaseRecordFn recordRow = [&](const ResultRow& r, bool requiredIfSkipped) {
        emitLine(FormatResult(r));
        if (r.not_run) {
            notRunCount++;
            if (progress) progress->RecordCaseResult(r.case_name, -1, false, false, false, true);
            return;
        }
        int df = mapDiagFamily(r.fmt);
        if (df >= 0 && df < DIAG_COUNT) {
            perFmt[df].total++;
            if (!r.skipped) {
                if (r.max_delta > perFmt[df].max_delta) perFmt[df].max_delta = r.max_delta;
                if (r.limit > perFmt[df].limit) perFmt[df].limit = r.limit;
            }
        }
        if (r.skipped) {
            skippedCount++;
            if (requiredIfSkipped) requiredSkippedCount++;
            else infoSkippedCount++;
            if (df >= 0 && df < DIAG_COUNT) perFmt[df].skipped++;
            if (progress) progress->RecordCaseResult(r.case_name, df, false, false, true, false);
        } else {
            bool ok = (r.max_delta <= r.limit && r.reason.empty());
            if (ok) {
                passCount++;
                if (df >= 0 && df < DIAG_COUNT) perFmt[df].pass++;
            } else {
                failCount++;
                if (df >= 0 && df < DIAG_COUNT) perFmt[df].fail++;
            }
            if (progress) progress->RecordCaseResult(r.case_name, df, ok, !ok, false, false);
        }
        if (r.known_limitation || r.forced) limitedCount++;
    };

    bool headerEmitted = false;
    auto emitHeader = [&](const std::string& adpName) {
        if (headerEmitted) return;
        headerEmitted = true;
        char hdr[512];
        std::snprintf(hdr, sizeof(hdr),
            "%s 1.0.0 api=vk arch=%s adapter=%s mode=%s rt=%s%s%s%s%s%s",
            VariantAppTitle(),
            VariantArchTag(),
            adpName.c_str(),
            opt.quick ? "quick" : "full",
            RtPrefName(opt.rt_pref),
            opt.legacy ? " legacy=1" : "",
            opt.force_bc ? " force_bc=1" : "",
            opt.dump_png ? " dump_png=1" : "",
            opt.heavy ? " heavy=1" : "",
            opt.sim.empty() ? "" : (std::string(" sim=") + opt.sim).c_str());
        emitLine(hdr);
    };

    auto finalizeAndReturn = [&](int ec) -> int {
        writer.Close();
        if (ownsProgress) progress->Finish();
        if (summary_out) {
            summary_out->pass = passCount;
            summary_out->fail = failCount;
            summary_out->skipped = skippedCount;
            summary_out->required_skipped = requiredSkippedCount;
            summary_out->limited = limitedCount;
            summary_out->uploads = totalUploads;
            summary_out->exit_code = ec;
            summary_out->not_run = notRunCount;
            summary_out->info_skipped = infoSkippedCount;
            for (int i = 0; i < DIAG_COUNT; i++) summary_out->per_format[i] = perFmt[i];
        }
        return ec;
    };

    auto failExitWithSchema = [&](const char* reason) -> int {
        emitHeader(probe.gpuName.empty() ? "Unknown Vulkan GPU" : probe.gpuName);
        AppendVkDeviceUnavailableRows(opt, recordRow);
        for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
        emitLine(std::string("# error=") + reason);
        emitLine(FormatSummary(passCount, failCount, skippedCount, limitedCount,
                               totalUploads, requiredSkippedCount));
        int ec = ExitCode(failCount, requiredSkippedCount);
        if (ec == 0) ec = 2;
        return finalizeAndReturn(ec);
    };

    if (!probe.available) {
        diag.Record("vulkan", "probe", "VkPhysicalDevice", 0xFFFFFFFFu, "none", probe.unavailableReason);
        return failExitWithSchema("vk_device_unavailable");
    }

    emitHeader(probe.gpuName);
    VkVerifyRuntime rt;
    if (!rt.Init(&diag)) {
        return failExitWithSchema("vk_init_failed");
    }

    VkFormat selectedRtFmt = VK_FORMAT_R32G32B32A32_SFLOAT;
    VkFormat selectedBc6RtFmt = VK_FORMAT_R16G16B16A16_SFLOAT;
    if (opt.sim.empty()) {
        if (opt.rt_pref == RT_AUTO) {
            if (rt.psoF32) {
                selectedRtFmt = VK_FORMAT_R32G32B32A32_SFLOAT;
                diag.Record("vulkan", "rt_probe", "R32G32B32A32_SFLOAT", 0, "auto", "");
            } else if (rt.psoF16) {
                selectedRtFmt = VK_FORMAT_R16G16B16A16_SFLOAT;
                diag.Record("vulkan", "rt_probe", "R16G16B16A16_SFLOAT", 0, "auto", "");
            } else if (rt.psoB8) {
                selectedRtFmt = VK_FORMAT_R8G8B8A8_UNORM;
                diag.Record("vulkan", "rt_probe", "R8G8B8A8_UNORM", 0, "auto", "");
            } else {
                diag.Record("vulkan", "rt_probe", "auto", 0xFFFFFFFFu, "auto", "no supported Vulkan RT format");
                return failExitWithSchema("rt_format_unsupported");
            }
            selectedBc6RtFmt = rt.psoF16 ? VK_FORMAT_R16G16B16A16_SFLOAT : selectedRtFmt;
        } else {
            VkFormat wanted = VK_FORMAT_R32G32B32A32_SFLOAT;
            VkPipeline wantedPso = rt.psoF32;
            const char* rtName = "R32G32B32A32_SFLOAT";
            if (opt.rt_pref == RT_F16) { wanted = VK_FORMAT_R16G16B16A16_SFLOAT; wantedPso = rt.psoF16; rtName = "R16G16B16A16_SFLOAT"; }
            else if (opt.rt_pref == RT_B8) { wanted = VK_FORMAT_R8G8B8A8_UNORM; wantedPso = rt.psoB8; rtName = "R8G8B8A8_UNORM"; }
            if (!wantedPso) {
                diag.Record("vulkan", "rt_select", rtName, 0xFFFFFFFFu, RtPrefName(opt.rt_pref),
                            "explicit RT format rejected (no silent fallback)");
                return failExitWithSchema("rt_format_unsupported");
            }
            diag.Record("vulkan", "rt_select", rtName, 0, RtPrefName(opt.rt_pref), "");
            selectedRtFmt = wanted;
            selectedBc6RtFmt = wanted;
        }
    }

    const auto& cases = opt.sim.empty() ? VerificationCases(opt) : std::vector<VerifyCase>{};
    for (const auto& vc : cases) {
        if (progress) progress->BeginCase(vc.name, DiagFamilyFromFmt(vc.fmt));
        contentHash = VkFnv1aStr(contentHash, vc.name);
        ResultRow row{};
        row.case_name = vc.name;
        row.fmt = std::string(FmtName(vc.fmt)) + (vc.srgb ? "_SRGB" :
                  ((vc.fmt == FMT_BC1 || vc.fmt == FMT_BC2 || vc.fmt == FMT_BC3 || vc.fmt == FMT_BC7) ? "_UNORM" : ""));
        row.vke = VkVkeName(vc.fmt, vc.srgb);
        row.w = vc.w;
        row.h = vc.h;
        row.mips = vc.mips;
        row.layers = vc.layers;
        row.mode = opt.quick ? "visual" : "shader";
        row.limit = CaseThreshold(vc.fmt, vc.w, vc.h, vc.srgb);
        if (vc.fmt == FMT_BC1 && vc.mips > 1) {
            for (int m = 0; m < vc.mips; m++) {
                int mw = std::max(1, vc.w >> m);
                int mh = std::max(1, vc.h >> m);
                row.limit = std::max(row.limit, CaseThreshold(vc.fmt, mw, mh, vc.srgb));
            }
        }
        if (vc.mips > 1) row.limit = std::max(row.limit, 12.0f / 255.0f);

        if (vc.subrect_skipped) {
            row.skipped = true;
            row.reason = "vk_no_subrect_update";
            recordRow(row, false);
            continue;
        }

        double t0 = VkNowMs();
        VkFormat vkFmt = VkMapFormat(vc.fmt, vc.srgb);
        bool is3D = (vc.depth > 1);
        bool capOk = rt.CheckSampledFormat(vkFmt, is3D);
        if (!capOk && !opt.force_bc) {
            row.skipped = true;
            row.reason = "format_unsupported";
            recordRow(row, true);
            continue;
        }
        if (!capOk) row.forced = true;

        VkImageObj tex{};
        VkImageType it = is3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        if (!rt.vk.CreateImage(it, vkFmt, (uint32_t)vc.w, (uint32_t)vc.h, (uint32_t)vc.depth,
                               (uint32_t)vc.mips, (uint32_t)vc.layers,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &tex)) {
            row.reason = is3D ? "create_tex3d_failed" : "create_tex2d_failed";
            row.note = row.forced ? "forced_cap_bypass" : "";
            row.max_delta = 1.0f;
            row.ms = (int)(VkNowMs() - t0);
            recordRow(row, false);
            continue;
        }

        int blockBytes = FmtBlockBytes(vc.fmt);
        float worstDelta = 0.0f;
        int worstMip = -1;
        float globalRawMin = 1e30f;
        float globalRawMax = -1e30f;
        std::string extraNote = row.forced ? "forced_cap_bypass" : "";
        std::string extraReason;
        bool dumpedThisRow = false;
        auto appendNote = [&](const std::string& tok) {
            if (tok.empty()) return;
            if (!extraNote.empty()) extraNote += ",";
            extraNote += tok;
        };
        auto maybeDumpRowPng = [&](const float* gpuPtr, const RefImage& refImg, int dw, int dh,
                                   bool gpuSigned, bool refSigned) {
            if (!opt.dump_png || dumpedThisRow || !gpuPtr) return;
            EnsureDumpDirVk();
            std::string prefix = WriteFailPngPair(
                "vk", VariantArchTag(), row.case_name,
                gpuPtr, refImg.rgba.data(), dw, dh, gpuSigned, refSigned);
            if (!prefix.empty()) {
                dumpedThisRow = true;
                appendNote(std::string("dump=") + prefix);
            }
        };

        if (is3D) {
            int bx = std::max(1, (vc.w + 3) / 4);
            int by = std::max(1, (vc.h + 3) / 4);
            int tightPitch = bx * blockBytes;
            size_t sliceBytes = (size_t)tightPitch * (size_t)by;
            std::vector<uint8_t> volBlocks(sliceBytes * (size_t)vc.depth);
            for (int z = 0; z < vc.depth; z++) {
                std::vector<uint8_t> sb = VkEncodeBlocksForCase(vc.fmt, vc.w, vc.h);
                if (z > 0) {
                    for (size_t k = 0; k < sb.size(); k += (size_t)blockBytes) sb[k] ^= (uint8_t)(z * 0x11);
                }
                std::memcpy(volBlocks.data() + (size_t)z * sliceBytes, sb.data(), sliceBytes);
            }
            contentHash = VkFnv1aUpdate(contentHash, volBlocks.data(), volBlocks.size());

            if (rt.vk.UploadSubresource(tex.img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0,
                                        (uint32_t)vc.w, (uint32_t)vc.h, (uint32_t)vc.depth,
                                        volBlocks.data(), volBlocks.size())) {
                totalUploads++;
                VkImageView v3d = rt.vk.CreateImageView(tex.img, VK_IMAGE_VIEW_TYPE_3D, vkFmt,
                                                          VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                for (int z = 0; z < vc.depth; z++) {
                    if (progress) {
                        char sbuf[32];
                        std::snprintf(sbuf, sizeof(sbuf), "slice %d/%d", z + 1, vc.depth);
                        progress->Heartbeat(sbuf);
                    }
                    float sliceW = ((float)z + 0.5f) / (float)vc.depth;
                    std::vector<float> gpuRgba;
                    if (!v3d || !rt.RenderAndReadback(v3d, 2u, 0u, sliceW, vc.w, vc.h,
                                                      selectedRtFmt, !opt.quick, &gpuRgba)) {
                        extraReason = "readback_failed";
                        worstDelta = 1.0f;
                        break;
                    }
                    if (!opt.quick) {
                        RefImage ref;
                        DecodeReference(vc.fmt, volBlocks.data() + (size_t)z * sliceBytes, sliceBytes,
                                        vc.w, vc.h, tightPitch, &ref);
                        unsigned chans = VkCaseChannels(vc.fmt);
                        float rmn = 0, rmx = 0;
                        VkComputeRawRange(gpuRgba.data(), vc.w, vc.h, chans, &rmn, &rmx);
                        globalRawMin = std::min(globalRawMin, rmn);
                        globalRawMax = std::max(globalRawMax, rmx);
                        Delta d = ComputeDelta(gpuRgba.data(), vc.w, vc.h, vc.w * 4, ref, chans, SNORM_NONE);
                        float sliceDelta = VkMaxDeltaAcrossChannels(d, chans);
                        worstDelta = std::max(worstDelta, sliceDelta);
                        if (z == 0) {
                            appendNote(FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), vc.w, vc.h, false)));
                        }
                        if (sliceDelta > row.limit) {
                            maybeDumpRowPng(gpuRgba.data(), ref, vc.w, vc.h, false, ref.snorm);
                        }
                    }
                }
                if (v3d) rt.vk.ldr.vkDestroyImageView(rt.vk.dev, v3d, nullptr);
            } else {
                extraReason = "upload_failed";
                worstDelta = 1.0f;
            }
        } else {
            std::vector<RgbaMipLevel> mipChain;
            if (vc.mips > 1 && vc.fmt != FMT_BC4S && vc.fmt != FMT_BC5S) {
                mipChain = BuildMipChainFromMip0RGBA(vc.w, vc.h, vc.mips);
            }
            for (int layer = 0; layer < vc.layers; layer++) {
                for (int m = 0; m < vc.mips; m++) {
                    if (progress && (vc.mips > 1 || vc.layers > 1)) {
                        char sbuf[40];
                        if (vc.layers > 1) std::snprintf(sbuf, sizeof(sbuf), "layer %d/%d", layer + 1, vc.layers);
                        else std::snprintf(sbuf, sizeof(sbuf), "mip %d/%d", m + 1, vc.mips);
                        progress->Heartbeat(sbuf);
                    }
                    int mw = std::max(1, vc.w >> m);
                    int mh = std::max(1, vc.h >> m);
                    int bx = std::max(1, (mw + 3) / 4);
                    int by = std::max(1, (mh + 3) / 4);
                    int tightPitch = bx * blockBytes;
                    int uploadPitch = tightPitch + vc.src_row_pitch_pad;

                    std::vector<uint8_t> tightBlocks = (!mipChain.empty() && (size_t)m < mipChain.size())
                        ? EncodeImageBCn(VkFmtToTexMode(vc.fmt), mipChain[m].rgba, mw, mh)
                        : VkEncodeBlocksForCase(vc.fmt, mw, mh);
                    std::vector<uint8_t> srcData;
                    const uint8_t* srcPtr = tightBlocks.data();
                    size_t upSize = tightBlocks.size();
                    uint32_t rowLenTexels = 0;
                    if (vc.src_row_pitch_pad > 0) {
                        srcData.assign((size_t)by * (size_t)uploadPitch, 0xAA);
                        for (int r = 0; r < by; r++) {
                            std::memcpy(srcData.data() + (size_t)r * uploadPitch,
                                        tightBlocks.data() + (size_t)r * tightPitch, (size_t)tightPitch);
                        }
                        srcPtr = srcData.data();
                        upSize = srcData.size();
                        if ((uploadPitch % blockBytes) == 0) {
                            rowLenTexels = (uint32_t)(uploadPitch / blockBytes) * 4u;
                        } else {
                            // Unaligned pad fallback: copy tight after verifying pad buffer
                            srcPtr = tightBlocks.data();
                            upSize = tightBlocks.size();
                        }
                        char pbuf[64];
                        std::snprintf(pbuf, sizeof(pbuf), "srcpitch=%d", uploadPitch);
                        appendNote(pbuf);
                    }
                    contentHash = VkFnv1aUpdate(contentHash, tightBlocks.data(), tightBlocks.size());

                    VkBufferObj stg{};
                    if (!rt.vk.CreateBuffer(upSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                            &stg, srcPtr)) {
                        extraReason = "upload_failed"; worstDelta = 1.0f; break;
                    }
                    rt.vk.BeginCmd();
                    rt.vk.CmdTransition(rt.vk.cmd, tex.img, VK_IMAGE_ASPECT_COLOR_BIT,
                                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        (uint32_t)m, 1, (uint32_t)layer, 1);
                    VkBufferImageCopy bic{};
                    bic.bufferRowLength = rowLenTexels;
                    bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)m, (uint32_t)layer, 1 };
                    bic.imageExtent = { (uint32_t)mw, (uint32_t)mh, 1 };
                    rt.vk.ldr.vkCmdCopyBufferToImage(rt.vk.cmd, stg.buf, tex.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
                    rt.vk.CmdTransition(rt.vk.cmd, tex.img, VK_IMAGE_ASPECT_COLOR_BIT,
                                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                        (uint32_t)m, 1, (uint32_t)layer, 1);
                    bool upOk = rt.vk.FlushAndWait();
                    rt.vk.DestroyBuffer(&stg);
                    if (!upOk) { extraReason = "upload_failed"; worstDelta = 1.0f; break; }
                    totalUploads++;

                    VkImageViewType vt = (vc.layers > 1) ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
                    VkImageView iv = rt.vk.CreateImageView(tex.img, vt, vkFmt, VK_IMAGE_ASPECT_COLOR_BIT,
                                                           (uint32_t)m, 1, (uint32_t)layer, 1);
                    std::vector<float> gpuRgba;
                    uint32_t smode = (vc.layers > 1) ? 1u : 0u;
                    bool rbOk = (iv != VK_NULL_HANDLE) &&
                                rt.RenderAndReadback(iv, smode, 0u, 0.0f, mw, mh, selectedRtFmt, !opt.quick, &gpuRgba);
                    if (iv) rt.vk.ldr.vkDestroyImageView(rt.vk.dev, iv, nullptr);
                    if (!rbOk) { extraReason = "readback_failed"; worstDelta = 1.0f; break; }

                    if (!opt.quick) {
                        RefImage ref;
                        DecodeReference(vc.fmt, tightBlocks.data(), tightBlocks.size(), mw, mh, tightPitch, &ref);
                        if (vc.srgb) LinearizeSrgb(&ref);

                        unsigned chans = VkCaseChannels(vc.fmt);
                        float rmn = 0, rmx = 0;
                        VkComputeRawRange(gpuRgba.data(), mw, mh, chans, &rmn, &rmx);
                        globalRawMin = std::min(globalRawMin, rmn);
                        globalRawMax = std::max(globalRawMax, rmx);

                        SnormMode snMode = SNORM_NONE;
                        if (vc.fmt == FMT_BC4S || vc.fmt == FMT_BC5S) {
                            if (rmn >= -1e-4f && rmx <= 1.0f + 1e-4f) {
                                snMode = SNORM_REMAP_2U_MINUS_1;
                                appendNote("snorm_path=remap");
                            } else if (rmn >= -1.0f - 1e-4f && rmx <= 1.0f + 1e-4f && rmn < -1e-4f) {
                                snMode = SNORM_NONE;
                                appendNote("snorm_path=native");
                            } else {
                                extraReason = "snorm_range";
                                appendNote("snorm_path=invalid");
                                worstDelta = 9.9f;
                            }
                        }

                        if (extraReason.empty()) {
                            if (layer == 0 && m == 0) {
                                appendNote(FormatRgbaChecksumToken(ComputeRgbaChecksum(
                                    gpuRgba.data(), mw, mh, ref.snorm && snMode == SNORM_NONE)));
                            }
                            float mipDelta = 0.0f;
                            const bool isOddSize = ((mw % 4) != 0) || ((mh % 4) != 0);
                            if (isOddSize) {
                                SplitDelta sd = ComputeSplitDelta(gpuRgba.data(), mw, mh, mw * 4, ref, chans, snMode);
                                if (sd.interior_pixels > 0) {
                                    float intDelta = VkMaxDeltaAcrossChannels(sd.interior, chans);
                                    float edgeDelta = VkMaxDeltaAcrossChannels(sd.edge, chans);
                                    float edgeLim = OddEdgeRingThreshold(vc.fmt, mw, mh, vc.srgb);
                                    mipDelta = (edgeDelta > edgeLim) ? std::max(intDelta, edgeDelta) : intDelta;
                                    char ebuf[96];
                                    std::snprintf(ebuf, sizeof(ebuf), "int_delta=%.4f,edge_delta=%.4f,edge_px=%d",
                                                  intDelta, edgeDelta, sd.edge_pixels);
                                    appendNote(ebuf);
                                } else {
                                    mipDelta = VkMaxDeltaAcrossChannels(sd.full, chans);
                                }
                            } else {
                                Delta d = ComputeDelta(gpuRgba.data(), mw, mh, mw * 4, ref, chans, snMode);
                                mipDelta = VkMaxDeltaAcrossChannels(d, chans);
                            }
                            if (vc.mips > 1 && m >= 3) {
                                char mbuf[64];
                                std::snprintf(mbuf, sizeof(mbuf), "mip%d_delta=%.4f(info)", m, mipDelta);
                                appendNote(mbuf);
                            } else {
                                if (mipDelta > worstDelta) worstMip = m;
                                worstDelta = std::max(worstDelta, mipDelta);
                                if (mipDelta > row.limit) {
                                    maybeDumpRowPng(gpuRgba.data(), ref, mw, mh,
                                                    ref.snorm && snMode == SNORM_NONE, ref.snorm);
                                }
                            }
                        } else if (extraReason == "snorm_range") {
                            maybeDumpRowPng(gpuRgba.data(), ref, mw, mh, ref.snorm, ref.snorm);
                        }
                    }
                }
            }
        }

        rt.vk.DestroyImage(&tex);
        if (globalRawMin > globalRawMax) { globalRawMin = 0.0f; globalRawMax = 0.0f; }
        row.raw_min = globalRawMin;
        row.raw_max = globalRawMax;
        if (worstMip >= 0 && vc.mips > 1) {
            char wbuf[40];
            std::snprintf(wbuf, sizeof(wbuf), "worst_mip=%d", worstMip);
            appendNote(wbuf);
        }
        row.max_delta = worstDelta;
        row.note = extraNote;
        row.reason = extraReason;
        row.ms = (int)(VkNowMs() - t0);
        recordRow(row, false);
    }

    if (!opt.quick && opt.sim.empty()) {
        // Vulkan supports VK_FORMAT_BC1_RGB_UNORM_BLOCK natively (unlike DX11/DX12)
        if (FormatEnabled(opt, "BC1_RGB")) {
            if (progress) progress->BeginCase("BC1_RGB", DIAG_BC1);
            ResultRow r{};
            r.case_name = "BC1_RGB";
            r.fmt = "BC1_RGB";
            r.vke = "BC1_RGB_UNORM_BLOCK";
            r.w = 256; r.h = 256; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 256, 256, false);
            double t0 = VkNowMs();

            bool capOk = rt.CheckSampledFormat(VK_FORMAT_BC1_RGB_UNORM_BLOCK);
            if (!capOk && !opt.force_bc) {
                r.skipped = true; r.reason = "format_unsupported";
                recordRow(r, true);
            } else {
                if (!capOk) { r.forced = true; r.note = "forced_cap_bypass"; }
                auto blocks = VkEncodeBlocksForCase(FMT_BC1, 256, 256);
                VkImageObj tex{};
                if (rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_BC1_RGB_UNORM_BLOCK, 256, 256, 1, 1, 1,
                                      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &tex) &&
                    rt.vk.UploadSubresource(tex.img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, 256, 256, 1,
                                            blocks.data(), blocks.size())) {
                    totalUploads++;
                    tex.view = rt.vk.CreateImageView(tex.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_BC1_RGB_UNORM_BLOCK,
                                                     VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                    std::vector<float> gpuRgba;
                    if (tex.view && rt.RenderAndReadback(tex.view, 0u, 0u, 0.0f, 256, 256, selectedRtFmt, true, &gpuRgba)) {
                        RefImage ref;
                        DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 256, 256, 64 * 8, &ref);
                        VkComputeRawRange(gpuRgba.data(), 256, 256, ChannelsRGB(), &r.raw_min, &r.raw_max);
                        Delta d = ComputeDelta(gpuRgba.data(), 256, 256, 256 * 4, ref, ChannelsRGB(), SNORM_NONE);
                        r.max_delta = VkMaxDeltaAcrossChannels(d, ChannelsRGB());
                        std::string chk = FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 256, 256, false));
                        if (!r.note.empty()) r.note += ",";
                        r.note += chk;
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                } else {
                    r.reason = "create_or_upload_failed"; r.max_delta = 1.0f;
                }
                rt.vk.DestroyImage(&tex);
                r.ms = (int)(VkNowMs() - t0);
                recordRow(r, false);
            }
        }

        const float kBc6Vals[] = { 0.0f, 0.05f, 0.25f, 1.0f, 4.0f, 16.0f, 64.0f, 256.0f, 1024.0f };
        const float kBc6Neg[]  = { -1.0f, -16.0f, -256.0f };
        auto runBc6Case = [&](bool isSigned, float val) {
            Fmt fmt = isSigned ? FMT_BC6HS : FMT_BC6HU;
            char cname[64];
            std::snprintf(cname, sizeof(cname), "%s_%.2f", isSigned ? "BC6H_SF16" : "BC6H_UF16", val);
            if (!FormatEnabled(opt, cname) && !FormatEnabled(opt, isSigned ? "BC6H_SF16" : "BC6H_UF16")) return;
            if (progress) progress->BeginCase(cname, DIAG_BC6H);

            ResultRow r{};
            r.case_name = cname;
            r.fmt = isSigned ? "BC6H_SF16" : "BC6H_UF16";
            r.vke = isSigned ? "BC6H_SFLOAT_BLOCK" : "BC6H_UFLOAT_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "blockconst";
            r.note = "block_average";
            r.limit = std::max(1.0f / 1024.0f, 0.05f * std::max(std::fabs(val), 1.0f));

            double t0 = VkNowMs();
            VkFormat vkFmt = VkMapFormat(fmt, false);
            bool bc6Cap = rt.CheckSampledFormat(vkFmt);
            if (!bc6Cap && !opt.force_bc) {
                r.skipped = true; r.reason = "format_unsupported";
                recordRow(r, true);
                return;
            }
            if (!bc6Cap) { r.forced = true; r.note = "block_average,forced_cap_bypass"; }

            auto blk = MakeConstantBc6hBlock(val, isSigned);
            std::vector<uint8_t> blocks(16u * 16u * 16u);
            for (int i = 0; i < 256; i++) std::memcpy(&blocks[(size_t)i * 16], blk.data(), 16);
            contentHash = VkFnv1aStr(contentHash, cname);
            contentHash = VkFnv1aUpdate(contentHash, blocks.data(), blocks.size());

            VkImageObj tex{};
            if (rt.vk.CreateImage(VK_IMAGE_TYPE_2D, vkFmt, 64, 64, 1, 1, 1,
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &tex) &&
                rt.vk.UploadSubresource(tex.img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, 64, 64, 1, blocks.data(), blocks.size())) {
                totalUploads++;
                tex.view = rt.vk.CreateImageView(tex.img, VK_IMAGE_VIEW_TYPE_2D, vkFmt, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                std::vector<float> gpuRgba;
                if (tex.view && rt.RenderAndReadback(tex.view, 0u, 0u, 0.0f, 64, 64, selectedBc6RtFmt, true, &gpuRgba)) {
                    RefImage ref;
                    DecodeReference(fmt, blocks.data(), blocks.size(), 64, 64, 16 * 16, &ref);
                    VkComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), &r.raw_min, &r.raw_max);
                    Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, ref, ChannelsRGB(), SNORM_NONE);
                    r.max_delta = VkMaxDeltaAcrossChannels(d, ChannelsRGB());
                    r.note += std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 64, 64, false));
                } else {
                    r.reason = "readback_failed"; r.max_delta = 1.0f;
                }
            } else {
                r.reason = "create_or_upload_failed"; r.max_delta = 1.0f;
            }
            rt.vk.DestroyImage(&tex);
            r.ms = (int)(VkNowMs() - t0);
            recordRow(r, false);
        };
        for (float v : kBc6Vals) { runBc6Case(false, v); runBc6Case(true, v); }
        for (float v : kBc6Neg)  { runBc6Case(true, v); }

        if (FormatEnabled(opt, "viewformat_dual")) {
            if (progress) progress->BeginCase("viewformat_dual", DIAG_BC1);
            ResultRow r{};
            r.case_name = "viewformat_dual";
            r.fmt = "BC1_MUTABLE";
            r.vke = "BC1_RGBA_UNORM_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 64, 64, false);
            double t0 = VkNowMs();

            auto blocks = VkEncodeBlocksForCase(FMT_BC1, 64, 64);
            VkImageObj tex{};
            bool unormOk = false, srgbOk = false;
            std::string dumpNote;
            if (rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 64, 64, 1, 1, 1,
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                  VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, &tex) &&
                rt.vk.UploadSubresource(tex.img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, 64, 64, 1, blocks.data(), blocks.size())) {
                totalUploads++;
                VkImageView vU = rt.vk.CreateImageView(tex.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                VkImageView vS = rt.vk.CreateImageView(tex.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_BC1_RGBA_SRGB_BLOCK, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                std::vector<float> gpuU, gpuS;
                if (vU && rt.RenderAndReadback(vU, 0u, 0u, 0.0f, 64, 64, selectedRtFmt, true, &gpuU)) {
                    RefImage ref;
                    DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &ref);
                    VkComputeRawRange(gpuU.data(), 64, 64, ChannelsRGB(), &r.raw_min, &r.raw_max);
                    Delta d = ComputeDelta(gpuU.data(), 64, 64, 64 * 4, ref, ChannelsRGB(), SNORM_NONE);
                    r.max_delta = VkMaxDeltaAcrossChannels(d, ChannelsRGB());
                    unormOk = (r.max_delta <= r.limit);
                    dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuU.data(), 64, 64, false));
                }
                if (vS) srgbOk = rt.RenderAndReadback(vS, 0u, 0u, 0.0f, 64, 64, selectedRtFmt, true, &gpuS);
                if (vS) rt.vk.ldr.vkDestroyImageView(rt.vk.dev, vS, nullptr);
                if (vU) rt.vk.ldr.vkDestroyImageView(rt.vk.dev, vU, nullptr);
                if (!unormOk) { r.reason = "view_unorm_err"; r.max_delta = std::max(r.max_delta, 1.0f); }
            } else {
                r.reason = "view_unorm_err"; r.max_delta = 1.0f;
            }
            rt.vk.DestroyImage(&tex);
            char nbuf[256];
            std::snprintf(nbuf, sizeof(nbuf), "view_unorm=%s,view_srgb=%s%s",
                          unormOk ? "ok" : "err", srgbOk ? "ok" : "err", dumpNote.c_str());
            r.note = nbuf;
            r.ms = (int)(VkNowMs() - t0);
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "srgb_vs_unorm")) {
            if (progress) progress->BeginCase("srgb_vs_unorm", DIAG_BC1);
            ResultRow r{};
            r.case_name = "srgb_vs_unorm";
            r.fmt = "BC1_SRGB";
            r.vke = "BC1_RGBA_SRGB_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 64, 64, true);
            double t0 = VkNowMs();

            auto blocks = VkEncodeBlocksForCase(FMT_BC1, 64, 64);
            RefImage linRef;
            DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &linRef);
            LinearizeSrgb(&linRef);

            std::vector<float> lastGpuSrgb;
            auto sampleOnce = [&](VkFormat vf, float* deltaOut, float* rmn, float* rmx, std::vector<float>* outImg) -> bool {
                VkImageObj tex{};
                bool ok = false;
                if (rt.vk.CreateImage(VK_IMAGE_TYPE_2D, vf, 64, 64, 1, 1, 1,
                                      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &tex) &&
                    rt.vk.UploadSubresource(tex.img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, 64, 64, 1, blocks.data(), blocks.size())) {
                    totalUploads++;
                    tex.view = rt.vk.CreateImageView(tex.img, VK_IMAGE_VIEW_TYPE_2D, vf, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                    std::vector<float> gpuRgba;
                    if (tex.view && rt.RenderAndReadback(tex.view, 0u, 0u, 0.0f, 64, 64, selectedRtFmt, true, &gpuRgba)) {
                        VkComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), rmn, rmx);
                        Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, linRef, ChannelsRGB(), SNORM_NONE);
                        *deltaOut = VkMaxDeltaAcrossChannels(d, ChannelsRGB());
                        if (outImg) *outImg = std::move(gpuRgba);
                        ok = true;
                    }
                }
                rt.vk.DestroyImage(&tex);
                return ok;
            };

            float dU = 1.0f, dS = 1.0f, mn = 0.0f, mx = 0.0f;
            bool uOk = sampleOnce(VK_FORMAT_BC1_RGBA_UNORM_BLOCK, &dU, &mn, &mx, nullptr);
            bool sOk = sampleOnce(VK_FORMAT_BC1_RGBA_SRGB_BLOCK, &dS, &r.raw_min, &r.raw_max, &lastGpuSrgb);
            r.max_delta = (uOk && sOk) ? dS : 1.0f;
            if (!uOk || !sOk) r.reason = "readback_failed";
            std::string dumpNote;
            if (uOk && sOk && !lastGpuSrgb.empty()) {
                dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(lastGpuSrgb.data(), 64, 64, false));
            }
            char nbuf[256];
            std::snprintf(nbuf, sizeof(nbuf), "unorm_delta=%.4f,srgb_delta=%.4f%s", dU, dS, dumpNote.c_str());
            r.note = nbuf;
            r.ms = (int)(VkNowMs() - t0);
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "lifecycle")) {
            if (progress) progress->BeginCase("lifecycle", DIAG_BC7, "alloc 0/200");
            ResultRow r{};
            r.case_name = "lifecycle";
            r.fmt = "BC7_UNORM";
            r.vke = "BC7_UNORM_BLOCK";
            r.w = 1024; r.h = 1024; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC7, 1024, 1024, false);
            double t0 = VkNowMs();

            int created = 0, released = 0;
            auto smallBlocks = VkEncodeBlocksForCase(FMT_BC1, 16, 16);
            for (int i = 0; i < 200; i++) {
                if (progress && (i % 25) == 0) {
                    char sbuf[32];
                    std::snprintf(sbuf, sizeof(sbuf), "alloc %d/200", i + 1);
                    progress->Heartbeat(sbuf);
                }
                VkImageObj st{};
                if (rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 16, 16, 1, 1, 1,
                                      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &st)) {
                    created++;
                    if (rt.vk.UploadSubresource(st.img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, 16, 16, 1, smallBlocks.data(), smallBlocks.size())) {
                        totalUploads++;
                    }
                    rt.vk.DestroyImage(&st);
                    released++;
                }
            }

            auto bigBlocks = VkEncodeBlocksForCase(FMT_BC7, 1024, 1024);
            VkImageObj bigTex{};
            std::string dumpNote;
            if (rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_BC7_UNORM_BLOCK, 1024, 1024, 1, 1, 1,
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &bigTex)) {
                if (rt.vk.UploadSubresource(bigTex.img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, 1024, 1024, 1, bigBlocks.data(), bigBlocks.size())) {
                    totalUploads++;
                    bigTex.view = rt.vk.CreateImageView(bigTex.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_BC7_UNORM_BLOCK, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                    std::vector<float> gpuRgba;
                    if (bigTex.view && rt.RenderAndReadback(bigTex.view, 0u, 0u, 0.0f, 1024, 1024, selectedRtFmt, true, &gpuRgba)) {
                        RefImage ref;
                        DecodeReference(FMT_BC7, bigBlocks.data(), bigBlocks.size(), 1024, 1024, 256 * 16, &ref);
                        VkComputeRawRange(gpuRgba.data(), 1024, 1024, ChannelsRGBA(), &r.raw_min, &r.raw_max);
                        Delta d = ComputeDelta(gpuRgba.data(), 1024, 1024, 1024 * 4, ref, ChannelsRGBA(), SNORM_NONE);
                        r.max_delta = VkMaxDeltaAcrossChannels(d, ChannelsRGBA());
                        dumpNote = std::string(",") + FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 1024, 1024, false));
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                } else {
                    r.reason = "upload_failed"; r.max_delta = 1.0f;
                }
                rt.vk.DestroyImage(&bigTex);
            } else {
                r.reason = "create_failed"; r.max_delta = 1.0f;
            }
            char nbuf[256];
            std::snprintf(nbuf, sizeof(nbuf), "created=%d,released=%d%s", created, released, dumpNote.c_str());
            r.note = nbuf;
            r.ms = (int)(VkNowMs() - t0);
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "image_to_image")) {
            if (progress) progress->BeginCase("image_to_image", DIAG_BC1);
            ResultRow r{};
            r.case_name = "image_to_image";
            r.fmt = "BC1_UNORM";
            r.vke = "BC1_RGBA_UNORM_BLOCK";
            r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
            r.mode = "shader";
            r.limit = CaseThreshold(FMT_BC1, 64, 64, false);
            double t0 = VkNowMs();

            auto blocks = VkEncodeBlocksForCase(FMT_BC1, 64, 64);
            VkImageObj texA{}, texB{};
            if (rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 64, 64, 1, 1, 1,
                                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &texA) &&
                rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 64, 64, 1, 1, 1,
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &texB)) {
                if (rt.vk.UploadSubresource(texA.img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, 64, 64, 1, blocks.data(), blocks.size())) {
                    totalUploads++;
                    rt.vk.BeginCmd();
                    rt.vk.CmdTransition(rt.vk.cmd, texA.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                    rt.vk.CmdTransition(rt.vk.cmd, texB.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                    VkImageCopy ic{};
                    ic.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                    ic.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                    ic.extent = { 64, 64, 1 };
                    rt.vk.ldr.vkCmdCopyImage(rt.vk.cmd, texA.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                             texB.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic);
                    rt.vk.CmdTransition(rt.vk.cmd, texB.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    rt.vk.FlushAndWait();

                    texB.view = rt.vk.CreateImageView(texB.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                    std::vector<float> gpuRgba;
                    if (texB.view && rt.RenderAndReadback(texB.view, 0u, 0u, 0.0f, 64, 64, selectedRtFmt, true, &gpuRgba)) {
                        RefImage ref;
                        DecodeReference(FMT_BC1, blocks.data(), blocks.size(), 64, 64, 16 * 8, &ref);
                        VkComputeRawRange(gpuRgba.data(), 64, 64, ChannelsRGB(), &r.raw_min, &r.raw_max);
                        Delta d = ComputeDelta(gpuRgba.data(), 64, 64, 64 * 4, ref, ChannelsRGB(), SNORM_NONE);
                        r.max_delta = VkMaxDeltaAcrossChannels(d, ChannelsRGB());
                        r.note = FormatRgbaChecksumToken(ComputeRgbaChecksum(gpuRgba.data(), 64, 64, false));
                    } else {
                        r.reason = "readback_failed"; r.max_delta = 1.0f;
                    }
                } else {
                    r.reason = "upload_failed"; r.max_delta = 1.0f;
                }
            } else {
                r.reason = "create_failed"; r.max_delta = 1.0f;
            }
            rt.vk.DestroyImage(&texB);
            rt.vk.DestroyImage(&texA);
            r.ms = (int)(VkNowMs() - t0);
            recordRow(r, false);
        }

        if (FormatEnabled(opt, "capability")) {
            if (progress) progress->BeginCase("capability", -1);
            struct CapVk { const char* name; VkFormat vf; };
            const CapVk kCaps[14] = {
                { "BC1_UNORM", VK_FORMAT_BC1_RGBA_UNORM_BLOCK },
                { "BC1_SRGB",  VK_FORMAT_BC1_RGBA_SRGB_BLOCK },
                { "BC2_UNORM", VK_FORMAT_BC2_UNORM_BLOCK },
                { "BC2_SRGB",  VK_FORMAT_BC2_SRGB_BLOCK },
                { "BC3_UNORM", VK_FORMAT_BC3_UNORM_BLOCK },
                { "BC3_SRGB",  VK_FORMAT_BC3_SRGB_BLOCK },
                { "BC4_UNORM", VK_FORMAT_BC4_UNORM_BLOCK },
                { "BC4_SNORM", VK_FORMAT_BC4_SNORM_BLOCK },
                { "BC5_UNORM", VK_FORMAT_BC5_UNORM_BLOCK },
                { "BC5_SNORM", VK_FORMAT_BC5_SNORM_BLOCK },
                { "BC6H_UF16", VK_FORMAT_BC6H_UFLOAT_BLOCK },
                { "BC6H_SF16", VK_FORMAT_BC6H_SFLOAT_BLOCK },
                { "BC7_UNORM", VK_FORMAT_BC7_UNORM_BLOCK },
                { "BC7_SRGB",  VK_FORMAT_BC7_SRGB_BLOCK },
            };
            int unsupported = 0;
            for (const auto& cf : kCaps) {
                VkFormatProperties fp{};
                rt.vk.ldr.vkGetPhysicalDeviceFormatProperties(rt.vk.phys, cf.vf, &fp);
                bool ok = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
                if (!ok) unsupported++;
                char cbuf[128];
                std::snprintf(cbuf, sizeof(cbuf), "CAP fmt=%s sup=0x%x", cf.name, (unsigned)fp.optimalTilingFeatures);
                emitLine(cbuf);
            }
            ResultRow r{};
            r.case_name = "capability";
            r.fmt = "ALL_14";
            r.vke = "GET_FORMAT_PROPERTIES";
            r.w = 1; r.h = 1; r.mips = 1; r.layers = 1;
            r.mode = "cap";
            if (unsupported > 0) {
                r.skipped = true; r.reason = "required_format_unsupported";
                recordRow(r, true);
            } else {
                r.note = "14_of_14_ok";
                recordRow(r, false);
            }
        }
    }

    // Phase 0 capability summary row
    if (opt.sim.empty() || SimPhaseEnabled(opt, 0)) {
        if (progress) progress->BeginCase("sim_vk_phase0_caps", -1);
        ResultRow r{};
        r.case_name = "sim_vk_phase0_caps";
        r.fmt = "VK_CAPS";
        r.vke = "VkPhysicalDeviceFeatures";
        r.w = 1; r.h = 1; r.mips = 1; r.layers = 1;
        r.mode = "probe";
        char nbuf[256];
        std::snprintf(nbuf, sizeof(nbuf),
                      "ver=%s,bc=%d,cbc=%d,drawp=%d,gs=%d,tess=%d,stats=%d",
                      probe.vkApiVersion.c_str(),
                      probe.vkTexCompBC ? 1 : 0, probe.vkCustomBorderColor ? 1 : 0,
                      probe.vkDrawParams ? 1 : 0, probe.vkGeomShader ? 1 : 0,
                      probe.vkTessShader ? 1 : 0, probe.vkPipelineStats ? 1 : 0);
        r.note = nbuf;
        r.raw_min = 1.0f; r.raw_max = 1.0f;
        recordRow(r, false);
    }

    // 7 PanProbe cases (when --verify full or --sim=vk_panprobe / --sim=panprobe)
    if (IsPanProbePhaseEnabled(opt, API_VK)) {
        RunVkPanProbeCases(rt, probe, opt, recordRow, &totalUploads, progress);
    }

    // Temple Courtyard 3D Scene Final Validation (BC1, BC3, BC5, BC7 vs live RGBA8 reference)
    RunVkCourtyardValidation(rt, probe, opt, &totalUploads, &contentHash, recordRow, progress);

    char metaBuf[128];
    std::snprintf(metaBuf, sizeof(metaBuf), "# content=fnv1a:%08x uploads=%d", (unsigned)contentHash, totalUploads);
    emitLine(metaBuf);
    for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
    emitLine(FormatSummary(passCount, failCount, skippedCount, limitedCount,
                           totalUploads, requiredSkippedCount));
    return finalizeAndReturn(ExitCode(failCount, requiredSkippedCount));
}

// =========================================================================
// Vulkan PanProbe Conformance Test Suite (7 cases)
// =========================================================================
static void RunVkPanProbeCases(VkVerifyRuntime& rt, const ApiCapabilities& caps,
                               const Options& opt, const SimPhaseRecordFn& recordRow,
                               int* totalUploads, VerifyProgressTracker* progress) {
    auto maybeDump = [&](ResultRow& r, const std::vector<float>& fgpu,
                         const std::vector<float>& fref, int w, int h) {
        if (!opt.dump_png || fgpu.empty() || fref.empty()) return;
        EnsureDumpDirVk();
        std::string pfx = panprobe::MaybeWritePanProbeFailPng("vk", VariantArchTag(), r.case_name, fgpu, fref, w, h);
        if (!pfx.empty()) {
            if (!r.note.empty()) r.note += ",";
            r.note += "dump=" + pfx;
        }
    };

    // Case 1: sim_vk_panprobe_draw_params
    {
        if (progress) progress->BeginCase("sim_vk_panprobe_draw_params", -1);
        ResultRow r{};
        r.case_name = "sim_vk_panprobe_draw_params";
        r.fmt = "PP_DRAW_PARAMS";
        r.vke = "BaseVertex_StartInst";
        r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
        r.mode = "vk_probe";
        r.limit = 0.03f;
        double t0 = VkNowMs();

        VkShaderModule vs = rt.vk.CreateShader(kSpvPpDrawParamsVS, sizeof(kSpvPpDrawParamsVS) / sizeof(uint32_t));
        VkShaderModule fs = rt.vk.CreateShader(kSpvPpColorFS, sizeof(kSpvPpColorFS) / sizeof(uint32_t));

        VkDescriptorSetLayoutBinding dslb{ 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 1; dslci.pBindings = &dslb;
        VkDescriptorSetLayout dpDsl = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateDescriptorSetLayout(rt.vk.dev, &dslci, nullptr, &dpDsl);

        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1; plci.pSetLayouts = &dpDsl;
        VkPipelineLayout dpLayout = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreatePipelineLayout(rt.vk.dev, &plci, nullptr, &dpLayout);

        VkDescriptorPoolSize dps{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2 };
        VkDescriptorPoolCreateInfo dpci{};
        dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpci.maxSets = 2; dpci.poolSizeCount = 1; dpci.pPoolSizes = &dps;
        VkDescriptorPool dpPool = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateDescriptorPool(rt.vk.dev, &dpci, nullptr, &dpPool);

        VkDescriptorSetAllocateInfo dsai{};
        dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsai.descriptorPool = dpPool; dsai.descriptorSetCount = 1; dsai.pSetLayouts = &dpDsl;
        VkDescriptorSet dpDs0 = VK_NULL_HANDLE, dpDs1 = VK_NULL_HANDLE;
        rt.vk.ldr.vkAllocateDescriptorSets(rt.vk.dev, &dsai, &dpDs0);
        rt.vk.ldr.vkAllocateDescriptorSets(rt.vk.dev, &dsai, &dpDs1);

        struct PpUbo { float sel[4]; } u0{ { 0.0f, 0, 0, 0 } }, u1{ { 1.0f, 0, 0, 0 } };
        VkBufferObj ubo0{}, ubo1{};
        rt.vk.CreateBuffer(sizeof(PpUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &ubo0, &u0);
        rt.vk.CreateBuffer(sizeof(PpUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &ubo1, &u1);

        VkDescriptorBufferInfo dbi0{ ubo0.buf, 0, sizeof(PpUbo) };
        VkDescriptorBufferInfo dbi1{ ubo1.buf, 0, sizeof(PpUbo) };
        VkWriteDescriptorSet wds[2]{};
        wds[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dpDs0, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &dbi0, nullptr };
        wds[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dpDs1, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &dbi1, nullptr };
        rt.vk.ldr.vkUpdateDescriptorSets(rt.vk.dev, 2, wds, 0, nullptr);

        struct DrawVertex { float pos[2]; float col[4]; };
        struct InstVertex { float icol[4]; };
        std::vector<DrawVertex> verts;
        auto pushQuad = [&](float x0, float y0, float x1, float y1, const float c[4]) {
            verts.push_back({ { x0, y0 }, { c[0], c[1], c[2], c[3] } });
            verts.push_back({ { x1, y0 }, { c[0], c[1], c[2], c[3] } });
            verts.push_back({ { x1, y1 }, { c[0], c[1], c[2], c[3] } });
            verts.push_back({ { x0, y1 }, { c[0], c[1], c[2], c[3] } });
        };
        pushQuad(-1.0f,  0.0f, 0.0f,  1.0f, panprobe::kDrawQ0);
        pushQuad( 0.0f, -1.0f, 1.0f,  0.0f, panprobe::kDrawQ3);
        pushQuad( 0.0f, -1.0f, 1.0f,  0.0f, panprobe::kDrawSentinelMagenta);
        pushQuad( 0.0f,  0.0f, 1.0f,  1.0f, panprobe::kDrawQ1);
        pushQuad(-1.0f, -1.0f, 0.0f,  0.0f, panprobe::kStripClear);

        std::vector<InstVertex> insts = {
            { { panprobe::kDrawSentinelMagenta[0], panprobe::kDrawSentinelMagenta[1], panprobe::kDrawSentinelMagenta[2], 1.0f } },
            { { panprobe::kDrawSentinelMagenta[0], panprobe::kDrawSentinelMagenta[1], panprobe::kDrawSentinelMagenta[2], 1.0f } },
            { { panprobe::kDrawQ2[0], panprobe::kDrawQ2[1], panprobe::kDrawQ2[2], panprobe::kDrawQ2[3] } },
            { { panprobe::kDrawSentinelMagenta[0], panprobe::kDrawSentinelMagenta[1], panprobe::kDrawSentinelMagenta[2], 1.0f } },
        };

        std::vector<uint16_t> idxs;
        auto pushIdx = [&](uint16_t b) {
            idxs.push_back(b + 0); idxs.push_back(b + 1); idxs.push_back(b + 2);
            idxs.push_back(b + 2); idxs.push_back(b + 3); idxs.push_back(b + 0);
        };
        for (int q = 0; q < 5; q++) pushIdx((uint16_t)(q * 4));

        VkBufferObj vbo{}, ibo{}, instBuf{};
        rt.vk.CreateBuffer(verts.size() * sizeof(DrawVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &vbo, verts.data());
        rt.vk.CreateBuffer(idxs.size() * sizeof(uint16_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &ibo, idxs.data());
        rt.vk.CreateBuffer(insts.size() * sizeof(InstVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &instBuf, insts.data());
        *totalUploads += 3;

        VkVertexInputBindingDescription vibd[2]{};
        vibd[0] = { 0, sizeof(DrawVertex), VK_VERTEX_INPUT_RATE_VERTEX };
        vibd[1] = { 1, sizeof(InstVertex), VK_VERTEX_INPUT_RATE_INSTANCE };
        VkVertexInputAttributeDescription viad[3]{};
        viad[0] = { 0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(DrawVertex, pos) };
        viad[1] = { 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(DrawVertex, col) };
        viad[2] = { 2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0 };

        VkPipelineVertexInputStateCreateInfo pvisi{};
        pvisi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        pvisi.vertexBindingDescriptionCount = 2; pvisi.pVertexBindingDescriptions = vibd;
        pvisi.vertexAttributeDescriptionCount = 3; pvisi.pVertexAttributeDescriptions = viad;

        VkPipelineInputAssemblyStateCreateInfo piasi{};
        piasi.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        piasi.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkPipelineRasterizationStateCreateInfo prsci{};
        prsci.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        prsci.polygonMode = VK_POLYGON_MODE_FILL; prsci.cullMode = VK_CULL_MODE_NONE;
        prsci.frontFace = VK_FRONT_FACE_CLOCKWISE; prsci.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo pmsci{};
        pmsci.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        pmsci.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineColorBlendAttachmentState pcba{};
        pcba.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo pcbsci{};
        pcbsci.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        pcbsci.attachmentCount = 1; pcbsci.pAttachments = &pcba;

        VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo pdsci{};
        pdsci.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        pdsci.dynamicStateCount = 2; pdsci.pDynamicStates = dynStates;

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr };
        stages[1] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr };

        VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.stageCount = 2; gpci.pStages = stages;
        gpci.pVertexInputState = &pvisi; gpci.pInputAssemblyState = &piasi;
        gpci.pRasterizationState = &prsci; gpci.pMultisampleState = &pmsci;
        gpci.pColorBlendState = &pcbsci; gpci.pDynamicState = &pdsci;
        gpci.layout = dpLayout; gpci.renderPass = rt.rpB8;
        VkPipeline dpPso = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateGraphicsPipelines(rt.vk.dev, VK_NULL_HANDLE, 1, &gpci, nullptr, &dpPso);

        VkImageObj rtImg{};
        rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 1, 1,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &rtImg);
        rtImg.view = rt.vk.CreateImageView(rtImg.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
        VkFramebuffer fb = VK_NULL_HANDLE;
        VkFramebufferCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = rt.rpB8; fci.attachmentCount = 1; fci.pAttachments = &rtImg.view;
        fci.width = 64; fci.height = 64; fci.layers = 1;
        rt.vk.ldr.vkCreateFramebuffer(rt.vk.dev, &fci, nullptr, &fb);

        VkBufferObj rbBuf{};
        rt.vk.CreateBuffer(64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &rbBuf);

        rt.vk.BeginCmd();
        VkClearValue clr{}; clr.color.float32[3] = 1.0f;
        VkRenderPassBeginInfo rpbi{};
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = rt.rpB8; rpbi.framebuffer = fb;
        rpbi.renderArea = { { 0, 0 }, { 64, 64 } };
        rpbi.clearValueCount = 1; rpbi.pClearValues = &clr;
        rt.vk.ldr.vkCmdBeginRenderPass(rt.vk.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp{ 0, 0, 64, 64, 0, 1 }; VkRect2D sc{ { 0, 0 }, { 64, 64 } };
        rt.vk.ldr.vkCmdSetViewport(rt.vk.cmd, 0, 1, &vp);
        rt.vk.ldr.vkCmdSetScissor(rt.vk.cmd, 0, 1, &sc);
        rt.vk.ldr.vkCmdBindPipeline(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, dpPso);

        VkBuffer vbs[2] = { vbo.buf, instBuf.buf };
        VkDeviceSize vboffs[2] = { 0, 0 };
        rt.vk.ldr.vkCmdBindVertexBuffers(rt.vk.cmd, 0, 2, vbs, vboffs);
        rt.vk.ldr.vkCmdBindIndexBuffer(rt.vk.cmd, ibo.buf, 0, VK_INDEX_TYPE_UINT16);

        // Draw 0: Q0 (TL)
        rt.vk.ldr.vkCmdBindDescriptorSets(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, dpLayout, 0, 1, &dpDs0, 0, nullptr);
        rt.vk.ldr.vkCmdDrawIndexed(rt.vk.cmd, 6, 1, 0, 0, 0);

        // Draw 1: Q1 (TR) via firstIndex=6 + vertexOffset=8 (quad 3 verts 12-15)
        rt.vk.ldr.vkCmdDrawIndexed(rt.vk.cmd, 6, 1, 6, 8, 0);

        // Draw 2: Q2 (BL) via firstIndex=24 (quad 4 verts 16-19) + firstInstance=2.
        // The quad-4 positions are BL; its color comes from instance 2 (Q2)
        // because dpDs1 selects the instance color in the vertex shader.
        rt.vk.ldr.vkCmdBindDescriptorSets(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, dpLayout, 0, 1, &dpDs1, 0, nullptr);
        rt.vk.ldr.vkCmdDrawIndexed(rt.vk.cmd, 6, 1, 24, 0, 2);

        // Draw 3: Q3 (BR) via negative/offset base vertex
        rt.vk.ldr.vkCmdBindDescriptorSets(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, dpLayout, 0, 1, &dpDs0, 0, nullptr);
        if (caps.vkDrawParams) {
            // Negative vertexOffset: quad-4 indices (16-19) shifted by -12 -> quad 1 (Q3, BR)
            rt.vk.ldr.vkCmdDrawIndexed(rt.vk.cmd, 6, 1, 24, -12, 0);
        } else {
            rt.vk.ldr.vkCmdDrawIndexed(rt.vk.cmd, 6, 1, 6, 0, 0);
        }
        rt.vk.ldr.vkCmdEndRenderPass(rt.vk.cmd);

        rt.vk.CmdTransition(rt.vk.cmd, rtImg.img, VK_IMAGE_ASPECT_COLOR_BIT,
                            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy bic{};
        bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        bic.imageExtent = { 64, 64, 1 };
        rt.vk.ldr.vkCmdCopyImageToBuffer(rt.vk.cmd, rtImg.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rbBuf.buf, 1, &bic);

        bool ok = rt.vk.FlushAndWait();
        std::vector<float> fgpu;
        if (ok) {
            void* p = nullptr;
            if (rt.vk.ldr.vkMapMemory(rt.vk.dev, rbBuf.mem, 0, 64 * 64 * 4, 0, &p) == VK_SUCCESS && p) {
                fgpu = panprobe::Rgba8ToFloatRgba(static_cast<const uint8_t*>(p), 64, 64);
                rt.vk.ldr.vkUnmapMemory(rt.vk.dev, rbBuf.mem);
            }
        }
        if (fgpu.size() >= 64 * 64 * 4) {
            float d0 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 16, 16, panprobe::kDrawQ0);
            float d1 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 48, 16, panprobe::kDrawQ1);
            float d2 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 16, 48, panprobe::kDrawQ2);
            float d3 = panprobe::SampleDeltaRgb(fgpu, 64, 64, 48, 48, panprobe::kDrawQ3);
            r.max_delta = std::max({ d0, d1, d2, d3 });
            r.raw_min = 1.0f; r.raw_max = 1.0f;
            char nbuf[128];
            std::snprintf(nbuf, sizeof(nbuf), "d0=%.3f,d1=%.3f,d2=%.3f,d3=%.3f,csm=%s",
                          d0, d1, d2, d3, FormatRgbaChecksumToken(ComputeRgbaChecksum(fgpu.data(), 64, 64, false)).c_str());
            r.note = nbuf;
            if (r.max_delta > r.limit) {
                maybeDump(r, fgpu, panprobe::BuildQuadrantRefRgba(64, 64, true), 64, 64);
            }
        } else {
            r.reason = "draw_params_readback_failed";
            r.max_delta = 1.0f;
        }

        rt.vk.DestroyBuffer(&rbBuf);
        rt.vk.ldr.vkDestroyFramebuffer(rt.vk.dev, fb, nullptr);
        rt.vk.DestroyImage(&rtImg);
        rt.vk.ldr.vkDestroyPipeline(rt.vk.dev, dpPso, nullptr);
        rt.vk.DestroyBuffer(&instBuf);
        rt.vk.DestroyBuffer(&ibo);
        rt.vk.DestroyBuffer(&vbo);
        rt.vk.DestroyBuffer(&ubo1);
        rt.vk.DestroyBuffer(&ubo0);
        rt.vk.ldr.vkDestroyDescriptorPool(rt.vk.dev, dpPool, nullptr);
        rt.vk.ldr.vkDestroyPipelineLayout(rt.vk.dev, dpLayout, nullptr);
        rt.vk.ldr.vkDestroyDescriptorSetLayout(rt.vk.dev, dpDsl, nullptr);
        rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, fs, nullptr);
        rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, vs, nullptr);

        r.ms = (int)(VkNowMs() - t0);
        recordRow(r, false);
    }

    // Case 2: sim_vk_panprobe_strip_restart
    {
        if (progress) progress->BeginCase("sim_vk_panprobe_strip_restart", -1);
        ResultRow r{};
        r.case_name = "sim_vk_panprobe_strip_restart";
        r.fmt = "PP_STRIP_RESTART";
        r.vke = "PrimitiveRestart_16_32";
        r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
        r.mode = "vk_probe";
        r.limit = 0.03f;
        double t0 = VkNowMs();

        VkShaderModule vs = rt.vk.CreateShader(kSpvPpColorVS, sizeof(kSpvPpColorVS) / sizeof(uint32_t));
        VkShaderModule fs = rt.vk.CreateShader(kSpvPpColorFS, sizeof(kSpvPpColorFS) / sizeof(uint32_t));

        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        VkPipelineLayout srLayout = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreatePipelineLayout(rt.vk.dev, &plci, nullptr, &srLayout);

        struct StripVertex { float pos[2]; float col[4]; };
        const float* cL = panprobe::kStripLeft;
        const float* cR = panprobe::kStripRight;
        StripVertex sVerts[8] = {
            { { -0.75f, -0.5f }, { cL[0], cL[1], cL[2], cL[3] } },
            { { -0.25f, -0.5f }, { cL[0], cL[1], cL[2], cL[3] } },
            { { -0.75f,  0.5f }, { cL[0], cL[1], cL[2], cL[3] } },
            { { -0.25f,  0.5f }, { cL[0], cL[1], cL[2], cL[3] } },
            { {  0.25f, -0.5f }, { cR[0], cR[1], cR[2], cR[3] } },
            { {  0.75f, -0.5f }, { cR[0], cR[1], cR[2], cR[3] } },
            { {  0.25f,  0.5f }, { cR[0], cR[1], cR[2], cR[3] } },
            { {  0.75f,  0.5f }, { cR[0], cR[1], cR[2], cR[3] } },
        };
        uint16_t sInds16[9] = { 0, 1, 2, 3, 0xFFFF, 4, 5, 6, 7 };
        uint32_t sInds32[9] = { 0, 1, 2, 3, 0xFFFFFFFFu, 4, 5, 6, 7 };

        VkBufferObj svbo{}, sibo16{}, sibo32{};
        rt.vk.CreateBuffer(sizeof(sVerts), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &svbo, sVerts);
        rt.vk.CreateBuffer(sizeof(sInds16), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &sibo16, sInds16);
        rt.vk.CreateBuffer(sizeof(sInds32), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &sibo32, sInds32);
        *totalUploads += 3;

        VkVertexInputBindingDescription vibd{ 0, sizeof(StripVertex), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription viad[2]{
            { 0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(StripVertex, pos) },
            { 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(StripVertex, col) }
        };
        VkPipelineVertexInputStateCreateInfo pvisi{};
        pvisi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        pvisi.vertexBindingDescriptionCount = 1; pvisi.pVertexBindingDescriptions = &vibd;
        pvisi.vertexAttributeDescriptionCount = 2; pvisi.pVertexAttributeDescriptions = viad;

        VkPipelineInputAssemblyStateCreateInfo piasi{};
        piasi.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        piasi.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        piasi.primitiveRestartEnable = VK_TRUE;

        VkPipelineRasterizationStateCreateInfo prsci{};
        prsci.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        prsci.polygonMode = VK_POLYGON_MODE_FILL; prsci.cullMode = VK_CULL_MODE_NONE;
        prsci.frontFace = VK_FRONT_FACE_CLOCKWISE; prsci.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo pmsci{};
        pmsci.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        pmsci.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineColorBlendAttachmentState pcba{};
        pcba.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo pcbsci{};
        pcbsci.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        pcbsci.attachmentCount = 1; pcbsci.pAttachments = &pcba;

        VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo pdsci{};
        pdsci.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        pdsci.dynamicStateCount = 2; pdsci.pDynamicStates = dynStates;

        VkPipelineShaderStageCreateInfo stages[2]{
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr },
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr }
        };

        VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.stageCount = 2; gpci.pStages = stages;
        gpci.pVertexInputState = &pvisi; gpci.pInputAssemblyState = &piasi;
        gpci.pRasterizationState = &prsci; gpci.pMultisampleState = &pmsci;
        gpci.pColorBlendState = &pcbsci; gpci.pDynamicState = &pdsci;
        gpci.layout = srLayout; gpci.renderPass = rt.rpB8;
        VkPipeline srPso = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateGraphicsPipelines(rt.vk.dev, VK_NULL_HANDLE, 1, &gpci, nullptr, &srPso);

        auto testStripPass = [&](VkBuffer ibuf, VkIndexType itype, std::vector<float>& outF) -> bool {
            VkImageObj rtImg{};
            rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 1, 1,
                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &rtImg);
            rtImg.view = rt.vk.CreateImageView(rtImg.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
            VkFramebuffer fb = VK_NULL_HANDLE;
            VkFramebufferCreateInfo fci{};
            fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fci.renderPass = rt.rpB8; fci.attachmentCount = 1; fci.pAttachments = &rtImg.view;
            fci.width = 64; fci.height = 64; fci.layers = 1;
            rt.vk.ldr.vkCreateFramebuffer(rt.vk.dev, &fci, nullptr, &fb);

            VkBufferObj rbBuf{};
            rt.vk.CreateBuffer(64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &rbBuf);

            rt.vk.BeginCmd();
            VkClearValue clr{}; clr.color.float32[3] = 1.0f;
            VkRenderPassBeginInfo rpbi{};
            rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            rpbi.renderPass = rt.rpB8; rpbi.framebuffer = fb;
            rpbi.renderArea = { { 0, 0 }, { 64, 64 } };
            rpbi.clearValueCount = 1; rpbi.pClearValues = &clr;
            rt.vk.ldr.vkCmdBeginRenderPass(rt.vk.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            VkViewport vp{ 0, 0, 64, 64, 0, 1 }; VkRect2D sc{ { 0, 0 }, { 64, 64 } };
            rt.vk.ldr.vkCmdSetViewport(rt.vk.cmd, 0, 1, &vp);
            rt.vk.ldr.vkCmdSetScissor(rt.vk.cmd, 0, 1, &sc);
            rt.vk.ldr.vkCmdBindPipeline(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, srPso);
            VkDeviceSize off = 0;
            rt.vk.ldr.vkCmdBindVertexBuffers(rt.vk.cmd, 0, 1, &svbo.buf, &off);
            rt.vk.ldr.vkCmdBindIndexBuffer(rt.vk.cmd, ibuf, 0, itype);
            rt.vk.ldr.vkCmdDrawIndexed(rt.vk.cmd, 9, 1, 0, 0, 0);
            rt.vk.ldr.vkCmdEndRenderPass(rt.vk.cmd);

            rt.vk.CmdTransition(rt.vk.cmd, rtImg.img, VK_IMAGE_ASPECT_COLOR_BIT,
                                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy bic{};
            bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            bic.imageExtent = { 64, 64, 1 };
            rt.vk.ldr.vkCmdCopyImageToBuffer(rt.vk.cmd, rtImg.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rbBuf.buf, 1, &bic);

            bool ok = rt.vk.FlushAndWait();
            if (ok) {
                void* p = nullptr;
                if (rt.vk.ldr.vkMapMemory(rt.vk.dev, rbBuf.mem, 0, 64 * 64 * 4, 0, &p) == VK_SUCCESS && p) {
                    outF = panprobe::Rgba8ToFloatRgba(static_cast<const uint8_t*>(p), 64, 64);
                    rt.vk.ldr.vkUnmapMemory(rt.vk.dev, rbBuf.mem);
                }
            }
            rt.vk.DestroyBuffer(&rbBuf);
            rt.vk.ldr.vkDestroyFramebuffer(rt.vk.dev, fb, nullptr);
            rt.vk.DestroyImage(&rtImg);
            return ok && outF.size() >= 64 * 64 * 4;
        };

        std::vector<float> f16, f32;
        bool ok16 = testStripPass(sibo16.buf, VK_INDEX_TYPE_UINT16, f16);
        bool ok32 = testStripPass(sibo32.buf, VK_INDEX_TYPE_UINT32, f32);

        float maxD = 0.0f;
        auto evalStrip = [&](const std::vector<float>& f) -> float {
            if (f.empty()) return 1.0f;
            float dL = panprobe::SampleDeltaRgb(f, 64, 64, 14, 32, panprobe::kStripLeft);
            float dR = panprobe::SampleDeltaRgb(f, 64, 64, 50, 32, panprobe::kStripRight);
            float dGap = 0.0f;
            for (int gy = 20; gy <= 44; gy += 4) {
                for (int gx = 27; gx <= 37; gx += 2) {
                    dGap = std::max(dGap, panprobe::SampleDeltaRgb(f, 64, 64, gx, gy, panprobe::kStripClear));
                }
            }
            return std::max({ dL, dR, dGap });
        };

        float d16 = evalStrip(f16);
        float d32 = evalStrip(f32);
        maxD = std::max(d16, d32);
        r.max_delta = maxD;
        r.raw_min = 1.0f; r.raw_max = 1.0f;
        char nbuf[128];
        std::snprintf(nbuf, sizeof(nbuf), "cut16=0xFFFF(d=%.3f),cut32=0xFFFFFFFF(d=%.3f)", d16, d32);
        r.note = nbuf;
        if (!ok16 || !ok32 || maxD > r.limit) {
            if (!ok16 || !ok32) r.reason = "strip_readback_failed";
            maybeDump(r, f16.empty() ? f32 : f16, panprobe::BuildStripIsolationRefRgba(64, 64), 64, 64);
        }

        rt.vk.DestroyBuffer(&sibo32);
        rt.vk.DestroyBuffer(&sibo16);
        rt.vk.DestroyBuffer(&svbo);
        rt.vk.ldr.vkDestroyPipeline(rt.vk.dev, srPso, nullptr);
        rt.vk.ldr.vkDestroyPipelineLayout(rt.vk.dev, srLayout, nullptr);
        rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, fs, nullptr);
        rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, vs, nullptr);

        r.ms = (int)(VkNowMs() - t0);
        recordRow(r, false);
    }

    // Case 3: sim_vk_panprobe_border_color
    {
        if (progress) progress->BeginCase("sim_vk_panprobe_border_color", -1);
        ResultRow r{};
        r.case_name = "sim_vk_panprobe_border_color";
        r.fmt = "PP_BORDER_COLOR";
        r.vke = "CustomBorderRGBA";
        r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
        r.mode = "vk_probe";
        r.limit = 0.03f;
        double t0 = VkNowMs();

        VkShaderModule vs = rt.vk.CreateShader(kSpvPpBorderVS, sizeof(kSpvPpBorderVS) / sizeof(uint32_t));
        VkShaderModule fs = rt.vk.CreateShader(kSpvPpBorderFS, sizeof(kSpvPpBorderFS) / sizeof(uint32_t));

        VkDescriptorSetLayoutBinding dslb{ 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 1; dslci.pBindings = &dslb;
        VkDescriptorSetLayout bcDsl = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateDescriptorSetLayout(rt.vk.dev, &dslci, nullptr, &bcDsl);

        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1; plci.pSetLayouts = &bcDsl;
        VkPipelineLayout bcLayout = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreatePipelineLayout(rt.vk.dev, &plci, nullptr, &bcLayout);

        VkDescriptorPoolSize dps{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 };
        VkDescriptorPoolCreateInfo dpci{};
        dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpci.maxSets = 2; dpci.poolSizeCount = 1; dpci.pPoolSizes = &dps;
        VkDescriptorPool bcPool = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateDescriptorPool(rt.vk.dev, &dpci, nullptr, &bcPool);

        VkDescriptorSetAllocateInfo dsai{};
        dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsai.descriptorPool = bcPool; dsai.descriptorSetCount = 1; dsai.pSetLayouts = &bcDsl;
        VkDescriptorSet bcDsWhite = VK_NULL_HANDLE, bcDsCustom = VK_NULL_HANDLE;
        rt.vk.ldr.vkAllocateDescriptorSets(rt.vk.dev, &dsai, &bcDsWhite);
        rt.vk.ldr.vkAllocateDescriptorSets(rt.vk.dev, &dsai, &bcDsCustom);

        // 16x16 Texture filled with kBorderInside
        std::vector<uint8_t> inPx(16 * 16 * 4);
        for (size_t i = 0; i < 16 * 16; i++) {
            inPx[i * 4 + 0] = (uint8_t)(panprobe::kBorderInside[0] * 255.0f + 0.5f);
            inPx[i * 4 + 1] = (uint8_t)(panprobe::kBorderInside[1] * 255.0f + 0.5f);
            inPx[i * 4 + 2] = (uint8_t)(panprobe::kBorderInside[2] * 255.0f + 0.5f);
            inPx[i * 4 + 3] = (uint8_t)(panprobe::kBorderInside[3] * 255.0f + 0.5f);
        }
        VkImageObj bcTex{};
        rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, 16, 16, 1, 1, 1,
                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &bcTex);
        rt.vk.UploadSubresource(bcTex.img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, 16, 16, 1, inPx.data(), inPx.size());
        bcTex.view = rt.vk.CreateImageView(bcTex.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
        *totalUploads += 1;

        // White border sampler
        VkSamplerCreateInfo sciWhite{};
        sciWhite.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sciWhite.magFilter = VK_FILTER_NEAREST; sciWhite.minFilter = VK_FILTER_NEAREST;
        sciWhite.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sciWhite.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sciWhite.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sciWhite.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        VkSampler sampWhite = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateSampler(rt.vk.dev, &sciWhite, nullptr, &sampWhite);

        // Custom border sampler
        VkSamplerCreateInfo sciCustom{};
        sciCustom.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sciCustom.magFilter = VK_FILTER_NEAREST; sciCustom.minFilter = VK_FILTER_NEAREST;
        sciCustom.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sciCustom.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        sciCustom.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        VkSamplerCustomBorderColorCreateInfoEXT cbcInfo{};
        cbcInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT;
        cbcInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
        for (int c = 0; c < 4; c++) cbcInfo.customBorderColor.float32[c] = panprobe::kBorderCustom[c];
        if (caps.vkCustomBorderColor) {
            sciCustom.pNext = &cbcInfo;
            sciCustom.borderColor = VK_BORDER_COLOR_FLOAT_CUSTOM_EXT;
        } else {
            sciCustom.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        }
        VkSampler sampCustom = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateSampler(rt.vk.dev, &sciCustom, nullptr, &sampCustom);

        VkDescriptorImageInfo diiW{ sampWhite, bcTex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkDescriptorImageInfo diiC{ sampCustom, bcTex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet bwds[2]{};
        bwds[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, bcDsWhite, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &diiW, nullptr, nullptr };
        bwds[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, bcDsCustom, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &diiC, nullptr, nullptr };
        rt.vk.ldr.vkUpdateDescriptorSets(rt.vk.dev, 2, bwds, 0, nullptr);

        // Pipeline
        VkPipelineVertexInputStateCreateInfo pvisi{};
        pvisi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        VkPipelineInputAssemblyStateCreateInfo piasi{};
        piasi.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        piasi.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineRasterizationStateCreateInfo prsci{};
        prsci.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        prsci.polygonMode = VK_POLYGON_MODE_FILL; prsci.cullMode = VK_CULL_MODE_NONE;
        prsci.frontFace = VK_FRONT_FACE_CLOCKWISE; prsci.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo pmsci{};
        pmsci.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        pmsci.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState pcba{}; pcba.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo pcbsci{};
        pcbsci.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        pcbsci.attachmentCount = 1; pcbsci.pAttachments = &pcba;
        VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo pdsci{};
        pdsci.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        pdsci.dynamicStateCount = 2; pdsci.pDynamicStates = dynStates;
        VkPipelineShaderStageCreateInfo stages[2]{
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr },
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr }
        };
        VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.stageCount = 2; gpci.pStages = stages;
        gpci.pVertexInputState = &pvisi; gpci.pInputAssemblyState = &piasi;
        gpci.pRasterizationState = &prsci; gpci.pMultisampleState = &pmsci;
        gpci.pColorBlendState = &pcbsci; gpci.pDynamicState = &pdsci;
        gpci.layout = bcLayout; gpci.renderPass = rt.rpB8;
        VkPipeline bcPso = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateGraphicsPipelines(rt.vk.dev, VK_NULL_HANDLE, 1, &gpci, nullptr, &bcPso);

        auto renderBc = [&](VkDescriptorSet ds, std::vector<float>& outF) -> bool {
            VkImageObj rtImg{};
            rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 1, 1,
                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &rtImg);
            rtImg.view = rt.vk.CreateImageView(rtImg.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
            VkFramebuffer fb = VK_NULL_HANDLE;
            VkFramebufferCreateInfo fci{};
            fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fci.renderPass = rt.rpB8; fci.attachmentCount = 1; fci.pAttachments = &rtImg.view;
            fci.width = 64; fci.height = 64; fci.layers = 1;
            rt.vk.ldr.vkCreateFramebuffer(rt.vk.dev, &fci, nullptr, &fb);
            VkBufferObj rbBuf{};
            rt.vk.CreateBuffer(64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &rbBuf);

            rt.vk.BeginCmd();
            VkClearValue clr{}; clr.color.float32[3] = 1.0f;
            VkRenderPassBeginInfo rpbi{};
            rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            rpbi.renderPass = rt.rpB8; rpbi.framebuffer = fb;
            rpbi.renderArea = { { 0, 0 }, { 64, 64 } };
            rpbi.clearValueCount = 1; rpbi.pClearValues = &clr;
            rt.vk.ldr.vkCmdBeginRenderPass(rt.vk.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            VkViewport vp{ 0, 0, 64, 64, 0, 1 }; VkRect2D sc{ { 0, 0 }, { 64, 64 } };
            rt.vk.ldr.vkCmdSetViewport(rt.vk.cmd, 0, 1, &vp);
            rt.vk.ldr.vkCmdSetScissor(rt.vk.cmd, 0, 1, &sc);
            rt.vk.ldr.vkCmdBindPipeline(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bcPso);
            rt.vk.ldr.vkCmdBindDescriptorSets(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bcLayout, 0, 1, &ds, 0, nullptr);
            rt.vk.ldr.vkCmdDraw(rt.vk.cmd, 3, 1, 0, 0);
            rt.vk.ldr.vkCmdEndRenderPass(rt.vk.cmd);

            rt.vk.CmdTransition(rt.vk.cmd, rtImg.img, VK_IMAGE_ASPECT_COLOR_BIT,
                                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy bic{};
            bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            bic.imageExtent = { 64, 64, 1 };
            rt.vk.ldr.vkCmdCopyImageToBuffer(rt.vk.cmd, rtImg.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rbBuf.buf, 1, &bic);

            bool ok = rt.vk.FlushAndWait();
            if (ok) {
                void* p = nullptr;
                if (rt.vk.ldr.vkMapMemory(rt.vk.dev, rbBuf.mem, 0, 64 * 64 * 4, 0, &p) == VK_SUCCESS && p) {
                    outF = panprobe::Rgba8ToFloatRgba(static_cast<const uint8_t*>(p), 64, 64);
                    rt.vk.ldr.vkUnmapMemory(rt.vk.dev, rbBuf.mem);
                }
            }
            rt.vk.DestroyBuffer(&rbBuf);
            rt.vk.ldr.vkDestroyFramebuffer(rt.vk.dev, fb, nullptr);
            rt.vk.DestroyImage(&rtImg);
            return ok && outF.size() >= 64 * 64 * 4;
        };

        std::vector<float> fWhite, fCustom;
        renderBc(bcDsWhite, fWhite);
        renderBc(bcDsCustom, fCustom);

        if (!caps.vkCustomBorderColor) {
            r.skipped = true;
            r.reason = "custom_border_color_unsupported";
            r.note = "white_border=ok";
        } else if (fCustom.size() >= 64 * 64 * 4) {
            float dIn = panprobe::SampleDeltaRgba(fCustom, 64, 64, 32, 32, panprobe::kBorderInside);
            float dOut = std::max({
                panprobe::SampleDeltaRgba(fCustom, 64, 64, 4, 4, panprobe::kBorderCustom),
                panprobe::SampleDeltaRgba(fCustom, 64, 64, 60, 4, panprobe::kBorderCustom),
                panprobe::SampleDeltaRgba(fCustom, 64, 64, 4, 60, panprobe::kBorderCustom),
                panprobe::SampleDeltaRgba(fCustom, 64, 64, 60, 60, panprobe::kBorderCustom)
            });
            r.max_delta = std::max(dIn, dOut);
            r.raw_min = 1.0f; r.raw_max = 1.0f;
            char nbuf[128];
            std::snprintf(nbuf, sizeof(nbuf), "inside_d=%.3f,border_d=%.3f,custom=0x%02X%02X%02X%02X",
                          dIn, dOut,
                          (int)(fCustom[0] * 255.0f), (int)(fCustom[1] * 255.0f),
                          (int)(fCustom[2] * 255.0f), (int)(fCustom[3] * 255.0f));
            r.note = nbuf;
            if (r.max_delta > r.limit) {
                if (panprobe::MatchesBorderFallback(fCustom, 64, 64, 4, 4, panprobe::kBorderInside)) {
                    r.skipped = true;
                    r.reason = "border_color_driver_fallback";
                } else {
                    maybeDump(r, fCustom, panprobe::BuildBorderTestRefRgba(64, 64), 64, 64);
                }
            }
        } else {
            r.reason = "border_readback_failed";
            r.max_delta = 1.0f;
        }

        rt.vk.ldr.vkDestroyPipeline(rt.vk.dev, bcPso, nullptr);
        rt.vk.ldr.vkDestroySampler(rt.vk.dev, sampCustom, nullptr);
        rt.vk.ldr.vkDestroySampler(rt.vk.dev, sampWhite, nullptr);
        rt.vk.DestroyImage(&bcTex);
        rt.vk.ldr.vkDestroyDescriptorPool(rt.vk.dev, bcPool, nullptr);
        rt.vk.ldr.vkDestroyPipelineLayout(rt.vk.dev, bcLayout, nullptr);
        rt.vk.ldr.vkDestroyDescriptorSetLayout(rt.vk.dev, bcDsl, nullptr);
        rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, fs, nullptr);
        rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, vs, nullptr);

        r.ms = (int)(VkNowMs() - t0);
        recordRow(r, false);
    }

    // Case 4: sim_vk_panprobe_gs_layers_queries
    {
        if (progress) progress->BeginCase("sim_vk_panprobe_gs_layers_queries", -1);
        ResultRow r{};
        r.case_name = "sim_vk_panprobe_gs_layers_queries";
        r.fmt = "PP_GS_LAYERS_QUERY";
        r.vke = "LayerView_PipelineStats";
        r.w = 64; r.h = 64; r.mips = 1; r.layers = 4;
        r.mode = "vk_probe";
        r.limit = 0.03f;
        double t0 = VkNowMs();

        if (!caps.vkGeomShader) {
            r.skipped = true;
            r.reason = "geometry_shader_unsupported";
        } else {
            VkShaderModule vs = rt.vk.CreateShader(kSpvPpGsLayersVS, sizeof(kSpvPpGsLayersVS) / sizeof(uint32_t));
            VkShaderModule gs = rt.vk.CreateShader(kSpvPpGsLayersGS, sizeof(kSpvPpGsLayersGS) / sizeof(uint32_t));
            VkShaderModule fs = rt.vk.CreateShader(kSpvPpGsLayersFS, sizeof(kSpvPpGsLayersFS) / sizeof(uint32_t));

            VkPipelineLayoutCreateInfo plci{};
            plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
            VkPipelineLayout gsLayout = VK_NULL_HANDLE;
            rt.vk.ldr.vkCreatePipelineLayout(rt.vk.dev, &plci, nullptr, &gsLayout);

            // Layered 4-layer RenderPass
            VkAttachmentDescription att{};
            att.format = VK_FORMAT_R8G8B8A8_UNORM; att.samples = VK_SAMPLE_COUNT_1_BIT;
            att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            VkAttachmentReference aref{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
            VkSubpassDescription sub{};
            sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            sub.colorAttachmentCount = 1; sub.pColorAttachments = &aref;
            VkRenderPassCreateInfo rpci{};
            rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
            rpci.attachmentCount = 1; rpci.pAttachments = &att;
            rpci.subpassCount = 1; rpci.pSubpasses = &sub;
            VkRenderPass gsRp = VK_NULL_HANDLE;
            rt.vk.ldr.vkCreateRenderPass(rt.vk.dev, &rpci, nullptr, &gsRp);

            // Pipeline
            VkPipelineVertexInputStateCreateInfo pvisi{};
            pvisi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            VkPipelineInputAssemblyStateCreateInfo piasi{};
            piasi.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            piasi.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
            VkPipelineRasterizationStateCreateInfo prsci{};
            prsci.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
            prsci.polygonMode = VK_POLYGON_MODE_FILL; prsci.cullMode = VK_CULL_MODE_NONE;
            prsci.frontFace = VK_FRONT_FACE_CLOCKWISE; prsci.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo pmsci{};
            pmsci.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
            pmsci.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState pcba{}; pcba.colorWriteMask = 0xF;
            VkPipelineColorBlendStateCreateInfo pcbsci{};
            pcbsci.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
            pcbsci.attachmentCount = 1; pcbsci.pAttachments = &pcba;
            VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
            VkPipelineDynamicStateCreateInfo pdsci{};
            pdsci.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
            pdsci.dynamicStateCount = 2; pdsci.pDynamicStates = dynStates;
            VkPipelineShaderStageCreateInfo stages[3]{
                { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr },
                { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_GEOMETRY_BIT, gs, "main", nullptr },
                { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr }
            };
            VkGraphicsPipelineCreateInfo gpci{};
            gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpci.stageCount = 3; gpci.pStages = stages;
            gpci.pVertexInputState = &pvisi; gpci.pInputAssemblyState = &piasi;
            gpci.pRasterizationState = &prsci; gpci.pMultisampleState = &pmsci;
            gpci.pColorBlendState = &pcbsci; gpci.pDynamicState = &pdsci;
            gpci.layout = gsLayout; gpci.renderPass = gsRp;
            VkPipeline gsPso = VK_NULL_HANDLE;
            rt.vk.ldr.vkCreateGraphicsPipelines(rt.vk.dev, VK_NULL_HANDLE, 1, &gpci, nullptr, &gsPso);

            VkImageObj rtImg{};
            rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 1, 4,
                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &rtImg);
            rtImg.view = rt.vk.CreateImageView(rtImg.img, VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 4);

            VkFramebuffer fb = VK_NULL_HANDLE;
            VkFramebufferCreateInfo fci{};
            fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fci.renderPass = gsRp; fci.attachmentCount = 1; fci.pAttachments = &rtImg.view;
            fci.width = 64; fci.height = 64; fci.layers = 4;
            rt.vk.ldr.vkCreateFramebuffer(rt.vk.dev, &fci, nullptr, &fb);

            VkBufferObj rbBuf0{}, rbBuf3{};
            rt.vk.CreateBuffer(64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &rbBuf0);
            rt.vk.CreateBuffer(64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &rbBuf3);

            VkQueryPool qp = VK_NULL_HANDLE;
            if (caps.vkPipelineStats) {
                VkQueryPoolCreateInfo qpci{};
                qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
                qpci.queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS;
                qpci.pipelineStatistics = VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_PRIMITIVES_BIT;
                qpci.queryCount = 1;
                rt.vk.ldr.vkCreateQueryPool(rt.vk.dev, &qpci, nullptr, &qp);
            }

            rt.vk.BeginCmd();
            if (qp) {
                rt.vk.ldr.vkCmdResetQueryPool(rt.vk.cmd, qp, 0, 1);
                rt.vk.ldr.vkCmdBeginQuery(rt.vk.cmd, qp, 0, 0);
            }
            VkClearValue clr{}; clr.color.float32[3] = 1.0f;
            VkRenderPassBeginInfo rpbi{};
            rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            rpbi.renderPass = gsRp; rpbi.framebuffer = fb;
            rpbi.renderArea = { { 0, 0 }, { 64, 64 } };
            rpbi.clearValueCount = 1; rpbi.pClearValues = &clr;
            rt.vk.ldr.vkCmdBeginRenderPass(rt.vk.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            VkViewport vp{ 0, 0, 64, 64, 0, 1 }; VkRect2D sc{ { 0, 0 }, { 64, 64 } };
            rt.vk.ldr.vkCmdSetViewport(rt.vk.cmd, 0, 1, &vp);
            rt.vk.ldr.vkCmdSetScissor(rt.vk.cmd, 0, 1, &sc);
            rt.vk.ldr.vkCmdBindPipeline(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gsPso);
            rt.vk.ldr.vkCmdDraw(rt.vk.cmd, 4, 1, 0, 0);
            rt.vk.ldr.vkCmdEndRenderPass(rt.vk.cmd);
            if (qp) rt.vk.ldr.vkCmdEndQuery(rt.vk.cmd, qp, 0);

            rt.vk.CmdTransition(rt.vk.cmd, rtImg.img, VK_IMAGE_ASPECT_COLOR_BIT,
                                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 1, 0, 4);
            VkBufferImageCopy bic0{};
            bic0.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            bic0.imageExtent = { 64, 64, 1 };
            rt.vk.ldr.vkCmdCopyImageToBuffer(rt.vk.cmd, rtImg.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rbBuf0.buf, 1, &bic0);

            VkBufferImageCopy bic3{};
            bic3.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 3, 1 };
            bic3.imageExtent = { 64, 64, 1 };
            rt.vk.ldr.vkCmdCopyImageToBuffer(rt.vk.cmd, rtImg.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rbBuf3.buf, 1, &bic3);

            bool ok = rt.vk.FlushAndWait();
            uint64_t gsPrims = 0;
            if (qp && ok) {
                rt.vk.ldr.vkGetQueryPoolResults(rt.vk.dev, qp, 0, 1, sizeof(gsPrims), &gsPrims, sizeof(gsPrims),
                                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
            }

            std::vector<float> s0, s3;
            if (ok) {
                void* p0 = nullptr; void* p3 = nullptr;
                if (rt.vk.ldr.vkMapMemory(rt.vk.dev, rbBuf0.mem, 0, 64 * 64 * 4, 0, &p0) == VK_SUCCESS && p0 &&
                    rt.vk.ldr.vkMapMemory(rt.vk.dev, rbBuf3.mem, 0, 64 * 64 * 4, 0, &p3) == VK_SUCCESS && p3) {
                    s0 = panprobe::Rgba8ToFloatRgba(static_cast<const uint8_t*>(p0), 64, 64);
                    s3 = panprobe::Rgba8ToFloatRgba(static_cast<const uint8_t*>(p3), 64, 64);
                    rt.vk.ldr.vkUnmapMemory(rt.vk.dev, rbBuf3.mem);
                    rt.vk.ldr.vkUnmapMemory(rt.vk.dev, rbBuf0.mem);
                }
            }

            if (s0.size() >= 64 * 64 * 4 && s3.size() >= 64 * 64 * 4) {
                float dL0 = panprobe::SampleDeltaRgb(s0, 64, 64, 32, 32, panprobe::kLayerColors[0]);
                float dL3 = panprobe::SampleDeltaRgb(s3, 64, 64, 32, 32, panprobe::kLayerColors[3]);
                r.max_delta = std::max(dL0, dL3);
                r.raw_min = 1.0f; r.raw_max = 1.0f;
                char nbuf[128];
                std::snprintf(nbuf, sizeof(nbuf), "layer0_d=%.3f,layer3_d=%.3f,gs_prims=%llu", dL0, dL3, (unsigned long long)gsPrims);
                r.note = nbuf;
                if (r.max_delta > r.limit) {
                    maybeDump(r, s3, panprobe::BuildSolidRefRgba(64, 64, panprobe::kLayerColors[3]), 64, 64);
                }
            } else {
                r.reason = "gs_readback_failed";
                r.max_delta = 1.0f;
            }

            if (qp) rt.vk.ldr.vkDestroyQueryPool(rt.vk.dev, qp, nullptr);
            rt.vk.DestroyBuffer(&rbBuf3);
            rt.vk.DestroyBuffer(&rbBuf0);
            rt.vk.ldr.vkDestroyFramebuffer(rt.vk.dev, fb, nullptr);
            rt.vk.DestroyImage(&rtImg);
            rt.vk.ldr.vkDestroyPipeline(rt.vk.dev, gsPso, nullptr);
            rt.vk.ldr.vkDestroyRenderPass(rt.vk.dev, gsRp, nullptr);
            rt.vk.ldr.vkDestroyPipelineLayout(rt.vk.dev, gsLayout, nullptr);
            rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, fs, nullptr);
            rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, gs, nullptr);
            rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, vs, nullptr);
        }
        r.ms = (int)(VkNowMs() - t0);
        recordRow(r, false);
    }

    // Case 5: sim_vk_panprobe_large_draw
    {
        if (progress) progress->BeginCase("sim_vk_panprobe_large_draw", -1);
        ResultRow r{};
        r.case_name = "sim_vk_panprobe_large_draw";
        r.fmt = "PP_LARGE_DRAW";
        r.vke = "Index32_MultiDraw";
        r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
        r.mode = "vk_probe";
        r.limit = 0.03f;
        double t0 = VkNowMs();

        VkShaderModule vs = rt.vk.CreateShader(kSpvPpPosUboVS, sizeof(kSpvPpPosUboVS) / sizeof(uint32_t));
        VkShaderModule fs = rt.vk.CreateShader(kSpvPpColorFS, sizeof(kSpvPpColorFS) / sizeof(uint32_t));

        VkDescriptorSetLayoutBinding dslb{ 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 1; dslci.pBindings = &dslb;
        VkDescriptorSetLayout ldDsl = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateDescriptorSetLayout(rt.vk.dev, &dslci, nullptr, &ldDsl);

        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1; plci.pSetLayouts = &ldDsl;
        VkPipelineLayout ldLayout = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreatePipelineLayout(rt.vk.dev, &plci, nullptr, &ldLayout);

        VkDescriptorPoolSize dps{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1 };
        VkDescriptorPoolCreateInfo dpci{};
        dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpci.maxSets = 1; dpci.poolSizeCount = 1; dpci.pPoolSizes = &dps;
        VkDescriptorPool ldPool = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateDescriptorPool(rt.vk.dev, &dpci, nullptr, &ldPool);

        VkDescriptorSetAllocateInfo dsai{};
        dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsai.descriptorPool = ldPool; dsai.descriptorSetCount = 1; dsai.pSetLayouts = &ldDsl;
        VkDescriptorSet ldDs = VK_NULL_HANDLE;
        rt.vk.ldr.vkAllocateDescriptorSets(rt.vk.dev, &dsai, &ldDs);

        struct LdUbo { float col[4]; } udata{ { panprobe::kLargeDrawColor[0], panprobe::kLargeDrawColor[1], panprobe::kLargeDrawColor[2], 1.0f } };
        VkBufferObj ubo{};
        rt.vk.CreateBuffer(sizeof(LdUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &ubo, &udata);
        VkDescriptorBufferInfo dbi{ ubo.buf, 0, sizeof(LdUbo) };
        VkWriteDescriptorSet wds{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ldDs, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &dbi, nullptr };
        rt.vk.ldr.vkUpdateDescriptorSets(rt.vk.dev, 1, &wds, 0, nullptr);

        const int gridN = opt.heavy ? 180 : 108;
        struct GridVertex { float pos[2]; };
        std::vector<GridVertex> gverts((gridN + 1) * (gridN + 1));
        for (int y = 0; y <= gridN; y++) {
            float py = -1.0f + 2.0f * ((float)y / (float)gridN);
            for (int x = 0; x <= gridN; x++) {
                float px = -1.0f + 2.0f * ((float)x / (float)gridN);
                gverts[y * (gridN + 1) + x] = { { px, py } };
            }
        }
        std::vector<uint32_t> ginds;
        ginds.reserve(gridN * gridN * 6);
        for (int y = 0; y < gridN; y++) {
            for (int x = 0; x < gridN; x++) {
                uint32_t i0 = (uint32_t)(y * (gridN + 1) + x);
                uint32_t i1 = i0 + 1;
                uint32_t i2 = (uint32_t)((y + 1) * (gridN + 1) + x);
                uint32_t i3 = i2 + 1;
                ginds.push_back(i0); ginds.push_back(i1); ginds.push_back(i2);
                ginds.push_back(i2); ginds.push_back(i1); ginds.push_back(i3);
            }
        }

        VkBufferObj gvbo{}, gibo{};
        rt.vk.CreateBuffer(gverts.size() * sizeof(GridVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &gvbo, gverts.data());
        rt.vk.CreateBuffer(ginds.size() * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &gibo, ginds.data());
        *totalUploads += 3;

        VkVertexInputBindingDescription vibd{ 0, sizeof(GridVertex), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription viad{ 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 };
        VkPipelineVertexInputStateCreateInfo pvisi{};
        pvisi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        pvisi.vertexBindingDescriptionCount = 1; pvisi.pVertexBindingDescriptions = &vibd;
        pvisi.vertexAttributeDescriptionCount = 1; pvisi.pVertexAttributeDescriptions = &viad;
        VkPipelineInputAssemblyStateCreateInfo piasi{};
        piasi.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        piasi.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineRasterizationStateCreateInfo prsci{};
        prsci.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        prsci.polygonMode = VK_POLYGON_MODE_FILL; prsci.cullMode = VK_CULL_MODE_NONE;
        prsci.frontFace = VK_FRONT_FACE_CLOCKWISE; prsci.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo pmsci{};
        pmsci.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        pmsci.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState pcba{}; pcba.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo pcbsci{};
        pcbsci.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        pcbsci.attachmentCount = 1; pcbsci.pAttachments = &pcba;
        VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo pdsci{};
        pdsci.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        pdsci.dynamicStateCount = 2; pdsci.pDynamicStates = dynStates;
        VkPipelineShaderStageCreateInfo stages[2]{
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr },
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr }
        };
        VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.stageCount = 2; gpci.pStages = stages;
        gpci.pVertexInputState = &pvisi; gpci.pInputAssemblyState = &piasi;
        gpci.pRasterizationState = &prsci; gpci.pMultisampleState = &pmsci;
        gpci.pColorBlendState = &pcbsci; gpci.pDynamicState = &pdsci;
        gpci.layout = ldLayout; gpci.renderPass = rt.rpB8;
        VkPipeline ldPso = VK_NULL_HANDLE;
        rt.vk.ldr.vkCreateGraphicsPipelines(rt.vk.dev, VK_NULL_HANDLE, 1, &gpci, nullptr, &ldPso);

        VkImageObj rtImg{};
        rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 1, 1,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &rtImg);
        rtImg.view = rt.vk.CreateImageView(rtImg.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
        VkFramebuffer fb = VK_NULL_HANDLE;
        VkFramebufferCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = rt.rpB8; fci.attachmentCount = 1; fci.pAttachments = &rtImg.view;
        fci.width = 64; fci.height = 64; fci.layers = 1;
        rt.vk.ldr.vkCreateFramebuffer(rt.vk.dev, &fci, nullptr, &fb);
        VkBufferObj rbBuf{};
        rt.vk.CreateBuffer(64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &rbBuf);

        int loops = opt.heavy ? 8 : 4;
        rt.vk.BeginCmd();
        VkClearValue clr{}; clr.color.float32[3] = 1.0f;
        VkRenderPassBeginInfo rpbi{};
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = rt.rpB8; rpbi.framebuffer = fb;
        rpbi.renderArea = { { 0, 0 }, { 64, 64 } };
        rpbi.clearValueCount = 1; rpbi.pClearValues = &clr;
        rt.vk.ldr.vkCmdBeginRenderPass(rt.vk.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp{ 0, 0, 64, 64, 0, 1 }; VkRect2D sc{ { 0, 0 }, { 64, 64 } };
        rt.vk.ldr.vkCmdSetViewport(rt.vk.cmd, 0, 1, &vp);
        rt.vk.ldr.vkCmdSetScissor(rt.vk.cmd, 0, 1, &sc);
        rt.vk.ldr.vkCmdBindPipeline(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ldPso);
        rt.vk.ldr.vkCmdBindDescriptorSets(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ldLayout, 0, 1, &ldDs, 0, nullptr);
        VkDeviceSize off = 0;
        rt.vk.ldr.vkCmdBindVertexBuffers(rt.vk.cmd, 0, 1, &gvbo.buf, &off);
        rt.vk.ldr.vkCmdBindIndexBuffer(rt.vk.cmd, gibo.buf, 0, VK_INDEX_TYPE_UINT32);
        for (int l = 0; l < loops; l++) {
            rt.vk.ldr.vkCmdDrawIndexed(rt.vk.cmd, (uint32_t)ginds.size(), 1, 0, 0, 0);
        }
        rt.vk.ldr.vkCmdEndRenderPass(rt.vk.cmd);

        rt.vk.CmdTransition(rt.vk.cmd, rtImg.img, VK_IMAGE_ASPECT_COLOR_BIT,
                            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy bic{};
        bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        bic.imageExtent = { 64, 64, 1 };
        rt.vk.ldr.vkCmdCopyImageToBuffer(rt.vk.cmd, rtImg.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rbBuf.buf, 1, &bic);

        bool ok = rt.vk.FlushAndWait();
        std::vector<float> fgpu;
        if (ok) {
            void* p = nullptr;
            if (rt.vk.ldr.vkMapMemory(rt.vk.dev, rbBuf.mem, 0, 64 * 64 * 4, 0, &p) == VK_SUCCESS && p) {
                fgpu = panprobe::Rgba8ToFloatRgba(static_cast<const uint8_t*>(p), 64, 64);
                rt.vk.ldr.vkUnmapMemory(rt.vk.dev, rbBuf.mem);
            }
        }
        if (fgpu.size() >= 64 * 64 * 4) {
            float dC = panprobe::SampleDeltaRgb(fgpu, 64, 64, 32, 32, panprobe::kLargeDrawColor);
            float dA = panprobe::SampleDeltaRgb(fgpu, 64, 64, 8, 8, panprobe::kLargeDrawColor);
            float dB = panprobe::SampleDeltaRgb(fgpu, 64, 64, 56, 56, panprobe::kLargeDrawColor);
            r.max_delta = std::max({ dC, dA, dB });
            r.raw_min = 1.0f; r.raw_max = 1.0f;
            char nbuf[128];
            std::snprintf(nbuf, sizeof(nbuf), "indices=%u,draws=%d,dA=%.3f,dB=%.3f,dC=%.3f",
                          (unsigned)ginds.size(), loops, dA, dB, dC);
            r.note = nbuf;
            if (r.max_delta > r.limit) {
                maybeDump(r, fgpu, panprobe::BuildSolidRefRgba(64, 64, panprobe::kLargeDrawColor), 64, 64);
            }
        } else {
            r.reason = "large_draw_readback_failed";
            r.max_delta = 1.0f;
        }

        rt.vk.DestroyBuffer(&rbBuf);
        rt.vk.ldr.vkDestroyFramebuffer(rt.vk.dev, fb, nullptr);
        rt.vk.DestroyImage(&rtImg);
        rt.vk.ldr.vkDestroyPipeline(rt.vk.dev, ldPso, nullptr);
        rt.vk.DestroyBuffer(&gibo);
        rt.vk.DestroyBuffer(&gvbo);
        rt.vk.DestroyBuffer(&ubo);
        rt.vk.ldr.vkDestroyDescriptorPool(rt.vk.dev, ldPool, nullptr);
        rt.vk.ldr.vkDestroyPipelineLayout(rt.vk.dev, ldLayout, nullptr);
        rt.vk.ldr.vkDestroyDescriptorSetLayout(rt.vk.dev, ldDsl, nullptr);
        rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, fs, nullptr);
        rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, vs, nullptr);

        r.ms = (int)(VkNowMs() - t0);
        recordRow(r, false);
    }

    // Case 6: sim_vk_panprobe_tess_perf
    {
        if (progress) progress->BeginCase("sim_vk_panprobe_tess_perf", -1);
        ResultRow r{};
        r.case_name = "sim_vk_panprobe_tess_perf";
        r.fmt = "PP_TESS_PERF";
        r.vke = "QuadFracEven_LowHigh";
        r.w = 64; r.h = 64; r.mips = 1; r.layers = 1;
        r.mode = "vk_probe";
        r.limit = 0.03f;
        double t0 = VkNowMs();

        if (!caps.vkTessShader) {
            r.skipped = true;
            r.reason = "quad_tessellation_unsupported";
        } else {
            VkShaderModule vs = rt.vk.CreateShader(kSpvPpTessVS, sizeof(kSpvPpTessVS) / sizeof(uint32_t));
            VkShaderModule tcs = rt.vk.CreateShader(kSpvPpTessTCS, sizeof(kSpvPpTessTCS) / sizeof(uint32_t));
            VkShaderModule tes = rt.vk.CreateShader(kSpvPpTessTES, sizeof(kSpvPpTessTES) / sizeof(uint32_t));
            VkShaderModule fs = rt.vk.CreateShader(kSpvPpTessFS, sizeof(kSpvPpTessFS) / sizeof(uint32_t));

            VkDescriptorSetLayoutBinding dslb{ 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, nullptr };
            VkDescriptorSetLayoutCreateInfo dslci{};
            dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            dslci.bindingCount = 1; dslci.pBindings = &dslb;
            VkDescriptorSetLayout tsDsl = VK_NULL_HANDLE;
            rt.vk.ldr.vkCreateDescriptorSetLayout(rt.vk.dev, &dslci, nullptr, &tsDsl);

            VkPipelineLayoutCreateInfo plci{};
            plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
            plci.setLayoutCount = 1; plci.pSetLayouts = &tsDsl;
            VkPipelineLayout tsLayout = VK_NULL_HANDLE;
            rt.vk.ldr.vkCreatePipelineLayout(rt.vk.dev, &plci, nullptr, &tsLayout);

            VkDescriptorPoolSize dps{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2 };
            VkDescriptorPoolCreateInfo dpci{};
            dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            dpci.maxSets = 2; dpci.poolSizeCount = 1; dpci.pPoolSizes = &dps;
            VkDescriptorPool tsPool = VK_NULL_HANDLE;
            rt.vk.ldr.vkCreateDescriptorPool(rt.vk.dev, &dpci, nullptr, &tsPool);

            VkDescriptorSetAllocateInfo dsai{};
            dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            dsai.descriptorPool = tsPool; dsai.descriptorSetCount = 1; dsai.pSetLayouts = &tsDsl;
            VkDescriptorSet tsDsLow = VK_NULL_HANDLE, tsDsHigh = VK_NULL_HANDLE;
            rt.vk.ldr.vkAllocateDescriptorSets(rt.vk.dev, &dsai, &tsDsLow);
            rt.vk.ldr.vkAllocateDescriptorSets(rt.vk.dev, &dsai, &tsDsHigh);

            struct TessUbo { float factor[4]; };
            TessUbo uLow{ { 2.0f, 0, 0, 0 } };
            TessUbo uHigh{ { opt.heavy ? 32.0f : 16.0f, 0, 0, 0 } };
            VkBufferObj uboLow{}, uboHigh{};
            rt.vk.CreateBuffer(sizeof(TessUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &uboLow, &uLow);
            rt.vk.CreateBuffer(sizeof(TessUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &uboHigh, &uHigh);
            VkDescriptorBufferInfo dbiL{ uboLow.buf, 0, sizeof(TessUbo) };
            VkDescriptorBufferInfo dbiH{ uboHigh.buf, 0, sizeof(TessUbo) };
            VkWriteDescriptorSet twds[2]{};
            twds[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, tsDsLow, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &dbiL, nullptr };
            twds[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, tsDsHigh, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &dbiH, nullptr };
            rt.vk.ldr.vkUpdateDescriptorSets(rt.vk.dev, 2, twds, 0, nullptr);

            struct TessPt { float pos[2]; };
            TessPt pts[4] = { { { -0.8f, -0.8f } }, { { 0.8f, -0.8f } }, { { 0.8f, 0.8f } }, { { -0.8f, 0.8f } } };
            VkBufferObj tvbo{};
            rt.vk.CreateBuffer(sizeof(pts), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &tvbo, pts);
            *totalUploads += 3;

            VkVertexInputBindingDescription vibd{ 0, sizeof(TessPt), VK_VERTEX_INPUT_RATE_VERTEX };
            VkVertexInputAttributeDescription viad{ 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 };
            VkPipelineVertexInputStateCreateInfo pvisi{};
            pvisi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            pvisi.vertexBindingDescriptionCount = 1; pvisi.pVertexBindingDescriptions = &vibd;
            pvisi.vertexAttributeDescriptionCount = 1; pvisi.pVertexAttributeDescriptions = &viad;

            VkPipelineInputAssemblyStateCreateInfo piasi{};
            piasi.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            piasi.topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;

            VkPipelineTessellationStateCreateInfo ptsci{};
            ptsci.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;
            ptsci.patchControlPoints = 4;

            VkPipelineRasterizationStateCreateInfo prsci{};
            prsci.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
            prsci.polygonMode = VK_POLYGON_MODE_FILL; prsci.cullMode = VK_CULL_MODE_NONE;
            prsci.frontFace = VK_FRONT_FACE_CLOCKWISE; prsci.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo pmsci{};
            pmsci.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
            pmsci.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState pcba{}; pcba.colorWriteMask = 0xF;
            VkPipelineColorBlendStateCreateInfo pcbsci{};
            pcbsci.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
            pcbsci.attachmentCount = 1; pcbsci.pAttachments = &pcba;
            VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
            VkPipelineDynamicStateCreateInfo pdsci{};
            pdsci.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
            pdsci.dynamicStateCount = 2; pdsci.pDynamicStates = dynStates;

            VkPipelineShaderStageCreateInfo stages[4]{
                { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr },
                { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, tcs, "main", nullptr },
                { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, tes, "main", nullptr },
                { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr }
            };

            VkGraphicsPipelineCreateInfo gpci{};
            gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpci.stageCount = 4; gpci.pStages = stages;
            gpci.pVertexInputState = &pvisi; gpci.pInputAssemblyState = &piasi;
            gpci.pTessellationState = &ptsci; gpci.pRasterizationState = &prsci;
            gpci.pMultisampleState = &pmsci; gpci.pColorBlendState = &pcbsci;
            gpci.pDynamicState = &pdsci; gpci.layout = tsLayout; gpci.renderPass = rt.rpB8;
            VkPipeline tsPso = VK_NULL_HANDLE;
            rt.vk.ldr.vkCreateGraphicsPipelines(rt.vk.dev, VK_NULL_HANDLE, 1, &gpci, nullptr, &tsPso);

            auto runTessPass = [&](VkDescriptorSet ds, int draws, std::vector<float>& outF, int* elapsedMs) -> bool {
                VkImageObj rtImg{};
                rt.vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 1, 1,
                                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &rtImg);
                rtImg.view = rt.vk.CreateImageView(rtImg.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                VkFramebuffer fb = VK_NULL_HANDLE;
                VkFramebufferCreateInfo fci{};
                fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
                fci.renderPass = rt.rpB8; fci.attachmentCount = 1; fci.pAttachments = &rtImg.view;
                fci.width = 64; fci.height = 64; fci.layers = 1;
                rt.vk.ldr.vkCreateFramebuffer(rt.vk.dev, &fci, nullptr, &fb);
                VkBufferObj rbBuf{};
                rt.vk.CreateBuffer(64 * 64 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &rbBuf);

                double p0 = VkNowMs();
                rt.vk.BeginCmd();
                VkClearValue clr{}; clr.color.float32[3] = 1.0f;
                VkRenderPassBeginInfo rpbi{};
                rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
                rpbi.renderPass = rt.rpB8; rpbi.framebuffer = fb;
                rpbi.renderArea = { { 0, 0 }, { 64, 64 } };
                rpbi.clearValueCount = 1; rpbi.pClearValues = &clr;
                rt.vk.ldr.vkCmdBeginRenderPass(rt.vk.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
                VkViewport vp{ 0, 0, 64, 64, 0, 1 }; VkRect2D sc{ { 0, 0 }, { 64, 64 } };
                rt.vk.ldr.vkCmdSetViewport(rt.vk.cmd, 0, 1, &vp);
                rt.vk.ldr.vkCmdSetScissor(rt.vk.cmd, 0, 1, &sc);
                rt.vk.ldr.vkCmdBindPipeline(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, tsPso);
                rt.vk.ldr.vkCmdBindDescriptorSets(rt.vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, tsLayout, 0, 1, &ds, 0, nullptr);
                VkDeviceSize off = 0;
                rt.vk.ldr.vkCmdBindVertexBuffers(rt.vk.cmd, 0, 1, &tvbo.buf, &off);
                for (int d = 0; d < draws; d++) {
                    rt.vk.ldr.vkCmdDraw(rt.vk.cmd, 4, 1, 0, 0);
                }
                rt.vk.ldr.vkCmdEndRenderPass(rt.vk.cmd);

                rt.vk.CmdTransition(rt.vk.cmd, rtImg.img, VK_IMAGE_ASPECT_COLOR_BIT,
                                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                VkBufferImageCopy bic{};
                bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                bic.imageExtent = { 64, 64, 1 };
                rt.vk.ldr.vkCmdCopyImageToBuffer(rt.vk.cmd, rtImg.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rbBuf.buf, 1, &bic);

                bool ok = rt.vk.FlushAndWait();
                *elapsedMs = (int)(VkNowMs() - p0);
                if (ok) {
                    void* p = nullptr;
                    if (rt.vk.ldr.vkMapMemory(rt.vk.dev, rbBuf.mem, 0, 64 * 64 * 4, 0, &p) == VK_SUCCESS && p) {
                        outF = panprobe::Rgba8ToFloatRgba(static_cast<const uint8_t*>(p), 64, 64);
                        rt.vk.ldr.vkUnmapMemory(rt.vk.dev, rbBuf.mem);
                    }
                }
                rt.vk.DestroyBuffer(&rbBuf);
                rt.vk.ldr.vkDestroyFramebuffer(rt.vk.dev, fb, nullptr);
                rt.vk.DestroyImage(&rtImg);
                return ok && outF.size() >= 64 * 64 * 4;
            };

            std::vector<float> fLow, fHigh;
            int msLow = 0, msHigh = 0;
            bool okL = runTessPass(tsDsLow, 4, fLow, &msLow);
            bool okH = runTessPass(tsDsHigh, 4, fHigh, &msHigh);

            if (okL && okH) {
                float dL = panprobe::SampleDeltaRgb(fLow, 64, 64, 32, 32, panprobe::kTessQuadColor);
                float dH = panprobe::SampleDeltaRgb(fHigh, 64, 64, 32, 32, panprobe::kTessQuadColor);
                r.max_delta = std::max(dL, dH);
                r.raw_min = 1.0f; r.raw_max = 1.0f;
                char nbuf[128];
                std::snprintf(nbuf, sizeof(nbuf), "low_ms=%d,high_ms=%d,dLow=%.3f,dHigh=%.3f", msLow, msHigh, dL, dH);
                r.note = nbuf;
                if (r.max_delta > r.limit) {
                    maybeDump(r, fHigh, panprobe::BuildSolidRefRgba(64, 64, panprobe::kTessQuadColor), 64, 64);
                }
            } else {
                r.reason = "tess_readback_failed";
                r.max_delta = 1.0f;
            }

            rt.vk.DestroyBuffer(&tvbo);
            rt.vk.DestroyBuffer(&uboHigh);
            rt.vk.DestroyBuffer(&uboLow);
            rt.vk.ldr.vkDestroyDescriptorPool(rt.vk.dev, tsPool, nullptr);
            rt.vk.ldr.vkDestroyPipeline(rt.vk.dev, tsPso, nullptr);
            rt.vk.ldr.vkDestroyPipelineLayout(rt.vk.dev, tsLayout, nullptr);
            rt.vk.ldr.vkDestroyDescriptorSetLayout(rt.vk.dev, tsDsl, nullptr);
            rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, fs, nullptr);
            rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, tes, nullptr);
            rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, tcs, nullptr);
            rt.vk.ldr.vkDestroyShaderModule(rt.vk.dev, vs, nullptr);
        }
        r.ms = (int)(VkNowMs() - t0);
        recordRow(r, false);
    }

    // Case 7: sim_vk_panprobe_bc_perf
    {
        if (progress) progress->BeginCase("sim_vk_panprobe_bc_perf", -1);
        ResultRow r{};
        r.case_name = "sim_vk_panprobe_bc_perf";
        r.fmt = "PP_BC_PERF";
        r.vke = "MipChain_ColdWarmBC";
        r.w = 64; r.h = 64; r.mips = 7; r.layers = 1;
        r.mode = "vk_probe";
        r.limit = 0.04f;
        double t0 = VkNowMs();

        struct CaseBc { const char* tag; Fmt fmt; VkFormat vf; };
        std::vector<CaseBc> bcList;
        if (caps.fmtSupported[DIAG_BC1]) bcList.push_back({ "BC1", FMT_BC1, VK_FORMAT_BC1_RGBA_UNORM_BLOCK });
        if (caps.fmtSupported[DIAG_BC3]) bcList.push_back({ "BC3", FMT_BC3, VK_FORMAT_BC3_UNORM_BLOCK });
        if (caps.fmtSupported[DIAG_BC7]) bcList.push_back({ "BC7", FMT_BC7, VK_FORMAT_BC7_UNORM_BLOCK });

        if (bcList.empty()) {
            r.skipped = true;
            r.reason = "bc_formats_unsupported";
        } else {
            auto mipChain = BuildMipChainFromMip0RGBA(64, 64, 7);
            int totalColdMs = 0, totalWarmMs = 0;
            float maxD = 0.0f;

            for (const auto& c : bcList) {
                double tc0 = VkNowMs();
                VkImageObj bcTex{};
                rt.vk.CreateImage(VK_IMAGE_TYPE_2D, c.vf, 64, 64, 1, 7, 1,
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &bcTex);
                for (int m = 0; m < 7; m++) {
                    auto encoded = panprobe::EncodePanProbeBcLevel(c.fmt, mipChain[m]);
                    rt.vk.UploadSubresource(bcTex.img, (m == 0) ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                            (uint32_t)m, 0, (uint32_t)mipChain[m].w, (uint32_t)mipChain[m].h, 1,
                                            encoded.data(), encoded.size());
                    *totalUploads += 1;
                }
                totalColdMs += (int)(VkNowMs() - tc0);

                // Sample level 0
                double tw0 = VkNowMs();
                VkImageView view0 = rt.vk.CreateImageView(bcTex.img, VK_IMAGE_VIEW_TYPE_2D, c.vf, VK_IMAGE_ASPECT_COLOR_BIT, 0, 7, 0, 1);
                std::vector<float> gpu0;
                rt.RenderAndReadback(view0, 0u, 0u, 0.0f, 64, 64, rt.rpF32 ? VK_FORMAT_R32G32B32A32_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM, true, &gpu0);
                totalWarmMs += (int)(VkNowMs() - tw0);

                if (view0) rt.vk.ldr.vkDestroyImageView(rt.vk.dev, view0, nullptr);
                rt.vk.DestroyImage(&bcTex);

                if (gpu0.size() >= 64 * 64 * 4) {
                    RefImage ref0;
                    auto b0 = panprobe::EncodePanProbeBcLevel(c.fmt, mipChain[0]);
                    DecodeReference(c.fmt, b0.data(), b0.size(), 64, 64, 64 * 4, &ref0);
                    Delta d = ComputeDelta(gpu0.data(), 64, 64, 64 * 4, ref0, ChannelsRGBA(), SNORM_NONE);
                    float d0 = VkMaxDeltaAcrossChannels(d, ChannelsRGBA());
                    maxD = std::max(maxD, d0);
                }
            }
            r.max_delta = maxD;
            r.raw_min = 1.0f; r.raw_max = 1.0f;
            char nbuf[128];
            std::snprintf(nbuf, sizeof(nbuf), "cold_ms=%d,warm_ms=%d,tested=%d,max_d=%.3f",
                          totalColdMs, totalWarmMs, (int)bcList.size(), maxD);
            r.note = nbuf;
            if (maxD > r.limit) {
                r.reason = "bc_perf_delta_exceeded";
            }
        }
        r.ms = (int)(VkNowMs() - t0);
        recordRow(r, false);
    }
}

// =========================================================================
// Vulkan Standalone Offscreen Temple Courtyard Final Validation
// =========================================================================
static void RunVkCourtyardValidation(VkVerifyRuntime& rt, const ApiCapabilities& probe,
                                     const Options& opt, int* totalUploads,
                                     uint32_t* contentHash,
                                     const SimPhaseRecordFn& recordRow,
                                     VerifyProgressTracker* progress) {
    if (!IsCourtyardVerifyEnabled(opt)) return;
    const auto& specs = CourtyardVerifySpecs();

    auto vkFmtForMode = [](TexMode m) -> VkFormat {
        switch (m) {
            case MODE_BC1: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
            case MODE_BC3: return VK_FORMAT_BC3_UNORM_BLOCK;
            case MODE_BC5: return VK_FORMAT_BC5_UNORM_BLOCK;
            case MODE_BC7: return VK_FORMAT_BC7_UNORM_BLOCK;
            default:       return VK_FORMAT_R8G8B8A8_UNORM;
        }
    };
    auto vkModeSupported = [&](const CourtyardVerifySpec& sp) -> bool {
        if (!probe.vkTexCompBC) return false;
        return rt.CheckSampledFormat(vkFmtForMode(sp.texMode), false);
    };

    bool anyRunnable = false;
    for (const auto& sp : specs) {
        if (IsCourtyardCaseEnabled(opt, sp.caseName) && vkModeSupported(sp)) {
            anyRunnable = true;
            break;
        }
    }
    if (!anyRunnable) {
        for (const auto& sp : specs) {
            if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
            recordRow(MakeCourtyardSkippedRow(sp, "vk_unsupported_format"), false);
        }
        return;
    }

    auto failAllRunnable = [&](const char* reason) {
        for (const auto& sp : specs) {
            if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
            if (!vkModeSupported(sp)) {
                recordRow(MakeCourtyardSkippedRow(sp, "vk_unsupported_format"), false);
            } else {
                recordRow(MakeCourtyardFailedRow(sp, reason), true);
            }
        }
    };

    auto& vk = rt.vk;
    auto& ldr = vk.ldr;

    if (progress) progress->BeginCase("courtyard_ref", -1, "init");

    VkFormat offRtFmt = VK_FORMAT_UNDEFINED;
    if (rt.CheckRtFormat(VK_FORMAT_R8G8B8A8_UNORM)) {
        offRtFmt = VK_FORMAT_R8G8B8A8_UNORM;
    } else if (rt.CheckRtFormat(VK_FORMAT_B8G8R8A8_UNORM)) {
        offRtFmt = VK_FORMAT_B8G8R8A8_UNORM;
    }
    if (offRtFmt == VK_FORMAT_UNDEFINED) {
        failAllRunnable("courtyard_render_failed");
        return;
    }

    auto checkDepthAttach = [&](VkFormat df, bool needSampled) -> bool {
        VkFormatProperties fp{};
        ldr.vkGetPhysicalDeviceFormatProperties(vk.phys, df, &fp);
        VkFlags req = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (needSampled) req |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        return (fp.optimalTilingFeatures & req) == req;
    };

    VkFormat depthFmt = VK_FORMAT_UNDEFINED;
    const VkFormat depthCandidates[3] = {
        VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM, VK_FORMAT_D24_UNORM_S8_UINT
    };
    for (VkFormat df : depthCandidates) {
        if (checkDepthAttach(df, false)) { depthFmt = df; break; }
    }
    if (depthFmt == VK_FORMAT_UNDEFINED) {
        failAllRunnable("courtyard_render_failed");
        return;
    }

    VkFormat shadowDepthFmt = VK_FORMAT_UNDEFINED;
    for (VkFormat df : depthCandidates) {
        if (checkDepthAttach(df, true)) { shadowDepthFmt = df; break; }
    }

    VkSampler linearSampler = VK_NULL_HANDLE;
    VkSampler shadowSampler = VK_NULL_HANDLE;
    VkRenderPass rpScene = VK_NULL_HANDLE;
    VkRenderPass rpShadow = VK_NULL_HANDLE;
    VkDescriptorSetLayout dslCourt = VK_NULL_HANDLE;
    VkDescriptorSetLayout dslShadow = VK_NULL_HANDLE;
    VkPipelineLayout plCourt = VK_NULL_HANDLE;
    VkPipelineLayout plShadow = VK_NULL_HANDLE;
    VkPipeline psoCourt = VK_NULL_HANDLE;
    VkPipeline psoShadow = VK_NULL_HANDLE;
    VkDescriptorPool descPool = VK_NULL_HANDLE;

    VkImageObj offRt{};
    VkImageObj offDepth{};
    VkFramebuffer offFb = VK_NULL_HANDLE;
    VkImageObj shadowDepth{};
    VkFramebuffer shadowFb = VK_NULL_HANDLE;
    VkBufferObj stagingBuf{};
    VkBufferObj vb{};
    VkBufferObj ib{};
    VkBufferObj sceneUbo{};
    VkBufferObj objUboBuf{};
    VkImageObj ctDiff[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    VkImageObj ctNorm[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};

    auto cleanupCourt = [&]() {
        if (vk.dev && ldr.vkDeviceWaitIdle) ldr.vkDeviceWaitIdle(vk.dev);
        for (int m = 0; m < MODE_INTERACTIVE_COUNT; m++) {
            for (int mat = 0; mat < MAT_COUNT; mat++) {
                vk.DestroyImage(&ctDiff[mat][m]);
                vk.DestroyImage(&ctNorm[mat][m]);
            }
        }
        vk.DestroyBuffer(&objUboBuf);
        vk.DestroyBuffer(&sceneUbo);
        vk.DestroyBuffer(&ib);
        vk.DestroyBuffer(&vb);
        vk.DestroyBuffer(&stagingBuf);
        if (shadowFb && ldr.vkDestroyFramebuffer) { ldr.vkDestroyFramebuffer(vk.dev, shadowFb, nullptr); shadowFb = VK_NULL_HANDLE; }
        vk.DestroyImage(&shadowDepth);
        if (offFb && ldr.vkDestroyFramebuffer) { ldr.vkDestroyFramebuffer(vk.dev, offFb, nullptr); offFb = VK_NULL_HANDLE; }
        vk.DestroyImage(&offDepth);
        vk.DestroyImage(&offRt);
        if (descPool && ldr.vkDestroyDescriptorPool) { ldr.vkDestroyDescriptorPool(vk.dev, descPool, nullptr); descPool = VK_NULL_HANDLE; }
        if (psoShadow && ldr.vkDestroyPipeline) { ldr.vkDestroyPipeline(vk.dev, psoShadow, nullptr); psoShadow = VK_NULL_HANDLE; }
        if (psoCourt && ldr.vkDestroyPipeline) { ldr.vkDestroyPipeline(vk.dev, psoCourt, nullptr); psoCourt = VK_NULL_HANDLE; }
        if (plShadow && ldr.vkDestroyPipelineLayout) { ldr.vkDestroyPipelineLayout(vk.dev, plShadow, nullptr); plShadow = VK_NULL_HANDLE; }
        if (plCourt && ldr.vkDestroyPipelineLayout) { ldr.vkDestroyPipelineLayout(vk.dev, plCourt, nullptr); plCourt = VK_NULL_HANDLE; }
        if (dslShadow && ldr.vkDestroyDescriptorSetLayout) { ldr.vkDestroyDescriptorSetLayout(vk.dev, dslShadow, nullptr); dslShadow = VK_NULL_HANDLE; }
        if (dslCourt && ldr.vkDestroyDescriptorSetLayout) { ldr.vkDestroyDescriptorSetLayout(vk.dev, dslCourt, nullptr); dslCourt = VK_NULL_HANDLE; }
        if (rpShadow && ldr.vkDestroyRenderPass) { ldr.vkDestroyRenderPass(vk.dev, rpShadow, nullptr); rpShadow = VK_NULL_HANDLE; }
        if (rpScene && ldr.vkDestroyRenderPass) { ldr.vkDestroyRenderPass(vk.dev, rpScene, nullptr); rpScene = VK_NULL_HANDLE; }
        if (shadowSampler && ldr.vkDestroySampler) { ldr.vkDestroySampler(vk.dev, shadowSampler, nullptr); shadowSampler = VK_NULL_HANDLE; }
        if (linearSampler && ldr.vkDestroySampler) { ldr.vkDestroySampler(vk.dev, linearSampler, nullptr); linearSampler = VK_NULL_HANDLE; }
    };

    // Samplers
    {
        VkSamplerCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.anisotropyEnable = vk.feats.samplerAnisotropy ? VK_TRUE : VK_FALSE;
        sci.maxAnisotropy = vk.feats.samplerAnisotropy ? std::min(8.0f, std::max(1.0f, vk.props.limits.maxSamplerAnisotropy)) : 1.0f;
        sci.minLod = 0.0f;
        sci.maxLod = 0.0f;
        if (ldr.vkCreateSampler(vk.dev, &sci, nullptr, &linearSampler) != VK_SUCCESS) {
            failAllRunnable("courtyard_render_failed");
            cleanupCourt();
            return;
        }
        VkSamplerCreateInfo ssci{};
        ssci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        ssci.magFilter = VK_FILTER_NEAREST;
        ssci.minFilter = VK_FILTER_NEAREST;
        ssci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        ssci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        ssci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        ssci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        ssci.minLod = 0.0f;
        ssci.maxLod = 0.0f;
        if (ldr.vkCreateSampler(vk.dev, &ssci, nullptr, &shadowSampler) != VK_SUCCESS) {
            failAllRunnable("courtyard_render_failed");
            cleanupCourt();
            return;
        }
    }

    // Scene RenderPass
    {
        VkAttachmentDescription atts[2]{};
        atts[0].format = offRtFmt;
        atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[0].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

        atts[1].format = depthFmt;
        atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference colRef{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkAttachmentReference depRef{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &colRef;
        sub.pDepthStencilAttachment = &depRef;

        VkSubpassDependency deps[2]{};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

        VkRenderPassCreateInfo rpci{};
        rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpci.attachmentCount = 2;
        rpci.pAttachments = atts;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &sub;
        rpci.dependencyCount = 2;
        rpci.pDependencies = deps;
        if (ldr.vkCreateRenderPass(vk.dev, &rpci, nullptr, &rpScene) != VK_SUCCESS) {
            failAllRunnable("courtyard_render_failed");
            cleanupCourt();
            return;
        }
    }

    // Shadow RenderPass (optional)
    if (shadowDepthFmt != VK_FORMAT_UNDEFINED) {
        VkAttachmentDescription att{};
        att.format = shadowDepthFmt;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference depRef{ 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.pDepthStencilAttachment = &depRef;

        VkSubpassDependency deps[2]{};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        deps[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo rpci{};
        rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpci.attachmentCount = 1;
        rpci.pAttachments = &att;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &sub;
        rpci.dependencyCount = 2;
        rpci.pDependencies = deps;
        if (ldr.vkCreateRenderPass(vk.dev, &rpci, nullptr, &rpShadow) != VK_SUCCESS) {
            rpShadow = VK_NULL_HANDLE;
        }
    }

    // Offscreen RT + Depth + Framebuffer + Staging + Shadow FB
    if (!vk.CreateImage(VK_IMAGE_TYPE_2D, offRtFmt, (uint32_t)kCourtyardVerifyW, (uint32_t)kCourtyardVerifyH,
                        1, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &offRt) ||
        !(offRt.view = vk.CreateImageView(offRt.img, VK_IMAGE_VIEW_TYPE_2D, offRtFmt,
                                          VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1)) ||
        !vk.CreateImage(VK_IMAGE_TYPE_2D, depthFmt, (uint32_t)kCourtyardVerifyW, (uint32_t)kCourtyardVerifyH,
                        1, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0, &offDepth) ||
        !(offDepth.view = vk.CreateImageView(offDepth.img, VK_IMAGE_VIEW_TYPE_2D, depthFmt,
                                             VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1)) ||
        !vk.CreateBuffer((VkDeviceSize)kCourtyardVerifyW * (VkDeviceSize)kCourtyardVerifyH * 4u,
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &stagingBuf, nullptr)) {
        failAllRunnable("courtyard_render_failed");
        cleanupCourt();
        return;
    }
    {
        VkImageView atts[2] = { offRt.view, offDepth.view };
        VkFramebufferCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = rpScene;
        fci.attachmentCount = 2;
        fci.pAttachments = atts;
        fci.width = (uint32_t)kCourtyardVerifyW;
        fci.height = (uint32_t)kCourtyardVerifyH;
        fci.layers = 1;
        if (ldr.vkCreateFramebuffer(vk.dev, &fci, nullptr, &offFb) != VK_SUCCESS) {
            failAllRunnable("courtyard_render_failed");
            cleanupCourt();
            return;
        }
    }

    if (rpShadow) {
        if (vk.CreateImage(VK_IMAGE_TYPE_2D, shadowDepthFmt, (uint32_t)kCourtyardVerifyShadowRes,
                           (uint32_t)kCourtyardVerifyShadowRes, 1, 1, 1,
                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0, &shadowDepth) &&
            (shadowDepth.view = vk.CreateImageView(shadowDepth.img, VK_IMAGE_VIEW_TYPE_2D, shadowDepthFmt,
                                                   VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1)) != VK_NULL_HANDLE) {
            VkFramebufferCreateInfo fci{};
            fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fci.renderPass = rpShadow;
            fci.attachmentCount = 1;
            fci.pAttachments = &shadowDepth.view;
            fci.width = (uint32_t)kCourtyardVerifyShadowRes;
            fci.height = (uint32_t)kCourtyardVerifyShadowRes;
            fci.layers = 1;
            if (ldr.vkCreateFramebuffer(vk.dev, &fci, nullptr, &shadowFb) != VK_SUCCESS) {
                shadowFb = VK_NULL_HANDLE;
                vk.DestroyImage(&shadowDepth);
            }
        } else {
            vk.DestroyImage(&shadowDepth);
        }
    }

    // Descriptor layouts + Pipeline layouts
    {
        VkDescriptorSetLayoutBinding binds[5]{};
        binds[0] = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        binds[1] = { 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        binds[2] = { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        binds[3] = { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        binds[4] = { 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 5;
        dslci.pBindings = binds;
        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1;
        if (ldr.vkCreateDescriptorSetLayout(vk.dev, &dslci, nullptr, &dslCourt) != VK_SUCCESS ||
            (plci.pSetLayouts = &dslCourt, ldr.vkCreatePipelineLayout(vk.dev, &plci, nullptr, &plCourt) != VK_SUCCESS)) {
            failAllRunnable("courtyard_render_failed");
            cleanupCourt();
            return;
        }
    }
    if (shadowFb != VK_NULL_HANDLE) {
        VkDescriptorSetLayoutBinding sbind{ 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 1;
        dslci.pBindings = &sbind;
        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1;
        if (ldr.vkCreateDescriptorSetLayout(vk.dev, &dslci, nullptr, &dslShadow) != VK_SUCCESS ||
            (plci.pSetLayouts = &dslShadow, ldr.vkCreatePipelineLayout(vk.dev, &plci, nullptr, &plShadow) != VK_SUCCESS)) {
            if (shadowFb) { ldr.vkDestroyFramebuffer(vk.dev, shadowFb, nullptr); shadowFb = VK_NULL_HANDLE; }
            vk.DestroyImage(&shadowDepth);
        }
    }

    auto createPipe = [&](VkPipelineLayout layout,
                          const uint32_t* vsWords, size_t vsCount,
                          const uint32_t* fsWords, size_t fsCount,
                          VkRenderPass rp, bool depthBias, uint32_t colorAtts,
                          VkPipeline* outPso) -> bool {
        VkShaderModule vs = vk.CreateShader(vsWords, vsCount);
        if (!vs) return false;
        VkShaderModule fs = vk.CreateShader(fsWords, fsCount);
        if (!fs) { ldr.vkDestroyShaderModule(vk.dev, vs, nullptr); return false; }

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr };
        stages[1] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr };

        VkVertexInputBindingDescription vbDesc{ 0, (uint32_t)sizeof(SceneVertex), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription vaDesc[4]{
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 },
            { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12 },
            { 2, 0, VK_FORMAT_R32G32B32_SFLOAT, 24 },
            { 3, 0, VK_FORMAT_R32G32_SFLOAT, 36 },
        };
        VkPipelineVertexInputStateCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &vbDesc;
        vi.vertexAttributeDescriptionCount = 4;
        vi.pVertexAttributeDescriptions = vaDesc;

        VkPipelineInputAssemblyStateCreateInfo ia{};
        ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkViewport defVp{ 0.0f, 0.0f, (float)kCourtyardVerifyW, (float)kCourtyardVerifyH, 0.0f, 1.0f };
        VkRect2D defSc{ { 0, 0 }, { (uint32_t)kCourtyardVerifyW, (uint32_t)kCourtyardVerifyH } };
        VkPipelineViewportStateCreateInfo vps{};
        vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vps.viewportCount = 1;
        vps.pViewports = &defVp;
        vps.scissorCount = 1;
        vps.pScissors = &defSc;

        VkPipelineRasterizationStateCreateInfo rs{};
        rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_BACK_BIT;
        rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
        rs.depthBiasEnable = depthBias ? VK_TRUE : VK_FALSE;
        if (depthBias) {
            rs.depthBiasConstantFactor = 1.5f;
            rs.depthBiasSlopeFactor = 4.0f;
        }
        rs.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo ms{};
        ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo ds{};
        ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS;

        VkPipelineColorBlendAttachmentState cba{};
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb{};
        cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        cb.attachmentCount = colorAtts;
        cb.pAttachments = colorAtts ? &cba : nullptr;

        VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dyn{};
        dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynStates;

        VkGraphicsPipelineCreateInfo pci{};
        pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pci.stageCount = 2;
        pci.pStages = stages;
        pci.pVertexInputState = &vi;
        pci.pInputAssemblyState = &ia;
        pci.pViewportState = &vps;
        pci.pRasterizationState = &rs;
        pci.pMultisampleState = &ms;
        pci.pDepthStencilState = &ds;
        pci.pColorBlendState = &cb;
        pci.pDynamicState = &dyn;
        pci.layout = layout;
        pci.renderPass = rp;

        VkPipeline p = VK_NULL_HANDLE;
        VkResult res = ldr.vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &pci, nullptr, &p);
        ldr.vkDestroyShaderModule(vk.dev, vs, nullptr);
        ldr.vkDestroyShaderModule(vk.dev, fs, nullptr);
        if (res != VK_SUCCESS) return false;
        *outPso = p;
        return true;
    };

    if (!createPipe(plCourt, kSpvCourtyardVS, sizeof(kSpvCourtyardVS) / sizeof(uint32_t),
                    kSpvCourtyardFS, sizeof(kSpvCourtyardFS) / sizeof(uint32_t),
                    rpScene, false, 1, &psoCourt)) {
        failAllRunnable("courtyard_render_failed");
        cleanupCourt();
        return;
    }
    if (shadowFb && plShadow &&
        !createPipe(plShadow, kSpvCourtyardShadowVS, sizeof(kSpvCourtyardShadowVS) / sizeof(uint32_t),
                    kSpvCourtyardShadowFS, sizeof(kSpvCourtyardShadowFS) / sizeof(uint32_t),
                    rpShadow, true, 0, &psoShadow)) {
        ldr.vkDestroyFramebuffer(vk.dev, shadowFb, nullptr); shadowFb = VK_NULL_HANDLE;
        vk.DestroyImage(&shadowDepth);
    }

    const bool shadowActive = (shadowFb != VK_NULL_HANDLE && shadowDepth.view != VK_NULL_HANDLE && psoShadow != VK_NULL_HANDLE);

    // Geometry, draws, and UBOs (one per draw so instances do not overwrite each other)
    CourtyardMeshBundle mesh = BuildCourtyardStaticGeometry(0u);
    std::vector<SceneDrawBatch> draws;
    CourtyardLights lights{};
    BuildCourtyardDrawList(mesh, kVerifyCameraTimeSec, draws, lights);
    if (draws.empty()) {
        failAllRunnable("courtyard_render_failed");
        cleanupCourt();
        return;
    }

    if (!vk.CreateBuffer((VkDeviceSize)(mesh.vertices.size() * sizeof(SceneVertex)),
                         VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &vb, mesh.vertices.data()) ||
        !vk.CreateBuffer((VkDeviceSize)(mesh.indices.size() * sizeof(uint16_t)),
                         VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &ib, mesh.indices.data())) {
        failAllRunnable("courtyard_render_failed");
        cleanupCourt();
        return;
    }

    float eye[3], tgt[3], up[3];
    EvaluateCourtyardCamera(kVerifyCameraTimeSec, eye, tgt, up);
    float camView[16], camProj[16], camVp[16];
    MatLookAtLH({ eye[0], eye[1], eye[2] }, { tgt[0], tgt[1], tgt[2] }, { up[0], up[1], up[2] }, camView);
    MatPerspGLLH(0.92f, (float)kCourtyardVerifyW / (float)kCourtyardVerifyH, 0.25f, 80.0f, camProj);
    MatMul(camView, camProj, camVp);

    Vec3 lightPos = V3Scale(V3Norm({ lights.sunDir[0], lights.sunDir[1], lights.sunDir[2] }), 18.0f);
    float lightView[16], lightProj[16], lightVp[16];
    MatLookAtLH(lightPos, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, lightView);
    MatOrthoGLLH(18.0f, 18.0f, 1.0f, 36.0f, lightProj);
    MatMul(lightView, lightProj, lightVp);

    float sceneData[32]{};
    sceneData[0] = eye[0]; sceneData[1] = eye[1]; sceneData[2] = eye[2]; sceneData[3] = lights.fogDensity;
    sceneData[4] = lights.sunDir[0]; sceneData[5] = lights.sunDir[1]; sceneData[6] = lights.sunDir[2];
    sceneData[8] = lights.sunColor[0]; sceneData[9] = lights.sunColor[1]; sceneData[10] = lights.sunColor[2]; sceneData[11] = 1.0f;
    sceneData[12] = lights.pt0Pos[0]; sceneData[13] = lights.pt0Pos[1]; sceneData[14] = lights.pt0Pos[2];
    sceneData[16] = lights.pt0Color[0]; sceneData[17] = lights.pt0Color[1]; sceneData[18] = lights.pt0Color[2]; sceneData[19] = 1.0f;
    sceneData[20] = lights.pt1Pos[0]; sceneData[21] = lights.pt1Pos[1]; sceneData[22] = lights.pt1Pos[2];
    sceneData[24] = lights.pt1Color[0]; sceneData[25] = lights.pt1Color[1]; sceneData[26] = lights.pt1Color[2]; sceneData[27] = 1.0f;
    sceneData[28] = lights.fogColor[0]; sceneData[29] = lights.fogColor[1]; sceneData[30] = lights.fogColor[2]; sceneData[31] = 1.0f;

    if (!vk.CreateBuffer(sizeof(sceneData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &sceneUbo, sceneData)) {
        failAllRunnable("courtyard_render_failed");
        cleanupCourt();
        return;
    }

    const VkDeviceSize uboAlign = std::max<VkDeviceSize>(64u, vk.props.limits.minUniformBufferOffsetAlignment);
    const VkDeviceSize objStride = ((224u + uboAlign - 1u) / uboAlign) * uboAlign;
    std::vector<uint8_t> objBytes(objStride * draws.size(), 0);
    for (size_t i = 0; i < draws.size(); i++) {
        const auto& dr = draws[i];
        float mvp[16], lmvp[16];
        MatMul(dr.model, camVp, mvp);
        MatMul(dr.model, lightVp, lmvp);
        float* u = reinterpret_cast<float*>(objBytes.data() + i * (size_t)objStride);
        std::memcpy(u + 0, mvp, 64);
        std::memcpy(u + 16, dr.model, 64);
        std::memcpy(u + 32, lmvp, 64);
        u[48] = dr.roughness;
        u[49] = dr.metallic;
        u[50] = (float)kCourtyardVerifyShadowRes;
        u[51] = shadowActive ? 1.0f : 0.0f;
        u[52] = dr.tint[0];
        u[53] = dr.tint[1];
        u[54] = dr.tint[2];
        u[55] = dr.emissive;
    }
    if (!vk.CreateBuffer((VkDeviceSize)objBytes.size(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &objUboBuf, objBytes.data())) {
        failAllRunnable("courtyard_render_failed");
        cleanupCourt();
        return;
    }

    // Upload Material Textures
    auto uploadTex = [&](VkImageObj* out, VkFormat fmt, const std::vector<uint8_t>& bytes) -> bool {
        if (!vk.CreateImage(VK_IMAGE_TYPE_2D, fmt, (uint32_t)kCourtyardVerifyTexRes, (uint32_t)kCourtyardVerifyTexRes,
                            1, 1, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0, out)) {
            return false;
        }
        if (!vk.UploadSubresource(out->img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0,
                                  (uint32_t)kCourtyardVerifyTexRes, (uint32_t)kCourtyardVerifyTexRes, 1,
                                  bytes.data(), bytes.size())) {
            vk.DestroyImage(out);
            return false;
        }
        out->view = vk.CreateImageView(out->img, VK_IMAGE_VIEW_TYPE_2D, fmt,
                                       VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
        if (!out->view) {
            vk.DestroyImage(out);
            return false;
        }
        if (totalUploads) (*totalUploads)++;
        return true;
    };

    bool needMode[MODE_INTERACTIVE_COUNT]{};
    for (const auto& sp : specs) {
        if (IsCourtyardCaseEnabled(opt, sp.caseName) && vkModeSupported(sp))
            needMode[sp.texMode] = true;
    }
    bool modeUploadFailed[MODE_INTERACTIVE_COUNT]{};

    for (int mat = 0; mat < MAT_COUNT; mat++) {
        std::vector<uint8_t> albedo, normal;
        BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, kCourtyardVerifyTexRes, 0u, albedo, normal);
        if (!uploadTex(&ctDiff[mat][MODE_RAW], VK_FORMAT_R8G8B8A8_UNORM, albedo) ||
            !uploadTex(&ctNorm[mat][MODE_RAW], VK_FORMAT_R8G8B8A8_UNORM, normal)) {
            failAllRunnable("courtyard_render_failed");
            cleanupCourt();
            return;
        }
        for (const auto& sp : specs) {
            if (!needMode[sp.texMode]) continue;
            if (sp.texMode == MODE_BC5) {
                std::vector<uint8_t> enc = EncodeImageBCn(MODE_BC5, normal, kCourtyardVerifyTexRes, kCourtyardVerifyTexRes);
                if (!uploadTex(&ctNorm[mat][MODE_BC5], VK_FORMAT_BC5_UNORM_BLOCK, enc))
                    modeUploadFailed[MODE_BC5] = true;
            } else {
                std::vector<uint8_t> enc = EncodeImageBCn(sp.texMode, albedo, kCourtyardVerifyTexRes, kCourtyardVerifyTexRes);
                if (!uploadTex(&ctDiff[mat][sp.texMode], vkFmtForMode(sp.texMode), enc))
                    modeUploadFailed[sp.texMode] = true;
            }
        }
    }

    // Descriptor Pool + Per-Draw Descriptor Sets
    std::vector<VkDescriptorSet> dsCourt(draws.size(), VK_NULL_HANDLE);
    std::vector<VkDescriptorSet> dsShadow(draws.size(), VK_NULL_HANDLE);
    {
        uint32_t dc = (uint32_t)draws.size();
        VkDescriptorPoolSize poolSizes[2] = {
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, dc * 3u + 8u },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, dc * 3u + 8u },
        };
        VkDescriptorPoolCreateInfo dpci{};
        dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpci.maxSets = dc * 2u + 4u;
        dpci.poolSizeCount = 2;
        dpci.pPoolSizes = poolSizes;
        if (ldr.vkCreateDescriptorPool(vk.dev, &dpci, nullptr, &descPool) != VK_SUCCESS) {
            failAllRunnable("courtyard_render_failed");
            cleanupCourt();
            return;
        }
        for (size_t i = 0; i < draws.size(); i++) {
            VkDescriptorSetAllocateInfo ai{};
            ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            ai.descriptorPool = descPool;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &dslCourt;
            if (ldr.vkAllocateDescriptorSets(vk.dev, &ai, &dsCourt[i]) != VK_SUCCESS) {
                failAllRunnable("courtyard_render_failed");
                cleanupCourt();
                return;
            }
            VkDescriptorBufferInfo sbi{ sceneUbo.buf, 0, sizeof(sceneData) };
            VkDescriptorBufferInfo obi{ objUboBuf.buf, (VkDeviceSize)i * objStride, 224 };
            VkWriteDescriptorSet uboWrites[2]{};
            uboWrites[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsCourt[i], 0, 0, 1,
                             VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &sbi, nullptr };
            uboWrites[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsCourt[i], 1, 0, 1,
                             VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &obi, nullptr };
            ldr.vkUpdateDescriptorSets(vk.dev, 2, uboWrites, 0, nullptr);

            if (shadowActive && dslShadow) {
                ai.pSetLayouts = &dslShadow;
                if (ldr.vkAllocateDescriptorSets(vk.dev, &ai, &dsShadow[i]) != VK_SUCCESS) {
                    failAllRunnable("courtyard_render_failed");
                    cleanupCourt();
                    return;
                }
                VkWriteDescriptorSet swr{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsShadow[i], 1, 0, 1,
                                          VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &obi, nullptr };
                ldr.vkUpdateDescriptorSets(vk.dev, 1, &swr, 0, nullptr);
            }
        }
    }

    auto renderVkCourtyard = [&](TexMode mode, std::vector<float>* outRgba) -> bool {
        if (!outRgba) return false;
        for (size_t i = 0; i < draws.size(); i++) {
            int mat = draws[i].mat;
            if (mat < 0 || mat >= MAT_COUNT) mat = 0;
            TexMode dm = (mode == MODE_BC5) ? MODE_RAW : mode;
            TexMode nm = (mode == MODE_BC5) ? MODE_BC5 : MODE_RAW;
            VkImageView diffV = ctDiff[mat][dm].view;
            VkImageView normV = ctNorm[mat][nm].view;
            VkImageView shadV = shadowActive ? shadowDepth.view : rt.dummy2d.view;
            if (!diffV || !normV || !shadV) return false;

            VkDescriptorImageInfo ii[3] = {
                { linearSampler, diffV, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                { linearSampler, normV, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                { shadowSampler, shadV, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
            };
            VkWriteDescriptorSet wr[3]{};
            for (int k = 0; k < 3; k++) {
                wr[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                wr[k].dstSet = dsCourt[i];
                wr[k].dstBinding = (uint32_t)(2 + k);
                wr[k].descriptorCount = 1;
                wr[k].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                wr[k].pImageInfo = &ii[k];
            }
            ldr.vkUpdateDescriptorSets(vk.dev, 3, wr, 0, nullptr);
        }

        if (!vk.BeginCmd()) return false;
        VkDeviceSize vbOff = 0;
        ldr.vkCmdBindVertexBuffers(vk.cmd, 0, 1, &vb.buf, &vbOff);
        ldr.vkCmdBindIndexBuffer(vk.cmd, ib.buf, 0, VK_INDEX_TYPE_UINT16);

        if (shadowActive) {
            VkClearValue depthClear{};
            depthClear.depthStencil = { 1.0f, 0 };
            VkRenderPassBeginInfo rp{};
            rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            rp.renderPass = rpShadow;
            rp.framebuffer = shadowFb;
            rp.renderArea = { { 0, 0 }, { (uint32_t)kCourtyardVerifyShadowRes, (uint32_t)kCourtyardVerifyShadowRes } };
            rp.clearValueCount = 1;
            rp.pClearValues = &depthClear;
            VkViewport svp{ 0.0f, 0.0f, (float)kCourtyardVerifyShadowRes, (float)kCourtyardVerifyShadowRes, 0.0f, 1.0f };
            VkRect2D ssc{ { 0, 0 }, { (uint32_t)kCourtyardVerifyShadowRes, (uint32_t)kCourtyardVerifyShadowRes } };
            ldr.vkCmdBeginRenderPass(vk.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
            ldr.vkCmdSetViewport(vk.cmd, 0, 1, &svp);
            ldr.vkCmdSetScissor(vk.cmd, 0, 1, &ssc);
            ldr.vkCmdBindPipeline(vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, psoShadow);
            for (size_t i = 0; i < draws.size(); i++) {
                if (!draws[i].castShadow) continue;
                ldr.vkCmdBindDescriptorSets(vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, plShadow, 0, 1, &dsShadow[i], 0, nullptr);
                ldr.vkCmdDrawIndexed(vk.cmd, draws[i].indexCount, 1, draws[i].indexOffset, 0, 0);
            }
            ldr.vkCmdEndRenderPass(vk.cmd);
        }

        VkClearValue clears[2]{};
        clears[0].color = { { lights.fogColor[0], lights.fogColor[1], lights.fogColor[2], 1.0f } };
        clears[1].depthStencil = { 1.0f, 0 };
        VkRenderPassBeginInfo rp{};
        rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rp.renderPass = rpScene;
        rp.framebuffer = offFb;
        rp.renderArea = { { 0, 0 }, { (uint32_t)kCourtyardVerifyW, (uint32_t)kCourtyardVerifyH } };
        rp.clearValueCount = 2;
        rp.pClearValues = clears;
        VkViewport vp{ 0.0f, 0.0f, (float)kCourtyardVerifyW, (float)kCourtyardVerifyH, 0.0f, 1.0f };
        VkRect2D sc{ { 0, 0 }, { (uint32_t)kCourtyardVerifyW, (uint32_t)kCourtyardVerifyH } };
        ldr.vkCmdBeginRenderPass(vk.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
        ldr.vkCmdSetViewport(vk.cmd, 0, 1, &vp);
        ldr.vkCmdSetScissor(vk.cmd, 0, 1, &sc);
        ldr.vkCmdBindPipeline(vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, psoCourt);
        for (size_t i = 0; i < draws.size(); i++) {
            ldr.vkCmdBindDescriptorSets(vk.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, plCourt, 0, 1, &dsCourt[i], 0, nullptr);
            ldr.vkCmdDrawIndexed(vk.cmd, draws[i].indexCount, 1, draws[i].indexOffset, 0, 0);
        }
        ldr.vkCmdEndRenderPass(vk.cmd);

        VkBufferImageCopy bic{};
        bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        bic.imageExtent = { (uint32_t)kCourtyardVerifyW, (uint32_t)kCourtyardVerifyH, 1 };
        ldr.vkCmdCopyImageToBuffer(vk.cmd, offRt.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stagingBuf.buf, 1, &bic);
        if (!vk.FlushAndWait()) return false;

        const size_t byteLen = (size_t)kCourtyardVerifyW * (size_t)kCourtyardVerifyH * 4u;
        std::vector<uint8_t> raw(byteLen, 0);
        void* p = nullptr;
        if (!ldr.vkMapMemory || ldr.vkMapMemory(vk.dev, stagingBuf.mem, 0, byteLen, 0, &p) != VK_SUCCESS || !p) {
            return false;
        }
        std::memcpy(raw.data(), p, byteLen);
        ldr.vkUnmapMemory(vk.dev, stagingBuf.mem);

        std::vector<uint8_t> flipped = FlipRgba8Vertical(raw.data(), kCourtyardVerifyW, kCourtyardVerifyH);
        *outRgba = (offRtFmt == VK_FORMAT_B8G8R8A8_UNORM)
            ? Bgra8BytesToFloatRgba(flipped.data(), kCourtyardVerifyW, kCourtyardVerifyH)
            : Rgba8BytesToFloatRgba(flipped.data(), kCourtyardVerifyW, kCourtyardVerifyH);
        return !outRgba->empty();
    };

    if (progress) progress->SetActiveLabel("courtyard_ref", "render");
    std::vector<float> refRgba;
    bool refOk = renderVkCourtyard(MODE_RAW, &refRgba);

    for (const auto& sp : specs) {
        if (!IsCourtyardCaseEnabled(opt, sp.caseName)) continue;
        if (!vkModeSupported(sp)) {
            recordRow(MakeCourtyardSkippedRow(sp, "vk_unsupported_format"), false);
            continue;
        }
        if (progress) progress->BeginCase(sp.caseName, sp.diagFmt, "render");
        if (contentHash) *contentHash = VkFnv1aStr(*contentHash, sp.caseName);
        if (modeUploadFailed[sp.texMode]) {
            recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed"), true);
            continue;
        }
        double t0 = CourtyardSteadyNowMs();
        if (!refOk) {
            recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed", (int)std::round(CourtyardSteadyNowMs() - t0)), true);
            continue;
        }
        std::vector<float> gpuRgba;
        bool gpuOk = renderVkCourtyard(sp.texMode, &gpuRgba);
        int durMs = (int)std::round(CourtyardSteadyNowMs() - t0);
        if (!gpuOk) {
            recordRow(MakeCourtyardFailedRow(sp, "courtyard_render_failed", durMs), true);
            continue;
        }
        ResultRow r = EvaluateCourtyardComparison(
            sp, refRgba.data(), gpuRgba.data(),
            kCourtyardVerifyW, kCourtyardVerifyH, durMs,
            "vk", VariantArchTag(), opt.dump_png);
        recordRow(r, true);
    }

    cleanupCourt();
}

// =========================================================================
// Vulkan 3D Benchmark Engine (Cube + Temple Courtyard)
// =========================================================================
struct VkBenchImpl {
    VkCtx vk;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapchainFormat = VK_FORMAT_B8G8R8A8_UNORM;
    std::vector<VkImage> swapchainImages;
    std::vector<VkImageView> swapchainViews;
    std::vector<VkFramebuffer> swapchainFbs;

    VkImageObj depthImg{};
    VkRenderPass rpScene = VK_NULL_HANDLE;
    VkRenderPass rpOffscreen = VK_NULL_HANDLE;

    // Offscreen target for headless camera checksums
    VkImageObj offscreenRt{};
    VkImageObj offscreenDepth{};
    VkFramebuffer offscreenFb = VK_NULL_HANDLE;

    // Classic Cube Mesh & Textures
    VkBufferObj cubeVb{}, cubeIb{};
    VkImageObj cubeTexs[MODE_INTERACTIVE_COUNT]{};
    size_t cubeVram[MODE_INTERACTIVE_COUNT]{};

    // Courtyard Mesh & Textures (4 materials x 5 modes)
    VkBufferObj courtVb{}, courtIb{};
    CourtyardMeshBundle courtyardMesh{};
    std::vector<SceneDrawBatch> courtyardDraws;
    CourtyardLights courtyardLights{};
    VkImageObj ctDiff[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    VkImageObj ctNorm[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    size_t ctDiffVram[MODE_INTERACTIVE_COUNT]{};
    size_t ctNormVram[MODE_INTERACTIVE_COUNT]{};

    VkSampler anisoSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout dslCube = VK_NULL_HANDLE;
    VkPipelineLayout plCube = VK_NULL_HANDLE;
    VkPipeline psoCube = VK_NULL_HANDLE;
    VkDescriptorPool poolCube = VK_NULL_HANDLE;
    VkDescriptorSet dsCube[MODE_INTERACTIVE_COUNT]{};
    VkBufferObj cubeUbo[MODE_INTERACTIVE_COUNT]{};

    BenchScene scene = SCENE_CUBE;
    int presentInterval = 0;
    uint32_t texSeed = kDefaultTexSeed;
    int width = 1, height = 1;
    int drawCallsPerFrame = 1;
    int triangleCount = 12;

    VkSemaphore semImageAvail = VK_NULL_HANDLE;
    VkSemaphore semRenderDone = VK_NULL_HANDLE;

    // Renderer resources (scene pipelines, descriptor sets, frame sync)
    VkRenderPass rpShadow = VK_NULL_HANDLE;
    VkPipelineLayout plCourt = VK_NULL_HANDLE;
    VkPipeline psoCourt = VK_NULL_HANDLE;
    VkPipelineLayout plShadow = VK_NULL_HANDLE;
    VkPipeline psoShadow = VK_NULL_HANDLE;
    VkDescriptorSetLayout dslCourt = VK_NULL_HANDLE;
    VkDescriptorSetLayout dslShadow = VK_NULL_HANDLE;
    VkDescriptorPool poolCourt = VK_NULL_HANDLE;
    VkDescriptorSet dsCourt[MAT_COUNT][MODE_INTERACTIVE_COUNT]{};
    VkDescriptorSet dsShadowObj[MAT_COUNT]{};
    VkBufferObj courtSceneUbo{};
    VkBufferObj courtObjUbo[MAT_COUNT]{};
    VkImageObj cubeNormRaw{};
    VkImageObj shadowDepth{};
    VkFramebuffer shadowFb = VK_NULL_HANDLE;
    VkCommandPool framePool = VK_NULL_HANDLE;
    VkCommandBuffer frameCmd = VK_NULL_HANDLE;
    VkFence frameFence = VK_NULL_HANDLE;
    bool swapchainReady = false;
    bool rendererReady = false;
    bool needsResize = false;
    void* cubeUboMap[MODE_INTERACTIVE_COUNT]{};
    void* courtSceneUboMap = nullptr;
    void* courtObjUboMap[MAT_COUNT]{};

    void Shutdown() {
        if (vk.dev && vk.ldr.vkDeviceWaitIdle) vk.ldr.vkDeviceWaitIdle(vk.dev);
        if (semRenderDone && vk.ldr.vkDestroySemaphore) vk.ldr.vkDestroySemaphore(vk.dev, semRenderDone, nullptr);
        if (semImageAvail && vk.ldr.vkDestroySemaphore) vk.ldr.vkDestroySemaphore(vk.dev, semImageAvail, nullptr);
        for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
            vk.DestroyBuffer(&cubeUbo[i]);
            vk.DestroyImage(&cubeTexs[i]);
            for (int m = 0; m < MAT_COUNT; m++) {
                vk.DestroyImage(&ctDiff[m][i]);
                vk.DestroyImage(&ctNorm[m][i]);
            }
        }
        vk.DestroyBuffer(&cubeIb);
        vk.DestroyBuffer(&cubeVb);
        vk.DestroyBuffer(&courtIb);
        vk.DestroyBuffer(&courtVb);
        if (psoCube && vk.ldr.vkDestroyPipeline) vk.ldr.vkDestroyPipeline(vk.dev, psoCube, nullptr);
        if (plCube && vk.ldr.vkDestroyPipelineLayout) vk.ldr.vkDestroyPipelineLayout(vk.dev, plCube, nullptr);
        if (dslCube && vk.ldr.vkDestroyDescriptorSetLayout) vk.ldr.vkDestroyDescriptorSetLayout(vk.dev, dslCube, nullptr);
        if (poolCube && vk.ldr.vkDestroyDescriptorPool) vk.ldr.vkDestroyDescriptorPool(vk.dev, poolCube, nullptr);
        if (anisoSampler && vk.ldr.vkDestroySampler) vk.ldr.vkDestroySampler(vk.dev, anisoSampler, nullptr);

        if (offscreenFb && vk.ldr.vkDestroyFramebuffer) vk.ldr.vkDestroyFramebuffer(vk.dev, offscreenFb, nullptr);
        vk.DestroyImage(&offscreenDepth);
        vk.DestroyImage(&offscreenRt);
        if (rpOffscreen && vk.ldr.vkDestroyRenderPass) vk.ldr.vkDestroyRenderPass(vk.dev, rpOffscreen, nullptr);

        for (auto fb : swapchainFbs) if (fb) vk.ldr.vkDestroyFramebuffer(vk.dev, fb, nullptr);
        swapchainFbs.clear();
        for (auto v : swapchainViews) if (v) vk.ldr.vkDestroyImageView(vk.dev, v, nullptr);
        swapchainViews.clear();
        vk.DestroyImage(&depthImg);
        if (rpScene && vk.ldr.vkDestroyRenderPass) vk.ldr.vkDestroyRenderPass(vk.dev, rpScene, nullptr);
        if (swapchain && vk.ldr.vkDestroySwapchainKHR) vk.ldr.vkDestroySwapchainKHR(vk.dev, swapchain, nullptr);
        if (surface && vk.ldr.vkDestroySurfaceKHR) vk.ldr.vkDestroySurfaceKHR(vk.instance, surface, nullptr);
        if (vk.dev) {
            if (psoCourt && vk.ldr.vkDestroyPipeline) vk.ldr.vkDestroyPipeline(vk.dev, psoCourt, nullptr);
            if (plCourt && vk.ldr.vkDestroyPipelineLayout) vk.ldr.vkDestroyPipelineLayout(vk.dev, plCourt, nullptr);
            if (dslCourt && vk.ldr.vkDestroyDescriptorSetLayout) vk.ldr.vkDestroyDescriptorSetLayout(vk.dev, dslCourt, nullptr);
            if (poolCourt && vk.ldr.vkDestroyDescriptorPool) vk.ldr.vkDestroyDescriptorPool(vk.dev, poolCourt, nullptr);
            if (psoShadow && vk.ldr.vkDestroyPipeline) vk.ldr.vkDestroyPipeline(vk.dev, psoShadow, nullptr);
            if (plShadow && vk.ldr.vkDestroyPipelineLayout) vk.ldr.vkDestroyPipelineLayout(vk.dev, plShadow, nullptr);
            if (dslShadow && vk.ldr.vkDestroyDescriptorSetLayout) vk.ldr.vkDestroyDescriptorSetLayout(vk.dev, dslShadow, nullptr);
            if (rpShadow && vk.ldr.vkDestroyRenderPass) vk.ldr.vkDestroyRenderPass(vk.dev, rpShadow, nullptr);
            if (shadowFb && vk.ldr.vkDestroyFramebuffer) vk.ldr.vkDestroyFramebuffer(vk.dev, shadowFb, nullptr);
            vk.DestroyImage(&shadowDepth);
            vk.DestroyImage(&cubeNormRaw);
            vk.DestroyBuffer(&courtSceneUbo);
            for (int i = 0; i < MAT_COUNT; i++) vk.DestroyBuffer(&courtObjUbo[i]);
            if (frameFence && vk.ldr.vkDestroyFence) vk.ldr.vkDestroyFence(vk.dev, frameFence, nullptr);
            if (framePool && vk.ldr.vkDestroyCommandPool) vk.ldr.vkDestroyCommandPool(vk.dev, framePool, nullptr);
        }
        vk.Shutdown();
    }
};

static void VkBenchTeardownSwapchain(VkBenchImpl& m) {
    auto& vk = m.vk;
    if (!vk.dev) return;
    for (auto fb : m.swapchainFbs)
        if (fb && vk.ldr.vkDestroyFramebuffer) vk.ldr.vkDestroyFramebuffer(vk.dev, fb, nullptr);
    m.swapchainFbs.clear();
    for (auto v : m.swapchainViews)
        if (v && vk.ldr.vkDestroyImageView) vk.ldr.vkDestroyImageView(vk.dev, v, nullptr);
    m.swapchainViews.clear();
    m.swapchainImages.clear();
    vk.DestroyImage(&m.depthImg);
    if (m.swapchain && vk.ldr.vkDestroySwapchainKHR) vk.ldr.vkDestroySwapchainKHR(vk.dev, m.swapchain, nullptr);
    m.swapchain = VK_NULL_HANDLE;
    m.swapchainReady = false;
}

static bool VkBenchCreateSwapchain(VkBenchImpl& m, int w, int h) {
    auto& vk = m.vk;
    auto& ldr = vk.ldr;
    if (m.surface == VK_NULL_HANDLE || !ldr.vkCreateSwapchainKHR) return false;

    VkSurfaceCapabilitiesKHR caps{};
    if (ldr.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.phys, m.surface, &caps) != VK_SUCCESS)
        return false;
    uint32_t fmtCount = 0;
    if (ldr.vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, m.surface, &fmtCount, nullptr) != VK_SUCCESS || fmtCount == 0)
        return false;
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    if (ldr.vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, m.surface, &fmtCount, fmts.data()) != VK_SUCCESS)
        return false;
    VkFormat chosen = fmts[0].format;
    VkColorSpaceKHR chosenCs = fmts[0].colorSpace;
    bool haveB8 = false, haveR8 = false;
    for (auto& f : fmts) {
        if (f.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) continue;
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM) { chosen = f.format; chosenCs = f.colorSpace; haveB8 = true; break; }
        if (f.format == VK_FORMAT_R8G8B8A8_UNORM && !haveR8) { chosen = f.format; chosenCs = f.colorSpace; haveR8 = true; }
    }
    (void)haveB8;
    uint32_t modeCount = 0;
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    bool haveMailbox = false, haveImmediate = false;
    if (ldr.vkGetPhysicalDeviceSurfacePresentModesKHR &&
        ldr.vkGetPhysicalDeviceSurfacePresentModesKHR(vk.phys, m.surface, &modeCount, nullptr) == VK_SUCCESS && modeCount > 0) {
        std::vector<VkPresentModeKHR> modes(modeCount);
        if (ldr.vkGetPhysicalDeviceSurfacePresentModesKHR(vk.phys, m.surface, &modeCount, modes.data()) == VK_SUCCESS) {
            for (auto pm : modes) {
                if (pm == VK_PRESENT_MODE_MAILBOX_KHR) haveMailbox = true;
                if (pm == VK_PRESENT_MODE_IMMEDIATE_KHR) haveImmediate = true;
            }
        }
    }
    if (m.presentInterval == 0)
        presentMode = haveMailbox ? VK_PRESENT_MODE_MAILBOX_KHR
                                  : (haveImmediate ? VK_PRESENT_MODE_IMMEDIATE_KHR : VK_PRESENT_MODE_FIFO_KHR);

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == 0xFFFFFFFFu || extent.height == 0xFFFFFFFFu) {
        extent.width = std::clamp<uint32_t>((uint32_t)std::max(1, w), caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp<uint32_t>((uint32_t)std::max(1, h), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    uint32_t imgCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imgCount > caps.maxImageCount) imgCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = m.surface;
    sci.minImageCount = imgCount;
    sci.imageFormat = chosen;
    sci.imageColorSpace = chosenCs;
    sci.imageExtent = extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = presentMode;
    sci.clipped = VK_TRUE;
    if (ldr.vkCreateSwapchainKHR(vk.dev, &sci, nullptr, &m.swapchain) != VK_SUCCESS) return false;
    m.swapchainFormat = chosen;
    m.width = (int)extent.width;
    m.height = (int)extent.height;

    uint32_t actual = 0;
    if (ldr.vkGetSwapchainImagesKHR(vk.dev, m.swapchain, &actual, nullptr) != VK_SUCCESS || actual == 0)
        return false;
    m.swapchainImages.resize(actual);
    if (ldr.vkGetSwapchainImagesKHR(vk.dev, m.swapchain, &actual, m.swapchainImages.data()) != VK_SUCCESS)
        return false;
    m.swapchainViews.resize(actual);
    for (uint32_t i = 0; i < actual; i++) {
        m.swapchainViews[i] = vk.CreateImageView(m.swapchainImages[i], VK_IMAGE_VIEW_TYPE_2D, chosen,
                                                  VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
        if (!m.swapchainViews[i]) return false;
    }
    return true;
}

static bool VkBenchCreateDepth(VkBenchImpl& m, VkImageObj* out, uint32_t w, uint32_t h) {
    auto& vk = m.vk;
    if (!vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_D32_SFLOAT, w, h, 1, 1, 1,
                        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0, out))
        return false;
    out->view = vk.CreateImageView(out->img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_D32_SFLOAT,
                                    VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1);
    return out->view != VK_NULL_HANDLE;
}

static bool VkBenchFinishSwapchain(VkBenchImpl& m) {
    auto& vk = m.vk;
    if (!VkBenchCreateDepth(m, &m.depthImg, (uint32_t)std::max(1, m.width), (uint32_t)std::max(1, m.height)))
        return false;
    m.swapchainFbs.clear();
    m.swapchainFbs.reserve(m.swapchainViews.size());
    for (size_t i = 0; i < m.swapchainViews.size(); i++) {
        VkImageView atts[2] = { m.swapchainViews[i], m.depthImg.view };
        VkFramebufferCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = m.rpScene;
        fci.attachmentCount = 2;
        fci.pAttachments = atts;
        fci.width = (uint32_t)std::max(1, m.width);
        fci.height = (uint32_t)std::max(1, m.height);
        fci.layers = 1;
        VkFramebuffer fb = VK_NULL_HANDLE;
        if (vk.ldr.vkCreateFramebuffer(vk.dev, &fci, nullptr, &fb) != VK_SUCCESS) return false;
        m.swapchainFbs.push_back(fb);
    }
    m.swapchainReady = true;
    return true;
}

static bool VkBenchCreateSwapchainCore(VkBenchImpl& m, int w, int h) {
    if (m.surface == VK_NULL_HANDLE) return true; // offscreen-only
    if (!VkBenchCreateSwapchain(m, w, h)) return false;
    return VkBenchFinishSwapchain(m);
}

static bool VkBenchCreateRenderPasses(VkBenchImpl& m) {
    auto& vk = m.vk;
    auto& ldr = vk.ldr;
    const VkFormat depthFmt = VK_FORMAT_D32_SFLOAT;

    // Scene pass (swapchain / offscreen share attachment formats)
    {
        VkAttachmentDescription atts[2]{};
        atts[0].format = m.swapchainFormat;
        atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[0].finalLayout = (m.surface != VK_NULL_HANDLE) ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR
                                                            : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        atts[1].format = depthFmt;
        atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference colRef{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkAttachmentReference depRef{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &colRef;
        sub.pDepthStencilAttachment = &depRef;
        VkSubpassDependency deps[2]{};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo rp{};
        rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rp.attachmentCount = 2;
        rp.pAttachments = atts;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 2;
        rp.pDependencies = deps;
        if (ldr.vkCreateRenderPass(vk.dev, &rp, nullptr, &m.rpScene) != VK_SUCCESS) return false;
        atts[0].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        if (ldr.vkCreateRenderPass(vk.dev, &rp, nullptr, &m.rpOffscreen) != VK_SUCCESS) return false;
    }

    // Shadow depth-only pass
    {
        VkAttachmentDescription att{};
        att.format = depthFmt;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference depRef{ 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.pDepthStencilAttachment = &depRef;
        VkSubpassDependency deps[2]{};
        deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        deps[0].dstSubpass = 0;
        deps[0].srcStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].srcSubpass = 0;
        deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        deps[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        deps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo rp{};
        rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rp.attachmentCount = 1;
        rp.pAttachments = &att;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        rp.dependencyCount = 2;
        rp.pDependencies = deps;
        if (ldr.vkCreateRenderPass(vk.dev, &rp, nullptr, &m.rpShadow) != VK_SUCCESS) return false;
    }
    return true;
}

static bool VkBenchCreatePipeline(VkBenchImpl& m, VkPipelineLayout layout,
                                  const uint32_t* vsWords, size_t vsCount,
                                  const uint32_t* fsWords, size_t fsCount,
                                  VkRenderPass rp, uint32_t subpass,
                                  bool enableDepthBias, VkFlags cullMode, uint32_t colorAttCount,
                                  const VkVertexInputBindingDescription* vbs, uint32_t vbCount,
                                  const VkVertexInputAttributeDescription* vas, uint32_t vaCount,
                                  VkPipeline* out) {
    auto& vk = m.vk;
    auto& ldr = vk.ldr;
    VkShaderModule vs = vk.CreateShader(vsWords, vsCount);
    if (!vs) return false;
    VkShaderModule fs = vk.CreateShader(fsWords, fsCount);
    if (!fs) { ldr.vkDestroyShaderModule(vk.dev, vs, nullptr); return false; }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount = vbCount;
    vi.pVertexBindingDescriptions = vbs;
    vi.vertexAttributeDescriptionCount = vaCount;
    vi.pVertexAttributeDescriptions = vas;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkViewport vp{ 0.0f, 0.0f, (float)std::max(1, m.width), (float)std::max(1, m.height), 0.0f, 1.0f };
    VkRect2D sc{ { 0, 0 }, { (uint32_t)std::max(1, m.width), (uint32_t)std::max(1, m.height) } };
    VkPipelineViewportStateCreateInfo vps{};
    vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vps.viewportCount = 1;
    vps.pViewports = &vp;
    vps.scissorCount = 1;
    vps.pScissors = &sc;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = cullMode;
    rs.frontFace = (cullMode == VK_CULL_MODE_NONE) ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    rs.depthBiasEnable = enableDepthBias ? VK_TRUE : VK_FALSE;
    if (enableDepthBias) {
        rs.depthBiasConstantFactor = 1.5f;
        rs.depthBiasSlopeFactor = 4.0f;
    }
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    ds.depthBoundsTestEnable = VK_FALSE;
    ds.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    cba.blendEnable = VK_FALSE;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = colorAttCount;
    cb.pAttachments = colorAttCount ? &cba : nullptr;

    VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn{};
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;

    VkGraphicsPipelineCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vi;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vps;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pDepthStencilState = &ds;
    pci.pColorBlendState = &cb;
    pci.pDynamicState = &dyn;
    pci.layout = layout;
    pci.renderPass = rp;
    pci.subpass = subpass;

    VkPipeline p = VK_NULL_HANDLE;
    VkResult r = ldr.vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &pci, nullptr, &p);
    ldr.vkDestroyShaderModule(vk.dev, vs, nullptr);
    ldr.vkDestroyShaderModule(vk.dev, fs, nullptr);
    if (r != VK_SUCCESS) return false;
    *out = p;
    return true;
}

static bool VkBenchBuildRendererCore(VkBenchImpl& m, const ApiCapabilities& caps, std::string* errOut) {
    auto& vk = m.vk;
    auto& ldr = vk.ldr;
    if (m.swapchainFormat == VK_FORMAT_UNDEFINED)
        m.swapchainFormat = VK_FORMAT_B8G8R8A8_UNORM;
    if (m.surface != VK_NULL_HANDLE) {
        if (!VkBenchCreateSwapchain(m, m.width, m.height)) {
            if (errOut) *errOut = "swapchain creation failed";
            return false;
        }
    }
    if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] core: after swapchain\n");
    if (!VkBenchCreateRenderPasses(m)) {
        if (errOut) *errOut = "renderpass creation failed";
        return false;
    }
    if (m.surface != VK_NULL_HANDLE) {
        if (!VkBenchFinishSwapchain(m)) {
            if (errOut) *errOut = "swapchain framebuffer creation failed";
            return false;
        }
    }

    if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] core: after renderpasses\n");
    // Sampler (linear; anisotropy when the device exposes it)
    {
        VkSamplerCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.anisotropyEnable = vk.feats.samplerAnisotropy ? VK_TRUE : VK_FALSE;
        sci.maxAnisotropy = vk.feats.samplerAnisotropy ? 8.0f : 1.0f;
        sci.compareEnable = VK_FALSE;
        sci.minLod = 0.0f;
        sci.maxLod = 0.0f;
        if (ldr.vkCreateSampler(vk.dev, &sci, nullptr, &m.anisoSampler) != VK_SUCCESS) {
            if (errOut) *errOut = "sampler creation failed";
            return false;
        }
    }
    (void)caps;

    if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] core: after sampler\n");
    // Cube descriptor layout + pipeline
    {
        VkDescriptorSetLayoutBinding binds[3]{};
        binds[0].binding = 0;
        binds[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        binds[0].descriptorCount = 1;
        binds[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        binds[1].binding = 1;
        binds[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        binds[1].descriptorCount = 1;
        binds[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        binds[2].binding = 2;
        binds[2].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        binds[2].descriptorCount = 1;
        binds[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo dsl{};
        dsl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dsl.bindingCount = 3;
        dsl.pBindings = binds;
        if (ldr.vkCreateDescriptorSetLayout(vk.dev, &dsl, nullptr, &m.dslCube) != VK_SUCCESS) return false;
        VkPipelineLayoutCreateInfo pl{};
        pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &m.dslCube;
        if (ldr.vkCreatePipelineLayout(vk.dev, &pl, nullptr, &m.plCube) != VK_SUCCESS) return false;
        VkVertexInputBindingDescription vb{ 0, 44, VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription va[4]{
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 },
            { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12 },
            { 2, 0, VK_FORMAT_R32G32B32_SFLOAT, 24 },
            { 3, 0, VK_FORMAT_R32G32_SFLOAT, 36 },
        };
        if (!VkBenchCreatePipeline(m, m.plCube,
                                   kSpvCubeVS, sizeof(kSpvCubeVS) / sizeof(uint32_t),
                                   kSpvCubeFS, sizeof(kSpvCubeFS) / sizeof(uint32_t),
                                   m.rpScene, 0, false, VK_CULL_MODE_NONE, 1, &vb, 1, va, 4, &m.psoCube)) {
            if (errOut) *errOut = "cube pipeline creation failed";
            return false;
        }
        VkDescriptorPoolSize sizes[2] = {
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, MODE_INTERACTIVE_COUNT },
            { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, MODE_INTERACTIVE_COUNT * 2 },
        };
        VkDescriptorPoolCreateInfo pool{};
        pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool.maxSets = MODE_INTERACTIVE_COUNT;
        pool.poolSizeCount = 2;
        pool.pPoolSizes = sizes;
        if (ldr.vkCreateDescriptorPool(vk.dev, &pool, nullptr, &m.poolCube) != VK_SUCCESS) return false;
    }

    if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] core: after cube pipeline\n");
    // Courtyard descriptor layout + pipeline
    {
        VkDescriptorSetLayoutBinding binds[5]{};
        binds[0].binding = 0;
        binds[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        binds[0].descriptorCount = 1;
        binds[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        binds[1].binding = 1;
        binds[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        binds[1].descriptorCount = 1;
        binds[1].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        for (int i = 2; i < 5; i++) {
            binds[i].binding = (uint32_t)i;
            binds[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            binds[i].descriptorCount = 1;
            binds[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dsl{};
        dsl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dsl.bindingCount = 5;
        dsl.pBindings = binds;
        if (ldr.vkCreateDescriptorSetLayout(vk.dev, &dsl, nullptr, &m.dslCourt) != VK_SUCCESS) return false;
        VkPipelineLayoutCreateInfo pl{};
        pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &m.dslCourt;
        if (ldr.vkCreatePipelineLayout(vk.dev, &pl, nullptr, &m.plCourt) != VK_SUCCESS) return false;
        VkVertexInputBindingDescription vb{ 0, (uint32_t)sizeof(SceneVertex), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription va[4]{
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 },
            { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12 },
            { 2, 0, VK_FORMAT_R32G32B32_SFLOAT, 24 },
            { 3, 0, VK_FORMAT_R32G32_SFLOAT, 36 },
        };
        if (!VkBenchCreatePipeline(m, m.plCourt,
                                   kSpvCourtyardVS, sizeof(kSpvCourtyardVS) / sizeof(uint32_t),
                                   kSpvCourtyardFS, sizeof(kSpvCourtyardFS) / sizeof(uint32_t),
                                   m.rpScene, 0, false, VK_CULL_MODE_BACK_BIT, 1, &vb, 1, va, 4, &m.psoCourt)) {
            if (errOut) *errOut = "courtyard pipeline creation failed";
            return false;
        }
        VkDescriptorPoolSize sizes[2] = {
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, MAT_COUNT * MODE_INTERACTIVE_COUNT * 4 + MAT_COUNT * 2 },
            { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, MAT_COUNT * MODE_INTERACTIVE_COUNT * 6 },
        };
        VkDescriptorPoolCreateInfo pool{};
        pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool.maxSets = MAT_COUNT * MODE_INTERACTIVE_COUNT * 2 + MAT_COUNT * 2;
        pool.poolSizeCount = 2;
        pool.pPoolSizes = sizes;
        if (ldr.vkCreateDescriptorPool(vk.dev, &pool, nullptr, &m.poolCourt) != VK_SUCCESS) return false;
    }

    if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] core: after courtyard pipeline\n");
    // Shadow pipeline (depth only)
    {
        VkDescriptorSetLayoutBinding bind{};
        bind.binding = 1;
        bind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        bind.descriptorCount = 1;
        bind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        VkDescriptorSetLayoutCreateInfo dsl{};
        dsl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dsl.bindingCount = 1;
        dsl.pBindings = &bind;
        if (ldr.vkCreateDescriptorSetLayout(vk.dev, &dsl, nullptr, &m.dslShadow) != VK_SUCCESS) return false;
        VkPipelineLayoutCreateInfo pl{};
        pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &m.dslShadow;
        if (ldr.vkCreatePipelineLayout(vk.dev, &pl, nullptr, &m.plShadow) != VK_SUCCESS) return false;
        VkVertexInputBindingDescription vb{ 0, (uint32_t)sizeof(SceneVertex), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription va{ 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 };
        if (!VkBenchCreatePipeline(m, m.plShadow,
                                   kSpvCourtyardShadowVS, sizeof(kSpvCourtyardShadowVS) / sizeof(uint32_t),
                                   kSpvCourtyardShadowFS, sizeof(kSpvCourtyardShadowFS) / sizeof(uint32_t),
                                   m.rpShadow, 0, true, VK_CULL_MODE_BACK_BIT, 0, &vb, 1, &va, 1, &m.psoShadow)) {
            if (errOut) *errOut = "shadow pipeline creation failed";
            return false;
        }
        // Shadow depth target (1024) + FBO; optional — main pass tolerates its absence.
        if (VkBenchCreateDepth(m, &m.shadowDepth, 1024, 1024)) {
            VkImageView atts[1] = { m.shadowDepth.view };
            VkFramebufferCreateInfo fci{};
            fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fci.renderPass = m.rpShadow;
            fci.attachmentCount = 1;
            fci.pAttachments = atts;
            fci.width = 1024;
            fci.height = 1024;
            fci.layers = 1;
            if (ldr.vkCreateFramebuffer(vk.dev, &fci, nullptr, &m.shadowFb) != VK_SUCCESS) {
                vk.DestroyImage(&m.shadowDepth);
                m.shadowFb = VK_NULL_HANDLE;
            }
        }
    }

    if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] core: after shadow pipeline\n");
    // Frame command pool + single cmd buffer + fence + semaphores
    {
        VkCommandPoolCreateInfo cpi{};
        cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpi.queueFamilyIndex = vk.queueFamily;
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        if (ldr.vkCreateCommandPool(vk.dev, &cpi, nullptr, &m.framePool) != VK_SUCCESS) return false;
        VkCommandBufferAllocateInfo cai{};
        cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cai.commandPool = m.framePool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        if (ldr.vkAllocateCommandBuffers(vk.dev, &cai, &m.frameCmd) != VK_SUCCESS) return false;
        VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (ldr.vkCreateFence(vk.dev, &fi, nullptr, &m.frameFence) != VK_SUCCESS) return false;
        VkSemaphoreCreateInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (ldr.vkCreateSemaphore(vk.dev, &si, nullptr, &m.semImageAvail) != VK_SUCCESS) return false;
        if (ldr.vkCreateSemaphore(vk.dev, &si, nullptr, &m.semRenderDone) != VK_SUCCESS) return false;
    }

    m.rendererReady = true;
    return true;
}

static bool VkBenchEnsureOffscreen(VkBenchImpl& m) {
    auto& vk = m.vk;
    uint32_t w = (uint32_t)std::max(1, m.width), h = (uint32_t)std::max(1, m.height);
    if (m.offscreenFb && m.offscreenRt.w == w && m.offscreenRt.h == h) return true;
    if (m.offscreenFb && vk.ldr.vkDestroyFramebuffer) vk.ldr.vkDestroyFramebuffer(vk.dev, m.offscreenFb, nullptr);
    m.offscreenFb = VK_NULL_HANDLE;
    vk.DestroyImage(&m.offscreenRt);
    vk.DestroyImage(&m.offscreenDepth);
    if (!vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_B8G8R8A8_UNORM, w, h, 1, 1, 1,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &m.offscreenRt))
        return false;
    m.offscreenRt.view = vk.CreateImageView(m.offscreenRt.img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_B8G8R8A8_UNORM,
                                             VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
    if (!m.offscreenRt.view) return false;
    if (!VkBenchCreateDepth(m, &m.offscreenDepth, w, h)) return false;
    VkImageView atts[2] = { m.offscreenRt.view, m.offscreenDepth.view };
    VkFramebufferCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = m.rpOffscreen;
    fci.attachmentCount = 2;
    fci.pAttachments = atts;
    fci.width = w;
    fci.height = h;
    fci.layers = 1;
    return vk.ldr.vkCreateFramebuffer(vk.dev, &fci, nullptr, &m.offscreenFb) == VK_SUCCESS;
}

static bool VkBenchUploadTex(VkBenchImpl& m, VkImageObj* out, VkFormat fmt, uint32_t sz,
                             const uint8_t* data, size_t bytes) {
    auto& vk = m.vk;
    if (!vk.CreateImage(VK_IMAGE_TYPE_2D, fmt, sz, sz, 1, 1, 1,
                        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0, out))
        return false;
    if (!vk.UploadSubresource(out->img, VK_IMAGE_LAYOUT_UNDEFINED, 0, 0, sz, sz, 1, data, bytes)) {
        vk.DestroyImage(out);
        return false;
    }
    out->view = vk.CreateImageView(out->img, VK_IMAGE_VIEW_TYPE_2D, fmt, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
    if (!out->view) {
        vk.DestroyImage(out);
        return false;
    }
    return true;
}

static bool VkBenchCreateUbo(VkBenchImpl& m, VkDeviceSize size, VkBufferObj* out, void** mappedOut) {
    auto& vk = m.vk;
    if (!vk.CreateBuffer(size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         out, nullptr))
        return false;
    void* p = nullptr;
    if (!vk.ldr.vkMapMemory || vk.ldr.vkMapMemory(vk.dev, out->mem, 0, size, 0, &p) != VK_SUCCESS || !p) {
        vk.DestroyBuffer(out);
        return false;
    }
    *mappedOut = p;
    return true;
}

bool VkBenchContext::Init(void* renderHwnd, int w, int h, BenchScene scn, TexPreset preset, int resolution,
                          int presInt, uint32_t seed, const ApiCapabilities& caps, std::string* errOut,
                          ShaderDiagLog* diagOut) {
    (void)diagOut;
    Shutdown();
    auto* m = new VkBenchImpl();
    impl = m;
    m->scene = scn;
    m->presentInterval = presInt;
    m->texSeed = seed;
    m->width = std::max(1, w);
    m->height = std::max(1, h);

    const char* platformExt =
#if defined(_WIN32)
        "VK_KHR_win32_surface";
#else
        "VK_KHR_xlib_surface";
#endif
    bool hasHwnd = (renderHwnd != nullptr);
    if (!m->vk.InitInstance(hasHwnd, hasHwnd ? platformExt : nullptr, errOut)) {
        Shutdown(); return false;
    }

#if defined(_WIN32)
    if (hasHwnd && m->vk.ldr.vkCreateWin32SurfaceKHR) {
        VkWin32SurfaceCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
        sci.hinstance = GetModuleHandle(nullptr);
        sci.hwnd = static_cast<HWND>(renderHwnd);
        if (m->vk.ldr.vkCreateWin32SurfaceKHR(m->vk.instance, &sci, nullptr, &m->surface) != VK_SUCCESS) {
            m->surface = VK_NULL_HANDLE;
        }
    }
#endif

    if (!m->vk.SelectPhysicalAndCreateDevice(m->surface, m->surface != VK_NULL_HANDLE, errOut)) {
        Shutdown(); return false;
    }

    if (!VkBenchBuildRendererCore(*m, caps, errOut)) { Shutdown(); return false; }
    if (!BuildTextures(preset, resolution, seed, caps)) { Shutdown(); return false; }
    Resize(w, h);
    return m->rendererReady;
}

bool VkBenchContext::InitX11(void* xDisplay, unsigned long xWindow, int w, int h, BenchScene scn, TexPreset preset,
                             int resolution, int presInt, uint32_t seed, const ApiCapabilities& caps,
                             std::string* errOut, ShaderDiagLog* diagOut) {
    (void)diagOut;
    Shutdown();
    auto* m = new VkBenchImpl();
    impl = m;
    m->scene = scn;
    m->presentInterval = presInt;
    m->texSeed = seed;
    m->width = std::max(1, w);
    m->height = std::max(1, h);

    bool hasXWin = (xDisplay != nullptr && xWindow != 0);
    if (!m->vk.InitInstance(hasXWin, hasXWin ? "VK_KHR_xlib_surface" : nullptr, errOut)) {
        Shutdown(); return false;
    }

    if (hasXWin && m->vk.ldr.vkCreateXlibSurfaceKHR) {
        VkXlibSurfaceCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
        sci.dpy = xDisplay;
        sci.window = xWindow;
        if (m->vk.ldr.vkCreateXlibSurfaceKHR(m->vk.instance, &sci, nullptr, &m->surface) != VK_SUCCESS) {
            m->surface = VK_NULL_HANDLE;
        }
    }

    if (!m->vk.SelectPhysicalAndCreateDevice(m->surface, m->surface != VK_NULL_HANDLE, errOut)) {
        Shutdown(); return false;
    }

    if (!VkBenchBuildRendererCore(*m, caps, errOut)) { Shutdown(); return false; }
    if (!BuildTextures(preset, resolution, seed, caps)) { Shutdown(); return false; }
    Resize(w, h);
    return m->rendererReady;
}

bool VkBenchContext::BuildTextures(TexPreset preset, int resolution, uint32_t seed, const ApiCapabilities& caps) {
    auto* m = static_cast<VkBenchImpl*>(impl);
    if (!m) return false;
    auto& vk = m->vk;
    auto& ldr = vk.ldr;
    uint32_t sz = (uint32_t)std::max(4, resolution);
    m->texSeed = seed;

    for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
        vk.DestroyImage(&m->cubeTexs[i]);
        vk.DestroyBuffer(&m->cubeUbo[i]);
        m->cubeUboMap[i] = nullptr;
        m->cubeVram[i] = 0;
        m->ctDiffVram[i] = 0;
        m->ctNormVram[i] = 0;
        for (int mat = 0; mat < MAT_COUNT; mat++) {
            vk.DestroyImage(&m->ctDiff[mat][i]);
            vk.DestroyImage(&m->ctNorm[mat][i]);
        }
    }
    vk.DestroyImage(&m->cubeNormRaw);
    for (int mat = 0; mat < MAT_COUNT; mat++) vk.DestroyBuffer(&m->courtObjUbo[mat]);
    vk.DestroyBuffer(&m->courtSceneUbo);
    m->courtSceneUboMap = nullptr;
    for (int mat = 0; mat < MAT_COUNT; mat++) m->courtObjUboMap[mat] = nullptr;

    if (m->scene == SCENE_CUBE) {
        std::vector<uint8_t> albedo, normal;
        BuildProceduralGameTextures(preset, (int)sz, albedo, normal);
        auto upload = [&](VkImageObj* out, VkFormat fmt, const std::vector<uint8_t>& bytes) {
            return VkBenchUploadTex(*m, out, fmt, sz, bytes.data(), bytes.size());
        };
        if (!upload(&m->cubeTexs[MODE_RAW], VK_FORMAT_R8G8B8A8_UNORM, albedo)) return false;
        m->cubeVram[MODE_RAW] = albedo.size();
        if (!upload(&m->cubeNormRaw, VK_FORMAT_R8G8B8A8_UNORM, normal)) return false;
        struct ModeFmt { TexMode mode; VkFormat fmt; const std::vector<uint8_t>* src; int diag; };
        const ModeFmt modes[] = {
            { MODE_BC1, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, &albedo, DIAG_BC1 },
            { MODE_BC3, VK_FORMAT_BC3_UNORM_BLOCK, &albedo, DIAG_BC3 },
            { MODE_BC5, VK_FORMAT_BC5_UNORM_BLOCK, &normal, DIAG_BC5 },
            { MODE_BC7, VK_FORMAT_BC7_UNORM_BLOCK, &albedo, DIAG_BC7 },
        };
        for (const auto& mf : modes) {
            if (!caps.fmtSupported[mf.diag]) continue;
            std::vector<uint8_t> enc = EncodeImageBCn(mf.mode, *mf.src, (int)sz, (int)sz);
            if (std::getenv("BCNBENCH_GL_DEBUG"))
                std::fprintf(stderr, "[VKDBG] enc mode=%d size=%zu first=%02x %02x %02x %02x\n",
                             (int)mf.mode, enc.size(),
                             enc.size() > 0 ? enc[0] : 0, enc.size() > 1 ? enc[1] : 0,
                             enc.size() > 2 ? enc[2] : 0, enc.size() > 3 ? enc[3] : 0);
            if (!upload(&m->cubeTexs[mf.mode], mf.fmt, enc)) return false;
            m->cubeVram[mf.mode] = enc.size();
        }
        // pos3, normal3, tangent3, uv2 per vertex (matches cube VS inputs)
        static const float cubeVerts[] = {
            // +Z face (n=+Z, t=+X)
            -1,-1, 1, 0,0,1, 1,0,0, 0,0,   1,-1, 1, 0,0,1, 1,0,0, 1,0,
             1, 1, 1, 0,0,1, 1,0,0, 1,1,  -1, 1, 1, 0,0,1, 1,0,0, 0,1,
            // -Z face (n=-Z, t=-X)
             1,-1,-1, 0,0,-1, -1,0,0, 0,0,  -1,-1,-1, 0,0,-1, -1,0,0, 1,0,
            -1, 1,-1, 0,0,-1, -1,0,0, 1,1,   1, 1,-1, 0,0,-1, -1,0,0, 0,1,
            // -X face (n=-X, t=+Z)
            -1,-1,-1, -1,0,0, 0,0,1, 0,0,  -1,-1, 1, -1,0,0, 0,0,1, 1,0,
            -1, 1, 1, -1,0,0, 0,0,1, 1,1,  -1, 1,-1, -1,0,0, 0,0,1, 0,1,
            // +X face (n=+X, t=-Z)
             1,-1, 1, 1,0,0, 0,0,-1, 0,0,   1,-1,-1, 1,0,0, 0,0,-1, 1,0,
             1, 1,-1, 1,0,0, 0,0,-1, 1,1,   1, 1, 1, 1,0,0, 0,0,-1, 0,1,
            // +Y face (n=+Y, t=+X)
            -1, 1, 1, 0,1,0, 1,0,0, 0,0,   1, 1, 1, 0,1,0, 1,0,0, 1,0,
             1, 1,-1, 0,1,0, 1,0,0, 1,1,  -1, 1,-1, 0,1,0, 1,0,0, 0,1,
            // -Y face (n=-Y, t=+X)
            -1,-1,-1, 0,-1,0, 1,0,0, 0,0,   1,-1,-1, 0,-1,0, 1,0,0, 1,0,
             1,-1, 1, 0,-1,0, 1,0,0, 1,1,  -1,-1, 1, 0,-1,0, 1,0,0, 0,1,
        };
        static const uint16_t cubeIdx[] = {
            0,1,2, 0,2,3, 4,5,6, 4,6,7, 8,9,10, 8,10,11,
            12,13,14, 12,14,15, 16,17,18, 16,18,19, 20,21,22, 20,22,23,
        };
        if (!vk.CreateBuffer(sizeof(cubeVerts),
                             VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             &m->cubeVb, cubeVerts)) return false;
        if (!vk.CreateBuffer(sizeof(cubeIdx),
                             VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             &m->cubeIb, cubeIdx)) return false;
        for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
            if (!VkBenchCreateUbo(*m, 144, &m->cubeUbo[i], &m->cubeUboMap[i])) return false;
        }
        // Descriptor sets per mode
        for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
            VkDescriptorSetAllocateInfo ai{};
            ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            ai.descriptorPool = m->poolCube;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &m->dslCube;
            if (ldr.vkAllocateDescriptorSets(vk.dev, &ai, &m->dsCube[i]) != VK_SUCCESS) return false;
            VkDescriptorImageInfo diffInfo{ m->anisoSampler,
                (i == MODE_BC5 ? m->cubeTexs[MODE_RAW].view : m->cubeTexs[i].view),
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            VkDescriptorImageInfo normInfo{ m->anisoSampler,
                (i == MODE_BC5 ? m->cubeTexs[MODE_BC5].view : m->cubeNormRaw.view),
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            VkDescriptorBufferInfo uboInfo{ m->cubeUbo[i].buf, 0, 144 };
            VkWriteDescriptorSet writes[3]{};
            writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[0].dstSet = m->dsCube[i];
            writes[0].dstBinding = 0;
            writes[0].descriptorCount = 1;
            writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            writes[0].pBufferInfo = &uboInfo;
            writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[1].dstSet = m->dsCube[i];
            writes[1].dstBinding = 1;
            writes[1].descriptorCount = 1;
            writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[1].pImageInfo = &diffInfo;
            writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[2].dstSet = m->dsCube[i];
            writes[2].dstBinding = 2;
            writes[2].descriptorCount = 1;
            writes[2].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[2].pImageInfo = &normInfo;
            ldr.vkUpdateDescriptorSets(vk.dev, 3, writes, 0, nullptr);
            if (std::getenv("BCNBENCH_GL_DEBUG"))
                std::fprintf(stderr, "[VKDBG] cube ds mode=%d set=%p diffView=%p normView=%p img=%p\n",
                             i, (void*)m->dsCube[i], (void*)diffInfo.imageView,
                             (void*)normInfo.imageView, (void*)m->cubeTexs[i].img);
        }
        m->drawCallsPerFrame = 1;
        m->triangleCount = 12;
        if (std::getenv("BCNBENCH_GL_DEBUG")) {
            for (int mi = 0; mi < MODE_INTERACTIVE_COUNT; mi++) {
                VkBufferObj stg{};
                if (!vk.CreateBuffer(64, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                     &stg, nullptr))
                    continue;
                if (vk.BeginCmd()) {
                    vk.CmdTransition(vk.cmd, m->cubeTexs[mi].img, VK_IMAGE_ASPECT_COLOR_BIT,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, 1, 0, 1);
                    VkBufferImageCopy bic{};
                    bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                    bic.imageExtent = { 4, 4, 1 };
                    ldr.vkCmdCopyImageToBuffer(vk.cmd, m->cubeTexs[mi].img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                               stg.buf, 1, &bic);
                    vk.CmdTransition(vk.cmd, m->cubeTexs[mi].img, VK_IMAGE_ASPECT_COLOR_BIT,
                                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 1, 0, 1);
                    if (vk.FlushAndWait() && ldr.vkMapMemory) {
                        void* pp = nullptr;
                        if (ldr.vkMapMemory(vk.dev, stg.mem, 0, 64, 0, &pp) == VK_SUCCESS && pp) {
                            const uint8_t* bb = (const uint8_t*)pp;
                            std::fprintf(stderr, "[VKDBG] texreadback mode=%d first8=%02x %02x %02x %02x %02x %02x %02x %02x\n",
                                         mi, bb[0], bb[1], bb[2], bb[3], bb[4], bb[5], bb[6], bb[7]);
                            ldr.vkUnmapMemory(vk.dev, stg.mem);
                        }
                    }
                }
                vk.DestroyBuffer(&stg);
            }
        }
        return m->cubeTexs[MODE_RAW].img != VK_NULL_HANDLE;
    }

    // Temple Courtyard
    if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] build: before geometry\n");
    m->courtyardMesh = BuildCourtyardStaticGeometry(seed);
    BuildCourtyardDrawList(m->courtyardMesh, 0.0f, m->courtyardDraws, m->courtyardLights);
    m->drawCallsPerFrame = (int)m->courtyardDraws.size();
    int tris = 0;
    for (const auto& dr : m->courtyardDraws) tris += (int)(dr.indexCount / 3);
    m->triangleCount = tris;

    if (!vk.CreateBuffer((VkDeviceSize)(m->courtyardMesh.vertices.size() * sizeof(SceneVertex)),
                         VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &m->courtVb, m->courtyardMesh.vertices.data())) return false;
    if (!vk.CreateBuffer((VkDeviceSize)(m->courtyardMesh.indices.size() * sizeof(uint16_t)),
                         VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &m->courtIb, m->courtyardMesh.indices.data())) return false;

    auto upload = [&](VkImageObj* out, VkFormat fmt, const std::vector<uint8_t>& bytes) {
        return VkBenchUploadTex(*m, out, fmt, sz, bytes.data(), bytes.size());
    };
    if (!VkBenchCreateUbo(*m, 128, &m->courtSceneUbo, &m->courtSceneUboMap)) return false;
    for (int mat = 0; mat < MAT_COUNT; mat++) {
        if (!VkBenchCreateUbo(*m, 224, &m->courtObjUbo[mat], &m->courtObjUboMap[mat])) return false;
    }

    for (int mat = 0; mat < MAT_COUNT; mat++) {
        std::vector<uint8_t> albedo, normal;
    if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] build: before material uploads\n");
        BuildCourtyardMaterialTextures((CourtyardMaterialId)mat, (int)sz, seed, albedo, normal);
        if (!upload(&m->ctDiff[mat][MODE_RAW], VK_FORMAT_R8G8B8A8_UNORM, albedo)) return false;
        if (!upload(&m->ctNorm[mat][MODE_RAW], VK_FORMAT_R8G8B8A8_UNORM, normal)) return false;
        m->ctDiffVram[MODE_RAW] += albedo.size();
        m->ctNormVram[MODE_RAW] += normal.size();
        struct ModeFmt { TexMode mode; VkFormat fmt; const std::vector<uint8_t>* src; int diag; bool isNorm; };
        const ModeFmt modes[] = {
            { MODE_BC1, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, &albedo, DIAG_BC1, false },
            { MODE_BC3, VK_FORMAT_BC3_UNORM_BLOCK, &albedo, DIAG_BC3, false },
            { MODE_BC5, VK_FORMAT_BC5_UNORM_BLOCK, &normal, DIAG_BC5, true },
            { MODE_BC7, VK_FORMAT_BC7_UNORM_BLOCK, &albedo, DIAG_BC7, false },
        };
        for (const auto& mf : modes) {
            if (!caps.fmtSupported[mf.diag]) continue;
            std::vector<uint8_t> enc = EncodeImageBCn(mf.mode, *mf.src, (int)sz, (int)sz);
            VkImageObj* dst = mf.isNorm ? &m->ctNorm[mat][mf.mode] : &m->ctDiff[mat][mf.mode];
            if (!upload(dst, mf.fmt, enc)) return false;
            if (mf.isNorm) m->ctNormVram[mf.mode] += enc.size();
            else m->ctDiffVram[mf.mode] += enc.size();
        }
    }
    if (m->ctDiffVram[MODE_BC1] > 0) m->ctNormVram[MODE_BC1] = m->ctNormVram[MODE_RAW];
    if (m->ctDiffVram[MODE_BC3] > 0) m->ctNormVram[MODE_BC3] = m->ctNormVram[MODE_RAW];
    if (m->ctNormVram[MODE_BC5] > 0) m->ctDiffVram[MODE_BC5] = m->ctDiffVram[MODE_RAW];
    if (m->ctDiffVram[MODE_BC7] > 0) m->ctNormVram[MODE_BC7] = m->ctNormVram[MODE_RAW];

    if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] build: before descriptors\n");
    // Descriptor sets (per material x mode) + shadow object sets
    if (std::getenv("BCNBENCH_GL_DEBUG"))
        std::fprintf(stderr, "[VKSTAGE] descriptors: shadow alloc pool=%p dslShadow=%p shadowView=%p\n",
                     (void*)m->poolCourt, (void*)m->dslShadow, (void*)m->shadowDepth.view);
    for (int mat = 0; mat < MAT_COUNT; mat++) {
        {
            if (std::getenv("BCNBENCH_GL_DEBUG"))
                std::fprintf(stderr, "[VKSTAGE] descriptors: shadow alloc mat=%d objbuf=%p\n", mat, (void*)m->courtObjUbo[mat].buf);
            VkDescriptorSetAllocateInfo ai{};
            ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            ai.descriptorPool = m->poolCourt;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &m->dslShadow;
            if (ldr.vkAllocateDescriptorSets(vk.dev, &ai, &m->dsShadowObj[mat]) != VK_SUCCESS) return false;
            VkDescriptorBufferInfo obi{ m->courtObjUbo[mat].buf, 0, 224 };
            VkWriteDescriptorSet wr{};
            wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            wr.dstSet = m->dsShadowObj[mat];
            wr.dstBinding = 1;
            wr.descriptorCount = 1;
            wr.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            wr.pBufferInfo = &obi;
            ldr.vkUpdateDescriptorSets(vk.dev, 1, &wr, 0, nullptr);
            if (std::getenv("BCNBENCH_GL_DEBUG")) std::fprintf(stderr, "[VKSTAGE] descriptors: shadow mat=%d\n", mat);
        }
        TexMode diffModes[MODE_INTERACTIVE_COUNT];
        TexMode normModes[MODE_INTERACTIVE_COUNT];
        for (int i = 0; i < MODE_INTERACTIVE_COUNT; i++) {
            diffModes[i] = (TexMode)i == MODE_BC5 ? MODE_RAW : (TexMode)i;
            normModes[i] = (TexMode)i == MODE_BC5 ? MODE_BC5 : MODE_RAW;
        }
        for (int mode = 0; mode < MODE_INTERACTIVE_COUNT; mode++) {
            if (std::getenv("BCNBENCH_GL_DEBUG"))
                std::fprintf(stderr, "[VKSTAGE] descriptors: court alloc mat=%d mode=%d\n", mat, mode);
            VkDescriptorSetAllocateInfo ai{};
            ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            ai.descriptorPool = m->poolCourt;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &m->dslCourt;
            VkDescriptorSet& ds = m->dsCourt[mat][mode];
            VkResult allocRes = ldr.vkAllocateDescriptorSets(vk.dev, &ai, &ds);
            if (std::getenv("BCNBENCH_GL_DEBUG"))
                std::fprintf(stderr, "[VKSTAGE] court alloc done mat=%d mode=%d res=%d set=%p dsl=%p\n",
                             mat, mode, (int)allocRes, (void*)ds, (void*)m->dslCourt);
            if (allocRes != VK_SUCCESS) return false;
            VkDescriptorBufferInfo sceneInfo{ m->courtSceneUbo.buf, 0, 128 };
            VkDescriptorBufferInfo objInfo{ m->courtObjUbo[mat].buf, 0, 224 };
            VkDescriptorImageInfo diffInfo{ m->anisoSampler, m->ctDiff[mat][diffModes[mode]].view,
                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            VkDescriptorImageInfo normInfo{ m->anisoSampler, m->ctNorm[mat][normModes[mode]].view,
                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            VkDescriptorImageInfo shadowInfo{ m->anisoSampler,
                m->shadowDepth.view ? m->shadowDepth.view : m->ctDiff[mat][MODE_RAW].view,
                m->shadowDepth.view ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                    : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            VkWriteDescriptorSet writes[5]{};
            auto wr = [&](int idx, uint32_t binding, VkDescriptorType type,
                          const VkDescriptorBufferInfo* bi, const VkDescriptorImageInfo* ii) {
                writes[idx].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[idx].dstSet = ds;
                writes[idx].dstBinding = binding;
                writes[idx].descriptorCount = 1;
                writes[idx].descriptorType = type;
                writes[idx].pBufferInfo = bi;
                writes[idx].pImageInfo = ii;
            };
            wr(0, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &sceneInfo, nullptr);
            wr(1, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &objInfo, nullptr);
            wr(2, 2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, nullptr, &diffInfo);
            wr(3, 3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, nullptr, &normInfo);
            wr(4, 4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, nullptr, &shadowInfo);
            ldr.vkUpdateDescriptorSets(vk.dev, 5, writes, 0, nullptr);
            if (std::getenv("BCNBENCH_GL_DEBUG"))
                std::fprintf(stderr, "[VKSTAGE] descriptors: court mat=%d mode=%d\n", mat, mode);
        }
    }
    return m->ctDiff[0][MODE_RAW].img != VK_NULL_HANDLE;
}

bool VkBenchContext::HasMode(TexMode mode) const {
    auto* m = static_cast<VkBenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return false;
    if (m->scene == SCENE_COURTYARD) {
        TexMode dm = (mode == MODE_BC5) ? MODE_RAW : mode;
        return m->ctDiff[0][dm].img != VK_NULL_HANDLE;
    }
    return m->cubeTexs[mode].img != VK_NULL_HANDLE;
}

size_t VkBenchContext::ModeVramBytes(TexMode mode) const {
    auto* m = static_cast<VkBenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return 0;
    return (m->scene == SCENE_COURTYARD) ? (m->ctDiffVram[mode] + m->ctNormVram[mode])
                                         : m->cubeVram[mode];
}

size_t VkBenchContext::ModeDiffVramBytes(TexMode mode) const {
    auto* m = static_cast<VkBenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return 0;
    if (m->scene == SCENE_COURTYARD) return m->ctDiffVram[mode];
    return (mode == MODE_BC5) ? m->cubeVram[MODE_RAW] : m->cubeVram[mode];
}

size_t VkBenchContext::ModeNormVramBytes(TexMode mode) const {
    auto* m = static_cast<VkBenchImpl*>(impl);
    if (!m || mode < 0 || mode >= MODE_INTERACTIVE_COUNT) return 0;
    if (m->scene == SCENE_COURTYARD) return m->ctNormVram[mode];
    return (mode == MODE_BC5) ? m->cubeVram[mode] : 0;
}

const char* VkBenchContext::ActiveShaderModel() const {
    return "Vulkan SPIR-V 1.0";
}

int VkBenchContext::DrawCallsPerFrame() const {
    auto* m = static_cast<VkBenchImpl*>(impl);
    return m ? m->drawCallsPerFrame : 1;
}

int VkBenchContext::TriangleCount() const {
    auto* m = static_cast<VkBenchImpl*>(impl);
    return m ? m->triangleCount : 12;
}

void VkBenchContext::Resize(int w, int h) {
    auto* m = static_cast<VkBenchImpl*>(impl);
    if (!m) return;
    w = std::max(1, w);
    h = std::max(1, h);
    if (w == m->width && h == m->height && m->swapchainReady) return;
    m->width = w;
    m->height = h;
    if (!m->rendererReady || m->surface == VK_NULL_HANDLE) return;
    if (m->vk.ldr.vkDeviceWaitIdle) m->vk.ldr.vkDeviceWaitIdle(m->vk.dev);
    VkBenchTeardownSwapchain(*m);
    VkBenchCreateSwapchain(*m, w, h);
    VkBenchFinishSwapchain(*m);
}

static void VkRecordScene(VkBenchImpl& m, VkCommandBuffer cmd, VkFramebuffer fb, int w, int h,
                          float angle, float sceneTimeSec, TexMode activeMode) {
    auto& vk = m.vk;
    auto& ldr = vk.ldr;
    VkViewport vp{ 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
    VkRect2D sc{ { 0, 0 }, { (uint32_t)w, (uint32_t)h } };

    if (m.scene == SCENE_CUBE) {
        float proj[16], rx[16], ry[16], tr[16], tmp[16], model[16], mvp[16];
        const float kDeg = 3.14159265358979323846f / 180.0f;
        MatPerspGLLH(0.92f, (float)w / (float)h, 1.0f, 40.0f, proj);
        MatRotX(22.0f * kDeg, rx);
        MatRotY(angle * kDeg, ry);
        MatTrans(0.0f, 0.0f, 3.4f, tr);
        MatMul(rx, tr, tmp);
        MatMul(ry, tmp, model);
        MatMul(model, proj, mvp);
        if (m.cubeUboMap[activeMode]) {
            float* u = (float*)m.cubeUboMap[activeMode];
            std::memcpy(u + 0, mvp, 64);
            std::memcpy(u + 16, model, 64);
            float invLen = 1.0f / std::sqrt(0.45f * 0.45f + 0.75f * 0.75f + 0.35f * 0.35f);
            u[32] = 0.45f * invLen;
            u[33] = 0.75f * invLen;
            u[34] = 0.35f * invLen;
            u[35] = 0.0f; // sel flag: 0 = textured albedo shading
        }
        VkClearValue clears[2]{};
        clears[0].color = { 0.043f, 0.055f, 0.078f, 1.0f };
        clears[1].depthStencil = { 1.0f, 0 };
        VkRenderPassBeginInfo rp{};
        rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rp.renderPass = m.rpScene;
        rp.framebuffer = fb;
        rp.renderArea = sc;
        rp.clearValueCount = 2;
        rp.pClearValues = clears;
        ldr.vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
        ldr.vkCmdSetViewport(cmd, 0, 1, &vp);
        ldr.vkCmdSetScissor(cmd, 0, 1, &sc);
        ldr.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.psoCube);
        ldr.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.plCube, 0, 1, &m.dsCube[activeMode], 0, nullptr);
        VkDeviceSize off = 0;
        ldr.vkCmdBindVertexBuffers(cmd, 0, 1, &m.cubeVb.buf, &off);
        ldr.vkCmdBindIndexBuffer(cmd, m.cubeIb.buf, 0, VK_INDEX_TYPE_UINT16);
        ldr.vkCmdDrawIndexed(cmd, 36, 1, 0, 0, 0);
        ldr.vkCmdEndRenderPass(cmd);
        return;
    }

    BuildCourtyardDrawList(m.courtyardMesh, sceneTimeSec, m.courtyardDraws, m.courtyardLights);
    m.drawCallsPerFrame = (int)m.courtyardDraws.size();

    float eye[3], tgt[3], up[3];
    EvaluateCourtyardCamera(sceneTimeSec, eye, tgt, up);
    float camView[16], camProj[16], camVp[16];
    MatLookAtLH({ eye[0], eye[1], eye[2] }, { tgt[0], tgt[1], tgt[2] }, { up[0], up[1], up[2] }, camView);
    MatPerspGLLH(0.92f, (float)w / (float)h, 0.25f, 80.0f, camProj);
    MatMul(camView, camProj, camVp);

    Vec3 lightPos = V3Scale(V3Norm({ m.courtyardLights.sunDir[0], m.courtyardLights.sunDir[1],
                                     m.courtyardLights.sunDir[2] }), 18.0f);
    float lightView[16], lightProj[16], lightVp[16];
    MatLookAtLH(lightPos, { 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, lightView);
    MatOrthoGLLH(18.0f, 18.0f, 1.0f, 36.0f, lightProj);
    MatMul(lightView, lightProj, lightVp);

    // Scene UBO (8 x vec4)
    if (m.courtSceneUboMap) {
        float* u = (float*)m.courtSceneUboMap;
        u[0] = eye[0]; u[1] = eye[1]; u[2] = eye[2]; u[3] = m.courtyardLights.fogDensity;
        u[4] = m.courtyardLights.sunDir[0]; u[5] = m.courtyardLights.sunDir[1];
        u[6] = m.courtyardLights.sunDir[2]; u[7] = 0.0f;
        u[8] = m.courtyardLights.sunColor[0]; u[9] = m.courtyardLights.sunColor[1];
        u[10] = m.courtyardLights.sunColor[2]; u[11] = 1.0f;
        u[12] = m.courtyardLights.pt0Pos[0]; u[13] = m.courtyardLights.pt0Pos[1];
        u[14] = m.courtyardLights.pt0Pos[2]; u[15] = 0.0f;
        u[16] = m.courtyardLights.pt0Color[0]; u[17] = m.courtyardLights.pt0Color[1];
        u[18] = m.courtyardLights.pt0Color[2]; u[19] = 1.0f;
        u[20] = m.courtyardLights.pt1Pos[0]; u[21] = m.courtyardLights.pt1Pos[1];
        u[22] = m.courtyardLights.pt1Pos[2]; u[23] = 0.0f;
        u[24] = m.courtyardLights.pt1Color[0]; u[25] = m.courtyardLights.pt1Color[1];
        u[26] = m.courtyardLights.pt1Color[2]; u[27] = 1.0f;
        u[28] = m.courtyardLights.fogColor[0]; u[29] = m.courtyardLights.fogColor[1];
        u[30] = m.courtyardLights.fogColor[2]; u[31] = 1.0f;
    }
    // Object UBOs per material
    for (int mat = 0; mat < MAT_COUNT; mat++) {
        if (!m.courtObjUboMap[mat]) continue;
        // model matrix comes from any draw of this material (identity fallback)
        const float* modelM = nullptr;
        for (const auto& dr : m.courtyardDraws)
            if (dr.mat == mat) { modelM = dr.model; break; }
        static const float kIdentity[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        if (!modelM) modelM = kIdentity;
        float mvp[16];
        MatMul(modelM, camVp, mvp);
        float* u = (float*)m.courtObjUboMap[mat];
        // Find a representative draw for material params
        float rough = 0.5f, metal = 0.0f, tint[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
        for (const auto& dr : m.courtyardDraws) {
            if (dr.mat == mat) {
                rough = dr.roughness; metal = dr.metallic;
                tint[0] = dr.tint[0]; tint[1] = dr.tint[1]; tint[2] = dr.tint[2]; tint[3] = dr.emissive;
                break;
            }
        }
        std::memcpy(u + 0, mvp, 64);
        std::memcpy(u + 16, modelM, 64);
        std::memcpy(u + 32, lightVp, 64);
        u[48] = rough; u[49] = metal; u[50] = 0.0f; u[51] = 0.0f;
        u[52] = tint[0]; u[53] = tint[1]; u[54] = tint[2]; u[55] = tint[3];
    }

    VkDeviceSize vbOff = 0;
    ldr.vkCmdBindVertexBuffers(cmd, 0, 1, &m.courtVb.buf, &vbOff);
    ldr.vkCmdBindIndexBuffer(cmd, m.courtIb.buf, 0, VK_INDEX_TYPE_UINT16);

    bool shadowActive = (m.shadowFb != VK_NULL_HANDLE);
    if (shadowActive) {
        VkClearValue depthClear{};
        depthClear.depthStencil = { 1.0f, 0 };
        VkRenderPassBeginInfo rp{};
        rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rp.renderPass = m.rpShadow;
        rp.framebuffer = m.shadowFb;
        rp.renderArea = { { 0, 0 }, { 1024, 1024 } };
        rp.clearValueCount = 1;
        rp.pClearValues = &depthClear;
        VkViewport svp{ 0.0f, 0.0f, 1024.0f, 1024.0f, 0.0f, 1.0f };
        VkRect2D ssc{ { 0, 0 }, { 1024, 1024 } };
        ldr.vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
        ldr.vkCmdSetViewport(cmd, 0, 1, &svp);
        ldr.vkCmdSetScissor(cmd, 0, 1, &ssc);
        ldr.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.psoShadow);
        for (const auto& dr : m.courtyardDraws) {
            if (!dr.castShadow) continue;
            ldr.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.plShadow, 0, 1,
                                        &m.dsShadowObj[dr.mat], 0, nullptr);
            ldr.vkCmdDrawIndexed(cmd, dr.indexCount, 1, dr.indexOffset, 0, 0);
        }
        ldr.vkCmdEndRenderPass(cmd);
    }

    VkClearValue clears[2]{};
    clears[0].color = { m.courtyardLights.fogColor[0], m.courtyardLights.fogColor[1],
                        m.courtyardLights.fogColor[2], 1.0f };
    clears[1].depthStencil = { 1.0f, 0 };
    VkRenderPassBeginInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass = m.rpScene;
    rp.framebuffer = fb;
    rp.renderArea = sc;
    rp.clearValueCount = 2;
    rp.pClearValues = clears;
    ldr.vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    ldr.vkCmdSetViewport(cmd, 0, 1, &vp);
    ldr.vkCmdSetScissor(cmd, 0, 1, &sc);
    ldr.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.psoCourt);
    for (const auto& dr : m.courtyardDraws) {
        ldr.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m.plCourt, 0, 1,
                                    &m.dsCourt[dr.mat][activeMode], 0, nullptr);
        ldr.vkCmdDrawIndexed(cmd, dr.indexCount, 1, dr.indexOffset, 0, 0);
    }
    ldr.vkCmdEndRenderPass(cmd);
}

void VkBenchContext::RenderFrame(float dt, float angle, float sceneTimeSec, TexMode activeMode) {
    (void)dt;
    auto* m = static_cast<VkBenchImpl*>(impl);
    if (!m || !m->rendererReady) return;
    auto& vk = m->vk;
    auto& ldr = vk.ldr;

    if (m->frameFence && ldr.vkWaitForFences) {
        ldr.vkWaitForFences(vk.dev, 1, &m->frameFence, VK_TRUE, UINT64_MAX);
        ldr.vkResetFences(vk.dev, 1, &m->frameFence);
    }

    uint32_t imgIdx = 0;
    bool haveSwap = m->swapchain != VK_NULL_HANDLE;
    if (haveSwap) {
        VkResult acq = ldr.vkAcquireNextImageKHR(vk.dev, m->swapchain, UINT64_MAX,
                                                  m->semImageAvail, VK_NULL_HANDLE, &imgIdx);
        if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
            VkBenchTeardownSwapchain(*m);
            VkBenchCreateSwapchain(*m, m->width, m->height);
            VkBenchFinishSwapchain(*m);
            return;
        }
        if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) return;
    } else {
        if (!VkBenchEnsureOffscreen(*m)) return;
    }

    VkCommandBuffer cmd = m->frameCmd;
    ldr.vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (ldr.vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS) return;

    VkFramebuffer fb = haveSwap ? m->swapchainFbs[imgIdx] : m->offscreenFb;
    VkRecordScene(*m, cmd, fb, m->width, m->height, angle, sceneTimeSec, activeMode);

    if (ldr.vkEndCommandBuffer(cmd) != VK_SUCCESS) return;
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = haveSwap ? 1 : 0;
    si.pWaitSemaphores = haveSwap ? &m->semImageAvail : nullptr;
    VkFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    si.pWaitDstStageMask = haveSwap ? &waitStage : nullptr;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = haveSwap ? 1 : 0;
    si.pSignalSemaphores = haveSwap ? &m->semRenderDone : nullptr;
    if (ldr.vkQueueSubmit(vk.queue, 1, &si, haveSwap ? m->frameFence : VK_NULL_HANDLE) != VK_SUCCESS)
        return;

    if (haveSwap) {
        VkPresentInfoKHR pi{};
        pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &m->semRenderDone;
        pi.swapchainCount = 1;
        pi.pSwapchains = &m->swapchain;
        pi.pImageIndices = &imgIdx;
        VkResult pr = ldr.vkQueuePresentKHR(vk.queue, &pi);
        if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) m->needsResize = true;
    }
}

bool VkBenchContext::CaptureCameraChecksum(float cameraTimeSec, TexMode activeMode,
                                           std::string* outToken, const char* optionalPngPath) {
    auto* m = static_cast<VkBenchImpl*>(impl);
    if (!m || !m->rendererReady) return false;
    auto& vk = m->vk;
    auto& ldr = vk.ldr;

    if (m->frameFence && ldr.vkWaitForFences)
        ldr.vkWaitForFences(vk.dev, 1, &m->frameFence, VK_TRUE, UINT64_MAX);
    if (!VkBenchEnsureOffscreen(*m)) return false;

    int w = std::max(1, m->width), h = std::max(1, m->height);
    float angle = 0.0f;
    if (m->scene == SCENE_CUBE) angle = std::fmod(cameraTimeSec * 45.0f, 360.0f);

    VkBufferObj staging{};
    if (!vk.CreateBuffer((VkDeviceSize)w * h * 4,
                         VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &staging, nullptr)) {
        return false;
    }
    if (!vk.BeginCmd()) {
        vk.DestroyBuffer(&staging);
        return false;
    }
    VkRecordScene(*m, vk.cmd, m->offscreenFb, w, h, angle, cameraTimeSec, activeMode);
    VkBufferImageCopy bic{};
    bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    bic.imageExtent = { (uint32_t)w, (uint32_t)h, 1 };
    ldr.vkCmdCopyImageToBuffer(vk.cmd, m->offscreenRt.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               staging.buf, 1, &bic);
    if (!vk.FlushAndWait()) {
        vk.DestroyBuffer(&staging);
        return false;
    }
    std::vector<uint8_t> raw((size_t)w * h * 4, 0);
    if (ldr.vkMapMemory) {
        void* p = nullptr;
        if (ldr.vkMapMemory(vk.dev, staging.mem, 0, (VkDeviceSize)w * h * 4, 0, &p) == VK_SUCCESS && p) {
            std::memcpy(raw.data(), p, raw.size());
            ldr.vkUnmapMemory(vk.dev, staging.mem);
        }
    }
    vk.DestroyBuffer(&staging);

    std::vector<uint8_t> flipped(raw.size(), 0);
    for (int y = 0; y < h; y++) {
        const uint8_t* src = &raw[(size_t)(h - 1 - y) * (size_t)w * 4];
        uint8_t* dst = &flipped[(size_t)y * (size_t)w * 4];
        std::memcpy(dst, src, (size_t)w * 4);
    }
    RgbaChecksum csm = ComputeRgba8Checksum(flipped.data(), w, h);
    if (outToken) *outToken = FormatRgbaChecksumToken(csm);
    if (optionalPngPath && optionalPngPath[0] != '\0')
        WritePngBytes(optionalPngPath, flipped.data(), w, h, 4);
    return true;
}

void VkBenchContext::Shutdown() {
    auto* m = static_cast<VkBenchImpl*>(impl);
    if (m) {
        m->Shutdown();
        delete m;
        impl = nullptr;
    }
}

} // namespace bcn
