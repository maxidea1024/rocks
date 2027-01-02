#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/PolyteVirtualShadowGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowHiddenStats.h>
#include <Renderer/VirtualShadowMaskGpu.h>
#include <Renderer/VirtualShadowMeshGpu.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VirtualShadowRequestGpu.h>
#include <Renderer/VirtualShadowVisualizeGpu.h>

namespace rocks::render {

class RendererVirtualShadows;
class SharedConstantBindings;
struct LightGridPipelines;
class RenderLightTable;
struct RenderViewResult;
struct VirtualShadowDrawParameters;

// 이 프레임 동안 쓰지 않은 장면의 풀을 놓는다(그리기를 멈춘 미리보기 창 등).
inline constexpr uint64 VirtualShadowIdleFrames = 300;

// 장면 하나의 프레임 입력이다. 모두 EndView가 마지막 화면을 닫을 때까지 살아 있어야 한다.
struct VirtualShadowFrameInputs {
    RenderSceneId scene;
    // 이 장면의 Build 결과다.
    const RendererVirtualShadows* shadows = nullptr;
    // PolyteShadowSettingsOf의 결과다.
    PolyteSettings polyte;
    // 이 프레임의 PolyteGpu::Prepare 뒤의 PolytePageStreaming::Revision이다.
    uint32 polyteRevision = 0;
    // 앞쪽 합을 구하는 CS들이다.
    const LightGridPipelines* scans = nullptr;
};

// 화면 하나의 입력이다. depth가 null이면 화소로 요청하지 않고 거친 페이지만 받는다. GBuffer를
// 만들지 못한 화면도 차례는 돌아야 하기 때문이다(8.2절).
struct VirtualShadowViewInputs {
    const RenderViewResult* view = nullptr;
    // 그 화면의 View 상수가 묶인 것이다. 기록 때 복사한다.
    const SharedConstantBindings* bindings = nullptr;
    // 장면의 Scene 상수다.
    const ConstantBlock* sceneConstants = nullptr;
    GraphBufferView lightData;
    GraphBufferView lightGrid;
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    // 아래 둘은 VirtualShadowRequestInputs의 같은 이름과 같다.
    GraphTexture waterDepth;
    bool includeCoarseOnly = false;
};

// 열린 화면 하나의 풀에 그릴 때 묶는 것이다. 그래프를 실행할 때까지 살아 있다.
struct VirtualShadowPoolTarget {
    VirtualShadowPageBuffers pages;
    // 풀에 그리는 셰이더의 View, Scene, ShadowDepth 상수다.
    const SharedConstantBindings* bindings = nullptr;
    const VirtualShadowDrawParameters* pool = nullptr;
    // 실행할 때 묶지 못해 건너뛴 그리기의 수다. 풀에 그리는 pass가 원자적으로 더한다. 0이 아니면
    // 다음 프레임이 페이지를 모두 버린다(9.6절).
    uint32* failures = nullptr;
};

// 렌더러의 가상 그림자 GPU 자원이다(Docs/Design/VirtualShadows 8.1절). 장면마다 풀과 메시 목록을,
// 렌더러에 하나씩 Polyte 그리기와 요청 셰이더를 갖는다. RendererGpu가 하나를 갖는다.
//
// 사용 예(렌더 lane, 장면마다):
//   (void)shadows.BeginFrame(frame, inputs);          // 장면의 첫 앞쪽 pass보다 먼저
//   for (번호를 받은 화면마다, 번호의 차례로) {
//       auto target = shadows.BeginView(frame, view); // 요청과 할당까지
//       auto list = shadows.AddMeshes(frame, templates, scene, groups);
//       ... list로 보통 메시를 그린다 ...
//       (void)shadows.AddPolyte(frame, polyte);
//       (void)shadows.EndView(frame);                 // 마지막 화면이면 프레임도 닫는다
//       auto masks = shadows.AddMasks(frame, view, lights, inputs); // 그 화면의 직접광 앞
//   }
//
// 도중에 실패하면 Fail을 부른다. 그 프레임의 남은 화면은 열지 않고, 다음 BeginFrame은 빈 풀에서
// 시작한다.
//
// 스레드: 렌더 lane 전용이다.
class RendererVirtualShadowsGpu {
public:
    ROCKS_RENDERER_API explicit RendererVirtualShadowsGpu(Allocator& allocator) noexcept;
    RendererVirtualShadowsGpu(const RendererVirtualShadowsGpu&) = delete;
    RendererVirtualShadowsGpu& operator=(const RendererVirtualShadowsGpu&) = delete;

