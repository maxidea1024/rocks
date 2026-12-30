#include "IntelXeSSVulkanExtensions.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

#include "IntelXeSSLog.h"

// XeSS Vulkan 확장·기능 provider다(Docs/Design/Renderer 50.8절 UP4d).
namespace rocks::xess {

namespace {

// Rocks Vulkan 장치가 요청하는 API 판이다(VulkanGraphics RequestedApiVersion — 50.8절 근거).
constexpr uint32_t RocksVulkanApiVersion = VK_API_VERSION_1_1;

// 이름 길이(NUL 제외)다. limit까지만 본다.
usize NameLength(const char* name, usize limit) noexcept {
    usize length = 0;
    while (length < limit && name[length] != '\0') {
        ++length;
    }

    return length;
}

} // namespace

static_assert(VK_MAX_EXTENSION_NAME_SIZE == 256, "NameBytes follows VK_MAX_EXTENSION_NAME_SIZE");

IntelXeSSVulkanExtensions::IntelXeSSVulkanExtensions(IntelXeSSLibrary& library) noexcept
    : library_(&library) {
}

const IntelXeSSFunctions* IntelXeSSVulkanExtensions::Functions() noexcept {
    if (!functions_.IsBound() && !library_->Bind(functions_)) {
        return nullptr;
    }

    return &functions_;
}

uint32 IntelXeSSVulkanExtensions::InstanceExtensions(Span<const char*> out) noexcept {
    instance_.count = 0;
    const IntelXeSSFunctions* functions = Functions();
    if (functions == nullptr) {
        return 0;
    }

    uint32_t count = 0;
    const char* const* names = nullptr;
    uint32_t minApiVersion = 0;
    const xess_result_t result =
        functions->vkGetRequiredInstanceExtensions(&count, &names, &minApiVersion);
    if (XeSSFailed(result)) {
        Log::Info(LogIntelXeSS,
                  "Intel XeSS could not list its Vulkan instance extensions (XeSS result "
                  "{Result}); XeSS is unsupported on Vulkan",
                  XeSSResultCode(result));
        return 0;
    }

    apiSupported_ = minApiVersion <= RocksVulkanApiVersion;
    if (!apiSupported_) {
        Log::Warning(LogIntelXeSS,
                     "Intel XeSS asks for Vulkan {Major}.{Minor} but Rocks creates Vulkan 1.1 "
                     "devices; XeSS is unsupported on Vulkan",
                     VK_API_VERSION_MAJOR(minApiVersion), VK_API_VERSION_MINOR(minApiVersion));
        return 0;
    }

    return Store(instance_, count, names, out, "instance");
}

uint32 IntelXeSSVulkanExtensions::DeviceExtensions(void* instance, void* physicalDevice,
                                                   Span<const char*> out) noexcept {
    device_.count = 0;
    deviceListed_ = false;
    featuresPatched_ = false;
    const IntelXeSSFunctions* functions = Functions();
    if (functions == nullptr || !apiSupported_) {
        return 0;
    }

    uint32_t count = 0;
    const char* const* names = nullptr;
    const xess_result_t result = functions->vkGetRequiredDeviceExtensions(
        static_cast<VkInstance>(instance), static_cast<VkPhysicalDevice>(physicalDevice), &count,
        &names);
    if (XeSSFailed(result)) {
        Log::Info(LogIntelXeSS,
                  "Intel XeSS could not list its Vulkan device extensions (XeSS result {Result}); "
                  "XeSS is unsupported on this Vulkan device",
                  XeSSResultCode(result));
        return 0;
    }

    deviceListed_ = true;
    return Store(device_, count, names, out, "device");
}

void IntelXeSSVulkanExtensions::PatchDeviceFeatures(void* instance, void* physicalDevice,
                                                    void** features) noexcept {
    const IntelXeSSFunctions* functions = Functions();
    if (functions == nullptr || features == nullptr || !deviceListed_) {
        return;
    }

    // XeSS가 사슬의 칸을 켜고 모자란 구조를 붙인다. 실패하면 사슬을 되돌린다(반쯤 고친 머리를 쓰지
    // 않는다 — 붙인 구조는 XeSS 소유).
    void* const head = *features;
    const xess_result_t result = functions->vkGetRequiredDeviceFeatures(
        static_cast<VkInstance>(instance), static_cast<VkPhysicalDevice>(physicalDevice), features);
    if (XeSSFailed(result)) {
        *features = head;
        Log::Info(LogIntelXeSS,
                  "Intel XeSS could not add its Vulkan device features (XeSS result {Result}); "
                  "XeSS is unsupported on this Vulkan device",
                  XeSSResultCode(result));
        return;
    }

    featuresPatched_ = true;
}

uint32 IntelXeSSVulkanExtensions::Store(Names& names, uint32 count, const char* const* list,
                                        Span<const char*> out, const char* what) noexcept {
    const uint32 limit = static_cast<uint32>(math::Min<usize>(MaxNames, out.Size()));
    const uint32 stored = list != nullptr ? math::Min(count, limit) : 0u;
    if (stored < count) {
        Log::Warning(LogIntelXeSS,
                     "Intel XeSS asks for {Count} Vulkan {What} extensions but only {Stored} fit; "
                     "the rest are not enabled",
                     count, what, stored);
    }

    for (uint32 index = 0; index < stored; ++index) {
        const usize length = NameLength(list[index], NameBytes - 1);
        platform::MemoryCopy(names.names[index], list[index], length);
        names.names[index][length] = '\0';
        out[index] = names.names[index];
    }

    names.count = stored;
    return stored;
}

} // namespace rocks::xess
