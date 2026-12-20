#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Graphics/VulkanExtensionRequests.h>

#include "NvidiaDlssSettings.h"

// DLSS가 요구하는 Vulkan 확장을 Vulkan 장치 생성에 내는 provider다(Docs/Design/Renderer 50.7절
// UP3a2· UP3d — NGX NVSDK_NGX_VULKAN_GetFeatureInstanceExtensionRequirements·
// GetFeatureDeviceExtensionRequirements, 폐기된 RequiredExtensions는 쓰지 않는다). 이름은 NGX가 준
// 배열을 이 객체 칸에 복사해 둔다(장치 생성 동안 산다).
//
// 사용 예(모듈 Startup):
//   NvidiaDlssVulkanExtensions provider_{identity_};   // 모듈 멤버 — 신원이 있을 때만 넣는다
//   (void)requests->Add(provider_);
namespace rocks::dlss {

class NvidiaDlssVulkanExtensions final : public graphics::VulkanExtensionProvider {
public:
    // identity는 모듈이 갖는 신원이다(이 객체보다 오래 산다).
    explicit NvidiaDlssVulkanExtensions(const NvidiaDlssIdentity& identity) noexcept;

    NvidiaDlssVulkanExtensions(const NvidiaDlssVulkanExtensions&) = delete;
    NvidiaDlssVulkanExtensions& operator=(const NvidiaDlssVulkanExtensions&) = delete;

    // NGX 질의가 실패하면 0개와 Warning이다(DLSS 초기화가 그 장치에서 실패해 쓸 수 없음으로
    // 알린다).
    uint32 InstanceExtensions(Span<const char*> out) noexcept override;
    uint32 DeviceExtensions(void* instance, void* physicalDevice,
                            Span<const char*> out) noexcept override;

private:
    // 한 질의의 이름 칸 수와 이름 byte(VK_MAX_EXTENSION_NAME_SIZE)다.
    static constexpr uint32 MaxNames = 16;
    static constexpr uint32 NameBytes = 256;

    struct Names {
        char names[MaxNames][NameBytes] = {};
        uint32 count = 0;
    };

    // NGX 배열(properties — VkExtensionProperties count개)을 names에 복사하고 out에 넣은 수다.
    static uint32 Store(Names& names, uint32 count, const void* properties, Span<const char*> out,
                        const char* what) noexcept;

    const NvidiaDlssIdentity* identity_ = nullptr;
    Names instance_;
    Names device_;
};

} // namespace rocks::dlss
