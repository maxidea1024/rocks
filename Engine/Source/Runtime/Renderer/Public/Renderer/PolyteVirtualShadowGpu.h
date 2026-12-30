#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/PolyteVirtualShadowBatch.h>

namespace rocks::render {

class SharedConstantBindings;
class VirtualShadowMapList;
struct PolyteBinding;
struct SceneGpuFrame;
struct VirtualShadowPageBuffers;

// 화면 하나의 입력이다. 모두 이 그래프의 것이다.
struct PolyteVirtualShadowDrawInputs {
    const PolyteBinding* meshes = nullptr;
    // PolyteListInputs의 같은 이름과 같다.
    GraphBufferView scene;
    GraphBufferView skin;
    GraphBufferView instanceGroups;
    GraphBufferView instanceCustomData;
    GraphBufferView sections;
    // 페이지 관리의 목록과 자원이다. FinishView와 MergeView 사이에 그린다.
    const VirtualShadowMapList* maps = nullptr;
    const VirtualShadowPageBuffers* pages = nullptr;
    uint32 poolPages = 0;
    Span<const PolyteVirtualShadowLight> lights;
    // 페이지를 요청한 화면의 View 상수가 든 공유 상수다. 그래프를 실행할 때까지 살아야 한다.
    const SharedConstantBindings* bindings = nullptr;
};

// Polyte 메시를 가상 그림자의 풀에 그린다(Docs/Design/VirtualShadows 5.4절). 광원의 맵과 mip마다
// cluster를 고르고, 겹치는 페이지 창마다 하드웨어 래스터로 그린다. 픽셀 셰이더가 깊이를 풀에
// 원자 연산으로 쓰므로 렌더 타깃이 없다.
//
// 사용 예(렌더 lane, 프레임마다):
//   shadows.BeginFrame(frame, settings);                  // 그래프 기록 전
//   ... pages.FinishView(frame, marks) ...
//   auto drawn = shadows.AddDraws(frame, settings, inputs);
//   auto merged = pages.MergeView(frame);
//
// 스레드: 렌더 lane 전용이다.
class PolyteVirtualShadowGpu {
public:
    ROCKS_RENDERER_API explicit PolyteVirtualShadowGpu(Allocator& allocator) noexcept;
    PolyteVirtualShadowGpu(const PolyteVirtualShadowGpu&) = delete;
    PolyteVirtualShadowGpu& operator=(const PolyteVirtualShadowGpu&) = delete;

    // 엔진 셰이더에서 연다. 실패하면 닫힌 상태다. 오류: 이 장치의 집합에 없으면 NotFound, 할당
    // 실패.
    ROCKS_RENDERER_API Result<void> Open(ShaderSet& shaders,
                                         const SharedConstantSlotTable& slots) noexcept;

    bool IsOpen() const noexcept {
        return open_;
    }

    // PolyteListGpu::BeginFrame과 같다.
    ROCKS_RENDERER_API void BeginFrame(const SceneGpuFrame& frame,
                                       const PolyteSettings& settings) noexcept;

    // 광원들의 물체를 그린다. 그릴 것이 없으면 무동작이다. settings는 PolyteShadowSettingsOf의
    // 결과다. 오류: 열지 않았거나 입력이 모자라면 InvalidArgument, 할당·그래프·파이프라인 오류.
    ROCKS_RENDERER_API Result<void> AddDraws(const SceneGpuFrame& frame,
                                             const PolyteSettings& settings,
                                             const PolyteVirtualShadowDrawInputs& inputs) noexcept;

    ROCKS_RENDERER_API void Release(graphics::Device& device,
                                    Array<RenderHandle>& retired) noexcept;

    const PolyteCullGpu& Culling() const noexcept {
        return lists_.Culling();
    }

private:
    // 고정 기능과 voxel의 칸이다.
    static constexpr usize ColumnCount = 2;

    Result<void> AddRaster(const SceneGpuFrame& frame, const PolyteVirtualShadowDrawInputs& inputs,
                           const PolyteListOutput& lists) noexcept;

    Allocator* allocator_;
    PolyteListGpu lists_;
    uint32 vertices_[ColumnCount] = {};
    FullscreenPixelShader pixels_[ColumnCount];
    bool open_ = false;
};

} // namespace rocks::render
