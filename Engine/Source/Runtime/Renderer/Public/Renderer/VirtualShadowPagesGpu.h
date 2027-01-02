#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <Core/Math/Vector3.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/StatsBoard.h>
#include <Renderer/VirtualShadowHzbGpu.h>
#include <Renderer/VirtualShadowInvalidation.h>
#include <Renderer/VirtualShadowPageRun.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VirtualShadowRedrawGpu.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

class ShaderSet;
class VirtualShadowMapList;
struct LightGridPipelines;
struct VirtualShadowScreen;
struct VirtualShadowPageConstants;
struct VirtualShadowPageParameters;

// 한 프레임의 페이지 관리가 GPU에서 센 수다. 몇 프레임 뒤에 온다.
struct VirtualShadowPageStats {
    // 센 프레임이다(VirtualShadowPagesInputs::frame).
    uint32 frame = 0;
    uint32 poolPages = 0;
    // 그 프레임에 요청된 서로 다른 페이지다(받지 못한 것은 뺀다).
    uint32 usedPages = 0;
    // 풀에 없어 새로 준 페이지와, 자리가 없어 받지 못한 요청이다.
    uint32 newPages = 0;
    uint32 failedRequests = 0;
    // 비우거나 정적 층을 복사한 페이지다.
    uint32 initializedPages = 0;
    // 그 프레임에 쓴 풀의 치우침이다(VirtualShadowPagesInputs::poolBias).
    float poolBias = 0.0f;
};

// 프레임의 입력이다.
struct VirtualShadowPagesInputs {
    // Finish한 목록이다. 이 프레임의 EndFrame까지 살아 있어야 한다.
    const VirtualShadowMapList* maps = nullptr;
    // 이 프레임에 BeginView를 부를 횟수다.
    uint32 viewCount = 0;
    // 풀의 페이지 수(512–16384)다. 바뀌면 풀을 새로 만들고 지난 페이지를 모두 버린다.
    uint32 poolPages = 0;
    // 요청되지 않은 페이지를 남기는 프레임 수다.
    uint32 maxPageAge = 0;
    uint32 frame = 0;
    // 앞쪽 합을 구하는 CS들이다.
    const LightGridPipelines* scans = nullptr;
    // 바뀐 물체 때문에 버릴 페이지다(9.3절). 이 프레임의 첫 FinishView까지 살아 있어야 한다.
    Span<const VirtualShadowInvalidation> invalidations;
    // 지난 페이지에 그려 둔 것을 하나도 믿지 않고 모두 다시 그린다. 지난 프레임의 그리기가 실행할
    // 때에야 실패해 무엇이 빠졌는지 모를 때와(9.6절), 캐시를 끌 때(9.9절) 쓴다. 페이지의 자리는
    // 그대로 두므로, 아직 실행하지 않은 화면은 Previous를 전과 같이 읽는다.
    bool redrawAll = false;
    // 더 자세한 Polyte를 기다리는 페이지를 다시
    // 그리는가다(VirtualShadowSettings::invalidateOnLodDelta).
    bool invalidateOnLodDelta = false;
    // 지금까지 올라온 Polyte page의 번호다. 이 프레임의 culling이 읽는 PolyteBinding::revision과
    // 같아야 한다. 위의 것이 참이면, 바뀔 때 성긴 단계로 그린 페이지를 차례로 다시 그린다(9.6절).
    uint32 polyteRevision = 0;
    // 막는 물체의 HZB를 둔다(11장). 끄면 텍스처를 놓는다. 켜면 화면마다 BuildHzb를 부른다.
    bool occlusion = false;
    // 풀이 차서 맵 자료의 치우침에 더한 값이다(VirtualShadowPoolPressure::Bias). 센 수와 함께
    // 돌려준다. 그리기에는 쓰지 않는다.
    float poolBias = 0.0f;
};

// 지금 화면의 자원이다. 배치는 Shared/VirtualShadowPageLayout.h다. 이 그래프에서만 쓴다.
struct VirtualShadowPageBuffers {
    // 원점을 이 화면의 카메라에서 잰 맵 자료(raw)다.
    GraphBufferView maps;
    // 요청과 받는 곳 mask다. BeginView와 FinishView 사이의 pass가 여기에 적는다.
    GraphBuffer requests;
    GraphBuffer flags;
    // 페이지 표, 페이지 기록, 깊이의 풀이다. 표는 이 프레임의 화면들이 함께 쓴다. 표의 끝에는 이
    // 화면의 맵 자료가 이어져 있다. 그림자를 읽는 셰이더는 표 하나와 풀만 묶고
    // VirtualShadowMapList::FirstReadMap의 번호를 쓴다(8.3절).
    GraphBuffer table;
    GraphBuffer records;
    GraphTexture depths;
    // 그릴 것의 목록을 GPU가 만드는 pass는 넘친 것을 여기에 적는다(9.6절). BeginView가 늘 채운다.
    const VirtualShadowRedrawGpu* redraw = nullptr;
    // 막는 물체의 HZB다. 물체를 거르는 셰이더가 페이지 기록의 VirtualShadowHzb* bit와 함께 읽는다.
    // 끄거나 만들지 못했으면 null이고, 모두 그리면 된다.
    GraphTextureView hzb;
};

