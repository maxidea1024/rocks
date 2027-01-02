#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/FullscreenPixelShader.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/PolyteVirtualShadowBatch.h>

namespace rocks::render {

class PolyteVirtualShadowMaterials;
class SharedConstantBindings;
class VirtualShadowMapList;
struct MeshPassParameters;
struct PolyteBinding;
struct SceneGpuFrame;
struct VirtualShadowPageBuffers;
class VirtualShadowPagesGpu;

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
    // pages를 준 쪽이다. pages의 hzb가 있으면 있어야 한다. 그린 페이지의 HZB를 여기서 다시 만든다.
    VirtualShadowPagesGpu* pageManager = nullptr;
    uint32 poolPages = 0;
    Span<const PolyteVirtualShadowLight> lights;
    // 페이지를 요청한 화면의 View 상수가 든 공유 상수다. 머티리얼 칸이 있으면 View는
    // MakeVirtualShadowViewConstants의 결과이고 Scene 상수도 든다. 그래프를 실행할 때까지 살아야
    // 한다.
    const SharedConstantBindings* bindings = nullptr;
    // 셰이딩 bin 번호마다의 칸, 칸의 수, 변위 머티리얼의 칸이다(PolyteListInputs의 같은 이름과
    // 같다). materials가 null이면 머티리얼 칸을 그리지 않으므로 기본값으로 둔다.
    Span<const uint32> binColumns;
    uint32 columns = 1;
    Span<const PolyteDisplacedColumn> displaced;
    PolyteVirtualShadowMaterials* materials = nullptr;
    // 머티리얼 셰이더가 읽는 장면 자원이다. materials와 함께 준다. 그래프 arena의 것이다.
    const MeshPassParameters* materialParameters = nullptr;
    // 실행할 때 묶지 못해 건너뛴 그리기의 수를 여기에 더한다(VirtualShadowPoolTarget::failures).
    // 그래프를 실행할 때까지 살아야 한다.
    uint32* failures = nullptr;
};

// Polyte 메시를 가상 그림자의 풀에 그린다(Docs/Design/VirtualShadows 5.4절). 광원의 맵과 mip마다
// cluster를 고르고, 겹치는 페이지 창마다 작은 삼각형은 compute로(12장), 나머지는 하드웨어
// 래스터로 그린다. 셰이더가 깊이를 풀에 원자 연산으로 쓰므로 렌더 타깃이 없다. 페이지에 HZB가
// 있으면 막는 물체에 가려진 것을 두 단계로 거르고(11.4절), 돌아왔을 때 HZB는 그린 것까지 담고
// 있다.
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
    // 결과다. 오류: 열지 않았거나 입력이 모자라면(머티리얼 칸이 있는데 materials나
    // materialParameters가 없는 것도) InvalidArgument, 할당·그래프·파이프라인 오류.
    ROCKS_RENDERER_API Result<void> AddDraws(const SceneGpuFrame& frame,
                                             const PolyteSettings& settings,
                                             const PolyteVirtualShadowDrawInputs& inputs) noexcept;

    ROCKS_RENDERER_API void Release(graphics::Device& device,
                                    Array<RenderHandle>& retired) noexcept;

    const PolyteCullGpu& Culling() const noexcept {
        return lists_.Culling();
    }

    // PolyteCullGpu::SetDeferredLimit과 같다(시험).
    void SetDeferredLimit(uint32 limit) noexcept {
        lists_.SetDeferredLimit(limit);
    }

private:
    // 고정 기능과 voxel의 칸이다.
    static constexpr usize ColumnCount = 2;

    // 광원 묶음 하나를 고르고 그린다. last는 이 화면의 마지막 묶음인가다.
    Result<void> AddBatch(const SceneGpuFrame& frame, const PolyteSettings& settings,
                          const PolyteVirtualShadowDrawInputs& inputs, const PolyteListInputs& list,
                          bool last) noexcept;
    // software면 compute가 채우는 pass도 넣는다. list는 lists를 만든 입력이다.
    Result<void> AddRaster(const SceneGpuFrame& frame, const PolyteVirtualShadowDrawInputs& inputs,
                           const PolyteListInputs& list, const PolyteListOutput& lists,
                           bool software) noexcept;
    // 고른 것 가운데 삼각형이 작은 cluster를 compute로 채운다(12.4절).
    Result<void> AddSoftware(const SceneGpuFrame& frame,
                             const PolyteVirtualShadowDrawInputs& inputs,
                             const PolyteListOutput& lists) noexcept;
    // 변위 표면을 compute로 그린다(Docs/Design/Polyte 13.4.3절). compute 줄이 없으면 무동작이다.
    Result<void> AddDisplaced(const SceneGpuFrame& frame,
                              const PolyteVirtualShadowDrawInputs& inputs,
                              const PolyteListInputs& list, const PolyteListOutput& lists) noexcept;
    Result<void> AddMaterialCompute(const SceneGpuFrame& frame,
                                    const PolyteVirtualShadowDrawInputs& inputs,
                                    const PolyteListOutput& lists,
                                    PolyteMaterialRasterStage stage) noexcept;
    // 이 프레임의 ShadowDepth 상수다. 머티리얼 셰이더에 풀이 대상임과 창의 자리를 알린다.
    Result<const ConstantBlock*> PoolConstants(graphics::Device& device,
                                               uint32 windowStart) noexcept;

    Allocator* allocator_;
    PolyteListGpu lists_;
    // 배열을 프레임마다 새로 키우지 않게 들고 있다. AddDraws 안에서만 뜻이 있다.
    PolyteVirtualShadowBatch batch_;
    ConstantBlock poolConstants_;
    // poolConstants_에 적은 창의 자리다.
    uint32 poolWindowStart_ = 0;
    uint64 frame_ = NumericLimits<uint64>::Max();
    uint32 vertices_[ColumnCount] = {};
    FullscreenPixelShader pixels_[ColumnCount];
    PostShaderPass software_;
    SharedConstantSlotMap softwareSlots_;
    bool open_ = false;
};

} // namespace rocks::render
