#pragma once

#include <Core/Containers/Span.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::graphics {

// Vulkan 장치 생성 때 켜 달라는 확장을 내는 쪽이다(Docs/Design/Renderer 50.7절 UP3a2 — 외부 SDK
// 플러그인, 예: DLSS의 NGX 요구 확장). 이름 문자열은 등록 동안 살아 있어야 한다.
class VulkanExtensionProvider {
public:
    // 켜 달라는 instance 확장 이름을 out에 넣고 넣은 수를 돌려준다(out 크기를 넘지 않는다).
    virtual uint32 InstanceExtensions(Span<const char*> out) noexcept = 0;

    // 켜 달라는 device 확장 이름을 out에 넣고 넣은 수를 돌려준다. instance·physicalDevice는
    // VkInstance·VkPhysicalDevice다(장치를 고른 뒤 묻는다 — NGX
    // GetFeatureDeviceExtensionRequirements).
    virtual uint32 DeviceExtensions(void* instance, void* physicalDevice,
                                    Span<const char*> out) noexcept = 0;

    // 켜 달라는 device 기능을 장치 생성의 기능 사슬에 더한다(Renderer 50.8절 UP4a — XeSS
    // xessVKGetRequiredDeviceFeatures). *features는 사슬 머리(VkPhysicalDeviceFeatures2*)이고,
    // provider는 사슬 안 구조의 칸을 켜거나 구조를 붙인 뒤 새 머리를 *features에 둔다. 붙인 구조는
    // 장치 생성 동안 살아 있어야 한다. 기본은 아무것도 하지 않는다(확장 이름만 필요한 provider).
    // 이 provider가 낸 device 확장이 하나라도 켜지지 않았으면 부르지 않는다(RenderBase 개정 92 —
    // 켜지 않은 확장의 기능 구조를 사슬에 붙이면 vkCreateDevice가 잘못된 사용이다).
    virtual void PatchDeviceFeatures(void* instance, void* physicalDevice,
                                     void** features) noexcept {
        (void)instance;
        (void)physicalDevice;
        (void)features;
    }

protected:
    ~VulkanExtensionProvider() = default;
};

// 등록부가 갖는 provider 수의 상한이다.
inline constexpr uint32 MaxVulkanExtensionProviders = 8;
// 기능 사슬 고치기 전 확인에서 provider 하나가 내는 device 확장 이름의 상한이다(넘는 이름은 보지
// 않는다 — 장치 생성의 모음 상한과 같은 자른 규칙).
inline constexpr uint32 MaxVulkanProviderDeviceExtensions = 32;

// 호스트가 HostServices에 올리는 Vulkan 확장 요청 등록부다(UE IVulkanDynamicRHI 정적
// AddEnabledInstanceExtensionsAndLayers·AddEnabledDeviceExtensionsAndLayers 대응 — Rocks는 전역
// 대신 호스트 서비스, GraphicsBackendRegistry와 같은 꼴). 플러그인 모듈 Startup이 provider를 넣고
// Shutdown이 뺀다. 호스트는 DeviceDesc::vulkanExtensions로 Vulkan 장치 생성에 준다. 등록·조회는
// 로더 스레드, 장치 생성은 그 뒤 같은 호스트가 한다(동시에 바꾸지 않는다).
//
// 사용 예:
//   // 호스트:
//   VulkanExtensionRequests requests;
//   (void)loader.Services().Register(requests);
//   desc.vulkanExtensions = &requests;
//   // 플러그인 Startup:
//   if (auto* requests = context.Services().Find<VulkanExtensionRequests>()) {
//       (void)requests->Add(provider_);
//   }
class VulkanExtensionRequests final {
public:
    // provider를 넣는다. 오류: 이미 있으면 AlreadyRegistered, MaxVulkanExtensionProviders개가
    // 차 있으면 CapacityExceeded.
    Result<void> Add(VulkanExtensionProvider& provider) noexcept {
        for (uint32 index = 0; index < count_; ++index) {
            if (providers_[index] == &provider) {
                return Result<void>::Failure(ErrorCode::AlreadyRegistered);
            }
        }

        if (count_ == MaxVulkanExtensionProviders) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        providers_[count_++] = &provider;
        return Result<void>::Success();
    }

