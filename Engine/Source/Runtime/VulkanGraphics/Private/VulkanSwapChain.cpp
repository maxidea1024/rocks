#include "VulkanDeviceImpl.h"
#include "VulkanFormats.h"

// 창 출력(swapchain)이다(Docs/Design/VulkanGraphics.ko.md 9절). 패스는 중간 이미지에 그리고
// EndFrame이 swapchain 이미지를 얻어 blit한 뒤 present한다(UE 기본 경로
// r.Vulkan.DelayAcquireBackBuffer=1과 같다). 그래서 swapchain 형식의 채널 순서(BGRA·RGBA)와
// 상관없이 파이프라인은 색 공간마다 SwapChainFormat 하나로 호환된다.
namespace rocks::graphics::vulkan {

namespace {

constexpr uint32 MaxSurfaceFormats = 64;
constexpr uint32 MaxPresentModes = 16;
// surface가 크기를 swapchain에 맡긴다는 currentExtent 표지다(사양 VkSurfaceCapabilitiesKHR).
constexpr uint32 SurfaceExtentUndefined = NumericLimits<uint32>::Max();

// 색 공간마다 swapchain 이미지 형식의 선호 순서다. 중간 이미지와 비트 수가 같아 blit이 값을 그대로
// (채널 순서만 맞춰) 옮긴다. Srgb는 중간 이미지가 sRGB로 인코딩한 byte를 UNORM으로 옮긴다.
constexpr VkFormat SrgbFormats[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
                                    VK_FORMAT_A8B8G8R8_UNORM_PACK32};
constexpr VkFormat Hdr10Formats[] = {VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                                     VK_FORMAT_A2R10G10B10_UNORM_PACK32};
constexpr VkFormat ScRgbFormats[] = {VK_FORMAT_R16G16B16A16_SFLOAT};

struct SurfaceColorSpace {
    VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    Span<const VkFormat> formats;
};

SurfaceColorSpace SurfaceColorSpaceOf(SwapChainColorSpace colorSpace) noexcept {
    switch (colorSpace) {
    case SwapChainColorSpace::Hdr10:
        return {VK_COLOR_SPACE_HDR10_ST2084_EXT, Span<const VkFormat>(Hdr10Formats)};
    case SwapChainColorSpace::ScRgb:
        return {VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT, Span<const VkFormat>(ScRgbFormats)};
    case SwapChainColorSpace::Srgb:
        break;
    }

    return {VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, Span<const VkFormat>(SrgbFormats)};
}

uint32 Clamp(uint32 value, uint32 low, uint32 high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

} // namespace

Result<VkSemaphore> VulkanDevice::TakeAcquireSemaphore() noexcept {
    const uint64 completed = CompletedValue();
    for (usize index = 0; index < acquireSemaphores_.Size(); ++index) {
        if (acquireSemaphores_[index].fenceValue <= completed) {
            const VkSemaphore semaphore = acquireSemaphores_[index].semaphore;
            auto removed = acquireSemaphores_.TryRemoveAtSwap(index);
            (void)removed;
            return Result<VkSemaphore>::Success(semaphore);
        }
    }

    VkSemaphoreCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    const VkResult result = functions_.vkCreateSemaphore(device_, &info, nullptr, &semaphore);
    if (result != VK_SUCCESS) {
        return FailWith<VkSemaphore>("vkCreateSemaphore", result);
    }

    return Result<VkSemaphore>::Success(semaphore);
}

void VulkanDevice::ReturnAcquireSemaphore(VkSemaphore semaphore, uint64 fenceValue) noexcept {
    if (!acquireSemaphores_.TryPushBack(AcquireSemaphore{semaphore, fenceValue})) {
        // 목록을 늘리지 못하면 소멸 때 파괴한다(GPU가 아직 기다릴 수 있다).
        auto kept = orphanSemaphores_.TryPushBack(semaphore);
        (void)kept;
    }
}

Result<void> VulkanDevice::CreateSwapChainTarget(SwapChainRecord& record) noexcept {
    // Srgb의 중간 이미지는 UNORM으로 두고 그리기 view를 SRGB와 UNORM 둘 만든다(MUTABLE_FORMAT —
    // SwapChainEncoding). blit은 UNORM끼리라 값을 바꾸지 않고, CopyPassTarget은 같은 크기
    // 부류(SRGB·UNORM RenderTarget)로 byte를 그대로 옮긴다. 다른 색 공간은 두 view의 형식이 같다.
    VkImageCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = TextureFormat(SwapChainBufferFormat(record.colorSpace)).format;
    info.extent = {record.width, record.height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    auto image = CreateImageWithMemory(info, record.target, record.targetMemory);
    if (!image) {
        return image;
    }

    const VkFormat viewFormat = TextureFormat(SwapChainFormat(record.colorSpace)).format;
    auto encoded =
        CreateSwapChainTargetView(record, viewFormat, record.targetView, record.framebuffer);
    auto raw = encoded ? CreateSwapChainTargetView(record, info.format, record.rawView,
                                                   record.rawFramebuffer)
                       : Move(encoded);
    if (!raw) {
        DestroySwapChainTarget(record);
        return raw;
    }

    record.targetLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    record.frameOpen = false;
    return Result<void>::Success();
}

Result<void> VulkanDevice::CreateSwapChainTargetView(const SwapChainRecord& record, VkFormat format,
                                                     VkImageView& view,
                                                     VkFramebuffer& framebuffer) noexcept {
    VkImageViewCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    info.image = record.target;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    info.format = format;
    info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkResult result = functions_.vkCreateImageView(device_, &info, nullptr, &view);
    if (result != VK_SUCCESS) {
        view = VK_NULL_HANDLE;
        return Fail("vkCreateImageView", result);
    }

    auto renderPass = RenderPassFor(format, false);
    if (!renderPass) {
        return Result<void>::Failure(renderPass.Error());
    }

    // 이어 그리기(Load) render pass도 지금 만들어 둔다(기록 중 실패를 없앤다).
    if (auto loadPass = RenderPassFor(format, true); !loadPass) {
        return Result<void>::Failure(loadPass.Error());
    }

    VkFramebufferCreateInfo target = {};
    target.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    target.renderPass = renderPass.Value();
    target.attachmentCount = 1;
    target.pAttachments = &view;
    target.width = record.width;
    target.height = record.height;
    target.layers = 1;
    result = functions_.vkCreateFramebuffer(device_, &target, nullptr, &framebuffer);
    if (result != VK_SUCCESS) {
        framebuffer = VK_NULL_HANDLE;
        return Fail("vkCreateFramebuffer", result);
    }

    return Result<void>::Success();
}

void VulkanDevice::DestroySwapChainTarget(SwapChainRecord& record) noexcept {
    if (record.framebuffer != VK_NULL_HANDLE) {
        functions_.vkDestroyFramebuffer(device_, record.framebuffer, nullptr);
    }

    if (record.rawFramebuffer != VK_NULL_HANDLE) {
        functions_.vkDestroyFramebuffer(device_, record.rawFramebuffer, nullptr);
    }

    if (record.rawView != VK_NULL_HANDLE) {
        functions_.vkDestroyImageView(device_, record.rawView, nullptr);
    }

    if (record.targetView != VK_NULL_HANDLE) {
        functions_.vkDestroyImageView(device_, record.targetView, nullptr);
    }

    if (record.target != VK_NULL_HANDLE) {
        functions_.vkDestroyImage(device_, record.target, nullptr);
    }

    FreeMemoryLocked(record.targetMemory);
    record.framebuffer = VK_NULL_HANDLE;
    record.rawFramebuffer = VK_NULL_HANDLE;
    record.rawView = VK_NULL_HANDLE;
    record.targetView = VK_NULL_HANDLE;
    record.target = VK_NULL_HANDLE;
    record.targetMemory = MemoryAllocation();
    record.targetLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    record.frameOpen = false;
}

void VulkanDevice::DestroySwapChainImages(SwapChainRecord& record, bool keepSwapchain) noexcept {
    for (uint32 index = 0; index < MaxSwapChainImages; ++index) {
        if (record.renderDone[index] != VK_NULL_HANDLE) {
            functions_.vkDestroySemaphore(device_, record.renderDone[index], nullptr);
            record.renderDone[index] = VK_NULL_HANDLE;
        }

        record.images[index] = VK_NULL_HANDLE;
    }

    record.imageCount = 0;
    if (!keepSwapchain && record.swapchain != VK_NULL_HANDLE) {
        functions_.vkDestroySwapchainKHR(device_, record.swapchain, nullptr);
        record.swapchain = VK_NULL_HANDLE;
    }
}

Result<VkSurfaceFormatKHR>
VulkanDevice::ChooseSurfaceFormat(VkSurfaceKHR surface, SwapChainColorSpace colorSpace) noexcept {
    VkSurfaceFormatKHR formats[MaxSurfaceFormats];
    uint32 formatCount = 0;
    VkResult result =
        functions_.vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface, &formatCount, nullptr);
    formatCount = formatCount < MaxSurfaceFormats ? formatCount : MaxSurfaceFormats;
    if (result == VK_SUCCESS) {
        result = functions_.vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface, &formatCount,
                                                                 formats);
    }

    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return FailWith<VkSurfaceFormatKHR>("vkGetPhysicalDeviceSurfaceFormatsKHR", result);
    }

