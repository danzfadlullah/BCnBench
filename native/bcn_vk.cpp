// bcn_vk.cpp - Vulkan Probe, Compute-Cull + Indirect Suite & Live Viewport
// Uses vendored bcn_vulkan_abi.h (no Vulkan SDK required) and embedded SPIR-V 1.0 shaders.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include "bcn_bc6h.hpp"
#include "bcn_bench_verify.hpp"
#include "bcn_core.hpp"
#include "bcn_diag.hpp"
#include "bcn_dxvk_env.hpp"
#include "bcn_game_worlds.hpp"
#include "bcn_options.hpp"
#include "bcn_png.hpp"
#include "bcn_result.hpp"
#include "bcn_unified_report.hpp"
#include "bcn_verify.hpp"
#include "bcn_vk.hpp"
#include "bcn_vk_spirv.hpp"
#include "bcn_vulkan_abi.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace bcn {
using namespace vk_spv;

// =========================================================================
// Dynamic Vulkan Loader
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
    PFN_vkCreateComputePipelines vkCreateComputePipelines = nullptr;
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
    PFN_vkCmdBeginRenderingKHR vkCmdBeginRenderingKHR = nullptr;
    PFN_vkCmdEndRenderingKHR vkCmdEndRenderingKHR = nullptr;
    PFN_vkCmdBindPipeline vkCmdBindPipeline = nullptr;
    PFN_vkCmdSetViewport vkCmdSetViewport = nullptr;
    PFN_vkCmdSetScissor vkCmdSetScissor = nullptr;
    PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets = nullptr;
    PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers = nullptr;
    PFN_vkCmdBindIndexBuffer vkCmdBindIndexBuffer = nullptr;
    PFN_vkCmdPushConstants vkCmdPushConstants = nullptr;
    PFN_vkCmdDispatch vkCmdDispatch = nullptr;
    PFN_vkCmdDrawIndexedIndirect vkCmdDrawIndexedIndirect = nullptr;
    PFN_vkCmdCopyBufferToImage vkCmdCopyBufferToImage = nullptr;
    PFN_vkCmdCopyImageToBuffer vkCmdCopyImageToBuffer = nullptr;
    PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier = nullptr;
    PFN_vkCreateFence vkCreateFence = nullptr;
    PFN_vkDestroyFence vkDestroyFence = nullptr;
    PFN_vkResetFences vkResetFences = nullptr;
    PFN_vkWaitForFences vkWaitForFences = nullptr;
    PFN_vkCreateSemaphore vkCreateSemaphore = nullptr;
    PFN_vkDestroySemaphore vkDestroySemaphore = nullptr;
    PFN_vkWaitSemaphores vkWaitSemaphores = nullptr;
    PFN_vkSignalSemaphore vkSignalSemaphore = nullptr;
    PFN_vkGetSemaphoreCounterValue vkGetSemaphoreCounterValue = nullptr;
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
            return reinterpret_cast<Fn>(vkGetDeviceProcAddr(dev, name));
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
        vkCreateComputePipelines = (PFN_vkCreateComputePipelines)get("vkCreateComputePipelines");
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
        vkCmdBeginRenderingKHR = (PFN_vkCmdBeginRenderingKHR)get("vkCmdBeginRendering");
        if (!vkCmdBeginRenderingKHR) vkCmdBeginRenderingKHR = (PFN_vkCmdBeginRenderingKHR)get("vkCmdBeginRenderingKHR");
        vkCmdEndRenderingKHR = (PFN_vkCmdEndRenderingKHR)get("vkCmdEndRendering");
        if (!vkCmdEndRenderingKHR) vkCmdEndRenderingKHR = (PFN_vkCmdEndRenderingKHR)get("vkCmdEndRenderingKHR");
        vkCmdBindPipeline = (PFN_vkCmdBindPipeline)get("vkCmdBindPipeline");
        vkCmdSetViewport = (PFN_vkCmdSetViewport)get("vkCmdSetViewport");
        vkCmdSetScissor = (PFN_vkCmdSetScissor)get("vkCmdSetScissor");
        vkCmdBindDescriptorSets = (PFN_vkCmdBindDescriptorSets)get("vkCmdBindDescriptorSets");
        vkCmdBindVertexBuffers = (PFN_vkCmdBindVertexBuffers)get("vkCmdBindVertexBuffers");
        vkCmdBindIndexBuffer = (PFN_vkCmdBindIndexBuffer)get("vkCmdBindIndexBuffer");
        vkCmdPushConstants = (PFN_vkCmdPushConstants)get("vkCmdPushConstants");
        vkCmdDispatch = (PFN_vkCmdDispatch)get("vkCmdDispatch");
        vkCmdDrawIndexedIndirect = (PFN_vkCmdDrawIndexedIndirect)get("vkCmdDrawIndexedIndirect");
        vkCmdCopyBufferToImage = (PFN_vkCmdCopyBufferToImage)get("vkCmdCopyBufferToImage");
        vkCmdCopyImageToBuffer = (PFN_vkCmdCopyImageToBuffer)get("vkCmdCopyImageToBuffer");
        vkCmdPipelineBarrier = (PFN_vkCmdPipelineBarrier)get("vkCmdPipelineBarrier");
        vkCreateFence = (PFN_vkCreateFence)get("vkCreateFence");
        vkDestroyFence = (PFN_vkDestroyFence)get("vkDestroyFence");
        vkResetFences = (PFN_vkResetFences)get("vkResetFences");
        vkWaitForFences = (PFN_vkWaitForFences)get("vkWaitForFences");
        vkCreateSemaphore = (PFN_vkCreateSemaphore)get("vkCreateSemaphore");
        vkDestroySemaphore = (PFN_vkDestroySemaphore)get("vkDestroySemaphore");
        vkWaitSemaphores = (PFN_vkWaitSemaphores)get("vkWaitSemaphores");
        if (!vkWaitSemaphores) vkWaitSemaphores = (PFN_vkWaitSemaphores)get("vkWaitSemaphoresKHR");
        vkSignalSemaphore = (PFN_vkSignalSemaphore)get("vkSignalSemaphore");
        if (!vkSignalSemaphore) vkSignalSemaphore = (PFN_vkSignalSemaphore)get("vkSignalSemaphoreKHR");
        vkGetSemaphoreCounterValue = (PFN_vkGetSemaphoreCounterValue)get("vkGetSemaphoreCounterValue");
        if (!vkGetSemaphoreCounterValue) vkGetSemaphoreCounterValue = (PFN_vkGetSemaphoreCounterValue)get("vkGetSemaphoreCounterValueKHR");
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
    uint32_t w = 1, h = 1;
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
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return 400;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 300;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return 200;
        case VK_PHYSICAL_DEVICE_TYPE_OTHER:          return 100;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:            return 10;
        default:                                     return 50;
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
    bool hasTimelineSemaphore = false;
    bool hasDescriptorIndexing = false;
    bool hasDynamicRendering = false;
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
        if (ldr.vkEnumerateInstanceVersion) ldr.vkEnumerateInstanceVersion(&instVer);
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

        instanceApiVersion = (instVer >= VK_API_VERSION_1_3) ? VK_API_VERSION_1_3
                           : (instVer >= VK_API_VERSION_1_2) ? VK_API_VERSION_1_2
                           : (instVer >= VK_API_VERSION_1_1) ? VK_API_VERSION_1_1 : VK_API_VERSION_1_0;
        VkApplicationInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        ai.pApplicationName = "BCnBench";
        ai.applicationVersion = 2;
        ai.pEngineName = "BCnBench_Vk_Sim";
        ai.engineVersion = 7;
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
                const VkFlags wantFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
                if ((qfs[q].queueFlags & wantFlags) != wantFlags) continue;
                if (optSurface != VK_NULL_HANDLE && ldr.vkGetPhysicalDeviceSurfaceSupportKHR) {
                    VkBool32 sup = VK_FALSE;
                    ldr.vkGetPhysicalDeviceSurfaceSupportKHR(pd, q, optSurface, &sup);
                    if (!sup) continue;
                }
                chosenQf = q;
                break;
            }
            if (chosenQf == UINT32_MAX) {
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
            if (errOut) *errOut = "No suitable Vulkan graphics+compute device";
            return false;
        }
        phys = bestPhys;
        queueFamily = bestQf;
        ldr.vkGetPhysicalDeviceProperties(phys, &props);
        ldr.vkGetPhysicalDeviceFeatures(phys, &feats);
        ldr.vkGetPhysicalDeviceMemoryProperties(phys, &memProps);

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

        const bool devSupports12 = (props.apiVersion >= VK_API_VERSION_1_2);
        const bool hasDynExt = VkHasExt(bestExts, "VK_KHR_dynamic_rendering");
        const bool canDynQuery = (props.apiVersion >= VK_API_VERSION_1_3) || hasDynExt;

        VkPhysicalDeviceFeatures2 f2{};
        f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        VkPhysicalDeviceVulkan12Features v12{};
        v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        VkPhysicalDeviceDynamicRenderingFeaturesKHR dynF{};
        dynF.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR;

        if (ldr.vkGetPhysicalDeviceFeatures2) {
            void** tail = &f2.pNext;
            if (devSupports12 && instanceApiVersion >= VK_API_VERSION_1_1) {
                *tail = &v12;
                tail = &v12.pNext;
            }
            if (canDynQuery) {
                *tail = &dynF;
                tail = &dynF.pNext;
            }
            ldr.vkGetPhysicalDeviceFeatures2(phys, &f2);
            hasTimelineSemaphore = (v12.timelineSemaphore == VK_TRUE) || VkHasExt(bestExts, "VK_KHR_timeline_semaphore");
            hasDescriptorIndexing = (v12.descriptorIndexing == VK_TRUE) || VkHasExt(bestExts, "VK_EXT_descriptor_indexing");
            hasDynamicRendering = (dynF.dynamicRendering == VK_TRUE);
        } else {
            hasTimelineSemaphore = VkHasExt(bestExts, "VK_KHR_timeline_semaphore");
            hasDescriptorIndexing = VkHasExt(bestExts, "VK_EXT_descriptor_indexing");
            hasDynamicRendering = false;
        }

        std::vector<const char*> devExts;
        if (needSwapchain) devExts.push_back("VK_KHR_swapchain");
        if (hasDynExt && props.apiVersion < VK_API_VERSION_1_3 && hasDynamicRendering) {
            devExts.push_back("VK_KHR_dynamic_rendering");
            if (VkHasExt(bestExts, "VK_KHR_depth_stencil_resolve")) devExts.push_back("VK_KHR_depth_stencil_resolve");
            if (VkHasExt(bestExts, "VK_KHR_create_renderpass2")) devExts.push_back("VK_KHR_create_renderpass2");
        }

        VkPhysicalDeviceFeatures enableFeats{};
        enableFeats.samplerAnisotropy = feats.samplerAnisotropy;
        enableFeats.multiDrawIndirect = feats.multiDrawIndirect;
        enableFeats.fullDrawIndexUint32 = feats.fullDrawIndexUint32;
        enableFeats.textureCompressionBC = feats.textureCompressionBC;
        enableFeats.vertexPipelineStoresAndAtomics = feats.vertexPipelineStoresAndAtomics;

        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{};
        qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qci.queueFamilyIndex = queueFamily;
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;

        VkPhysicalDeviceVulkan12Features en12{};
        en12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        en12.timelineSemaphore = v12.timelineSemaphore;
        en12.descriptorIndexing = v12.descriptorIndexing;

        VkPhysicalDeviceDynamicRenderingFeaturesKHR enDyn{};
        enDyn.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR;
        enDyn.dynamicRendering = dynF.dynamicRendering;

        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = (uint32_t)devExts.size();
        dci.ppEnabledExtensionNames = devExts.empty() ? nullptr : devExts.data();
        dci.pEnabledFeatures = &enableFeats;

        void** pNextTail = const_cast<void**>(&dci.pNext);
        if (devSupports12 && instanceApiVersion >= VK_API_VERSION_1_1 &&
            (v12.timelineSemaphore || v12.descriptorIndexing)) {
            *pNextTail = &en12;
            pNextTail = &en12.pNext;
        }
        if (hasDynamicRendering) {
            *pNextTail = &enDyn;
            pNextTail = &enDyn.pNext;
        }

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

    bool CreateImage(VkImageType type, VkFormat fmt, uint32_t w, uint32_t h,
                     VkFlags usage, VkImageObj* out) {
        *out = VkImageObj{};
        VkImageCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.imageType = type;
        ici.format = fmt;
        ici.extent = { w, h, 1 };
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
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
        out->fmt = fmt; out->w = w; out->h = h;
        return true;
    }

    VkImageView CreateImageView(VkImage img, VkFormat fmt, VkFlags aspect) {
        VkImageViewCreateInfo iv{};
        iv.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        iv.image = img;
        iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
        iv.format = fmt;
        iv.subresourceRange = { aspect, 0, 1, 0, 1 };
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
                       VkImageLayout oldLayout, VkImageLayout newLayout) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldLayout;
        b.newLayout = newLayout;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img;
        b.subresourceRange = { aspect, 0, 1, 0, 1 };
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
        } else if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
            b.srcAccessMask = 0;
            b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            dstStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        } else if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) {
            b.srcAccessMask = 0;
            b.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            dstStage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        } else if (oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
            b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            srcStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        }
        ldr.vkCmdPipelineBarrier(cb, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    }

    VkShaderModule CreateShader(const uint32_t* words, size_t wordCount) {
        if (!words || wordCount == 0 || !ldr.vkCreateShaderModule) return VK_NULL_HANDLE;
        VkShaderModuleCreateInfo smci{};
        smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        smci.codeSize = wordCount * sizeof(uint32_t);
        smci.pCode = words;
        VkShaderModule mod = VK_NULL_HANDLE;
        if (ldr.vkCreateShaderModule(dev, &smci, nullptr, &mod) != VK_SUCCESS) return VK_NULL_HANDLE;
        return mod;
    }

    bool UploadTex2D(VkFormat fmt, uint32_t w, uint32_t h, const void* bytes, size_t byteLen, VkImageObj* out) {
        if (!bytes || byteLen == 0) return false;
        if (!CreateImage(VK_IMAGE_TYPE_2D, fmt, w, h,
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, out)) {
            return false;
        }
        VkBufferObj stg{};
        if (!CreateBuffer(byteLen, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          &stg, bytes)) {
            DestroyImage(out);
            return false;
        }
        bool ok = false;
        if (BeginCmd()) {
            CmdTransition(cmd, out->img, VK_IMAGE_ASPECT_COLOR_BIT,
                          VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkBufferImageCopy bic{};
            bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            bic.imageExtent = { w, h, 1 };
            ldr.vkCmdCopyBufferToImage(cmd, stg.buf, out->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bic);
            CmdTransition(cmd, out->img, VK_IMAGE_ASPECT_COLOR_BIT,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            ok = FlushAndWait();
        }
        DestroyBuffer(&stg);
        if (!ok) {
            DestroyImage(out);
            return false;
        }
        out->view = CreateImageView(out->img, fmt, VK_IMAGE_ASPECT_COLOR_BIT);
        if (!out->view) {
            DestroyImage(out);
            return false;
        }
        return true;
    }
};

// =========================================================================
// ProbeCapabilitiesVk
// =========================================================================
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
    out->vkSamplerAniso = (vk.feats.samplerAnisotropy == VK_TRUE);
    out->vkTimelineSemaphores = vk.hasTimelineSemaphore;
    out->vkDescriptorIndexing = vk.hasDescriptorIndexing;
    out->vkDynamicRendering = vk.hasDynamicRendering;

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
        char lb[384];
        std::snprintf(lb, sizeof(lb),
                      "Vulkan Tiers: Img2D=%u Aniso=%d Timeline=%d DescIdx=%d DynRender=%d",
                      vk.props.limits.maxImageDimension2D,
                      out->vkSamplerAniso ? 1 : 0,
                      out->vkTimelineSemaphores ? 1 : 0,
                      out->vkDescriptorIndexing ? 1 : 0,
                      out->vkDynamicRendering ? 1 : 0);
        out->vkLimitsText = lb;
    }
    {
        char fb[256];
        std::snprintf(fb, sizeof(fb), "textureCompressionBC=%d, multiDrawIndirect=%d, samplerAnisotropy=%d",
                      vk.feats.textureCompressionBC ? 1 : 0,
                      vk.feats.multiDrawIndirect ? 1 : 0,
                      vk.feats.samplerAnisotropy ? 1 : 0);
        out->vkFeaturesText = fb;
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
    rep += "API Version: " + out->vkApiVersion + "  Driver: " + out->vkDriverName + "\n";
    char vbuf[160];
    std::snprintf(vbuf, sizeof(vbuf),
                  "Vendor/Device: 0x%04X / 0x%04X  VRAM: %llu MB\n"
                  "Tiers: BC=%d Timeline=%d DescIdx=%d DynamicRendering=%d Aniso=%d\n",
                  out->vendorId, out->deviceId, out->vramMB,
                  out->vkTexCompBC ? 1 : 0,
                  out->vkTimelineSemaphores ? 1 : 0,
                  out->vkDescriptorIndexing ? 1 : 0,
                  out->vkDynamicRendering ? 1 : 0,
                  out->vkSamplerAniso ? 1 : 0);
    rep += vbuf;
    out->capsClipboardReport = rep;
    out->available = true;
}

