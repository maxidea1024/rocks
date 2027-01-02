#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteExportGpu.h>
#include <Renderer/PolyteMaterialClusterGpu.h>
#include <Renderer/PolytePatchSplitGpu.h>
#include <Renderer/PolyteRasterGpu.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/PolyteShadingGpu.h>
#include <Renderer/PolyteTessellateGpu.h>
#include <Renderer/PolyteVisualizeGpu.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

class PolyteSectionTable;
class SceneTableBuffer;
struct ViewConstants;

// 섹션 상태 표에서 바뀐 구간을 장치에 올리고 이 그래프의 view(R32Uint)를 준다. 표가 비었으면
// null이다. buffer는 PolyteSectionsLabel로 놓는다. 오류: 장치의 버퍼 상한을 넘으면
// CapacityExceeded, 할당·장치 실패. 올리지 못한 구간은 다음에 다시 올린다.
ROCKS_RENDERER_API Result<GraphBufferView> UploadPolyteSections(const SceneGpuFrame& frame,
                                                                Allocator& allocator,
                                                                SceneTableBuffer& buffer,
                                                                PolyteSectionTable& table) noexcept;
inline constexpr char PolyteSectionsLabel[] = "PolyteSections";

struct PolyteViewOutput;

// 머티리얼 래스터의 단계다. Patches는 변위를 compute로 그릴 때만 있다(13.4절): Clusters가 작은
// 삼각형을 그리며 큰 patch를 대기열에 넣고, 그것을 나눈 뒤 Patches가 그린다.
enum class PolyteMaterialRasterStage : uint8 {
    Clusters,
    Patches,
};

// 머티리얼이 깊이를 정하는 섹션을 그리는 함수다(5.7절). 머티리얼을 아는 쪽이 준다. AddMain과
// AddPost가 bin마다의 cluster 목록(과 변위 섹션의 작은 삼각형)을 만든 뒤 단계마다 한 번씩 부른다.
struct PolyteMaterialRasterHook {
    void* user = nullptr;
    Result<void> (*add)(void* user, const PolyteViewOutput& drawn,
                        const PolyteMaterialClusterOutput& clusters,
                        PolyteMaterialRasterStage stage) noexcept = nullptr;

    // function은 이 값을 쓰는 동안 살아 있어야 한다.
    template <typename Function>
    static PolyteMaterialRasterHook Of(Function& function) noexcept {
        PolyteMaterialRasterHook hook;
        hook.user = &function;
        hook.add = [](void* user, const PolyteViewOutput& drawn,
                      const PolyteMaterialClusterOutput& clusters,
                      PolyteMaterialRasterStage stage) noexcept {
            return (*static_cast<Function*>(user))(drawn, clusters, stage);
        };
        return hook;
    }
};

// Polyte로 그리는 view 하나다. 모두 이 그래프의 것이다.
struct PolyteViewInputs {
    // null이면 그릴 수 없다(InvalidArgument).
    const PolyteBinding* meshes = nullptr;
    const ViewConstants* view = nullptr;
    // 보는 방향이다(단위 길이).
    shader::ShaderFloat3 forward;
    IntVec2 renderSize;
    Span<const PolyteCullCandidate> candidates;
    // GPU Scene 항목, skin 자료(PolyteCullInputs::skin), 인스턴스 묶음의 값,
    // InstanceCustomData(모두 RGBA32Float), 섹션 상태 표(R32Uint)다.
    GraphBufferView scene;
    GraphBufferView skin;
    GraphBufferView instanceGroups;
    GraphBufferView instanceCustomData;
    GraphBufferView sections;
    PolyteExportDepth depth;
    // 이전 프레임의 furthest HZB다. null이면 가림을 보지 않는다. view의 크기와 HZB의 크기는 두
    // 프레임이 같다.
    GraphTextureView previousHzb;
    // 머티리얼 래스터가 필요한 bin이 있을 때만 둔다. add가 null이면 그 단계를 건너뛴다.
    PolyteMaterialRasterHook materialRaster;
    // candidates가 쓰는 셰이딩 bin 번호의 끝(가장 큰 번호 + 1)이다. materialRaster가 있을 때 쓴다.
    uint32 binLimit = 0;
    // candidates가 쓰는 변위 머티리얼의 bin이다. materialRaster가 있을 때 쓴다.
    Span<const PolyteDisplacedColumn> displaced;
};

// view 하나를 그린 결과다. 만든 그래프에서만 쓴다.
struct PolyteViewOutput {
    PolyteCullOutput culled;
    PolyteVisibilityTarget visibility;
    // Main이 나눈 변위 표면이다. compute로 그리면 비었다.
    PolyteTessellationOutput displaced;
    // compute로 그린 변위 표면 가운데 Main이 미룬 것이다. Post가 없으면 비었다.
    PolytePatchSplitOutput occludedPatches;

    bool IsEmpty() const noexcept {
        return culled.IsEmpty();
    }
};