// 가상 그림자의 페이지 관리를 GPU에서 한다(Docs/Design/VirtualShadows 3장). 풀, 페이지 기록,
// 페이지의 차례를 프레임 사이에 갖는다. 규칙의 CPU 기준은 VirtualShadowPageReference다.
//
// 사용 예(렌더 lane, 프레임마다):
//   pages.Collect(device);
//   pages.RequestReadback(frame);                 // 그래프 기록 전
//   if (auto begun = pages.BeginFrame(frame, inputs); !begun) { ... }
//   for (화면마다) {
//       auto buffers = pages.BeginView(frame, view, VirtualShadowScreenOf(renderView, settings));
//       ... buffers.requests에 요청을 적는 pass들 ...
//       auto done = pages.FinishView(frame, coarseMarks, translucentCells);
//       ... Polyte를 그리는 pass들 ...
//       auto built = pages.BuildHzb(frame, true);      // occlusion을 켰으면
//       ... 남은 것을 그리는 pass들 ...
//       auto merged = pages.MergeView(frame);
//   }
//   auto ended = pages.EndFrame(frame);
//
// 도중에 실패한 프레임의 그림자는 쓰지 않는다. 다음 BeginFrame이 풀을 새로 만들어 이어 간다.
//
// 스레드: 렌더 lane 전용이다.
class VirtualShadowPagesGpu {
public:
    ROCKS_RENDERER_API explicit VirtualShadowPagesGpu(Allocator& allocator) noexcept;
    VirtualShadowPagesGpu(const VirtualShadowPagesGpu&) = delete;
    VirtualShadowPagesGpu& operator=(const VirtualShadowPagesGpu&) = delete;

    // 셰이더를 연다. 오류: 이 장치의 셰이더 집합에 없으면 NotFound(가상 그림자를 쓰지 못하는
    // 장치).
    ROCKS_RENDERER_API Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.mark.map != nullptr;
    }

    // 다 온 통계를 읽는다. 요청을 받지 못하기 시작하면 Warning을 한 번 낸다.
    ROCKS_RENDERER_API void Collect(graphics::Device& device) noexcept;

    // 직전 그래프의 통계를 장치에 요청한다. 장치가 기록 중이 아닐 때 부른다.
    ROCKS_RENDERER_API void RequestReadback(const SceneGpuFrame& frame) noexcept;

    // 풀을 준비하고 표를 비운다. 오류: 열지 않았거나 입력이 틀리면 InvalidArgument, 그 밖에는
    // 그래프와 할당 오류다.
    ROCKS_RENDERER_API Result<void> BeginFrame(const SceneGpuFrame& frame,
                                               const VirtualShadowPagesInputs& inputs) noexcept;

    // 화면 하나의 요청을 받을 준비를 한다. view는 맵 목록에 준 화면 번호다. 번호가 작은 화면부터
    // 부른다.
    ROCKS_RENDERER_API Result<VirtualShadowPageBuffers>
    BeginView(const SceneGpuFrame& frame, uint32 view, const VirtualShadowScreen& screen) noexcept;

    // marks와 앞서 적은 요청으로 페이지를 주고, 표를 만들고, 새로 그릴 페이지를 초기화한다. cells는
    // 받는 곳 mask만 켠다.
    ROCKS_RENDERER_API Result<void> FinishView(const SceneGpuFrame& frame,
                                               Span<const VirtualShadowPageMark> marks,
                                               Span<const VirtualShadowCellMark> cells) noexcept;

    // Polyte를 그린 페이지의 HZB를 다시 만든다(11.4절). FinishView 뒤, MergeView 앞에 Polyte를 그린
    // 뒤마다 부른다. last는 이 화면에서 더 부르지 않는다는 뜻이다. HZB가 없으면(buffers.hzb가 null)
    // 아무 일도 하지 않는다. 오류: 때가 아니면 InvalidArgument, 그 밖에는 그래프와 할당 오류다.
    ROCKS_RENDERER_API Result<void> BuildHzb(const SceneGpuFrame& frame, bool last) noexcept;

    // 새로 그린 정적 층을 읽는 층에 합친다(3.6절). FinishView가 준비한 페이지에 다 그린 뒤, 다음
    // BeginView 앞에 부른다. 오류: FinishView 뒤가 아니거나 두 번 부르면 InvalidArgument, 그 밖에는
    // 그래프와 할당 오류다.
    ROCKS_RENDERER_API Result<void> MergeView(const SceneGpuFrame& frame) noexcept;

    // 바로 앞 프레임이 남긴 표와 풀이다. 이번 표를 만들기 전에 도는 pass가 읽는다(8.4절). 맵 번호는
    // VirtualShadowMapList::Previous가 준다. BeginFrame 뒤에 부르고 그 그래프에서만 쓴다. 첫
    // 프레임, 건너뛴 프레임, 풀을 새로 만든 프레임에는 pages가 null이다.
    const VirtualShadowReads& Previous() const noexcept {
        return previous_;
    }

    // 다음 프레임에 넘길 것을 내보낸다. 모든 화면의 FinishView 뒤에 부른다.
    ROCKS_RENDERER_API Result<void> EndFrame(const SceneGpuFrame& frame) noexcept;

    // 풀과 진행 중인 readback을 놓는다. 다시 BeginFrame을 부를 수 있다.
    ROCKS_RENDERER_API void Release(graphics::Device& device,
                                    Array<RenderHandle>& retired) noexcept;

    // 가장 최근에 읽은 통계다.
    const VirtualShadowPageStats& Stats() const noexcept {
        return stats_;
    }

    // 지금 실행의 번호다. BeginView 뒤에 읽는다.
    const VirtualShadowRunNumbers& Numbers() const noexcept {
        return numbers_;
    }

    // 지금 화면의 초기화 목록과 상태다. FinishView 뒤에 읽는다. 시험이 CPU 기준과 견준다.
    GraphBuffer InitPages() const noexcept {
        return run_.initPages;
    }

    GraphBuffer State() const noexcept {
        return run_.state;
    }

    // 프레임 사이에 남는 페이지 기록, 페이지의 차례, 페이지 표(끝에 마지막 화면의 맵 자료가
    // 이어진다), 깊이의 풀이다. EndFrame 뒤에 읽는다. 풀이 없으면 null이다. EndFrame이 이미
    // 내보냈으므로 부르는 쪽이 같은 버퍼를 다시 내보낼 수 없다.
    RenderHandle Records() const noexcept {
        return recordsHandle_;
    }

    RenderHandle Order() const noexcept {
        return orderHandle_;
    }

    RenderHandle Table() const noexcept {
        return tableHandle_;
    }

    RenderHandle Depths() const noexcept {
        return depthsHandle_;
    }

    // 넘친 목록 때문에 다시 그릴 범위의 버퍼다.
    RenderHandle Redraw() const noexcept {
        return redraw_.Handle();
    }

    // 막는 물체의 HZB다. EndFrame 뒤에 읽는다. 없으면 null이다.
    RenderHandle Hzb() const noexcept {
        return hzb_.Handle();
    }