// =========================================================================
// GPU-Driven Vulkan Renderer (Compute Cull + Clustered Forward PBR)
// =========================================================================
struct alignas(16) VkSceneUbo {
    float viewProj[16];
    float camPosFog[4];
    float sunDir[4];
    float sunCol[4];
    float keyLightPos[4];
    float keyLightCol[4];
    float rimLightPos[4];
    float rimLightCol[4];
    float fogColor[4];
    float cullPlane[4];
};
static_assert(sizeof(VkSceneUbo) == 208, "VkSceneUbo must match SPIR-V layout (208 bytes)");

struct alignas(16) VkBatchInfo {
    float model[16];
    float bounds[4];
    float tint[4];
    float param[4];
    uint32_t drawMeta[4]; // x=indexCount, y=firstIndex, z=materialSlot, w=0
};
static_assert(sizeof(VkBatchInfo) == 128, "VkBatchInfo must match SPIR-V std140 layout (128 bytes)");

struct VkRenderer {
    VkCtx vk;
    VkShaderModule csCull = VK_NULL_HANDLE;
    VkShaderModule vsScene = VK_NULL_HANDLE;
    VkShaderModule fsScene = VK_NULL_HANDLE;

    VkDescriptorSetLayout dslScene = VK_NULL_HANDLE;
    VkPipelineLayout plScene = VK_NULL_HANDLE;
    VkPipeline psoCull = VK_NULL_HANDLE;
    VkPipeline psoScene = VK_NULL_HANDLE;
    VkPipeline psoDyn = VK_NULL_HANDLE;
    VkRenderPass rpScene = VK_NULL_HANDLE;
    VkRenderPass rpOffscreen = VK_NULL_HANDLE;

    VkDescriptorPool descPool = VK_NULL_HANDLE;
    VkDescriptorSet dsMode[MODE_COUNT]{};
    VkDescriptorSet dsAllBc = VK_NULL_HANDLE;
    // Per-mode reference sets: CPU decode of the uploaded BC bytes in one slot,
    // RAW in the rest; the reference frame for a BC case.
    VkDescriptorSet dsRefMode[MODE_COUNT]{};

    VkSampler sampler = VK_NULL_HANDLE;
    VkBufferObj vb{}, ib{}, sceneUbo{}, batchBuf{}, indirectBuf{};
    void* sceneUboMap = nullptr;
    void* batchMap = nullptr;

