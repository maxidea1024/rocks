#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/StatsBoard.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Renderer/VirtualShadowMeshInputs.h>

namespace rocks::graphics {
class Device;
struct DeviceLimits;
} // namespace rocks::graphics

namespace rocks::render {

class ShaderSet;
struct LightGridPipelines;
struct VirtualShadowPageBuffers;

// 항목 용량의 시작 값과 상한이다. 항목 하나는 버퍼 둘에 28 byte를 쓴다.
inline constexpr uint32 VirtualShadowMeshInitialItems = 1u << 14;
inline constexpr uint32 VirtualShadowMeshMaxItems = 1u << 22;

// (그리기, 창 크기) 자리가 slots개일 때 이 장치에 담을 수 있는 항목의 수다. 자리의 머리도 들어가지
// 않으면 0이다.
ROCKS_RENDERER_API uint32 VirtualShadowMeshItemLimit(const graphics::DeviceLimits& limits,
                                                     uint32 slots) noexcept;

// 화면 하나의 입력이다. 모두 이 그래프의 것이다.
struct VirtualShadowMeshViewInputs {
    // VirtualShadowMeshDraws::View의 결과다. HasWork가 참이어야 한다.
    VirtualShadowMeshDrawView draws;
    // 그리기마다 하나다.
    Span<const VirtualShadowMeshTemplate> templates;
    // GPU Scene과 인스턴스 묶음의 값(RGBA32Float)이다.
    GraphBufferView scene;
    GraphBufferView instanceGroups;
    // 페이지 관리의 자원이다. FinishView와 MergeView 사이에 부른다. HZB가 있으면 막는 물체에
    // 가려진 것을 거른다(11장). 그래서 이 화면의 Polyte를 모두 그린 뒤에 불러야 한다.
    const VirtualShadowPageBuffers* pages = nullptr;
    uint32 poolPages = 0;
    // 화면 카메라의 world 위치(cm)다.
    Vec3d camera;
    // 앞쪽 합을 구하는 CS들이다.
    const LightGridPipelines* scans = nullptr;
};

// 화면 하나의 결과다. 그리기 draw를 창 크기 size로 그리는 자리는 draw × 3 + size다.
struct VirtualShadowMeshList {
    // 자리 slot의 인자(DrawIndexed)는 VirtualShadowMeshArgumentOffset(slot)에 있다.
    GraphBuffer arguments;
    // 정점 셰이더가 instanceIndices 자리에서 읽는 목록(R32Uint)이다.
    GraphBuffer instanceBuffer;
    GraphBufferView instances;
};

// 간접 인자 버퍼에서 자리 slot의 시작 byte다.
ROCKS_RENDERER_API uint64 VirtualShadowMeshArgumentOffset(uint32 slot) noexcept;

// 보통 메시를 그릴 페이지마다 나눠 간접 그리기 인자와 인스턴스 목록을 만든다
// (Docs/Design/VirtualShadows 5.5절). 항목의 용량은 GPU가 센 수를 몇 프레임 뒤에 읽어 늘린다.
//
// 사용 예(렌더 lane, 프레임마다):
//   meshes.Collect(device);
//   meshes.RequestReadback(frame);                        // 그래프 기록 전
//   auto begun = meshes.BeginFrame(frame, viewCount);
//   for (화면마다) {
//       ... pages.FinishView(frame, marks) ...
//       auto list = meshes.AddView(frame, inputs);        // 후보가 있을 때만
//       ... 그리기마다 창 크기 셋을 DrawIndexedIndirect로 그린다 ...
//       ... pages.MergeView(frame) ...
//   }
//   auto ended = meshes.EndFrame(frame);
//
// 스레드: 렌더 lane 전용이다.
class VirtualShadowMeshGpu {
public:
    ROCKS_RENDERER_API explicit VirtualShadowMeshGpu(Allocator& allocator) noexcept;
    VirtualShadowMeshGpu(const VirtualShadowMeshGpu&) = delete;
    VirtualShadowMeshGpu& operator=(const VirtualShadowMeshGpu&) = delete;

    // 셰이더를 연다. 오류: 이 장치의 셰이더 집합에 없으면 NotFound(가상 그림자를 쓰지 못하는
    // 장치).
    ROCKS_RENDERER_API Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.cull.map != nullptr;
    }

    // 다 온 수를 읽어 용량을 늘린다. 상한을 넘으면 Warning을 한 번 낸다.
    ROCKS_RENDERER_API void Collect(graphics::Device& device) noexcept;

    // 직전 그래프의 수를 장치에 요청한다. 장치가 기록 중이 아닐 때 부른다.
    ROCKS_RENDERER_API void RequestReadback(const SceneGpuFrame& frame) noexcept;

    // viewCount는 이 프레임에 AddView를 부를 수 있는 횟수(1 이상)다. 오류: 열지 않았거나 화면이
    // 없으면 InvalidArgument, 그래프 오류.
    ROCKS_RENDERER_API Result<void> BeginFrame(const SceneGpuFrame& frame,
                                               uint32 viewCount) noexcept;

    // 화면 하나의 목록을 만든다. 용량을 넘은 항목은 그려지지 않는다. 오류: 입력이 모자라거나
    // BeginFrame에 준 횟수를 넘으면 InvalidArgument, 장치에 담을 수 없으면 CapacityExceeded, 그
    // 밖에는 그래프와 할당 오류다.
    ROCKS_RENDERER_API Result<VirtualShadowMeshList>
    AddView(const SceneGpuFrame& frame, const VirtualShadowMeshViewInputs& inputs) noexcept;

    ROCKS_RENDERER_API Result<void> EndFrame(const SceneGpuFrame& frame) noexcept;

    // 진행 중인 readback을 놓는다.
    ROCKS_RENDERER_API void Release(graphics::Device& device,
                                    Array<RenderHandle>& retired) noexcept;

    // 지금 용량이다. 다음 AddView부터 쓴다.
    uint32 Capacity() const noexcept {
        return capacity_;
    }

    // 다음 프레임의 용량을 정한다. 시험이 넘치는 자리를 만들 때 쓴다.
    void SetCapacity(uint32 items) noexcept {
        capacity_ = items;
    }

    // 가장 최근에 읽은 프레임에서 화면 하나가 넣으려 한 항목의 최댓값이다.
    uint32 WantedItems() const noexcept {
        return wanted_;
    }

    // 가장 최근에 읽은 프레임에서 막는 물체에 가려져 버린 수다. 화면을 모두 더한 것이고, 물체
    // 하나가 닿는 맵과 mip마다 하나로 센다.
    uint32 HiddenItems() const noexcept {
        return hidden_;
    }

private:
    struct Shaders {
        PostShaderPass cull;
        PostShaderPass arguments;
        PostShaderPass sort;
    };

    void ReportOverflow(uint32 limit) noexcept;

    Allocator* allocator_;
    Shaders shaders_;
    // 이 프레임의 것이다.
    GraphTextureView boardView_;
    uint32 viewCount_ = 0;
    uint32 views_ = 0;
    uint32 frameCapacity_ = 0;
    // 화면마다 한 줄이다. 칸은 넣으려 한 항목의 수와 가려져 버린 수다.
    StatsBoard board_;
    uint32 capacity_ = VirtualShadowMeshInitialItems;
    uint32 wanted_ = 0;
    uint32 hidden_ = 0;
    bool overflowReported_ = false;
};

} // namespace rocks::render
