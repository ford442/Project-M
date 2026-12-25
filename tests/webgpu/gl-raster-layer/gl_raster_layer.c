/**
 * @file gl_raster_layer.c
 * @brief A Vulkan layer that rasterizes by OpenGL's conventions, for the GL/WebGPU parity check.
 *
 * WebGPU leaves two things to the implementation that OpenGL settles, and Dawn leaves them at
 * Vulkan's defaults:
 *
 *  - How lines are drawn: lavapipe draws one-pixel-wide perpendicular rectangles, llvmpipe's GL
 *    uses Bresenham's algorithm.
 *  - The provoking vertex: Vulkan's is the first, GL's the last. No shader here uses flat inputs,
 *    but Mesa's rasterizer also interpolates starting from it, so the order changes the rounding.
 *
 * scripts/check_wgpu_parity.py compares the two devices pixel by pixel, so it loads this layer to
 * have both follow the same rules. Test only: nothing else uses it.
 */
#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#include <stdlib.h>
#include <string.h>

/* One instance and one device per process is all the parity check creates. */
static PFN_vkGetInstanceProcAddr s_getInstanceProcAddr;
static PFN_vkGetDeviceProcAddr s_getDeviceProcAddr;
static PFN_vkCreateGraphicsPipelines s_createGraphicsPipelines;

#define LAYER_EXPORT __attribute__((visibility("default")))

static VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks* allocator, VkInstance* instance)
{
    VkLayerInstanceCreateInfo* link = (VkLayerInstanceCreateInfo*) info->pNext;
    while (link != NULL && !(link->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && link->function == VK_LAYER_LINK_INFO))
    {
        link = (VkLayerInstanceCreateInfo*) link->pNext;
    }
    if (link == NULL)
    {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    s_getInstanceProcAddr = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    PFN_vkCreateInstance next = (PFN_vkCreateInstance) s_getInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance");
    return next(info, allocator, instance);
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo* info, const VkAllocationCallbacks* allocator, VkDevice* device)
{
    VkLayerDeviceCreateInfo* link = (VkLayerDeviceCreateInfo*) info->pNext;
    while (link != NULL && !(link->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && link->function == VK_LAYER_LINK_INFO))
    {
        link = (VkLayerDeviceCreateInfo*) link->pNext;
    }
    if (link == NULL)
    {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    s_getInstanceProcAddr = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    s_getDeviceProcAddr = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    PFN_vkCreateDevice next = (PFN_vkCreateDevice) s_getInstanceProcAddr(VK_NULL_HANDLE, "vkCreateDevice");

    const char** extensions = malloc((info->enabledExtensionCount + 2) * sizeof(char*));
    if (extensions == NULL)
    {
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    if (info->enabledExtensionCount > 0)
    {
        memcpy(extensions, info->ppEnabledExtensionNames, info->enabledExtensionCount * sizeof(char*));
    }
    extensions[info->enabledExtensionCount] = VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME;
    extensions[info->enabledExtensionCount + 1] = VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME;

    VkPhysicalDeviceLineRasterizationFeaturesEXT lineFeatures = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT,
        .pNext = (void*) info->pNext,
        .bresenhamLines = VK_TRUE};
    VkPhysicalDeviceProvokingVertexFeaturesEXT vertexFeatures = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT,
        .pNext = &lineFeatures,
        .provokingVertexLast = VK_TRUE};
    VkDeviceCreateInfo changed = *info;
    changed.pNext = &vertexFeatures;
    changed.enabledExtensionCount = info->enabledExtensionCount + 2;
    changed.ppEnabledExtensionNames = extensions;
    const VkResult result = next(physicalDevice, &changed, allocator, device);
    free(extensions);
    if (result == VK_SUCCESS)
    {
        s_createGraphicsPipelines = (PFN_vkCreateGraphicsPipelines) s_getDeviceProcAddr(*device, "vkCreateGraphicsPipelines");
    }
    return result;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice device, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo* infos, const VkAllocationCallbacks* allocator, VkPipeline* pipelines)
{
    VkGraphicsPipelineCreateInfo* changed = malloc(count * sizeof(*changed));
    VkPipelineRasterizationStateCreateInfo* rasters = malloc(count * sizeof(*rasters));
    VkPipelineRasterizationLineStateCreateInfoEXT* lines = calloc(count, sizeof(*lines));
    VkPipelineRasterizationProvokingVertexStateCreateInfoEXT* vertices = calloc(count, sizeof(*vertices));
    VkResult result = VK_ERROR_OUT_OF_HOST_MEMORY;
    if (changed != NULL && rasters != NULL && lines != NULL && vertices != NULL)
    {
        for (uint32_t i = 0; i < count; i++)
        {
            changed[i] = infos[i];
            if (infos[i].pRasterizationState == NULL)
            {
                continue;
            }
            rasters[i] = *infos[i].pRasterizationState;
            lines[i].sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_LINE_STATE_CREATE_INFO_EXT;
            lines[i].pNext = rasters[i].pNext;
            lines[i].lineRasterizationMode = VK_LINE_RASTERIZATION_MODE_BRESENHAM_EXT;
            vertices[i].sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT;
            vertices[i].pNext = &lines[i];
            vertices[i].provokingVertexMode = VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT;
            rasters[i].pNext = &vertices[i];
            changed[i].pRasterizationState = &rasters[i];
        }
        result = s_createGraphicsPipelines(device, cache, count, changed, allocator, pipelines);
    }
    free(vertices);
    free(lines);
    free(rasters);
    free(changed);
    return result;
}

LAYER_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice device, const char* name)
{
    if (strcmp(name, "vkGetDeviceProcAddr") == 0)
    {
        return (PFN_vkVoidFunction) vkGetDeviceProcAddr;
    }
    if (strcmp(name, "vkCreateGraphicsPipelines") == 0)
    {
        return (PFN_vkVoidFunction) CreateGraphicsPipelines;
    }
    return s_getDeviceProcAddr(device, name);
}

LAYER_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char* name)
{
    if (strcmp(name, "vkGetInstanceProcAddr") == 0)
    {
        return (PFN_vkVoidFunction) vkGetInstanceProcAddr;
    }
    if (strcmp(name, "vkGetDeviceProcAddr") == 0)
    {
        return (PFN_vkVoidFunction) vkGetDeviceProcAddr;
    }
    if (strcmp(name, "vkCreateInstance") == 0)
    {
        return (PFN_vkVoidFunction) CreateInstance;
    }
    if (strcmp(name, "vkCreateDevice") == 0)
    {
        return (PFN_vkVoidFunction) CreateDevice;
    }
    return s_getInstanceProcAddr != NULL ? s_getInstanceProcAddr(instance, name) : NULL;
}