    VkImageObj imgRaw[GMAT_SLOT_COUNT]{};
    VkImageObj imgBc[GMAT_SLOT_COUNT]{};
    VkImageObj imgRef[GMAT_SLOT_COUNT]{};
    bool hasMode[MODE_COUNT]{};

    GameWorldBundle staticWorld;
    int drawCalls = 0, triCount = 0;

    // Live swapchain / offscreen state
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkFormat colorFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    std::vector<VkImage> scImages;
    std::vector<VkImageView> scViews;
    std::vector<VkFramebuffer> scFbs;
    VkImageObj scDepth{};

    VkImageObj offCol{}, offDepth{};
    VkFramebuffer offFb = VK_NULL_HANDLE;
    uint32_t offW = 0, offH = 0;

    VkCommandPool framePool = VK_NULL_HANDLE;
    VkCommandBuffer frameCmd = VK_NULL_HANDLE;
    VkFence frameFence = VK_NULL_HANDLE;
    VkSemaphore semAvail = VK_NULL_HANDLE, semDone = VK_NULL_HANDLE;
    int width = 256, height = 256;
    int presentInterval = 0;
    bool rendererReady = false;

    ~VkRenderer() { Shutdown(); }

    void TeardownSwapchain() {
        auto& ldr = vk.ldr;
        if (!vk.dev) return;
        for (auto fb : scFbs) if (fb && ldr.vkDestroyFramebuffer) ldr.vkDestroyFramebuffer(vk.dev, fb, nullptr);
        scFbs.clear();
        for (auto v : scViews) if (v && ldr.vkDestroyImageView) ldr.vkDestroyImageView(vk.dev, v, nullptr);
        scViews.clear();
        scImages.clear();
        vk.DestroyImage(&scDepth);
        if (swapchain && ldr.vkDestroySwapchainKHR) ldr.vkDestroySwapchainKHR(vk.dev, swapchain, nullptr);
        swapchain = VK_NULL_HANDLE;
    }

    void Shutdown() {
        auto& ldr = vk.ldr;
        if (vk.dev && ldr.vkDeviceWaitIdle) ldr.vkDeviceWaitIdle(vk.dev);
        TeardownSwapchain();
        if (offFb && ldr.vkDestroyFramebuffer) { ldr.vkDestroyFramebuffer(vk.dev, offFb, nullptr); offFb = VK_NULL_HANDLE; }
        vk.DestroyImage(&offDepth);
        vk.DestroyImage(&offCol);
        for (int i = 0; i < GMAT_SLOT_COUNT; i++) {
            vk.DestroyImage(&imgRaw[i]);
            vk.DestroyImage(&imgBc[i]);
            vk.DestroyImage(&imgRef[i]);
        }
        if (sceneUboMap && sceneUbo.mem && ldr.vkUnmapMemory) { ldr.vkUnmapMemory(vk.dev, sceneUbo.mem); sceneUboMap = nullptr; }
        if (batchMap && batchBuf.mem && ldr.vkUnmapMemory) { ldr.vkUnmapMemory(vk.dev, batchBuf.mem); batchMap = nullptr; }
        vk.DestroyBuffer(&indirectBuf);
        vk.DestroyBuffer(&batchBuf);
        vk.DestroyBuffer(&sceneUbo);
        vk.DestroyBuffer(&ib);
        vk.DestroyBuffer(&vb);
        if (sampler && ldr.vkDestroySampler) { ldr.vkDestroySampler(vk.dev, sampler, nullptr); sampler = VK_NULL_HANDLE; }
        if (descPool && ldr.vkDestroyDescriptorPool) { ldr.vkDestroyDescriptorPool(vk.dev, descPool, nullptr); descPool = VK_NULL_HANDLE; }
        if (psoDyn && ldr.vkDestroyPipeline) { ldr.vkDestroyPipeline(vk.dev, psoDyn, nullptr); psoDyn = VK_NULL_HANDLE; }
        if (psoScene && ldr.vkDestroyPipeline) { ldr.vkDestroyPipeline(vk.dev, psoScene, nullptr); psoScene = VK_NULL_HANDLE; }
        if (psoCull && ldr.vkDestroyPipeline) { ldr.vkDestroyPipeline(vk.dev, psoCull, nullptr); psoCull = VK_NULL_HANDLE; }
        if (rpOffscreen && ldr.vkDestroyRenderPass) { ldr.vkDestroyRenderPass(vk.dev, rpOffscreen, nullptr); rpOffscreen = VK_NULL_HANDLE; }
        if (rpScene && ldr.vkDestroyRenderPass) { ldr.vkDestroyRenderPass(vk.dev, rpScene, nullptr); rpScene = VK_NULL_HANDLE; }
        if (plScene && ldr.vkDestroyPipelineLayout) { ldr.vkDestroyPipelineLayout(vk.dev, plScene, nullptr); plScene = VK_NULL_HANDLE; }
        if (dslScene && ldr.vkDestroyDescriptorSetLayout) { ldr.vkDestroyDescriptorSetLayout(vk.dev, dslScene, nullptr); dslScene = VK_NULL_HANDLE; }
        if (fsScene && ldr.vkDestroyShaderModule) { ldr.vkDestroyShaderModule(vk.dev, fsScene, nullptr); fsScene = VK_NULL_HANDLE; }
        if (vsScene && ldr.vkDestroyShaderModule) { ldr.vkDestroyShaderModule(vk.dev, vsScene, nullptr); vsScene = VK_NULL_HANDLE; }
        if (csCull && ldr.vkDestroyShaderModule) { ldr.vkDestroyShaderModule(vk.dev, csCull, nullptr); csCull = VK_NULL_HANDLE; }
        if (semDone && ldr.vkDestroySemaphore) { ldr.vkDestroySemaphore(vk.dev, semDone, nullptr); semDone = VK_NULL_HANDLE; }
        if (semAvail && ldr.vkDestroySemaphore) { ldr.vkDestroySemaphore(vk.dev, semAvail, nullptr); semAvail = VK_NULL_HANDLE; }
        if (frameFence && ldr.vkDestroyFence) { ldr.vkDestroyFence(vk.dev, frameFence, nullptr); frameFence = VK_NULL_HANDLE; }
        if (framePool && ldr.vkDestroyCommandPool) { ldr.vkDestroyCommandPool(vk.dev, framePool, nullptr); framePool = VK_NULL_HANDLE; }
        if (surface && vk.instance && ldr.vkDestroySurfaceKHR) { ldr.vkDestroySurfaceKHR(vk.instance, surface, nullptr); surface = VK_NULL_HANDLE; }
        vk.Shutdown();
        rendererReady = false;
    }

    bool CreateRenderPasses() {
        auto& ldr = vk.ldr;
        auto makeRp = [&](VkImageLayout finalColor, VkRenderPass* outRp) -> bool {
            VkAttachmentDescription atts[2]{};
            atts[0].format = colorFormat;
            atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
            atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            atts[0].finalLayout = finalColor;

            atts[1].format = VK_FORMAT_D32_SFLOAT;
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
            deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            deps[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
            deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            deps[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

            VkRenderPassCreateInfo rpci{};
            rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
            rpci.attachmentCount = 2;
            rpci.pAttachments = atts;
            rpci.subpassCount = 1;
            rpci.pSubpasses = &sub;
            rpci.dependencyCount = 2;
            rpci.pDependencies = deps;
            return ldr.vkCreateRenderPass(vk.dev, &rpci, nullptr, outRp) == VK_SUCCESS;
        };
        return makeRp(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, &rpScene) &&
               makeRp(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, &rpOffscreen);
    }

    bool CreateGraphicsPso(VkRenderPass rp, bool dynamicRendering, VkPipeline* outPso) {
        auto& ldr = vk.ldr;
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vsScene;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fsScene;
        stages[1].pName = "main";

        VkVertexInputBindingDescription vbDesc{ 0, (uint32_t)sizeof(GameVertex), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription vaDesc[5] = {
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 },
            { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12 },
            { 2, 0, VK_FORMAT_R32G32B32_SFLOAT, 24 },
            { 3, 0, VK_FORMAT_R32G32_SFLOAT,    36 },
            { 4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 44 },
        };
        VkPipelineVertexInputStateCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &vbDesc;
        vi.vertexAttributeDescriptionCount = 5;
        vi.pVertexAttributeDescriptions = vaDesc;

        VkPipelineInputAssemblyStateCreateInfo ia{};
        ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkPipelineViewportStateCreateInfo vps{};
        vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vps.viewportCount = 1;
        vps.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo rs{};
        rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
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
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;

        VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dys{};
        dys.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dys.dynamicStateCount = 2;
        dys.pDynamicStates = dyn;

        VkPipelineRenderingCreateInfoKHR prci{};
        prci.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
        prci.colorAttachmentCount = 1;
        prci.pColorAttachmentFormats = &colorFormat;
        prci.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;

        VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.pNext = dynamicRendering ? &prci : nullptr;
        gpci.stageCount = 2;
        gpci.pStages = stages;
        gpci.pVertexInputState = &vi;
        gpci.pInputAssemblyState = &ia;
        gpci.pViewportState = &vps;
        gpci.pRasterizationState = &rs;
        gpci.pMultisampleState = &ms;
        gpci.pDepthStencilState = &ds;
        gpci.pColorBlendState = &cb;
        gpci.pDynamicState = &dys;
        gpci.layout = plScene;
        gpci.renderPass = dynamicRendering ? VK_NULL_HANDLE : rp;

        return ldr.vkCreateGraphicsPipelines(vk.dev, VK_NULL_HANDLE, 1, &gpci, nullptr, outPso) == VK_SUCCESS;
    }

    bool CreateSwapchain(int w, int h) {
        auto& ldr = vk.ldr;
        if (surface == VK_NULL_HANDLE || !ldr.vkCreateSwapchainKHR) return false;
        VkSurfaceCapabilitiesKHR scaps{};
        if (ldr.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.phys, surface, &scaps) != VK_SUCCESS) return false;

        uint32_t fmtCnt = 0;
        if (ldr.vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, surface, &fmtCnt, nullptr) != VK_SUCCESS || fmtCnt == 0)
            return false;
        std::vector<VkSurfaceFormatKHR> fmts(fmtCnt);
        if (ldr.vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, surface, &fmtCnt, fmts.data()) != VK_SUCCESS) return false;