    const SurfaceColorSpace wanted = SurfaceColorSpaceOf(colorSpace);
    for (const VkFormat preferred : wanted.formats) {
        VkFormatProperties support = {};
        functions_.vkGetPhysicalDeviceFormatProperties(physical_, preferred, &support);
        if ((support.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) == 0) {
            continue;
        }

        for (uint32 index = 0; index < formatCount; ++index) {
            if (formats[index].format == preferred &&
                formats[index].colorSpace == wanted.colorSpace) {
                return Result<VkSurfaceFormatKHR>::Success(formats[index]);
            }
        }
    }

    auto failed = FailCode("ChooseSurfaceFormat", ErrorCode::Unsupported,
                           "surface offers no usable format in the requested color space");
    return Result<VkSurfaceFormatKHR>::Failure(failed.Error());
}

// swapchain을 (다시) 만든다. 앞 swapchain이 있으면 oldSwapchain으로 넘기고 만든 뒤 파괴한다.
// 호출자가 queue idle을 보장한다(앞 present의 semaphore 대기가 끝났다).
Result<void> VulkanDevice::BuildSwapChain(SwapChainRecord& record) noexcept {
    VkSurfaceCapabilitiesKHR capabilities = {};
    VkResult result = functions_.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
        physical_, record.surface, &capabilities);
    if (result != VK_SUCCESS) {
        return Fail("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", result);
    }

    VkExtent2D extent = capabilities.currentExtent;
    if (extent.width == SurfaceExtentUndefined) {
        extent.width = Clamp(record.width, capabilities.minImageExtent.width,
                             capabilities.maxImageExtent.width);
        extent.height = Clamp(record.height, capabilities.minImageExtent.height,
                              capabilities.maxImageExtent.height);
    }

    if (extent.width == 0 || extent.height == 0) {
        return FailCode("BuildSwapChain", ErrorCode::DependencyFailed,
                        "surface extent is zero (minimized window)");
    }

    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0) {
        return FailCode("BuildSwapChain", ErrorCode::Unsupported,
                        "swap chain images cannot be transfer destinations");
    }

    auto chosen = ChooseSurfaceFormat(record.surface, record.colorSpace);
    if (!chosen) {
        return Result<void>::Failure(chosen.Error());
    }

    VkPresentModeKHR modes[MaxPresentModes];
    uint32 modeCount = 0;
    result = functions_.vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, record.surface,
                                                                  &modeCount, nullptr);
    modeCount = modeCount < MaxPresentModes ? modeCount : MaxPresentModes;
    if (result == VK_SUCCESS) {
        result = functions_.vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, record.surface,
                                                                      &modeCount, modes);
    }

    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return Fail("vkGetPhysicalDeviceSurfacePresentModesKHR", result);
    }

    // vsync면 FIFO(모든 장치가 지원), 아니면 IMMEDIATE → MAILBOX → FIFO다(UE
    // VulkanSwapChain.cpp:477–493).
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (!record.vsync) {
        const VkPresentModeKHR order[] = {VK_PRESENT_MODE_IMMEDIATE_KHR,
                                          VK_PRESENT_MODE_MAILBOX_KHR};
        bool found = false;
        for (const VkPresentModeKHR wanted : order) {
            for (uint32 index = 0; index < modeCount && !found; ++index) {
                if (modes[index] == wanted) {
                    presentMode = wanted;
                    found = true;
                }
            }
        }
    }

    uint32 imageCount = RequestedSwapChainImages > capabilities.minImageCount
                            ? RequestedSwapChainImages
                            : capabilities.minImageCount;
    if (capabilities.maxImageCount != 0 && imageCount > capabilities.maxImageCount) {
        imageCount = capabilities.maxImageCount;
    }

    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if ((capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0) {
        for (uint32 bit = 1; bit != 0 && bit <= capabilities.supportedCompositeAlpha; bit <<= 1) {
            if ((capabilities.supportedCompositeAlpha & bit) != 0) {
                alpha = static_cast<VkCompositeAlphaFlagBitsKHR>(bit);
                break;
            }
        }
    }

    const VkSwapchainKHR previous = record.swapchain;
    VkSwapchainCreateInfoKHR info = {};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = record.surface;
    info.minImageCount = imageCount;
    info.imageFormat = chosen.Value().format;
    info.imageColorSpace = chosen.Value().colorSpace;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = capabilities.currentTransform;
    info.compositeAlpha = alpha;
    info.presentMode = presentMode;
    info.clipped = VK_TRUE;
    info.oldSwapchain = previous;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    result = functions_.vkCreateSwapchainKHR(device_, &info, nullptr, &swapchain);
    DestroySwapChainImages(record, false);
    if (result != VK_SUCCESS) {
        return Fail("vkCreateSwapchainKHR", result);
    }

    record.swapchain = swapchain;
    record.extent = extent;
    record.imageFormat = chosen.Value().format;
    uint32 count = MaxSwapChainImages;
    result = functions_.vkGetSwapchainImagesKHR(device_, swapchain, &count, record.images);
    if (result != VK_SUCCESS) {
        DestroySwapChainImages(record, false);
        return Fail("vkGetSwapchainImagesKHR", result);
    }

    record.imageCount = count;
    for (uint32 index = 0; index < count; ++index) {
        VkSemaphoreCreateInfo semaphore = {};
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        result =
            functions_.vkCreateSemaphore(device_, &semaphore, nullptr, &record.renderDone[index]);
        if (result != VK_SUCCESS) {
            record.renderDone[index] = VK_NULL_HANDLE;
            DestroySwapChainImages(record, false);
            return Fail("vkCreateSemaphore", result);
        }
    }

    record.outOfDate = false;
    return Result<void>::Success();
}