    // provider를 뺀다(없으면 아무것도 하지 않는다). 나머지 순서는 유지한다.
    void Remove(VulkanExtensionProvider& provider) noexcept {
        for (uint32 index = 0; index < count_; ++index) {
            if (providers_[index] == &provider) {
                for (uint32 next = index + 1; next < count_; ++next) {
                    providers_[next - 1] = providers_[next];
                }

                providers_[--count_] = nullptr;
                return;
            }
        }
    }

    uint32 ProviderCount() const noexcept {
        return count_;
    }

    // 넣은 순서대로 provider들의 instance 확장을 out에 모으고 수를 돌려준다(넘치면 자른다 —
    // provider가 남은 칸보다 큰 수를 돌려줘도 남은 칸까지만 센다).
    uint32 CollectInstance(Span<const char*> out) const noexcept {
        uint32 written = 0;
        for (uint32 index = 0; index < count_ && written < out.Size(); ++index) {
            const Span<const char*> rest(out.Data() + written, out.Size() - written);
            written += Clamp(providers_[index]->InstanceExtensions(rest), rest.Size());
        }

        return written;
    }

    // 넣은 순서대로 provider들의 device 확장을 out에 모으고 수를 돌려준다(넘치면 자른다).
    uint32 CollectDevice(void* instance, void* physicalDevice,
                         Span<const char*> out) const noexcept {
        uint32 written = 0;
        for (uint32 index = 0; index < count_ && written < out.Size(); ++index) {
            const Span<const char*> rest(out.Data() + written, out.Size() - written);
            written += Clamp(providers_[index]->DeviceExtensions(instance, physicalDevice, rest),
                             rest.Size());
        }

        return written;
    }

    // 넣은 순서대로 provider들이 기능 사슬(features — 머리 포인터의 주소)을 고치게 한다. 자기
    // device 확장(DeviceExtensions를 다시 묻는다)이 모두 enabled 안에 있는 provider만 부르고,
    // 건너뛴 provider 수를 돌려준다(호출자가 Warning — RenderBase 개정 92). enabled는 장치 생성에
    // 켠 확장 이름이다.
    //
    // 사용 예(Vulkan 장치 생성):
    //   void* chain = &enabled2;
    //   const uint32 skipped = requests.PatchDeviceFeatures(
    //       instance, physical, Span<const char* const>(enabled, enabledCount), &chain);
    uint32 PatchDeviceFeatures(void* instance, void* physicalDevice,
                               Span<const char* const> enabled, void** features) const noexcept {
        uint32 skipped = 0;
        for (uint32 index = 0; index < count_; ++index) {
            const char* names[MaxVulkanProviderDeviceExtensions] = {};
            const uint32 count = Clamp(providers_[index]->DeviceExtensions(
                                           instance, physicalDevice, Span<const char*>(names)),
                                       MaxVulkanProviderDeviceExtensions);
            bool all = true;
            for (uint32 name = 0; name < count && all; ++name) {
                all = names[name] == nullptr || Contains(enabled, names[name]);
            }

            if (!all) {
                ++skipped;
                continue;
            }

            providers_[index]->PatchDeviceFeatures(instance, physicalDevice, features);
        }

        return skipped;
    }

private:
    static uint32 Clamp(uint32 count, usize limit) noexcept {
        return count < limit ? count : static_cast<uint32>(limit);
    }

    static bool Contains(Span<const char* const> enabled, const char* name) noexcept {
        for (const char* candidate : enabled) {
            if (candidate != nullptr && StringView(candidate) == StringView(name)) {
                return true;
            }
        }

        return false;
    }

    VulkanExtensionProvider* providers_[MaxVulkanExtensionProviders] = {};
    uint32 count_ = 0;
};

} // namespace rocks::graphics

ROCKS_DECLARE_HOST_SERVICE(rocks::graphics::VulkanExtensionRequests, ROCKS_GRAPHICS_API)
