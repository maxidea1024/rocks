#include "NvidiaDlssVulkanExtensions.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

#include "NvidiaDlssApi.h"
#include "NvidiaDlssLog.h"

// DLSS Vulkan 확장 provider다(Docs/Design/Renderer 50.7절 UP3d).
namespace rocks::dlss {

static_assert(VK_MAX_EXTENSION_NAME_SIZE == 256, "NameBytes follows VK_MAX_EXTENSION_NAME_SIZE");

NvidiaDlssVulkanExtensions::NvidiaDlssVulkanExtensions(const NvidiaDlssIdentity& identity) noexcept
    : identity_(&identity) {
}

uint32 NvidiaDlssVulkanExtensions::InstanceExtensions(Span<const char*> out) noexcept {
    const NvidiaDlssCommonInfo common(*identity_);
    const NVSDK_NGX_FeatureDiscoveryInfo discovery = MakeNvidiaDlssDiscovery(*identity_, common);
    uint32_t count = 0;
    VkExtensionProperties* properties = nullptr;
    const NVSDK_NGX_Result result =
        NVSDK_NGX_VULKAN_GetFeatureInstanceExtensionRequirements(&discovery, &count, &properties);
    if (NVSDK_NGX_FAILED(result)) {
        Log::Warning(LogNvidiaDlss,
                     "NVIDIA DLSS could not list its Vulkan instance extensions (NGX result "
                     "{Result}); DLSS may be unsupported on Vulkan",
                     NgxResultCode(result));
        instance_.count = 0;
        return 0;
    }

    return Store(instance_, count, properties, out, "instance");
}

uint32 NvidiaDlssVulkanExtensions::DeviceExtensions(void* instance, void* physicalDevice,
                                                    Span<const char*> out) noexcept {
    const NvidiaDlssCommonInfo common(*identity_);
    const NVSDK_NGX_FeatureDiscoveryInfo discovery = MakeNvidiaDlssDiscovery(*identity_, common);
    uint32_t count = 0;
    VkExtensionProperties* properties = nullptr;
    const NVSDK_NGX_Result result = NVSDK_NGX_VULKAN_GetFeatureDeviceExtensionRequirements(
        static_cast<VkInstance>(instance), static_cast<VkPhysicalDevice>(physicalDevice),
        &discovery, &count, &properties);
    if (NVSDK_NGX_FAILED(result)) {
        Log::Warning(LogNvidiaDlss,
                     "NVIDIA DLSS could not list its Vulkan device extensions (NGX result "
                     "{Result}); DLSS may be unsupported on Vulkan",
                     NgxResultCode(result));
        device_.count = 0;
        return 0;
    }

    return Store(device_, count, properties, out, "device");
}

uint32 NvidiaDlssVulkanExtensions::Store(Names& names, uint32 count, const void* properties,
                                         Span<const char*> out, const char* what) noexcept {
    const auto* list = static_cast<const VkExtensionProperties*>(properties);
    const uint32 limit = static_cast<uint32>(math::Min<usize>(MaxNames, out.Size()));
    const uint32 stored = list != nullptr ? math::Min(count, limit) : 0u;
    if (stored < count) {
        Log::Warning(LogNvidiaDlss,
                     "NVIDIA DLSS asks for {Count} Vulkan {What} extensions but only {Stored} fit; "
                     "the rest are not enabled",
                     count, what, stored);
    }

    for (uint32 index = 0; index < stored; ++index) {
        platform::MemoryCopy(names.names[index], list[index].extensionName, NameBytes);
        names.names[index][NameBytes - 1] = '\0';
        out[index] = names.names[index];
    }

    names.count = stored;
    return stored;
}

} // namespace rocks::dlss