    // 셰이더를 연다. 이미 있는 장면의 풀은 다음 프레임에 비운다. 오류: 이 장치의 집합에 없으면
    // NotFound(닫힌 상태), 그 밖에는 할당과 자원 map 오류다.
    ROCKS_RENDERER_API Result<void> Open(ShaderSet& shaders,
                                         const SharedConstantSlotTable& slots) noexcept;

    bool IsOpen() const noexcept {
        return open_;
    }

    // 장면의 프레임을 연다. 그릴 화면이 없으면(shadows의 Maps가 null) 오래 쓰지 않은 풀만 놓는다.
    // 장치가 기록 중이 아닐 때 부른다. 오류: 열지 않았으면 InvalidArgument, 할당·그래프 오류.
    // 실패하면 Fail을 부른 것과 같다.
    ROCKS_RENDERER_API Result<void> BeginFrame(const SceneGpuFrame& frame,
                                               const VirtualShadowFrameInputs& inputs) noexcept;

    // 이 장면의 화면을 열 수 있는가다.
    bool IsDrawing() const noexcept {
        return scene_ != nullptr;
    }

    // 바로 앞 프레임의 표와 풀이다. 이 장면의 첫 화면을 열기 전에 도는 pass가 읽는다(8.4절). 읽을
    // 것이 없으면 pages가 null이다.
    VirtualShadowReads PreviousReads() const noexcept {
        return scene_ != nullptr ? scene_->pages.Previous() : VirtualShadowReads{};
    }

    // 다음 번호의 화면을 열고, 페이지를 요청하고, 새로 그릴 페이지를 비운다. 오류: 순서가 틀리면
    // InvalidArgument, 할당·그래프 오류.
    ROCKS_RENDERER_API Result<VirtualShadowPoolTarget>
    BeginView(const SceneGpuFrame& frame, const VirtualShadowViewInputs& inputs) noexcept;

    // 열린 화면의 보통 메시 목록을 만든다. templates는 VirtualShadowMeshDraws::Draws마다 하나다.
    // 후보가 있을 때만 부른다. 오류는 VirtualShadowMeshGpu::AddView와 같다.
    ROCKS_RENDERER_API Result<VirtualShadowMeshList>
    AddMeshes(const SceneGpuFrame& frame, Span<const VirtualShadowMeshTemplate> templates,
              GraphBufferView scene, GraphBufferView instanceGroups) noexcept;

    // 열린 화면의 Polyte 물체를 그린다. maps, pages, poolPages, lights, bindings, failures는 이
    // 함수가 채운다. 오류는 PolyteVirtualShadowGpu::AddDraws와 같다.
    ROCKS_RENDERER_API Result<void> AddPolyte(const SceneGpuFrame& frame,
                                              PolyteVirtualShadowDrawInputs inputs) noexcept;

    // 화면을 닫는다. 마지막 화면이면 프레임도 닫는다. 오류: 순서가 틀리면 InvalidArgument,
    // 그래프 오류.
    ROCKS_RENDERER_API Result<void> EndView(const SceneGpuFrame& frame) noexcept;

    // 닫은 화면의 그림자를 광선으로 읽어 화면 마스크를 만든다(10장). inputs에는 reads, bindings,
    // lightData, lightGrid, 깊이와 GBuffer, blueNoise를 채워 준다. 나머지는 이 함수가 채운다.
    // 마스크를 쓰는 광원이 없거나 설정의 광선 수가 0인 종류는 결과가 null이고, 그러면 조명이 그림자
    // 맵을 한 번 읽는다. 오류: 열지 않았거나 inputs가 모자라면 InvalidArgument, 할당·그래프 오류.
    ROCKS_RENDERER_API Result<VirtualShadowMaskTargets>
    AddMasks(const SceneGpuFrame& frame, const RenderViewResult& view,
             const RenderLightTable& lights, const VirtualShadowSettings& settings,
             VirtualShadowMaskInputs inputs) noexcept;

    // 시각화(AddVirtualShadowVisualizePass)의 셰이더다. Open이 함께 연다.
    const VirtualShadowVisualizeShaders& Visualizer() const noexcept {
        return visualize_;
    }