Result<void> VulkanDevice::RecreateSwapChain(SwapChainRecord& record) noexcept {
    // present의 semaphore 대기까지 끝난 뒤에 앞 객체를 놓는다(fence는 present를 덮지 않는다).
    (void)functions_.vkQueueWaitIdle(queue_);
    if (record.surfaceLost) {
        // 같은 창에 surface를 겹쳐 만들지 않도록 swapchain과 surface를 먼저 파괴한다.
        DestroySwapChainImages(record, false);
        if (record.surface != VK_NULL_HANDLE) {
            functions_.vkDestroySurfaceKHR(instance_, record.surface, nullptr);
            record.surface = VK_NULL_HANDLE;
        }

        const VkResult result = CreateSurface(functions_, instance_, record.native.window,
                                              record.native.instance, record.surface);
        if (result != VK_SUCCESS) {
            record.surface = VK_NULL_HANDLE;
            record.broken = true;
            return Fail("CreateSurface", result);
        }

        record.surfaceLost = false;
    }

    auto built = BuildSwapChain(record);
    record.broken = !built;
    return built;
}

Result<SwapChainHandle> VulkanDevice::CreateSwapChain(const SwapChainDesc& desc) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<SwapChainHandle>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    if (desc.surface.window == nullptr || desc.width == 0 || desc.height == 0 ||
        !IsValidSwapChainColorSpace(desc.colorSpace) ||
        !IsValidSwapChainBufferCount(desc.bufferCount)) {
        return Result<SwapChainHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (!swapchainExtension_) {
        auto failed = FailCode("CreateSwapChain", ErrorCode::Unsupported,
                               "VK_KHR_swapchain or the platform surface extension is missing");
        return Result<SwapChainHandle>::Failure(failed.Error());
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<SwapChainHandle>::Failure(reserved.Error());
    }

    SwapChainRecord record;
    record.native = desc.surface;
    record.width = desc.width;
    record.height = desc.height;
    record.vsync = desc.vsync;
    record.colorSpace = desc.colorSpace;
    VkResult result = CreateSurface(functions_, instance_, desc.surface.window,
                                    desc.surface.instance, record.surface);
    if (result != VK_SUCCESS) {
        return FailWith<SwapChainHandle>("CreateSurface", result);
    }

    VkBool32 presentable = VK_FALSE;
    result = functions_.vkGetPhysicalDeviceSurfaceSupportKHR(physical_, queueFamily_,
                                                             record.surface, &presentable);
    if (result != VK_SUCCESS || presentable != VK_TRUE) {
        functions_.vkDestroySurfaceKHR(instance_, record.surface, nullptr);
        auto failed = FailCode("vkGetPhysicalDeviceSurfaceSupportKHR", ErrorCode::Unsupported,
                               "the graphics queue cannot present to this surface");
        return Result<SwapChainHandle>::Failure(failed.Error());
    }

    auto target = CreateSwapChainTarget(record);
    if (!target) {
        functions_.vkDestroySurfaceKHR(instance_, record.surface, nullptr);
        return Result<SwapChainHandle>::Failure(target.Error());
    }

    auto built = BuildSwapChain(record);
    if (!built) {
        DestroySwapChainTarget(record);
        functions_.vkDestroySurfaceKHR(instance_, record.surface, nullptr);
        return Result<SwapChainHandle>::Failure(built.Error());
    }

    auto added = swapChains_.TryAdd(Move(record));
    if (!added) {
        DestroySwapChainTarget(record);
        DestroySwapChainImages(record, false);
        functions_.vkDestroySurfaceKHR(instance_, record.surface, nullptr);
        return Result<SwapChainHandle>::Failure(added.Error());
    }

    return Result<SwapChainHandle>::Success(SwapChainHandle{added.Value()});
}

