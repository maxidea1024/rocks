#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteMaterialClusterGpu.h>
#include <Renderer/PolytePatchSplitGpu.h>
#include <Renderer/PolyteRasterArgsGpu.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/PolyteTessellateGpu.h>

namespace rocks::render {

// 대상에 바로 그리는 view들의 입력이다. 모두 이 그래프의 것이다.
struct PolyteListInputs {
    // null이면 그릴 수 없다(InvalidArgument).
    const PolyteBinding* meshes = nullptr;
    // GPU Scene 항목, skin 자료(PolyteCullInputs::skin), 인스턴스 묶음의 값,
    // InstanceCustomData(모두 RGBA32Float), 섹션 상태 표(R32Uint)다.
    GraphBufferView scene;
    GraphBufferView skin;
    GraphBufferView instanceGroups;
    GraphBufferView instanceCustomData;
    GraphBufferView sections;
    Span<const PolyteCullCandidate> candidates;
    Span<const PolyteCullView> views;
    // 셰이딩 bin 번호마다의 칸이다. 없는 번호와 0은 고정 기능 칸으로 간다.
    Span<const uint32> binColumns;
    // view 하나의 칸 수다(고정 기능 칸을 넣어 1 이상). voxel 칸은 넣지 않는다.
    uint32 columns = 1;
    // 색을 쓰는 pass다. 깊이를 정하지 않는 섹션도 자기 bin의 칸에 넣는다(5.8.4절).
    bool everyBin = false;
    // 변위 머티리얼의 칸들이다. 그 칸은 cluster 목록 대신 나눈 작은 삼각형으로 그린다(9.4절).
    // everyBin이면 밀지 않으므로 비워 둔다.
    Span<const PolyteDisplacedColumn> displaced;
    // 그림자 깊이다. 약해지는 변위가 가장 안쪽으로 간다.
    bool isShadow = false;
    // null이 아니면 가상 그림자의 풀에 그릴 목록이다(Docs/Design/VirtualShadows 5.4절).
    // candidates를 보지 않고, 모든 view가 줄을 함께 쓴다(PolyteListOutput::RowOf(0, 칸)). HZB가
    // 있으면 결과의 culled.needsPost가 참이고, 그때는 AddPostLists도 부른다(11.4절).
    const PolyteVirtualShadowInputs* virtualShadows = nullptr;
    // 결과를 여러 프레임 쓴다. 넘침을 놓치지 않게 이 호출의 카운터를 읽는다(프레임마다 처음 하나).
    bool mustCount = false;
};

// view마다, 칸마다의 cluster 목록이다. 만든 그래프에서만 쓴다.
struct PolyteListOutput {
    PolyteCullOutput culled;
    // 줄 번호는 RowOf다.
    PolyteMaterialClusterOutput clusters;
    // 이번 단계의 cluster로 만든 간접 인자다(PolyteCullLayout.h의 PolyteRaster*Offset). 가상
    // 그림자의 소프트웨어 래스터가 쓴다.
    GraphBuffer rasterArguments;
    // 셰이더가 다시 보는 칸 표(R32Uint)다.
    GraphBufferView binRemap;
    // voxel 칸을 넣은 수다.
    uint32 columns = 0;
    // view의 마지막 칸이 voxel이다(10.6.5절). voxel을 가진 메시가 없거나 everyBin이면 거짓이다.
    bool hasVoxelColumn = false;

    bool IsEmpty() const noexcept {
        return clusters.IsEmpty();
    }

    uint32 RowOf(uint32 view, uint32 column) const noexcept {
        return view * columns + column;
    }