        VkFormat chosen = fmts[0].format;
        VkColorSpaceKHR chosenCs = fmts[0].colorSpace;
        for (const auto& f : fmts) {
            if (f.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) continue;
            if (f.format == VK_FORMAT_B8G8R8A8_UNORM) { chosen = f.format; chosenCs = f.colorSpace; break; }
            if (f.format == VK_FORMAT_R8G8B8A8_UNORM) { chosen = f.format; chosenCs = f.colorSpace; }
        }
        colorFormat = chosen;

        VkExtent2D ext = scaps.currentExtent;
        if (ext.width == 0xFFFFFFFFu || ext.height == 0xFFFFFFFFu) {
            ext.width = std::clamp<uint32_t>((uint32_t)std::max(1, w), scaps.minImageExtent.width, scaps.maxImageExtent.width);
            ext.height = std::clamp<uint32_t>((uint32_t)std::max(1, h), scaps.minImageExtent.height, scaps.maxImageExtent.height);
        }
        uint32_t imgCount = scaps.minImageCount + 1;
        if (scaps.maxImageCount > 0 && imgCount > scaps.maxImageCount) imgCount = scaps.maxImageCount;

        VkSwapchainCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        sci.surface = surface;
        sci.minImageCount = imgCount;
        sci.imageFormat = chosen;
        sci.imageColorSpace = chosenCs;
        sci.imageExtent = ext;
        sci.imageArrayLayers = 1;
        sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sci.preTransform = scaps.currentTransform;
        sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        sci.clipped = VK_TRUE;
        if (ldr.vkCreateSwapchainKHR(vk.dev, &sci, nullptr, &swapchain) != VK_SUCCESS) return false;

        width = (int)ext.width;
        height = (int)ext.height;