Result<void> VulkanDevice::ResizeSwapChain(SwapChainHandle handle, uint32 width,
                                           uint32 height) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (width == 0 || height == 0 || recording_) {
        return Result<void>::Failure(recording_ ? ErrorCode::Busy : ErrorCode::InvalidArgument);
    }

    // 중간 이미지·swapchain 이미지를 쓰는 GPU 작업과 present가 모두 끝난 뒤 다시 만든다.
    auto idle = WaitIdleLocked();
    if (!idle) {
        return idle;
    }

    (void)functions_.vkQueueWaitIdle(queue_);
    record = swapChains_.Find(handle.slot);
    return RebuildSwapChain(*record, width, height, record->colorSpace);
}

Result<void> VulkanDevice::RebuildSwapChain(SwapChainRecord& record, uint32 width, uint32 height,
                                            SwapChainColorSpace colorSpace) noexcept {
    DestroySwapChainTarget(record);
    record.width = width;
    record.height = height;
    record.colorSpace = colorSpace;
    record.broken = true;
    auto target = CreateSwapChainTarget(record);
    if (!target) {
        return target;
    }

    return RecreateSwapChain(record);
}

Result<void> VulkanDevice::SetSwapChainColorSpace(SwapChainHandle handle,
                                                  SwapChainColorSpace colorSpace) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (recording_ || !IsValidSwapChainColorSpace(colorSpace)) {
        return Result<void>::Failure(recording_ ? ErrorCode::Busy : ErrorCode::InvalidArgument);
    }

    if (record->colorSpace == colorSpace) {
        return Result<void>::Success();
    }

    // 받지 않는 색 공간이면 지금 swapchain을 건드리지 않고 거절한다.
    if (record->surface != VK_NULL_HANDLE && !record->surfaceLost) {
        auto supported = ChooseSurfaceFormat(record->surface, colorSpace);
        if (!supported) {
            return Result<void>::Failure(supported.Error());
        }
    }

    auto idle = WaitIdleLocked();
    if (!idle) {
        return idle;
    }

    (void)functions_.vkQueueWaitIdle(queue_);
    record = swapChains_.Find(handle.slot);
    const SwapChainColorSpace previous = record->colorSpace;
    auto changed = RebuildSwapChain(*record, record->width, record->height, colorSpace);
    if (!changed) {
        // 되돌리지 못하면 broken이 남아 다음 ResizeSwapChain이 다시 만든다.
        auto restored = RebuildSwapChain(*record, record->width, record->height, previous);
        (void)restored;
    }

    return changed;
}