    // 이 프레임에는 더 그리지 않는다.
    void Fail() noexcept {
        scene_ = nullptr;
    }

    ROCKS_RENDERER_API void RemoveScene(graphics::Device& device, RenderSceneId scene,
                                        Array<RenderHandle>& retired) noexcept;
    // 모든 장면의 것을 놓는다. 셰이더는 열린 채다.
    ROCKS_RENDERER_API void Release(graphics::Device& device,
                                    Array<RenderHandle>& retired) noexcept;

    // 장면의 가장 최근 통계다. 풀이 없는 장면이면 모두 0이다.
    ROCKS_RENDERER_API VirtualShadowPageStats StatsOf(RenderSceneId scene) const noexcept;

    // 가려져 그리지 않은 수다. 풀이 없는 장면이면 모두 0이고, 설정에서 가림을 끄고 그린 프레임의
    // 것도 0이다.
    ROCKS_RENDERER_API VirtualShadowHiddenStats HiddenOf(RenderSceneId scene) const noexcept;

    // 풀을 가진 장면의 수다.
    usize SceneCount() const noexcept {
        return scenes_.Size();
    }

private:
    // 화면 하나의 상수다.
    struct ViewBlocks {
        explicit ViewBlocks(Allocator& allocator) noexcept;

        ConstantBlock view;
        ConstantBlock shadowDepth;
    };

    // Polyte를 어떻게 그리는지 정하는 설정이다. 바뀌면 남은 페이지를 모두 다시 그린다(9.9절).
    // 스트리밍이 낮춘 화질은 조금씩 자주 바뀌므로 넣지 않는다.
    struct PolyteDrawSettings {
        float maxPixelsPerEdge = 0.0f;
        float minPixelsPerEdgeHardware = 0.0f;
        float dicingRate = 0.0f;
        // 목록이 차서 낮춘 나누기 배율이다(Docs/Design/Polyte 9.4.1절).
        float dicingQuality = 0.0f;
        bool computeRaster = false;
        bool tessellation = false;

        bool operator==(const PolyteDrawSettings&) const noexcept = default;
    };

    struct SceneEntry {
        SceneEntry(Allocator& allocator, RenderSceneId id) noexcept
            : scene(id), pages(allocator), meshes(allocator), blocks(allocator) {
        }

        RenderSceneId scene;
        // 마지막으로 연 렌더러 프레임이다.
        uint64 lastFrame = 0;
        // VirtualShadowPoolTarget::failures가 가리킨다.
        uint32 drawFailures = 0;
        // 풀에 남은 페이지를 그린 설정이다.
        PolyteDrawSettings polyteDraws;
        VirtualShadowPagesGpu pages;
        VirtualShadowMeshGpu meshes;
        // 화면 번호마다 하나다.
        Array<UniquePtr<ViewBlocks>> blocks;
    };

    const SceneEntry* Find(RenderSceneId scene) const noexcept;
    static void ReleaseEntry(graphics::Device& device, SceneEntry& entry,
                             Array<RenderHandle>& retired) noexcept;
    Result<SceneEntry*> EntryFor(ShaderSet& shaders, RenderSceneId scene) noexcept;
    void ReleaseIdle(const SceneGpuFrame& frame) noexcept;
    Result<void> OpenFrame(const SceneGpuFrame& frame,
                           const VirtualShadowFrameInputs& inputs) noexcept;
    // 화면 번호의 상수를 채운다.
    Result<ViewBlocks*> CommitBlocks(graphics::Device& device, const RenderViewResult& view,
                                     uint32 number) noexcept;

    Allocator* allocator_;
    const SharedConstantSlotTable* slots_ = nullptr;
    bool open_ = false;
    PolyteVirtualShadowGpu polyte_;
    VirtualShadowRequestShaders request_;
    VirtualShadowMaskShaders mask_;
    VirtualShadowVisualizeShaders visualize_;
    Array<VirtualShadowMaskLight> maskLights_;
    Array<UniquePtr<SceneEntry>> scenes_;

    // 이 장면의 프레임이다. scene_이 null이면 열 화면이 없다.
    SceneEntry* scene_ = nullptr;
    VirtualShadowFrameInputs inputs_;
    // 다음에 열 화면의 번호와, 지금 열려 있는 화면이다.
    uint32 nextView_ = 0;
    bool viewOpen_ = false;
    VirtualShadowPoolTarget target_;
};

} // namespace rocks::render