        uint32_t actual = 0;
        if (ldr.vkGetSwapchainImagesKHR(vk.dev, swapchain, &actual, nullptr) != VK_SUCCESS || actual == 0) return false;
        scImages.resize(actual);
        if (ldr.vkGetSwapchainImagesKHR(vk.dev, swapchain, &actual, scImages.data()) != VK_SUCCESS) return false;
        scViews.resize(actual);
        for (uint32_t i = 0; i < actual; i++) {
            scViews[i] = vk.CreateImageView(scImages[i], chosen, VK_IMAGE_ASPECT_COLOR_BIT);
            if (!scViews[i]) return false;
        }
        if (!vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_D32_SFLOAT, ext.width, ext.height,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, &scDepth)) {
            return false;
        }
        scDepth.view = vk.CreateImageView(scDepth.img, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT);
        if (!scDepth.view) return false;

        scFbs.resize(actual);
        for (uint32_t i = 0; i < actual; i++) {
            VkImageView atts[2] = { scViews[i], scDepth.view };
            VkFramebufferCreateInfo fci{};
            fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fci.renderPass = rpScene;
            fci.attachmentCount = 2;
            fci.pAttachments = atts;
            fci.width = ext.width;
            fci.height = ext.height;
            fci.layers = 1;
            if (ldr.vkCreateFramebuffer(vk.dev, &fci, nullptr, &scFbs[i]) != VK_SUCCESS) return false;
        }
        return true;
    }

    bool EnsureOffscreen(uint32_t w, uint32_t h) {
        if (offFb && offW == w && offH == h) return true;
        auto& ldr = vk.ldr;
        if (offFb && ldr.vkDestroyFramebuffer) { ldr.vkDestroyFramebuffer(vk.dev, offFb, nullptr); offFb = VK_NULL_HANDLE; }
        vk.DestroyImage(&offDepth);
        vk.DestroyImage(&offCol);
        if (!vk.CreateImage(VK_IMAGE_TYPE_2D, colorFormat, w, h,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &offCol)) {
            return false;
        }
        offCol.view = vk.CreateImageView(offCol.img, colorFormat, VK_IMAGE_ASPECT_COLOR_BIT);
        if (!offCol.view) return false;
        if (!vk.CreateImage(VK_IMAGE_TYPE_2D, VK_FORMAT_D32_SFLOAT, w, h,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, &offDepth)) {
            return false;
        }
        offDepth.view = vk.CreateImageView(offDepth.img, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT);
        if (!offDepth.view) return false;
        VkImageView atts[2] = { offCol.view, offDepth.view };
        VkFramebufferCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = rpOffscreen;
        fci.attachmentCount = 2;
        fci.pAttachments = atts;
        fci.width = w;
        fci.height = h;
        fci.layers = 1;
        if (ldr.vkCreateFramebuffer(vk.dev, &fci, nullptr, &offFb) != VK_SUCCESS) return false;
        offW = w;
        offH = h;
        return true;
    }

    bool BuildRenderer(uint32_t texSeed, const ApiCapabilities& caps, ShaderDiagLog* diag, std::string* errOut) {
        auto& ldr = vk.ldr;

        if (!CreateRenderPasses()) {
            if (errOut) *errOut = "vkCreateRenderPass failed";
            return false;
        }
        if (surface != VK_NULL_HANDLE) {
            if (!CreateSwapchain(width, height)) {
                if (errOut) *errOut = "CreateSwapchain failed";
                return false;
            }
            // Recreate renderpasses with actual swapchain colorFormat if different
            if (colorFormat != VK_FORMAT_B8G8R8A8_UNORM) {
                TeardownSwapchain();
                ldr.vkDestroyRenderPass(vk.dev, rpScene, nullptr); rpScene = VK_NULL_HANDLE;
                ldr.vkDestroyRenderPass(vk.dev, rpOffscreen, nullptr); rpOffscreen = VK_NULL_HANDLE;
                if (!CreateRenderPasses() || !CreateSwapchain(width, height)) {
                    if (errOut) *errOut = "Swapchain format rebind failed";
                    return false;
                }
            }
        }

        csCull = vk.CreateShader(kSpvVkCullCS, sizeof(kSpvVkCullCS) / sizeof(uint32_t));
        vsScene = vk.CreateShader(kSpvVkSceneVS, sizeof(kSpvVkSceneVS) / sizeof(uint32_t));
        fsScene = vk.CreateShader(kSpvVkSceneFS, sizeof(kSpvVkSceneFS) / sizeof(uint32_t));
        if (diag) {
            diag->Record("vulkan", "compile_vk_spv", "spirv1.0",
                         (csCull && vsScene && fsScene) ? 0u : 1u, "vk",
                         (csCull && vsScene && fsScene) ? "" : "SPIR-V CreateShaderModule failed");
        }
        if (!csCull || !vsScene || !fsScene) {
            if (errOut) *errOut = "Vulkan SPIR-V shader creation failed";
            return false;
        }

        VkDescriptorSetLayoutBinding binds[8]{};
        binds[0] = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                     VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        binds[1] = { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                     VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT, nullptr };
        binds[2] = { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                     VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        for (uint32_t i = 0; i < GMAT_SLOT_COUNT; i++) {
            binds[3 + i] = { 3 + i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        }
        VkDescriptorSetLayoutCreateInfo dslci{};
        dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        dslci.bindingCount = 8;
        dslci.pBindings = binds;
        if (ldr.vkCreateDescriptorSetLayout(vk.dev, &dslci, nullptr, &dslScene) != VK_SUCCESS) return false;

        VkPushConstantRange pcr{ VK_SHADER_STAGE_VERTEX_BIT, 0, 16 };
        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &dslScene;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
        if (ldr.vkCreatePipelineLayout(vk.dev, &plci, nullptr, &plScene) != VK_SUCCESS) return false;

        // Compute culling PSO
        if (!ldr.vkCreateComputePipelines) {
            if (errOut) *errOut = "vkCreateComputePipelines missing";
            return false;
        }
        VkComputePipelineCreateInfo cpci{};
        cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cpci.stage.module = csCull;
        cpci.stage.pName = "main";
        cpci.layout = plScene;
        if (ldr.vkCreateComputePipelines(vk.dev, VK_NULL_HANDLE, 1, &cpci, nullptr, &psoCull) != VK_SUCCESS) {
            if (errOut) *errOut = "Compute frustum cull pipeline creation failed";
            return false;
        }

        // Graphics PSO (VkRenderPass path)
        if (!CreateGraphicsPso(surface ? rpScene : rpOffscreen, false, &psoScene)) {
            if (errOut) *errOut = "Vulkan graphics pipeline creation failed";
            return false;
        }

        // Optional Dynamic Rendering PSO
        if (vk.hasDynamicRendering && ldr.vkCmdBeginRenderingKHR) {
            if (!CreateGraphicsPso(VK_NULL_HANDLE, true, &psoDyn)) {
                psoDyn = VK_NULL_HANDLE;
            }
        }

        // Sampler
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
        sci.maxLod = 0.0f;
        if (ldr.vkCreateSampler(vk.dev, &sci, nullptr, &sampler) != VK_SUCCESS) return false;

        // Geometry & GPU-driven buffers
        staticWorld = BuildGameWorldGeometry(API_VK, 0.0f, texSeed);
        drawCalls = (int)staticWorld.draws.size();
        triCount = (int)(staticWorld.indices.size() / 3u);

        if (!vk.CreateBuffer((VkDeviceSize)(staticWorld.vertices.size() * sizeof(GameVertex)),
                             VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             &vb, staticWorld.vertices.data())) return false;
        if (!vk.CreateBuffer((VkDeviceSize)(staticWorld.indices.size() * sizeof(uint16_t)),
                             VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             &ib, staticWorld.indices.data())) return false;
        if (!vk.CreateBuffer(sizeof(VkSceneUbo),
                             VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             &sceneUbo)) return false;
        if (ldr.vkMapMemory(vk.dev, sceneUbo.mem, 0, sizeof(VkSceneUbo), 0, &sceneUboMap) != VK_SUCCESS) return false;

        if (!vk.CreateBuffer(sizeof(VkBatchInfo) * 64u,
                             VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                             &batchBuf)) return false;
        if (ldr.vkMapMemory(vk.dev, batchBuf.mem, 0, sizeof(VkBatchInfo) * 64u, 0, &batchMap) != VK_SUCCESS) return false;

        if (!vk.CreateBuffer(320u * sizeof(uint32_t),
                             VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                             &indirectBuf)) {
            if (!vk.CreateBuffer(320u * sizeof(uint32_t),
                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                 &indirectBuf)) return false;
        }

        // Upload scene textures (RAW RGBA8/RGBA16F + BC1, BC3, BC5, BC6H, BC7)
        const int texSize = 128;
        std::vector<uint8_t> col, nrm;
        std::vector<float> hdrF;

        BuildGameMaterialTextures(API_VK, GMAT_BASE_BC1, texSize, texSeed, col, nrm);
        if (!vk.UploadTex2D(VK_FORMAT_R8G8B8A8_UNORM, texSize, texSize, col.data(), col.size(), &imgRaw[0])) return false;
        if (caps.fmtSupported[DIAG_BC1]) {
            auto enc = EncodeImageBCn(MODE_BC1, col, texSize, texSize);
            hasMode[MODE_BC1] = vk.UploadTex2D(VK_FORMAT_BC1_RGBA_UNORM_BLOCK, texSize, texSize, enc.data(), enc.size(), &imgBc[0]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC1, enc.data(), texSize, texSize);
            if (!refDec.empty()) vk.UploadTex2D(VK_FORMAT_R8G8B8A8_UNORM, texSize, texSize, refDec.data(), refDec.size(), &imgRef[0]);
        }

        BuildGameMaterialTextures(API_VK, GMAT_ALPHA_BC3, texSize, texSeed, col, nrm);
        if (!vk.UploadTex2D(VK_FORMAT_R8G8B8A8_UNORM, texSize, texSize, col.data(), col.size(), &imgRaw[1])) return false;
        if (caps.fmtSupported[DIAG_BC3]) {
            auto enc = EncodeImageBCn(MODE_BC3, col, texSize, texSize);
            hasMode[MODE_BC3] = vk.UploadTex2D(VK_FORMAT_BC3_UNORM_BLOCK, texSize, texSize, enc.data(), enc.size(), &imgBc[1]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC3, enc.data(), texSize, texSize);
            if (!refDec.empty()) vk.UploadTex2D(VK_FORMAT_R8G8B8A8_UNORM, texSize, texSize, refDec.data(), refDec.size(), &imgRef[1]);
        }

        BuildGameMaterialTextures(API_VK, GMAT_NORM_BC5, texSize, texSeed, col, nrm);
        if (!vk.UploadTex2D(VK_FORMAT_R8G8B8A8_UNORM, texSize, texSize, nrm.data(), nrm.size(), &imgRaw[2])) return false;
        if (caps.fmtSupported[DIAG_BC5]) {
            auto enc = EncodeImageBCn(MODE_BC5, nrm, texSize, texSize);
            hasMode[MODE_BC5] = vk.UploadTex2D(VK_FORMAT_BC5_UNORM_BLOCK, texSize, texSize, enc.data(), enc.size(), &imgBc[2]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC5, enc.data(), texSize, texSize);
            if (!refDec.empty()) vk.UploadTex2D(VK_FORMAT_R8G8B8A8_UNORM, texSize, texSize, refDec.data(), refDec.size(), &imgRef[2]);
        }

        BuildGameMaterialTextures(API_VK, GMAT_HDR_BC6H, texSize, texSeed, col, nrm, &hdrF);
        auto hdrHalf = FloatRgbaToHalfRgba(hdrF, texSize, texSize);
        if (!vk.UploadTex2D(VK_FORMAT_R16G16B16A16_SFLOAT, texSize, texSize, hdrHalf.data(), hdrHalf.size() * 2u, &imgRaw[3])) return false;
        if (caps.fmtSupported[DIAG_BC6H]) {
            auto enc6 = EncodeImageBC6HUFloat(hdrF, texSize, texSize);
            hasMode[MODE_BC6H] = vk.UploadTex2D(VK_FORMAT_BC6H_UFLOAT_BLOCK, texSize, texSize, enc6.data(), enc6.size(), &imgBc[3]);
            // BC6H decodes to HDR floats; keep them via the half-float path, not an RGBA8 clamp.
            auto refF = DecodeBcBytesToFloatRgba(MODE_BC6H, enc6.data(), texSize, texSize);
            if (!refF.empty()) {
                auto refHalf = FloatRgbaToHalfRgba(refF, texSize, texSize);
                vk.UploadTex2D(VK_FORMAT_R16G16B16A16_SFLOAT, texSize, texSize, refHalf.data(), refHalf.size() * 2u, &imgRef[3]);
            }
        }

        BuildGameMaterialTextures(API_VK, GMAT_HERO_BC7, texSize, texSeed, col, nrm);
        if (!vk.UploadTex2D(VK_FORMAT_R8G8B8A8_UNORM, texSize, texSize, col.data(), col.size(), &imgRaw[4])) return false;
        if (caps.fmtSupported[DIAG_BC7]) {
            auto enc = EncodeImageBCn(MODE_BC7, col, texSize, texSize);
            hasMode[MODE_BC7] = vk.UploadTex2D(VK_FORMAT_BC7_UNORM_BLOCK, texSize, texSize, enc.data(), enc.size(), &imgBc[4]);
            auto refDec = DecodeBcBytesToRgba8(MODE_BC7, enc.data(), texSize, texSize);
            if (!refDec.empty()) vk.UploadTex2D(VK_FORMAT_R8G8B8A8_UNORM, texSize, texSize, refDec.data(), refDec.size(), &imgRef[4]);
        }
        hasMode[MODE_RAW] = true;

        // Allocate 16 descriptor sets (we use MODE_COUNT + 1 = 7)
        VkDescriptorPoolSize psizes[3] = {
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16 },
            { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 32 },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 80 },
        };
        VkDescriptorPoolCreateInfo dpci{};
        dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpci.maxSets = 16;
        dpci.poolSizeCount = 3;
        dpci.pPoolSizes = psizes;
        if (ldr.vkCreateDescriptorPool(vk.dev, &dpci, nullptr, &descPool) != VK_SUCCESS) return false;

        auto fillSet = [&](VkDescriptorSet* outDs, bool b1, bool b3, bool b5, bool b6h, bool b7,
                           int refSlot = -1) -> bool {
            VkDescriptorSetAllocateInfo dsai{};
            dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            dsai.descriptorPool = descPool;
            dsai.descriptorSetCount = 1;
            dsai.pSetLayouts = &dslScene;
            if (ldr.vkAllocateDescriptorSets(vk.dev, &dsai, outDs) != VK_SUCCESS) return false;

            VkDescriptorBufferInfo bi0{ sceneUbo.buf, 0, sizeof(VkSceneUbo) };
            VkDescriptorBufferInfo bi1{ batchBuf.buf, 0, sizeof(VkBatchInfo) * 64u };
            VkDescriptorBufferInfo bi2{ indirectBuf.buf, 0, 320u * sizeof(uint32_t) };
            const bool want[GMAT_SLOT_COUNT] = { b1, b3, b5, b6h, b7 };
            VkDescriptorImageInfo ii[GMAT_SLOT_COUNT]{};
            for (int s = 0; s < GMAT_SLOT_COUNT; s++) {
                VkImageView v = imgRaw[s].view;
                if (refSlot == s && imgRef[s].view) v = imgRef[s].view;
                else if (want[s] && imgBc[s].view) v = imgBc[s].view;
                ii[s] = { sampler, v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
            }
            VkWriteDescriptorSet wr[8]{};
            auto setBuf = [&](int idx, uint32_t bind, VkDescriptorType t, const VkDescriptorBufferInfo* bi) {
                wr[idx].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                wr[idx].dstSet = *outDs;
                wr[idx].dstBinding = bind;
                wr[idx].descriptorCount = 1;
                wr[idx].descriptorType = t;
                wr[idx].pBufferInfo = bi;
            };
            setBuf(0, 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &bi0);
            setBuf(1, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &bi1);
            setBuf(2, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &bi2);
            for (int s = 0; s < GMAT_SLOT_COUNT; s++) {
                wr[3 + s].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                wr[3 + s].dstSet = *outDs;
                wr[3 + s].dstBinding = (uint32_t)(3 + s);
                wr[3 + s].descriptorCount = 1;
                wr[3 + s].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                wr[3 + s].pImageInfo = &ii[s];
            }
            ldr.vkUpdateDescriptorSets(vk.dev, 8, wr, 0, nullptr);
            return true;
        };

        if (!fillSet(&dsMode[MODE_RAW],  false, false, false, false, false)) return false;
        if (!fillSet(&dsMode[MODE_BC1],  true,  false, false, false, false)) return false;
        if (!fillSet(&dsMode[MODE_BC3],  false, true,  false, false, false)) return false;
        if (!fillSet(&dsMode[MODE_BC5],  false, false, true,  false, false)) return false;
        if (!fillSet(&dsMode[MODE_BC6H], false, false, false, true,  false)) return false;
        if (!fillSet(&dsMode[MODE_BC7],  false, false, false, false, true))  return false;
        if (!fillSet(&dsAllBc,           true,  true,  true,  true,  true))  return false;

        // Reference sets for BC cases: decoded BC bytes in the case slot, RAW elsewhere.
        if (imgRef[GMAT_BASE_BC1].view) {
            if (!fillSet(&dsRefMode[MODE_BC1], false, false, false, false, false, GMAT_BASE_BC1)) return false;
        }
        if (imgRef[GMAT_ALPHA_BC3].view) {
            if (!fillSet(&dsRefMode[MODE_BC3], false, false, false, false, false, GMAT_ALPHA_BC3)) return false;
        }
        if (imgRef[GMAT_NORM_BC5].view) {
            if (!fillSet(&dsRefMode[MODE_BC5], false, false, false, false, false, GMAT_NORM_BC5)) return false;
        }
        if (imgRef[GMAT_HDR_BC6H].view) {
            if (!fillSet(&dsRefMode[MODE_BC6H], false, false, false, false, false, GMAT_HDR_BC6H)) return false;
        }
        if (imgRef[GMAT_HERO_BC7].view) {
            if (!fillSet(&dsRefMode[MODE_BC7], false, false, false, false, false, GMAT_HERO_BC7)) return false;
        }

        // Frame command buffer + sync
        VkCommandPoolCreateInfo cpci2{};
        cpci2.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpci2.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpci2.queueFamilyIndex = vk.queueFamily;
        if (ldr.vkCreateCommandPool(vk.dev, &cpci2, nullptr, &framePool) != VK_SUCCESS) return false;
        VkCommandBufferAllocateInfo cbai{};
        cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbai.commandPool = framePool;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = 1;
        if (ldr.vkAllocateCommandBuffers(vk.dev, &cbai, &frameCmd) != VK_SUCCESS) return false;
        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (ldr.vkCreateFence(vk.dev, &fci, nullptr, &frameFence) != VK_SUCCESS) return false;
        VkSemaphoreCreateInfo smci{};
        smci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (ldr.vkCreateSemaphore(vk.dev, &smci, nullptr, &semAvail) != VK_SUCCESS) return false;
        if (ldr.vkCreateSemaphore(vk.dev, &smci, nullptr, &semDone) != VK_SUCCESS) return false;

        rendererReady = true;
        return true;
    }

    void RecordScene(VkCommandBuffer cb, VkFramebuffer fb, VkRenderPass rp,
                     bool useDynRender, VkImage dynColorImg, VkImageView dynColorView, VkImageView dynDepthView,
                     int w, int h, float sceneTimeSec, VkDescriptorSet ds) {
        auto& ldr = vk.ldr;
        w = std::max(1, w); h = std::max(1, h);

        GameWorldBundle dynFrame = BuildGameWorldGeometry(API_VK, sceneTimeSec, kDefaultGameSeed);
        GameWorldCamera cam{};
        GameWorldLights lgt{};
        EvaluateGameCameraAndLights(API_VK, sceneTimeSec, cam, lgt);

        float view[16], proj[16], vp[16];
        MatLookAtLH({ cam.eye[0], cam.eye[1], cam.eye[2] },
                    { cam.target[0], cam.target[1], cam.target[2] },
                    { cam.up[0], cam.up[1], cam.up[2] }, view);
        MatPerspVkLH(cam.fovY, (float)w / (float)h, 0.25f, 160.0f, proj);
        MatMul(view, proj, vp);

        Vec3 fwd = V3Norm(V3Sub({ cam.target[0], cam.target[1], cam.target[2] },
                                { cam.eye[0], cam.eye[1], cam.eye[2] }));

        auto* su = static_cast<VkSceneUbo*>(sceneUboMap);
        std::memcpy(su->viewProj, vp, 64);
        su->camPosFog[0] = cam.eye[0]; su->camPosFog[1] = cam.eye[1]; su->camPosFog[2] = cam.eye[2]; su->camPosFog[3] = lgt.fogAndPost[0];
        su->sunDir[0] = lgt.sunDir[0]; su->sunDir[1] = lgt.sunDir[1]; su->sunDir[2] = lgt.sunDir[2]; su->sunDir[3] = lgt.fogAndPost[3];
        std::memcpy(su->sunCol, lgt.sunCol, 16);
        std::memcpy(su->keyLightPos, lgt.keyLightPos, 16);
        std::memcpy(su->keyLightCol, lgt.keyLightCol, 16);
        std::memcpy(su->rimLightPos, lgt.rimLightPos, 16);
        std::memcpy(su->rimLightCol, lgt.rimLightCol, 16);
        std::memcpy(su->fogColor, lgt.fogColor, 16);
        su->cullPlane[0] = fwd.x; su->cullPlane[1] = fwd.y; su->cullPlane[2] = fwd.z; su->cullPlane[3] = 0.0f;

        const uint32_t count = (uint32_t)std::min<size_t>(dynFrame.draws.size(), 64u);
        drawCalls = (int)count;
        auto* bs = static_cast<VkBatchInfo*>(batchMap);
        for (uint32_t i = 0; i < count; i++) {
            const GameDrawBatch& db = dynFrame.draws[i];
            std::memcpy(bs[i].model, db.model, 64);
            bs[i].bounds[0] = db.boundsCenter[0]; bs[i].bounds[1] = db.boundsCenter[1];
            bs[i].bounds[2] = db.boundsCenter[2]; bs[i].bounds[3] = db.boundsRadius;
            std::memcpy(bs[i].tint, db.tint, 16);
            bs[i].param[0] = db.param[0]; bs[i].param[1] = db.param[1];
            bs[i].param[2] = db.param[2]; bs[i].param[3] = (float)db.materialSlot;
            bs[i].drawMeta[0] = db.indexCount;
            bs[i].drawMeta[1] = db.firstIndex;
            bs[i].drawMeta[2] = db.materialSlot;
            bs[i].drawMeta[3] = 0u;
        }

        // Compute culling dispatch
        ldr.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, psoCull);
        ldr.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, plScene, 0, 1, &ds, 0, nullptr);
        ldr.vkCmdDispatch(cb, std::max(1u, count), 1u, 1u);

        VkBufferMemoryBarrier bmb{};
        bmb.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        bmb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        bmb.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        bmb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        bmb.buffer = indirectBuf.buf;
        bmb.offset = 0;
        bmb.size = VK_WHOLE_SIZE;
        ldr.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                                 0, 0, nullptr, 1, &bmb, 0, nullptr);

        VkViewport vpRect{ 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
        VkRect2D scRect{ { 0, 0 }, { (uint32_t)w, (uint32_t)h } };

        if (useDynRender && psoDyn && ldr.vkCmdBeginRenderingKHR && ldr.vkCmdEndRenderingKHR) {
            vk.CmdTransition(cb, dynColorImg, VK_IMAGE_ASPECT_COLOR_BIT,
                             VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            vk.CmdTransition(cb, offDepth.img, VK_IMAGE_ASPECT_DEPTH_BIT,
                             VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);

            VkRenderingAttachmentInfoKHR colAtt{};
            colAtt.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR;
            colAtt.imageView = dynColorView;
            colAtt.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            colAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            colAtt.clearValue.color = { { lgt.fogColor[0], lgt.fogColor[1], lgt.fogColor[2], 1.0f } };

            VkRenderingAttachmentInfoKHR depAtt{};
            depAtt.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR;
            depAtt.imageView = dynDepthView;
            depAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            depAtt.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            depAtt.clearValue.depthStencil = { 1.0f, 0 };

            VkRenderingInfoKHR ri{};
            ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO_KHR;
            ri.renderArea = scRect;
            ri.layerCount = 1;
            ri.colorAttachmentCount = 1;
            ri.pColorAttachments = &colAtt;
            ri.pDepthAttachment = &depAtt;

            ldr.vkCmdBeginRenderingKHR(cb, &ri);
            ldr.vkCmdSetViewport(cb, 0, 1, &vpRect);
            ldr.vkCmdSetScissor(cb, 0, 1, &scRect);
            ldr.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, psoDyn);
            ldr.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, plScene, 0, 1, &ds, 0, nullptr);
            VkDeviceSize vboff = 0;
            ldr.vkCmdBindVertexBuffers(cb, 0, 1, &vb.buf, &vboff);
            ldr.vkCmdBindIndexBuffer(cb, ib.buf, 0, VK_INDEX_TYPE_UINT16);
            for (uint32_t i = 0; i < count; i++) {
                uint32_t push[4] = { i, 0, 0, 0 };
                ldr.vkCmdPushConstants(cb, plScene, VK_SHADER_STAGE_VERTEX_BIT, 0, 16, push);
                ldr.vkCmdDrawIndexedIndirect(cb, indirectBuf.buf, (VkDeviceSize)i * 20u, 1u, 20u);
            }
            ldr.vkCmdEndRenderingKHR(cb);
            vk.CmdTransition(cb, dynColorImg, VK_IMAGE_ASPECT_COLOR_BIT,
                             VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            return;
        }

        VkClearValue clears[2]{};
        clears[0].color = { { lgt.fogColor[0], lgt.fogColor[1], lgt.fogColor[2], 1.0f } };
        clears[1].depthStencil = { 1.0f, 0 };
        VkRenderPassBeginInfo rpbi{};
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = rp;
        rpbi.framebuffer = fb;
        rpbi.renderArea = scRect;
        rpbi.clearValueCount = 2;
        rpbi.pClearValues = clears;
        ldr.vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        ldr.vkCmdSetViewport(cb, 0, 1, &vpRect);
        ldr.vkCmdSetScissor(cb, 0, 1, &scRect);
        ldr.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, psoScene);
        ldr.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, plScene, 0, 1, &ds, 0, nullptr);
        VkDeviceSize vboff = 0;
        ldr.vkCmdBindVertexBuffers(cb, 0, 1, &vb.buf, &vboff);
        ldr.vkCmdBindIndexBuffer(cb, ib.buf, 0, VK_INDEX_TYPE_UINT16);
        for (uint32_t i = 0; i < count; i++) {
            uint32_t push[4] = { i, 0, 0, 0 };
            ldr.vkCmdPushConstants(cb, plScene, VK_SHADER_STAGE_VERTEX_BIT, 0, 16, push);
            ldr.vkCmdDrawIndexedIndirect(cb, indirectBuf.buf, (VkDeviceSize)i * 20u, 1u, 20u);
        }
        ldr.vkCmdEndRenderPass(cb);
    }

    bool RenderOffscreenReadback(VkDescriptorSet ds, bool useDynRender, int w, int h, float sceneTimeSec, std::vector<uint8_t>& outRgba) {
        if (!EnsureOffscreen((uint32_t)w, (uint32_t)h)) return false;
        VkBufferObj stg{};
        const VkDeviceSize byteSz = (VkDeviceSize)w * (VkDeviceSize)h * 4u;
        if (!vk.CreateBuffer(byteSz, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &stg)) {
            return false;
        }
        if (!vk.BeginCmd()) {
            vk.DestroyBuffer(&stg);
            return false;
        }
        RecordScene(vk.cmd, offFb, rpOffscreen, useDynRender, offCol.img, offCol.view, offDepth.view, w, h, sceneTimeSec, ds);
        VkBufferImageCopy bic{};
        bic.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        bic.imageExtent = { (uint32_t)w, (uint32_t)h, 1 };
        vk.ldr.vkCmdCopyImageToBuffer(vk.cmd, offCol.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stg.buf, 1, &bic);
        if (!vk.FlushAndWait()) {
            vk.DestroyBuffer(&stg);
            return false;
        }
        outRgba.assign((size_t)w * (size_t)h * 4u, 0);
        void* p = nullptr;
        if (vk.ldr.vkMapMemory(vk.dev, stg.mem, 0, byteSz, 0, &p) == VK_SUCCESS && p) {
            const uint8_t* src = static_cast<const uint8_t*>(p);
            const size_t pxCount = (size_t)w * (size_t)h;
            if (colorFormat == VK_FORMAT_B8G8R8A8_UNORM) {
                for (size_t i = 0; i < pxCount; i++) {
                    outRgba[i * 4 + 0] = src[i * 4 + 2];
                    outRgba[i * 4 + 1] = src[i * 4 + 1];
                    outRgba[i * 4 + 2] = src[i * 4 + 0];
                    outRgba[i * 4 + 3] = src[i * 4 + 3];
                }
            } else {
                std::memcpy(outRgba.data(), src, outRgba.size());
            }
            vk.ldr.vkUnmapMemory(vk.dev, stg.mem);
        }
        vk.DestroyBuffer(&stg);
        return true;
    }
};