// Vulkan에는 화면의 휘도와 원색을 묻는 공통 확장이 없다. surface가 HDR10을 받는지만 알린다.
Result<SwapChainDisplay> VulkanDevice::QuerySwapChainDisplay(SwapChainHandle handle) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<SwapChainDisplay>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    const SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return Result<SwapChainDisplay>::Failure(ErrorCode::StaleHandle);
    }

    if (record->surface == VK_NULL_HANDLE || record->surfaceLost) {
        return Result<SwapChainDisplay>::Failure(ErrorCode::NotFound);
    }

    auto hdr10 = ChooseSurfaceFormat(record->surface, SwapChainColorSpace::Hdr10);
    if (!hdr10 && hdr10.Error() != ErrorCode::Unsupported) {
        return Result<SwapChainDisplay>::Failure(hdr10.Error());
    }

    SwapChainDisplay display;
    display.hdr = hdr10.IsOk();
    return Result<SwapChainDisplay>::Success(display);
}

void VulkanDevice::Retire(SwapChainHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    SwapChainRecord* record = swapChains_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    // 중간 이미지·swapchain·surface·semaphore를 마지막 사용 fence 뒤에(그리고 present가 끝나도록
    // queue idle 뒤에) 놓는다. 기록 중인 프레임이 이 swapchain에 그리고 있으면 present만 생략된다.
    Retired entry;
    entry.image = record->target;
    entry.view = record->targetView;
    entry.framebuffer = record->framebuffer;
    entry.attachmentView = record->rawView;
    entry.rawFramebuffer = record->rawFramebuffer;
    entry.memory = record->targetMemory;
    entry.swapchain = record->swapchain;
    entry.surface = record->surface;
    for (uint32 index = 0; index < MaxSwapChainImages; ++index) {
        if (record->renderDone[index] != VK_NULL_HANDLE) {
            entry.semaphores[entry.semaphoreCount++] = record->renderDone[index];
        }
    }

    entry.presentIdle = true;
    RetireEntry(Move(entry));
    auto removed = swapChains_.TryRemove(handle.slot);
    (void)removed;
}