    // hasVoxelColumn일 때만 부른다. 정점 수가 다른 칸과 다르므로 voxel 셰이더로만 그린다.
    uint32 VoxelRowOf(uint32 view) const noexcept {
        return RowOf(view, columns - 1);
    }
};

// 대상에 바로 그리는 view들(그림자, custom depth, 선택, Radia 카드)의 cluster를 고르고, 간접 그리기
// 하나가 목록 하나가 되게 나눈다(Docs/Design/Polyte 5.8.1절). 그리는 것은 부르는 쪽이다. 메인
// view의 용량과 섞이지 않게 쓰는 쪽마다 하나를 갖는다.
//
// 사용 예(렌더 lane):
//   lists.BeginFrame(frame, settings);                 // 그래프 기록 전, 프레임마다
//   auto made = lists.AddLists(frame, settings, inputs);
//   ... view와 칸마다 commands.DrawIndirect(arguments, PolyteShadingGpu::ArgumentOffset(row)) ...
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteListGpu {
public:
    explicit PolyteListGpu(Allocator& allocator) noexcept;
    PolyteListGpu(const PolyteListGpu&) = delete;
    PolyteListGpu& operator=(const PolyteListGpu&) = delete;

    // 엔진 셰이더에서 연다. 실패하면 닫힌 상태다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    // 가상 그림자의 목록도 만들 수 있게 한다. Open 뒤에 부른다. 오류는
    // PolyteCullGpu::OpenVirtualShadows와 같다.
    Result<void> OpenVirtualShadows(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return open_;
    }

    // 다 온 카운터를 읽어 용량을 늘리고 다음 것을 요청한다. 렌더러 프레임의 첫 호출만 일한다.
    // 그래프를 실행하는 중이 아닐 때, AddLists를 부르지 않는 프레임에도 부른다.
    void BeginFrame(const SceneGpuFrame& frame, const PolyteSettings& settings) noexcept;

    // culling과 목록 pass들을 넣는다. 한 프레임에 여러 번 부를 수 있다(카운터는 프레임마다 하나씩
    // 돌아가며 읽는다). 후보가 없으면 빈 결과다. 오류: 셰이더가 없거나 입력이 모자라면
    // InvalidArgument, 할당·그래프·파이프라인 오류.
    Result<PolyteListOutput> AddLists(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                      const PolyteListInputs& inputs) noexcept;

    // 앞의 AddLists가 보류한 것을 currentHzb로 다시 보아 더 그릴 목록을 만든다. main은 그 결과이고
    // inputs는 그때와 같다. 앞의 것을 그려 HZB를 다시 만든 뒤, 다음 AddLists 앞에 부른다. main에
    // 있던 것은 들어 있지 않다. culled.needsPost가 거짓이면 무동작이고 빈 결과다. 오류:
    // currentHzb가 null이면 InvalidArgument, 그 밖에는 AddLists와 같다.
    //
    // 사용 예:
    //   auto main = lists.AddLists(frame, settings, inputs);
    //   ... main을 그리고 HZB를 다시 만든다 ...
    //   auto post = lists.AddPostLists(frame, settings, inputs, main.Value(), hzb);
    //   ... post를 그린다 ...
    Result<PolyteListOutput> AddPostLists(const SceneGpuFrame& frame,
                                          const PolyteSettings& settings,
                                          const PolyteListInputs& inputs,
                                          const PolyteListOutput& main,
                                          GraphTextureView currentHzb) noexcept;

    // compute로 그리는 변위의 큰 patch를 나누고 칸마다 모은다(13.4절). lists는 AddLists나
    // AddPostLists의 결과이고 inputs는 그때와 같다. clusters.computeRows가 0이 아니면, 그 줄들을
    // 그려 대기열을 채운 뒤에 부른다. 나눌 것이 없으면 무동작이다. 오류:
    // PolytePatchSplitGpu::AddSplits와 같다.
    //
    // 사용 예:
    //   ... 칸마다 commands.DispatchIndirect(clusters.arguments, computeRows + 칸) ...
    //   auto added = lists.AddPatchSplits(frame, inputs, out);
    //   ... 칸마다 commands.DispatchIndirect(clusters.patches.rowArguments, 칸) ...
    Result<void> AddPatchSplits(const SceneGpuFrame& frame, const PolyteListInputs& inputs,
                                const PolyteListOutput& lists) const noexcept;

    // 같은 입력의 결과가 달라질 수 있을 때마다 커진다: 목록의 용량이 늘었거나 허용 오차, 변위
    // 설정이 바뀌었다. 결과를 여러 프레임 쓰는 쪽(그림자 캐시)이 저장하고 비교한다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    void Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

    const PolyteCullGpu& Culling() const noexcept {
        return culling_;
    }

    // PolyteCullGpu::SetDeferredLimit과 같다(시험).
    void SetDeferredLimit(uint32 limit) noexcept {
        culling_.SetDeferredLimit(limit);
    }

private:
    // 이번 단계가 고른 cluster를 칸마다의 목록으로 나눈다. out의 culled와 binRemap은 채워져 있다.
    // main은 Post일 때의 AddLists 결과다.
    Result<void> AddColumns(const SceneGpuFrame& frame, const PolyteSettings& settings,
                            const PolyteListInputs& inputs, const PolyteListOutput* main,
                            PolyteListOutput& out) noexcept;

    PolyteCullGpu culling_;
    PolyteRasterArgsGpu arguments_;
    PolyteMaterialClusterGpu clusters_;
    PolyteTessellateGpu tessellation_;
    // 가상 그림자의 변위를 compute로 그릴 때만 쓴다(13.4.3절).
    PolytePatchSplitGpu patchSplitter_;
    Allocator* allocator_;
    uint64 frame_ = NumericLimits<uint64>::Max();
    uint64 revision_ = 1;
    float pixelsPerEdge_ = 0.0f;
    float dicingRate_ = 0.0f;
    // 변위의 patch와 작은 삼각형 목록의 상한이다.
    uint32 patchLimits_[2] = {};
    bool tessellates_ = false;
    // 이 프레임의 AddLists 수와, 그 가운데 카운터를 읽는 순번이다.
    uint32 calls_ = 0;
    uint32 countedCall_ = 0;
    bool counted_ = false;
    // 마지막 AddLists의 카운터를 AddPostLists가 읽는다.
    bool countsPost_ = false;
    bool open_ = false;
};

} // namespace rocks::render