// =========================================================================
// VkGameContext (Live Child Viewport)
// =========================================================================
struct VkGameImpl {
    VkRenderer r;
    std::string label;
};

bool VkGameContext::Init(void* renderHwnd, int w, int h, uint32_t texSeed,
                         const ApiCapabilities& caps, std::string* errOut, ShaderDiagLog* diagOut) {
    Shutdown();
    auto* imp = new VkGameImpl();
    imp->r.width = std::max(16, w);
    imp->r.height = std::max(16, h);

    bool hasHwnd = (renderHwnd != nullptr);
#if defined(_WIN32)
    if (!imp->r.vk.InitInstance(hasHwnd, hasHwnd ? "VK_KHR_win32_surface" : nullptr, errOut)) {
        delete imp; return false;
    }
    if (hasHwnd && imp->r.vk.ldr.vkCreateWin32SurfaceKHR) {
        VkWin32SurfaceCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
        sci.hinstance = GetModuleHandle(nullptr);
        sci.hwnd = static_cast<HWND>(renderHwnd);
        if (imp->r.vk.ldr.vkCreateWin32SurfaceKHR(imp->r.vk.instance, &sci, nullptr, &imp->r.surface) != VK_SUCCESS) {
            imp->r.surface = VK_NULL_HANDLE;
        }
    }
#else
    (void)hasHwnd;
    if (!imp->r.vk.InitInstance(false, nullptr, errOut)) {
        delete imp; return false;
    }
#endif
    if (!imp->r.vk.SelectPhysicalAndCreateDevice(imp->r.surface, imp->r.surface != VK_NULL_HANDLE, errOut) ||
        !imp->r.BuildRenderer(texSeed, caps, diagOut, errOut)) {
        delete imp; return false;
    }
    imp->label = imp->r.vk.hasTimelineSemaphore
        ? "Vulkan (Compute Cull + Timeline)"
        : "Vulkan (Compute Cull + RenderPass)";
    impl = imp;
    return true;
}