private:
    struct Shaders {
        PostShaderPass mark;
        PostShaderPass invalidate;
        PostShaderPass update;
        PostShaderPass sort;
        PostShaderPass count;
        PostShaderPass allocate;
        PostShaderPass link;
        PostShaderPass prepare;
        PostShaderPass init;
        PostShaderPass merge;
        PostShaderPass stats;
    };

    // 화면 하나의 버퍼다.
    struct Run {
        uint32 view = 0;
        // 맵 자료의 원점을 잰 카메라다.
        Vec3d camera;
        GraphBufferView maps;
        GraphBuffer requests;
        GraphBuffer flags;
        GraphBuffer state;
        GraphBuffer initPages;
        // 초기화 pass의 것이다. 합치기가 같은 것을 쓴다. 합칠 것이 없으면 null이다.
        const VirtualShadowPageParameters* parameters = nullptr;
        const VirtualShadowPageConstants* constants = nullptr;
    };

    // 한 프레임이 어디까지 왔는가다.
    enum class Step : uint8 {
        Idle,
        Frame,
        View
    };

    void ReleasePool(Array<RenderHandle>& retired) noexcept;
    Result<void> PreparePool(const SceneGpuFrame& frame) noexcept;
    Result<void> ImportPreviousTable(const SceneGpuFrame& frame) noexcept;
    Result<void> RecordRun(const SceneGpuFrame& frame, Span<const VirtualShadowPageMark> marks,
                           Span<const VirtualShadowCellMark> cells) noexcept;
    void ReadStats(const StatsBoardInfo& info, Span<const uint32> words) noexcept;

    Allocator* allocator_;
    Shaders shaders_;
    VirtualShadowRunCounter runs_;
    VirtualShadowRedrawGpu redraw_;
    VirtualShadowHzbGpu hzb_;

    // 프레임 사이에 남는 것이다.
    RenderHandle recordsHandle_;
    RenderHandle orderHandle_;
    RenderHandle depthsHandle_;
    RenderHandle tableHandle_;
    uint32 poolPages_ = 0;
    uint64 lastSerial_ = 0;
    uint32 lastFrame_ = 0;
    // 지난 프레임을 EndFrame까지 마쳤는가다. 아니면 남은 기록을 믿지 않는다.
    bool complete_ = false;

    // 이 프레임의 것이다.
    Step step_ = Step::Idle;
    VirtualShadowPagesInputs inputs_;
    // 기록과 차례가 아직 없다.
    bool reset_ = true;
    uint32 runIndex_ = 0;
    VirtualShadowRunNumbers numbers_;
    VirtualShadowReads previous_;
    GraphBuffer table_;
    GraphBuffer records_;
    GraphBuffer order_;
    GraphTexture depths_;
    GraphBufferView blocks_;
    GraphBufferView remaps_;
    GraphTextureView boardView_;
    Run run_;

    // 통계의 판이다. capacity는 풀의 페이지 수, 줄은 실행이다.
    StatsBoard board_;
    VirtualShadowPageStats stats_;
    bool overflowReported_ = false;
};

} // namespace rocks::render
