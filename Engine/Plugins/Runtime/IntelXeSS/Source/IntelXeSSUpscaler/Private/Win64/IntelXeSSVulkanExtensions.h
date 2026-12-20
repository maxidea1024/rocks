#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Graphics/VulkanExtensionRequests.h>

#include "IntelXeSSApi.h"
#include "IntelXeSSLibrary.h"

// XeSS가 요구하는 Vulkan 확장과 장치 기능을 Vulkan 장치 생성에 내는 provider다(Docs/Design/Renderer
// 50.8절 UP4a·UP4d — xessVKGetRequiredInstanceExtensions·GetRequiredDeviceExtensions·
// GetRequiredDeviceFeatures). 처음 질의 때 라이브러리를 연다(없으면 0개 — 사유는 라이브러리가 Info
// 한 번). 이름은 이 객체 칸에 복사해 둔다(장치 생성 동안 산다).
//
// 사용 예(모듈 Startup):
//   IntelXeSSVulkanExtensions provider_{library_};   // 모듈 멤버
//   (void)requests->Add(provider_);
namespace rocks::xess {

class IntelXeSSVulkanExtensions final : public graphics::VulkanExtensionProvider {
public:
    // library는 모듈이 갖는 라이브러리다(이 객체보다 오래 산다).
    explicit IntelXeSSVulkanExtensions(IntelXeSSLibrary& library) noexcept;

    IntelXeSSVulkanExtensions(const IntelXeSSVulkanExtensions&) = delete;
    IntelXeSSVulkanExtensions& operator=(const IntelXeSSVulkanExtensions&) = delete;

    // XeSS 질의가 실패하면 0개와 Info다(XeSS가 그 장치에서 쓸 수 없음으로 판정된다). 요구 API
    // 판이 Rocks 요청 판(1.1)보다 높으면 Warning이고 instance·device 확장 모두 0개다(그 판의 기능
    // 구조를 1.1 장치 사슬에 붙일 수 없다 — 50.8절 UP4e).
    uint32 InstanceExtensions(Span<const char*> out) noexcept override;
    uint32 DeviceExtensions(void* instance, void* physicalDevice,
                            Span<const char*> out) noexcept override;
    // XeSS가 기능 사슬을 고친다(지원되는 것만 — XeSS 계약). 직전 device 확장 질의가 성공했을 때만
    // 고친다(질의가 실패한 장치에 XeSS 기능을 켜면 vkCreateDevice가 실패한다). 실패는 Info이고
    // 사슬은 그대로다.
    void PatchDeviceFeatures(void* instance, void* physicalDevice,
                             void** features) noexcept override;

    // 마지막 Vulkan 장치 생성이 XeSS 확장·기능을 켰는가(기능 사슬 고치기가 성공했다 — 확장이 모두
    // 켜진 provider만 고친다)다. 거짓이면 그 Vulkan 장치에서 XeSS는 Unsupported다(50.8절 개정
    // 517).
    bool VulkanDeviceReady() const noexcept {
        return featuresPatched_;
    }

private:
    // 한 질의의 이름 칸 수와 이름 byte(VK_MAX_EXTENSION_NAME_SIZE)다.
    static constexpr uint32 MaxNames = 16;
    static constexpr uint32 NameBytes = 256;

    struct Names {
        char names[MaxNames][NameBytes] = {};
        uint32 count = 0;
    };

    const IntelXeSSFunctions* Functions() noexcept;
    static uint32 Store(Names& names, uint32 count, const char* const* list, Span<const char*> out,
                        const char* what) noexcept;

    IntelXeSSLibrary* library_ = nullptr;
    IntelXeSSFunctions functions_;
    Names instance_;
    Names device_;
    // XeSS 요구 API 판이 Rocks 판 이하인가(InstanceExtensions가 정한다)다.
    bool apiSupported_ = true;
    // 직전 DeviceExtensions 질의가 성공했는가다.
    bool deviceListed_ = false;
    // 직전 장치 생성의 기능 사슬을 XeSS가 고쳤는가다(DeviceExtensions가 지운다).
    bool featuresPatched_ = false;
};

} // namespace rocks::xess