bool VkGameContext::InitX11(void* xDisplay, unsigned long xWindow, int w, int h, uint32_t texSeed,
                            const ApiCapabilities& caps, std::string* errOut, ShaderDiagLog* diagOut) {
    Shutdown();
    auto* imp = new VkGameImpl();
    imp->r.width = std::max(16, w);
    imp->r.height = std::max(16, h);
    const bool hasXWin = (xDisplay != nullptr && xWindow != 0);
    if (!imp->r.vk.InitInstance(hasXWin, hasXWin ? "VK_KHR_xlib_surface" : nullptr, errOut)) {
        delete imp; return false;
    }
    if (hasXWin && imp->r.vk.ldr.vkCreateXlibSurfaceKHR) {
        VkXlibSurfaceCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
        sci.dpy = xDisplay;
        sci.window = xWindow;
        if (imp->r.vk.ldr.vkCreateXlibSurfaceKHR(imp->r.vk.instance, &sci, nullptr, &imp->r.surface) != VK_SUCCESS) {
            imp->r.surface = VK_NULL_HANDLE;
        }
    }
    if (!imp->r.vk.SelectPhysicalAndCreateDevice(imp->r.surface, imp->r.surface != VK_NULL_HANDLE, errOut) ||
        !imp->r.BuildRenderer(texSeed, caps, diagOut, errOut)) {
        delete imp; return false;
    }
    imp->label = imp->r.vk.hasTimelineSemaphore
        ? "Vulkan (Compute Cull + Timeline)"
        : "Vulkan (Compute Cull + RenderPass)";
    impl = imp;
    return true;
}

bool VkGameContext::HasMode(TexMode mode) const {
    auto* imp = static_cast<VkGameImpl*>(impl);
    return imp && (unsigned)mode < MODE_COUNT && imp->r.hasMode[mode];
}

const char* VkGameContext::ActivePipelineLabel() const {
    auto* imp = static_cast<VkGameImpl*>(impl);
    return imp ? imp->label.c_str() : "Vulkan";
}

int VkGameContext::DrawCallsPerFrame() const {
    auto* imp = static_cast<VkGameImpl*>(impl);
    return imp ? imp->r.drawCalls : 0;
}

int VkGameContext::TriangleCount() const {
    auto* imp = static_cast<VkGameImpl*>(impl);
    return imp ? imp->r.triCount : 0;
}

void VkGameContext::Resize(int w, int h) {
    auto* imp = static_cast<VkGameImpl*>(impl);
    if (!imp) return;
    w = std::max(1, w);
    h = std::max(1, h);
    if (w == imp->r.width && h == imp->r.height && imp->r.swapchain) return;
    imp->r.width = w;
    imp->r.height = h;
    if (!imp->r.rendererReady || imp->r.surface == VK_NULL_HANDLE) return;
    if (imp->r.vk.ldr.vkDeviceWaitIdle) imp->r.vk.ldr.vkDeviceWaitIdle(imp->r.vk.dev);
    imp->r.TeardownSwapchain();
    imp->r.CreateSwapchain(w, h);
}

void VkGameContext::RenderFrame(float /*dt*/, float sceneTimeSec, TexMode activeMode) {
    auto* imp = static_cast<VkGameImpl*>(impl);
    if (!imp || !imp->r.rendererReady || imp->r.swapchain == VK_NULL_HANDLE) return;
    auto& r = imp->r;
    auto& ldr = r.vk.ldr;

    ldr.vkWaitForFences(r.vk.dev, 1, &r.frameFence, VK_TRUE, UINT64_MAX);
    ldr.vkResetFences(r.vk.dev, 1, &r.frameFence);

    uint32_t imgIdx = 0;
    VkResult acq = ldr.vkAcquireNextImageKHR(r.vk.dev, r.swapchain, UINT64_MAX, r.semAvail, VK_NULL_HANDLE, &imgIdx);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        r.TeardownSwapchain();
        r.CreateSwapchain(r.width, r.height);
        return;
    }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) return;

    ldr.vkResetCommandBuffer(r.frameCmd, 0);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (ldr.vkBeginCommandBuffer(r.frameCmd, &bi) != VK_SUCCESS) return;

    VkDescriptorSet ds = (activeMode == MODE_RAW) ? r.dsMode[MODE_RAW] : r.dsAllBc;
    r.RecordScene(r.frameCmd, r.scFbs[imgIdx], r.rpScene, false, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE,
                  r.width, r.height, sceneTimeSec, ds);
    if (ldr.vkEndCommandBuffer(r.frameCmd) != VK_SUCCESS) return;

    VkFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &r.semAvail;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &r.frameCmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &r.semDone;
    if (ldr.vkQueueSubmit(r.vk.queue, 1, &si, r.frameFence) != VK_SUCCESS) return;

    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &r.semDone;
    pi.swapchainCount = 1;
    pi.pSwapchains = &r.swapchain;
    pi.pImageIndices = &imgIdx;
    ldr.vkQueuePresentKHR(r.vk.queue, &pi);
}

void VkGameContext::Shutdown() {
    auto* imp = static_cast<VkGameImpl*>(impl);
    if (imp) {
        delete imp;
        impl = nullptr;
    }
}

