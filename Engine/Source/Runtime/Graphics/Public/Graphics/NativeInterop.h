#pragma once

#include <Base/Types.h>

// 외부 SDK(DLSS 등)가 장치·명령 목록·자원을 직접 쓰게 하는 native 접근이다(Docs/Design/Renderer
// 50.7절 UP3a1 — UE ID3D12DynamicRHI·IVulkanDynamicRHI의 RHIGetDevice·RHIGetCommandQueue·
// RHIGetGraphicsCommandList·RHIGetResource·RHIGetVkImage 대응). 칸은 backend 타입을 void*로 담고,
// 쓰는 쪽이 api를 보고 그 타입으로 바꾼다. 쓰지 않는 칸은 null·0이다.
//
// 사용 예(외부 기록 compute pass — 그래프 pass 표시 NeverParallel):
//   auto native = commands.BeginNativeCommands();
//   if (native) {
//       auto color = commands.GetNativeTexture(colorTexture);
//       if (native.Value().api == graphics::NativeApi::D3D12) {
//           auto* list = static_cast<ID3D12GraphicsCommandList*>(native.Value().commands);
//           ... SDK 평가(list, static_cast<ID3D12Resource*>(color.Value().resource)) ...
//       }
//       commands.EndNativeCommands();
//   }
namespace rocks::graphics {

// native 칸이 담은 API다.
enum class NativeApi : uint8 {
    None,
    D3D11,
    D3D12,
    Vulkan,
    Metal
};

// 장치의 native 객체다(Device::GetNativeDevice). 장치 수명 동안 유효하다.
struct NativeDevice {
    NativeApi api = NativeApi::None;
    // ID3D11Device*·ID3D12Device*·VkDevice·id<MTLDevice>다.
    void* device = nullptr;
    // ID3D11DeviceContext*(immediate)·ID3D12CommandQueue*(graphics)·VkQueue(graphics)·
    // id<MTLCommandQueue>다.
    void* queue = nullptr;
    // Vulkan만: VkInstance·VkPhysicalDevice와 PFN_vkGetInstanceProcAddr·PFN_vkGetDeviceProcAddr다.
    void* instance = nullptr;
    void* physicalDevice = nullptr;
    void* getInstanceProcAddr = nullptr;
    void* getDeviceProcAddr = nullptr;
    // Vulkan graphics queue family 번호다.
    uint32 queueFamily = 0;
    // adapter LUID(D3D·Vulkan deviceLUID — 없으면 0)다.
    uint64 adapterLuid = 0;
};

// 텍스처 하나의 native 객체와 지금 상태다(CommandContext::GetNativeTexture). 값은 그 호출 시점의
// 기록 안 상태이고 handle이 살아 있는 동안 객체가 유효하다.
struct NativeTexture {
    // ID3D11Resource*·ID3D12Resource*·VkImage·id<MTLTexture>다(view handle이면 원 텍스처의 자원).
    void* resource = nullptr;
    // Vulkan·Metal만: 이 handle의 기본 image view(view handle이면 그 view, Metal은
    // id<MTLTexture>)다.
    void* view = nullptr;
    // 보기 형식이다(DXGI_FORMAT·VkFormat·MTLPixelFormat — view handle이면 view 형식, typeless
    // 자원도 읽는 형식).
    uint32 format = 0;
    uint32 width = 0;
    uint32 height = 0;
    // handle이 가리키는 mip·slice 범위다(view가 아니면 전체).
    uint32 firstMip = 0;
    uint32 mipCount = 0;
    uint32 firstSlice = 0;
    uint32 sliceCount = 0;
    // 첫 subresource의 지금 상태다(D3D12_RESOURCE_STATES·VkImageLayout — D3D11·Metal은 0).
    uint32 state = 0;
};

// 외부 기록에 쓰는 native 명령 목록이다(CommandContext::BeginNativeCommands — EndNativeCommands까지
// 유효).
struct NativeCommands {
    NativeApi api = NativeApi::None;
    // ID3D11DeviceContext*(immediate — D3D11 deferred context는 SDK가 받지 않는다)·
    // ID3D12GraphicsCommandList*·VkCommandBuffer·id<MTLCommandBuffer>(열린 encoder
    // 없음 — 외부 코드는 자기가 연 encoder를 닫는다)다.
    void* commands = nullptr;
};

} // namespace rocks::graphics