// view의 Polyte 인스턴스를 장면 깊이와 velocity에 그린다(Docs/Design/Polyte 5.1–6.1절, UE
// DeferredShadingRenderer RenderNanite). cluster 고르기, 고정 기능과 머티리얼 래스터, 내보내기를
// 순서대로 부르고, 카운터는 프레임마다 view 하나씩 돌아가며 읽는다. RendererGpu가 하나를 갖는다.
//
// 사용 예(장면마다, depth prepass 자리):
//   views.BeginFrame(frame, settings);                        // 그래프 기록 전
//   auto drawn = views.AddMain(frame, settings, inputs);      // 깊이를 지우고 시작한다
//   ... 보통 메시의 depth prepass를 잇고 현재 HZB를 만든다 ...
//   (void)views.AddPost(frame, settings, inputs, drawn.Value(), hzb);
//   ... velocity pass ...
//   (void)views.AddVelocity(frame, inputs, drawn.Value(), velocity, format);
//   ... 보통 메시의 base pass ...
//   auto tiles = views.AddShadingTiles(frame, inputs, drawn.Value(), rows.bins, bufferSize);
//
// 한 view의 AddMain과 AddPost 사이에 다른 view의 AddMain을 부르지 않는다. 스레드: 렌더 lane
// 전용이다.
class ROCKS_RENDERER_API PolyteViewGpu {
public:
    explicit PolyteViewGpu(Allocator& allocator) noexcept;
    PolyteViewGpu(const PolyteViewGpu&) = delete;
    PolyteViewGpu& operator=(const PolyteViewGpu&) = delete;

    // 엔진 셰이더에서 연다. 실패하면 닫힌 상태다. 오류: 집합에 없으면 NotFound(Polyte를 쿠킹하지
    // 않는 backend), 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return open_;
    }

    // 지난 호출 뒤에 Open이 성공했으면 참을 주고 지운다(RendererPolyte::MarkAvailable을 부를 때).
    bool TakeOpened() noexcept {
        const bool opened = opened_;
        opened_ = false;
        return opened;
    }

    // 다 온 카운터를 읽고 다음 것을 요청한다. 렌더러 프레임의 첫 호출만 일한다. 그래프를 실행하는
    // 중이 아닐 때 부른다.
    void BeginFrame(const SceneGpuFrame& frame, const PolyteSettings& settings) noexcept;

    // 이전 프레임에 보인 것을 그린다. 깊이와 스텐실을 0으로 지우고 시작한다. 오류: 셰이더가 없거나
    // 입력이 모자라면 InvalidArgument, 할당·그래프·파이프라인 오류.
    Result<PolyteViewOutput> AddMain(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                     const PolyteViewInputs& inputs) noexcept;

    // AddMain이 가려졌다고 본 것을 현재 furthest HZB로 다시 보고 마저 그린다. AddMain에
    // previousHzb를 주지 않았으면 무동작이다. settings와 inputs는 AddMain에 준 것과 같다. 오류:
    // AddMain과 같다.
    Result<void> AddPost(const SceneGpuFrame& frame, const PolyteSettings& settings,
                         const PolyteViewInputs& inputs, const PolyteViewOutput& drawn,
                         GraphTextureView currentHzb) noexcept;

    // 움직이는 인스턴스의 velocity를 이미 그린 velocity에 잇는다. 오류: AddMain과 같다.
    Result<void> AddVelocity(const SceneGpuFrame& frame, const PolyteViewInputs& inputs,
                             const PolyteViewOutput& drawn, GraphTexture velocity,
                             graphics::PixelFormat format) noexcept;

    // 최종 장면 깊이에서 보이는 픽셀을 bin의 타일로 나눈다. bufferSize는 inputs.depth 텍스처의
    // 크기다. 오류: AddMain과 같다.
    Result<PolyteShadingOutput> AddShadingTiles(const SceneGpuFrame& frame,
                                                const PolyteViewInputs& inputs,
                                                const PolyteViewOutput& drawn,
                                                Span<const PolyteShadingBin> bins,
                                                IntVec2 bufferSize) const noexcept;

    // 장치 자원을 놓고 닫는다.
    void Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

    const PolyteCullGpu& Culling() const noexcept {
        return culling_;
    }

    // AddMain의 결과를 색으로 보인다. Open한 뒤에 쓴다.
    const PolyteVisualizeGpu& Visualizer() const noexcept {
        return visualizer_;
    }

private:
    // 한 단계의 래스터다. hzb는 그 단계가 가림을 보는 피라미드다. 변위의 결과를 pieces와
    // occluded에 남긴다.
    struct RasterPhase {
        GraphTextureView hzb;
        bool isPost = false;
        PolyteTessellationOutput pieces;
        PolytePatchSplitOutput occluded;
    };

    Result<void> AddRaster(const SceneGpuFrame& frame, const PolyteSettings& settings,
                           const PolyteViewInputs& inputs, const PolyteViewOutput& drawn,
                           RasterPhase& phase) noexcept;
    Result<void> AddMaterialRaster(const SceneGpuFrame& frame, const PolyteSettings& settings,
                                   const PolyteViewInputs& inputs, const PolyteViewOutput& drawn,
                                   GraphBuffer rasterArguments, RasterPhase& phase) noexcept;
    Result<void> AddCounters(const SceneGpuFrame& frame) noexcept;

    PolyteCullGpu culling_;
    PolyteRasterGpu raster_;
    PolyteMaterialClusterGpu materialClusters_;
    PolyteTessellateGpu tessellation_;
    PolytePatchSplitGpu patchSplitter_;
    PolyteExportGpu exporter_;
    PolyteShadingGpu shading_;
    PolyteVisualizeGpu visualizer_;
    uint64 frame_ = NumericLimits<uint64>::Max();
    // 이 프레임에 그린 view 수와, 그 가운데 카운터를 읽는 순번이다.
    uint32 views_ = 0;
    uint32 countedView_ = 0;
    bool open_ = false;
    bool opened_ = false;
};

} // namespace rocks::render