Result<void> VulkanDevice::RecordPresentBlit(SwapChainRecord& record, uint32& imageIndex,
                                             VkSemaphore& acquired) noexcept {
    // 중간 이미지는 blit 원본으로 쉰다(다음 패스가 TRANSFER 뒤에서 그리기로 바꾼다).
    Barrier(frame_, record.target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    if (record.broken) {
        return FailCode("EndFrame", ErrorCode::DependencyFailed,
                        "swap chain has no images; present skipped");
    }

    if (record.outOfDate || record.surfaceLost || record.swapchain == VK_NULL_HANDLE) {
        auto rebuilt = RecreateSwapChain(record);
        if (!rebuilt) {
            return rebuilt;
        }
    }

    auto semaphore = TakeAcquireSemaphore();
    if (!semaphore) {
        return Result<void>::Failure(semaphore.Error());
    }

    uint32 index = 0;
    VkResult result = VK_ERROR_OUT_OF_DATE_KHR;
    // OUT_OF_DATE·SURFACE_LOST는 다시 만들고 한 번 더 얻는다(UE는 최대 4회,
    // VulkanViewport.cpp:198–228).
    for (uint32 attempt = 0; attempt < 2; ++attempt) {
        result = functions_.vkAcquireNextImageKHR(device_, record.swapchain,
                                                  NumericLimits<uint64>::Max(), semaphore.Value(),
                                                  VK_NULL_HANDLE, &index);
        if (result != VK_ERROR_OUT_OF_DATE_KHR && result != VK_ERROR_SURFACE_LOST_KHR) {
            break;
        }

        record.surfaceLost = result == VK_ERROR_SURFACE_LOST_KHR;
        auto rebuilt = RecreateSwapChain(record);
        if (!rebuilt) {
            // 실패한 acquire는 semaphore를 신호하지 않으므로 바로 다시 쓸 수 있다.
            ReturnAcquireSemaphore(semaphore.Value(), 0);
            return rebuilt;
        }
    }

    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        ReturnAcquireSemaphore(semaphore.Value(), 0);
        return Fail("vkAcquireNextImageKHR", result);
    }

    const VkImage image = record.images[index];
    // semaphore 대기 단계(TRANSFER)와 사슬을 잇도록 TRANSFER에서 전이한다.
    Barrier(frame_, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 1,
            VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageBlit region = {};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.srcOffsets[1] = {static_cast<int32>(record.width), static_cast<int32>(record.height), 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstOffsets[1] = {static_cast<int32>(record.extent.width),
                            static_cast<int32>(record.extent.height), 1};
    const bool sameSize =
        record.extent.width == record.width && record.extent.height == record.height;
    functions_.vkCmdBlitImage(frame_, record.target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region,
                              sameSize ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    Barrier(frame_, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, 0,
            1);
    imageIndex = index;
    acquired = semaphore.Value();
    return Result<void>::Success();
}

} // namespace rocks::graphics::vulkan
