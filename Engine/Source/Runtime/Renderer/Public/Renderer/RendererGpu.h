#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/DrawItemKey.h>
#include <ShaderCore/ShaderType.h>

// 렌더러의 렌더 lane GPU 쪽이다(Docs/Design/Renderer 22.9.2절 RS0a2d). Renderer(CPU 표)가 만든
// 장면·view 결과로 장면마다 GPU Scene 버퍼를 올리고(UploadScene) 그래프에 장면 pass(depth
// prepass·velocity)를 더한다(AddScenePasses). 렌더 lane 처리기가 OnLaneStart에서 Open, 프레임마다
// Renderer::ApplyFrame 뒤 UploadScene과 AddScenePasses, OnLaneStop에서 Close를 부른다. 렌더 lane
// 처리기와 독립이다(장치·handle 표·그래프·파이프라인 캐시를 인자로 받는다).
//
// handle 회수: 장면 GPU Scene 버퍼 handle은 이 객체가 handle 표에 잇고(Reserve·BindBuffer), 버릴
// 때는 회수할 handle을 돌려준다(RemoveScene·Close의 retired). 주인이 lane Retire(lane이 있을 때)
// 또는 BeginRetire·ReleaseRetiredResource·GPU 완료 뒤 Remove(lane 없는 도구·시험)로 회수한다.
//
// 사용 예(렌더 lane 프레임 — 장면 하나):
//   (void)renderer.ApplyFrame(packet, context.FrameNumber());
//   (void)gpu.UploadScene(device, handles, packet.scene);
//   Array<render::RendererSceneOutput> outputs(allocator);
//   (void)gpu.AddScenePasses(device, handles, graph, cache, packet.scene, outputs);
//
// 스레드: 렌더 lane(장치 소유 스레드) 전용이다.
namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::render {

class Renderer;
class RenderGraph;
class RenderHandleTable;
class ShaderSet;

// depth prepass 깊이 형식이다(22.9절 표 — reversed-Z, clear 0).
inline constexpr graphics::PixelFormat RendererSceneDepthFormat = graphics::PixelFormat::D32Float;

// velocity 형식이다(22.9절 표). clear 값은 (RendererVelocityNotWrittenMarker, 0)이다.
inline constexpr graphics::PixelFormat RendererSceneVelocityFormat =
    graphics::PixelFormat::RG16Float;
// velocity 인코딩 값이다(C++ 소비자용 — 셰이더 공용 Shared/VelocityLayout.h와 같은 값임을
// RendererGpu.cpp가 static_assert로 묶는다, 22.9절 RA8). 쓰지 않은 표본은 x = 표지(half 최댓값),
// y = 0이고(소비자는 x ≥ 표지면 카메라 이동분만 쓴다), 쓴 표본은 (이전 − 현재) viewport UV를
// 성분마다 [−MaxMagnitude, MaxMagnitude]로 자른 값이며 clip w는 MinClipW 아래로 내리지 않는다.
inline constexpr float RendererVelocityNotWrittenMarker = 65504.0f;
inline constexpr float RendererVelocityMaxMagnitude = 2.0f;
inline constexpr float RendererVelocityMinClipW = 1.0e-6f;

// HZB 크기다(22.9.1절 — UE SceneTextureReductions.cpp:136–138): 축마다 renderSize를 2의
// 거듭제곱으로 올린 뒤 절반(최소 1).
ROCKS_RENDERER_API IntVec2 HzbSizeFor(IntVec2 renderSize) noexcept;

// HZB mip 수다: max(floor(log2(max(x, y))), 1)(UE SceneTextureReductions.cpp:140).
ROCKS_RENDERER_API uint32 HzbMipCountFor(IntVec2 hzbSize) noexcept;

// view 하나의 장면 pass 결과다(Renderer::Views() 순서). depth·velocity는 view의 bufferSize이고
// 그리는 영역은 viewRectMin + renderSize다. depth는 밖이 clear 값 0이다. velocity는 움직인
// 인스턴스의 표본만 (이전 − 현재) viewport UV이고 나머지(밖·정지·teleport)는 표지
// (VelocityNotWrittenMarker, 0)다. historyReset view(처음·cut·빠진 프레임)는 velocity가 null이다
// (소비자는 깊이와 이전 view 행렬로 카메라 이동분만 쓴다 — 22.9절 RA8). hzbFurthest·hzbClosest는
// view 사각형 깊이의 피라미드(HzbSizeFor·HzbMipCountFor, R16Float 또는 R32Float — 22.9.1절)이고
// 매 프레임 만든다.
struct RendererSceneOutput {
    ViewId view;
    GraphTexture depth;
    GraphTexture velocity;
    GraphTexture hzbFurthest;
    GraphTexture hzbClosest;
};

// export한 HZB 피라미드 둘의 handle과 크기다(없으면 null handle).
struct RendererHzbHandles {
    RenderHandle furthest;
    RenderHandle closest;
    IntVec2 size;

    bool IsNull() const noexcept {
        return furthest.IsNull();
    }
};

class ROCKS_RENDERER_API RendererGpu {
public:
    RendererGpu(Allocator& allocator, Renderer& renderer) noexcept;
    ~RendererGpu();

    RendererGpu(const RendererGpu&) = delete;
    RendererGpu& operator=(const RendererGpu&) = delete;

    // 셰이더 집합에서 장면 pass 항목(depth: DepthPositionOnlyVertex·StaticMesh, DepthOnlyPixel —
    // velocity: VelocityPositionOnlyVertex·VelocityPositionOnlyPixel, 둘 다 StaticMesh)을 찾고
    // pass마다 공유 slot 지도·장면 자원 지도를 만든다. HZB 항목(HzbBuildCompute)은 장치 형식
    // 능력을 아는 첫 AddScenePasses가 고른다. 오류: 항목 없음 NotFound, 지도 실패
    // InvalidArgument(Log Error).
    Result<void> Open(ShaderSet& shaders, const SharedConstantSlotTable& slots) noexcept;

    // 모든 장면의 GPU 자원을 놓는다: 상수 블록은 장치 Retire하고 GPU Scene 버퍼·HZB handle은
    // retired에 붙인다(주인이 회수한다). 그 뒤 Open 전 상태다.
    void Close(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

    // 마지막 Renderer::ApplyFrame의 장면(scene)의 GPU Scene 버퍼를 보장하고(처음이면 만들어 handle
    // 표에 잇는다) 이번 업로드 구간을 올린 뒤 Scene 상수를 commit한다. ApplyFrame이 성공한 뒤 그
    // 장면마다 늘 부른다(장면 pass를 그리지 않는 프레임도 — 올리지 않은 구간은 다음
    // GpuScene::Update가 전체 재동기화로 되살린다). 오류: scene이 마지막 적용 장면이 아님
    // InvalidArgument, 장치·할당 실패는 그 오류다.
    Result<void> UploadScene(graphics::Device& device, RenderHandleTable& handles,
                             RenderSceneId scene) noexcept;

    // 마지막 ApplyFrame의 view마다 View 상수를 commit하고 장면 pass를 graph에 더한다: depth
    // prepass(깊이 쓰기), historyReset이 아닌 view는 velocity pass(depth를 GreaterEqual로 읽고 쓰지
    // 않음, 움직인 인스턴스만), 그 뒤 HZB(mip마다 compute dispatch — 두 피라미드를 export해 이
    // 객체가 handle을 갖는다). 장면 입력(GPU Scene import·InstanceIndices)은 한 번 만든다. 같은
    // lane 프레임에 UploadScene을 먼저 불러야 한다. outputs에 view마다 결과를 붙인다. 직전 프레임의
    // HZB handle은 retired에 붙는다(PreviousHzb가 이번 프레임 동안 돌려주므로 주인은 이 그래프를
    // 실행한 뒤 회수한다 — 이번 프레임에 없는 view의 handle도 함께, 실패한 호출도 retired는
    // 회수한다). 메시 버퍼가 Pending·Failed면
    // 그 묶음을 그리지 않는다(상태가 바뀔 때 Warning·Error 한 번). 상수·자원 묶기가 실패한 그리기는
    // 건너뛰고 pass마다 Log Error 한 번이다. 그래프 하나에 장면마다 한 번 부른다(View 상수 블록은
    // 장면마다 따로다). 오류: scene이 마지막 적용 장면이 아니거나 이번 프레임 UploadScene 전
    // InvalidArgument, Open 전 NotReady, HZB 셰이더 항목 없음 NotFound, 장치·그래프·할당 실패는 그
    // 오류다.
    Result<void> AddScenePasses(graphics::Device& device, RenderHandleTable& handles,
                                RenderGraph& graph, PipelineCache& cache, RenderSceneId scene,
                                Array<RendererSceneOutput>& outputs,
                                Array<RenderHandle>& retired) noexcept;

    // 이번 AddScenePasses 전에 담겨 있던 view의 직전 프레임 HZB다(RS4가 이번 그래프에서 import해
    // 읽는다 — 이번 그래프 기록 동안만 유효하다, 주인이 그래프 실행 뒤 retired로 회수한다). 직전
    // 프레임에 그 view가 없었거나 historyReset이거나 HZB 크기가 바뀌었거나 handle이 Ready가
    // 아니면(직전 그래프 실패) null이다.
    RendererHzbHandles PreviousHzb(RenderSceneId scene, ViewId view) const noexcept;

    // 마지막 AddScenePasses가 export한 view의 HZB다(시험·진단 readback, 다음 프레임의 PreviousHzb).
    RendererHzbHandles LatestHzb(RenderSceneId scene, ViewId view) const noexcept;

    // HZB 텍스처 형식이다(첫 AddScenePasses가 고른다 — 그 전은 Unknown, 22.9.1절 결정 RA6).
    graphics::PixelFormat HzbPixelFormat() const noexcept {
        return hzb_.ready ? hzb_.format : graphics::PixelFormat::Unknown;
    }

    // 장면의 GPU 자원을 놓는다(Renderer::RemoveScene과 함께 — 22.7절 개정 25): 상수 블록은 장치
    // Retire, GPU Scene 버퍼·HZB handle은 retired에 붙인다. 없는 장면은 아무것도 하지 않는다.
    void RemoveScene(graphics::Device& device, RenderSceneId scene,
                     Array<RenderHandle>& retired) noexcept;

private:
    // view 하나의 export한 HZB다.
    struct HzbEntry {
        ViewId view;
        RendererHzbHandles handles;
    };

    struct SceneBuffers {
        explicit SceneBuffers(Allocator& allocator) noexcept
            : viewConstants(allocator), latestHzb(allocator), previousHzb(allocator) {
        }

        RenderSceneId scene;
        RenderHandle instanceData;
        uint32 capacity = 0;
        // 마지막 UploadScene의 Renderer 프레임 번호다(AddScenePasses 순서 검사).
        uint64 uploadedFrame = 0;
        UniquePtr<ConstantBlock> sceneConstants;
        // view 순번마다 View 상수 블록이다(장면마다 따로 — 같은 그래프에 장면이 여럿이어도 섞이지
        // 않는다).
        Array<UniquePtr<ConstantBlock>> viewConstants;
        // 마지막 AddScenePasses가 export한 HZB(view마다)와 그 호출 전에 담겨 있던 직전 HZB다.
        Array<HzbEntry> latestHzb;
        Array<HzbEntry> previousHzb;
    };

    // HZB 생성 파이프라인이다(첫 AddScenePasses가 장치 형식 능력으로 형식을 고른다 — 22.9.1절).
    struct HzbPipeline {
        bool ready = false;
        graphics::PixelFormat format = graphics::PixelFormat::R16Float;
        graphics::PipelineHandle pipeline;
        uint32 furthestSourceSlot = 0;
        uint32 closestSourceSlot = 0;
    };

    // pass 하나의 셰이더 항목과 지도다(Open이 채운다).
    struct PassShaders {
        uint32 vertexEntry = 0;
        uint32 pixelEntry = 0;
        SharedConstantSlotMap slotMap;
        UniquePtr<ShaderResourceMap> resourceMap;
    };

    struct PipelineKey {
        MeshPass pass = MeshPass::PositionDepth;
        graphics::CullMode cull = graphics::CullMode::Back;
        uint32 stride = 0;
        graphics::PipelineHandle pipeline;
    };

    struct MeshState {
        RenderMeshId mesh;
        RenderResourceState state = RenderResourceState::Ready;
    };

    SceneBuffers* FindScene(RenderSceneId scene) noexcept;
    Result<SceneBuffers*> CreateScene(graphics::Device& device, RenderHandleTable& handles,
                                      RenderSceneId scene, uint32 capacity) noexcept;
    void ReleaseScene(graphics::Device& device, SceneBuffers& scene,
                      Array<RenderHandle>& retired) noexcept;
    Result<void> OpenPass(ShaderSet& shaders, const SharedConstantSlotTable& slots,
                          const shader::ShaderTypeName& vertexType,
                          const shader::ShaderTypeName& pixelType,
                          shader::VertexInputTypeId pixelVertexInput, PassShaders& out) noexcept;
    Result<graphics::PipelineHandle> PipelineFor(PipelineCache& cache, MeshPass pass,
                                                 graphics::CullMode cull, uint32 stride) noexcept;
    Result<ConstantBlock*> ViewConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<void> PrepareHzb(graphics::Device& device, PipelineCache& cache) noexcept;
    const SceneBuffers* FindScene(RenderSceneId scene) const noexcept;
    void ReportMeshState(RenderMeshId mesh, RenderResourceState state) noexcept;

    Allocator* allocator_;
    Renderer* renderer_;
    ShaderSet* shaders_ = nullptr;
    const SharedConstantSlotTable* slots_ = nullptr;
    PassShaders depthShaders_;
    PassShaders velocityShaders_;
    Array<UniquePtr<SceneBuffers>> scenes_;
    Array<PipelineKey> pipelines_;
    Array<MeshState> meshStates_;
    HzbPipeline hzb_;
};

} // namespace rocks::render