// =========================================================================
// RunGameSuiteVk: Single-Button Vulkan Suite
// =========================================================================
int RunGameSuiteVk(const Options& opt, const char* out_path,
                   VerifySummary* summary_out,
                   VerifyProgressTracker* progress,
                   const ApiCapabilities* cachedCaps) {
    VerifySummary sum{};
    ApiCapabilities caps{};
    if (cachedCaps && cachedCaps->probed) caps = *cachedCaps;
    else ProbeCapabilitiesVk(&caps);

    std::vector<GameCaseSpec> cases = GameSuiteCases(API_VK, opt);
    if (progress && progress->Snapshot().state == VERIFY_IDLE) {
        int estTotal = 0; int perFmt[DIAG_COUNT]{};
        EstimateGameSuiteTotals(opt, API_VK, &estTotal, perFmt);
        progress->Start(API_VK, "VK", estTotal, perFmt);
    }

    IncrementalResultWriter writer;
    if (out_path && out_path[0]) writer.Open(out_path);

    auto emitLine = [&](const std::string& line) {
        writer.WriteLine(line);
        std::printf("%s\n", line.c_str());
    };

    char hdr[384];
    std::snprintf(hdr, sizeof(hdr), "# api=vk adapter=\"%s\" game=\"%s\"",
                  caps.gpuName.c_str(), GameTitleForApi(API_VK));
    emitLine(hdr);

    auto pushRow = [&](const ResultRow& r, int diagFmt, bool requiredIfSkipped) {
        emitLine(FormatResult(r));
        if (r.skipped) {
            sum.skipped++;
            if (requiredIfSkipped) sum.required_skipped++;
        } else if (r.reason.empty()) {
            sum.pass++;
        } else {
            sum.fail++;
        }
        if (diagFmt >= 0 && diagFmt < DIAG_COUNT) {
            sum.per_format[diagFmt].total++;
            if (r.skipped) sum.per_format[diagFmt].skipped++;
            else if (r.reason.empty()) sum.per_format[diagFmt].pass++;
            else sum.per_format[diagFmt].fail++;
            sum.per_format[diagFmt].max_delta = std::max(sum.per_format[diagFmt].max_delta, r.max_delta);
            sum.per_format[diagFmt].limit = r.limit;
        }
        if (progress) {
            progress->RecordCaseResult(r.case_name, diagFmt, !r.skipped && r.reason.empty(),
                                       !r.skipped && !r.reason.empty(), r.skipped, false);
        }
    };

    if (!caps.available) {
        AppendGameUnavailableRows(API_VK, opt, [&](const ResultRow& r, bool req) { pushRow(r, -1, req); });
        emitLine(FormatEngageResultComment("vk", CollectDxvkEngageInfo(API_VK)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, std::max(1, sum.required_skipped)));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = ExitCode(sum.fail, std::max(1, sum.required_skipped));
        if (summary_out) *summary_out = sum;
        return sum.exit_code;
    }

    VkRenderer ren;
    ShaderDiagLog diag{};
    std::string initErr;
    if (!ren.vk.InitInstance(false, nullptr, &initErr) ||
        !ren.vk.SelectPhysicalAndCreateDevice(VK_NULL_HANDLE, false, &initErr) ||
        !ren.BuildRenderer(kDefaultGameSeed, caps, &diag, &initErr)) {
        for (const auto& c : cases) pushRow(MakeGameFailedRow(c, "vk", "vk_renderer_init_failed", 0), c.diagFmt, false);
        emitLine(FormatEngageResultComment("vk", CollectDxvkEngageInfo(API_VK)));
        emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
        writer.Close();
        if (progress) progress->Finish();
        sum.exit_code = 1;
        if (summary_out) *summary_out = sum;
        return 1;
    }

    const float camTime = GameVerifyCameraTime(API_VK);
    std::vector<uint8_t> refFrame;
    const bool haveRef = ren.RenderOffscreenReadback(ren.dsMode[MODE_RAW], false,
                                                   kGameOffscreenSize, kGameOffscreenSize, camTime, refFrame);
    sum.uploads = 5;

    double totalMs = 0.0;
    int timedCount = 0;

    for (const auto& c : cases) {
        if (progress) progress->BeginCase(c.caseName, c.diagFmt);
        auto t0 = std::chrono::steady_clock::now();

        if (c.kind == GCASE_OPTIONAL_FEATURE) {
            if (std::strcmp(c.caseName, "vk_feature_timeline_bindless") == 0) {
                if (!caps.vkTimelineSemaphores || !caps.vkDescriptorIndexing ||
                    !ren.vk.ldr.vkWaitSemaphores || !ren.vk.ldr.vkSignalSemaphore) {
                    pushRow(MakeGameSkippedRow(c, "vk", "optional_feature_unsupported", "fallback_binary_sem", 0), c.diagFmt, false);
                    continue;
                }
                // Exercise actual VK_SEMAPHORE_TYPE_TIMELINE create + signal + wait
                VkSemaphoreTypeCreateInfo tci{};
                tci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
                tci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
                tci.initialValue = 1;
                VkSemaphoreCreateInfo sci{};
                sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
                sci.pNext = &tci;
                VkSemaphore tlSem = VK_NULL_HANDLE;
                bool tlOk = (ren.vk.ldr.vkCreateSemaphore(ren.vk.dev, &sci, nullptr, &tlSem) == VK_SUCCESS && tlSem != VK_NULL_HANDLE);
                if (tlOk) {
                    VkSemaphoreSignalInfo ssi{};
                    ssi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
                    ssi.semaphore = tlSem;
                    ssi.value = 2;
                    tlOk = (ren.vk.ldr.vkSignalSemaphore(ren.vk.dev, &ssi) == VK_SUCCESS);
                    if (tlOk) {
                        uint64_t val = 2;
                        VkSemaphoreWaitInfo swi{};
                        swi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
                        swi.semaphoreCount = 1;
                        swi.pSemaphores = &tlSem;
                        swi.pValues = &val;
                        tlOk = (ren.vk.ldr.vkWaitSemaphores(ren.vk.dev, &swi, 1000000000ULL) == VK_SUCCESS);
                    }
                    ren.vk.ldr.vkDestroySemaphore(ren.vk.dev, tlSem, nullptr);
                }
                int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                if (!tlOk) pushRow(MakeGameSkippedRow(c, "vk", "optional_feature_unsupported", "fallback_binary_sem", ms), c.diagFmt, false);
                else pushRow(MakeGameFeaturePassRow(c, "vk", "timeline_sem_descriptor_idx_active", ms), c.diagFmt, false);
                continue;
            }
            if (std::strcmp(c.caseName, "vk_feature_dynamic_rendering") == 0) {
                if (!caps.vkDynamicRendering || !ren.psoDyn || !ren.vk.ldr.vkCmdBeginRenderingKHR) {
                    pushRow(MakeGameSkippedRow(c, "vk", "optional_feature_unsupported", "fallback_vk_renderpass", 0), c.diagFmt, false);
                    continue;
                }
                std::vector<uint8_t> dynFrame;
                bool okDyn = ren.RenderOffscreenReadback(ren.dsMode[MODE_RAW], true,
                                                         kGameOffscreenSize, kGameOffscreenSize, camTime, dynFrame);
                int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                GamePassEval ev = EvaluateGamePassFrame(haveRef ? refFrame.data() : nullptr,
                                                        okDyn ? dynFrame.data() : nullptr,
                                                        kGameOffscreenSize, kGameOffscreenSize, 0.05f);
                if (!ev.ok) pushRow(MakeGameFailedRow(c, "vk", ev.reason.c_str(), ms), c.diagFmt, false);
                else pushRow(MakeGameFeaturePassRow(c, "vk", "khr_dynamic_rendering_active", ms), c.diagFmt, false);
                continue;
            }
        }

        if (c.diagFmt >= 0 && c.diagFmt < DIAG_COUNT && !caps.fmtSupported[c.diagFmt] && !opt.force_bc) {
            pushRow(MakeGameSkippedRow(c, "vk", "vk_unsupported_format", c.fallbackNote, 0), c.diagFmt, c.requiredByApi);
            continue;
        }

        if (!ren.hasMode[c.texMode] || !haveRef) {
            pushRow(MakeGameFailedRow(c, "vk", haveRef ? "texture_upload_failed" : "ref_readback_failed", 0), c.diagFmt, false);
            continue;
        }

        // Fair reference: CPU decode of the uploaded BC bytes for this case's slot,
        // RAW for the other slots, so the delta isolates driver decode & sampling.
        const bool refTexOk = (ren.dsRefMode[c.texMode] != VK_NULL_HANDLE);
        VkDescriptorSet refDs = refTexOk ? ren.dsRefMode[c.texMode] : ren.dsMode[MODE_RAW];
        std::vector<uint8_t> caseRef;
        bool haveCaseRef = ren.RenderOffscreenReadback(refDs, false,
                                                       kGameOffscreenSize, kGameOffscreenSize, camTime, caseRef);
        const uint8_t* refData;
        if (refTexOk && haveCaseRef && !caseRef.empty()) {
            refData = caseRef.data();
        } else {
            refData = refFrame.data();
            const char* refWhy = !refTexOk ? "decoded reference texture missing"
                              : !haveCaseRef ? "case reference readback failed"
                                             : "case reference readback empty";
            diag.Record("vk", "case_reference", c.caseName, 0, "raw_source_fallback", refWhy);
        }

        // Measure only the test frame; the reference render above is outside this window.
        t0 = std::chrono::steady_clock::now();
        std::vector<uint8_t> testFrame;
        const bool okRead = ren.RenderOffscreenReadback(ren.dsMode[c.texMode], false,
                                                      kGameOffscreenSize, kGameOffscreenSize, camTime, testFrame);
        int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        totalMs += ms; timedCount++;

        GamePassEval ev = EvaluateGamePassFrame(refData,
                                                okRead ? testFrame.data() : nullptr,
                                                kGameOffscreenSize, kGameOffscreenSize, c.maxDeltaLimit);
        if (!ev.ok && !testFrame.empty() && !refFrame.empty()) {
            WriteGameFailPngPair(".", API_VK, VariantArchTag(), c.caseName,
                                 testFrame.data(), refData, kGameOffscreenSize, kGameOffscreenSize);
        }
        pushRow(MakeGamePassResultRow(c, "vk", ev, ms), c.diagFmt, false);
    }

    if (timedCount > 0) sum.avg_frame_ms = totalMs / (double)timedCount;
    sum.exit_code = ExitCode(sum.fail, sum.required_skipped);

    ren.Shutdown();

    emitLine(FormatEngageResultComment("vk", CollectDxvkEngageInfo(API_VK)));
    for (const auto& dl : diag.FormatAllLines()) emitLine(dl);
    emitLine(FormatSummary(sum.pass, sum.fail, sum.skipped, sum.limited, sum.uploads, sum.required_skipped));
    writer.Close();

    if (progress) progress->Finish();
    if (summary_out) *summary_out = sum;
    return sum.exit_code;
}

} // namespace bcn
