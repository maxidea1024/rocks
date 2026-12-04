#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/GraphicsBackend.h>

namespace rocks::graphics {

// backend 하나의 장치 생성 함수다(CreateD3D11Device·CreateVulkanDevice 등과 같은 모양).
using GraphicsDeviceFactory = Result<UniquePtr<Device>> (*)(Allocator& allocator,
                                                            const DeviceDesc& desc,
                                                            DeviceCreateReport* report) noexcept;

// backend 구현 모듈 이름이다("D3D12Graphics"·"D3D11Graphics"·"OpenGLGraphics"·"VulkanGraphics").
// 구현 모듈이 없는 backend(Metal)와 범위 밖은 빈 값이다. 호스트가 그 모듈을 실행 중 적재한다.
ROCKS_GRAPHICS_API StringView BackendModuleName(Backend backend) noexcept;

// 호스트가 HostServices에 올리는 그래픽 backend 등록부다(Docs/Design/RocksStrata 16.12절 — UE RHI
// 모듈 동적 선택 대응, 오디오 AudioOutputBackendRegistry와 같은 꼴). 실행 중 backend를 고르는
// 호스트 (Rocks Strata)는 backend 모듈을 링크하지 않고 DynamicModules로 적재하므로, 그 모듈의
// Startup이 자기 칸에 장치 생성 함수를 넣고 장치를 만드는 쪽이 Factory로 꺼낸다. 서비스를 올리지
// 않은 호스트(backend를 직접 링크하는 게임·Sandbox)에는 영향이 없다. 등록·조회는 로더 스레드에서
// 한다(HostServices 계약).
//
// 사용 예:
//   // 호스트:
//   GraphicsBackendRegistry registry;
//   (void)loader.Services().Register(registry);
//   (void)loader.Load(BackendModuleName(Backend::Vulkan));
//   // backend 모듈 Startup:
//   if (auto* registry = context.Services().Find<GraphicsBackendRegistry>()) {
//       claimed_ = registry->Claim(Backend::Vulkan, &CreateVulkanDevice);
//   }
//   // 장치를 만드는 쪽:
//   GraphicsDeviceFactory create = registry->Factory(Backend::Vulkan);
//   auto device = create ? create(allocator, desc, &report) : ...;
class GraphicsBackendRegistry final {
public:
    // backend 칸이 비어 있으면 factory를 넣고 참이다. 이미 다른 factory가 있거나 범위 밖·null이면
    // 거짓이고 그대로 둔다(같은 factory면 참).
    bool Claim(Backend backend, GraphicsDeviceFactory factory) noexcept {
        const uint32 index = static_cast<uint32>(backend);
        if (index >= BackendCount || factory == nullptr) {
            return false;
        }

        if (factories_[index] != nullptr && factories_[index] != factory) {
            return false;
        }

        factories_[index] = factory;
        return true;
    }

    // backend 칸이 factory이면 비운다(모듈 Shutdown — 자기 것만 뺀다).
    void Release(Backend backend, GraphicsDeviceFactory factory) noexcept {
        const uint32 index = static_cast<uint32>(backend);
        if (index < BackendCount && factories_[index] == factory) {
            factories_[index] = nullptr;
        }
    }

    // backend의 장치 생성 함수다(없으면 nullptr — 모듈을 적재하지 않았거나 구현이 없다).
    GraphicsDeviceFactory Factory(Backend backend) const noexcept {
        const uint32 index = static_cast<uint32>(backend);
        return index < BackendCount ? factories_[index] : nullptr;
    }

private:
    GraphicsDeviceFactory factories_[BackendCount] = {};
};

} // namespace rocks::graphics

ROCKS_DECLARE_HOST_SERVICE(rocks::graphics::GraphicsBackendRegistry, ROCKS_GRAPHICS_API)
