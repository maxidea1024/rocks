#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/DeviceCaps.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PassFailureStreak.h>
#include <Renderer/ReadbackRing.h>
#include <Renderer/VirtualTextureProducer.h>
#include <Renderer/VirtualTextureSampling.h>
#include <Renderer/VirtualTextureSettings.h>
#include <Renderer/VirtualTextureSystem.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

struct GraphicsPipelineRequest;
struct SceneGpuFrame;

// 셰이더에 묶을 것이다. ready가 거짓이면 나머지는 비었고, 부르는 쪽이 대체 자원과 0인 상수를
// 묶는다.
struct VirtualTextureBinding {
    bool ready = false;
    GraphTexture pageTable;
    // 풀의 layer다. 생산자의 layout.layerCount개다.
    GraphTexture layers[VirtualTextureMaxLayers];
    VirtualTextureLookupConstants constants{};
};

// view 하나가 피드백을 적을 곳이다. board가 null이면 적지 않는다(상수는 0이다).
struct VirtualTextureFeedbackBinding {
    GraphTexture board;
    VirtualTextureFeedbackConstants constants{};
};

// 풀 하나의 상태다(통계와 시험).
struct VirtualTexturePoolStatistics {
    VirtualTexturePoolLayout layout;
    IntVec2 tiles;
    uint32 used = 0;
    uint32 locked = 0;
    float mipBias = 0.0f;
};

// 가상 텍스처의 GPU 쪽이다(Docs/Design/VirtualTexture 4장). 풀과 페이지 테이블 텍스처, 피드백의
// readback, 생산자 부르기를 맡는다. 어떤 페이지를 만들지는 VirtualTextureSystem이 정한다. 렌더러
// 하나에 하나이고 모든 장면이 함께 쓴다.
//
// 사용 예(프레임마다):
//   textures.BeginFrame(frame);
//   for (const RenderSceneId& scene : scenes) {
//       textures.Update(scene, frame.number);
//       if (auto drawn = textures.AddPasses(frame, scene); !drawn) { ... }   // 그래프의 실패다
//       (void)textures.PrepareFeedback(frame, scene, viewSizes);
//       auto binding = textures.Binding(frame, id);                // 그리는 pass가 묶는다
//       const VirtualTextureFeedbackBinding feedback = textures.Feedback(scene, viewIndex);
//       ... // 장면을 그리는 pass를 모두 기록한다
//   }
//   ... // 그래프를 실행한다
//   textures.Complete(graphSucceeded);
//
// 장면마다 Update부터 그리는 pass까지 끝낸 뒤 다음 장면으로 간다. 뒤의 장면이 앞 장면의 오래된
// 타일을 가져가면 그래프는 앞 장면이 다 읽은 뒤에 그 타일을 채우고, 앞 장면의 테이블은 다음
// 프레임에 고친다.
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API VirtualTextureGpu {
public:
    explicit VirtualTextureGpu(Allocator& allocator) noexcept;

    VirtualTextureGpu(const VirtualTextureGpu&) = delete;
    VirtualTextureGpu& operator=(const VirtualTextureGpu&) = delete;

    // 셰이더를 연다. 셰이더 집합이 바뀌면 다시 부른다. 오류: 집합에 타입이 없으면 NotFound(오래된
    // 쿠킹), 할당 실패. 실패하면 앞의 것이 남는다.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return pageTableMap_ != nullptr;
    }

    // 페이지 테이블을 고치는 파이프라인을 만든다. 만들었으면 바로 성공한다. 장치가 거부하면 Error를
    // 한 번 남기고 다음 Open까지 같은 오류를 돌려준다. 그런 장치에서는 가상 텍스처를 더하지 않는다.
    // 오류: Open 전 NotReady, 파이프라인의 오류.
    Result<void> OpenPipeline(const SceneGpuFrame& frame) noexcept;

    bool HasPipeline() const noexcept {
        return hasPipeline_;
    }

    // 다음 BeginFrame부터 쓴다. 풀의 크기가 바뀌면 그때 풀을 비운다.
    void SetSettings(const VirtualTextureSettings& settings) noexcept;

    const VirtualTextureSettings& Settings() const noexcept {
        return settings_;
    }

    // 가상 텍스처를 더한다. desc의 pool과 border는 layout에서 채우므로 보지 않는다. producer는
    // 있어야 한다. 오류: layout이 장치에 맞지 않거나, 모양이 틀렸거나, 잠글 페이지가 풀에 들어가지
    // 않으면 InvalidArgument(필요한 타일 수를 Error로 남긴다), 장면의 공간이 모자라면
    // CapacityExceeded, 할당 실패.
    Result<VirtualTextureId> Add(const graphics::Device& device,
                                 const VirtualTexturePoolLayout& layout,
                                 const VirtualTextureDesc& desc, uint64 frame) noexcept;

    // 지금 있는 것을 그대로 둔 채 Add할 자리가 있는지 본다. 로그를 남기지 않는다. 성공이면 Add는
    // 할당에만 실패할 수 있다. desc의 모양은 옳아야 한다. 오류: 잠글 페이지가 풀에 들어가지 않거나,
    // 풀에 타일이 둘도 들어가지 않거나, 장면의 공간이 모자라면 CapacityExceeded. 다른 것을 없애거나
    // 풀을 키우면 풀릴 수 있다.
    Result<void> CheckRoom(const graphics::Device& device, const VirtualTexturePoolLayout& layout,
                           const VirtualTextureDesc& desc) const noexcept;

    // 없으면 아무것도 하지 않는다. 그 장면의 Update와 Complete 사이에는 부르지 않는다.
    void Remove(VirtualTextureId texture, Array<RenderHandle>& retired) noexcept;

    // 장면의 가상 텍스처와 피드백을 모두 없앤다. 부르는 때는 Remove와 같다.
    void RemoveScene(graphics::Device& device, const RenderSceneId& scene,
                     Array<RenderHandle>& retired) noexcept;

    // 가진 것을 모두 놓는다. 그 뒤에는 처음과 같다(셰이더는 열려 있다).
    void Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

    // 프레임의 처음에 한 번 부른다. 잃은 텍스처와 바뀐 설정을 처리하고, 앞 프레임의 피드백을
    // 읽는다.
    void BeginFrame(const SceneGpuFrame& frame) noexcept;

    // 장면의 이 프레임 타일을 고른다. 가상 텍스처가 없는 장면이면 아무것도 하지 않는다. 할당에
    // 실패하면 이 프레임에는 새 타일이 없다(Error를 한 번 남긴다).
    void Update(const RenderSceneId& scene, uint64 frame) noexcept;

    // 이 장면에 고른 타일을 생산자에게 그리게 하고 페이지 테이블을 고친다. 이 프레임에 Update하지
    // 않은 장면이면 아무것도 하지 않는다. 오류: 생산자의 오류, 그래프와 할당 오류. 반쯤 그린 타일이
    // 이어져 있으므로 Fail을 부른다.
    Result<void> AddPasses(const SceneGpuFrame& frame, const RenderSceneId& scene) noexcept;

    // 풀에 쓰는 pass를 모두 더했다. 이 프레임에 만든 풀 텍스처를 다음 프레임에도 쓰도록 내보낸다.
    // 아직 쓰는 pass가 없는 layer는 두고 넘어간다. 아무도 쓰지 않은 텍스처를 내보내면 그래프 전체가
    // 실패하기 때문이다. Produce 안에서 pass를 더하는 생산자의 것은 AddPasses가 부르고, 나중에
    // 더하는 쪽은 더한 뒤에 직접 부른다. 오류: 그래프의 오류.
    Result<void> KeepLayers(const SceneGpuFrame& frame, VirtualTexturePoolId pool) noexcept;

    // 장면의 피드백 판을 만들고 비운다. renderSizes는 view마다의 렌더 크기이고 줄을 차례로 나눠
    // 갖는다. 크기가 0인 view는 적지 않는다. 적는 view나 준비된 가상 텍스처가 없으면 만들지 않는다.
    // 오류: 그래프와 할당 오류.
    Result<void> PrepareFeedback(const SceneGpuFrame& frame, const RenderSceneId& scene,
                                 Span<const IntVec2> renderSizes) noexcept;

    // 이 장면의 이 프레임 타일을 믿을 수 없다. 이 프레임에는 이 장면의 것을 묶지 않고, Complete가
    // 그래프의 결과와 상관없이 실패로 다룬다. 다른 장면은 그대로다. Update하지 않은 장면이면
    // 아무것도 하지 않는다.
    void Fail(const RenderSceneId& scene) noexcept;

    // 이 프레임에 묶을 것이다. AddPasses 뒤에 부른다. 없거나 준비되지 않았거나 Fail한 장면의 것이면
    // ready가 거짓이다.
    // 오류: 그래프 오류.
    Result<VirtualTextureBinding> Binding(const SceneGpuFrame& frame,
                                          VirtualTextureId texture) noexcept;

    // PrepareFeedback에 준 순서의 view다. 이 프레임에 판이 없거나 적지 않는 view면 board가
    // null이다.
    VirtualTextureFeedbackBinding Feedback(const RenderSceneId& scene, usize view) const noexcept;

    // 그래프의 결과를 알린다. 부르지 않고 다음 BeginFrame이 오면 실패로 본다.
    void Complete(bool succeeded) noexcept;

    void Invalidate(VirtualTextureId texture, const VirtualTextureRegion& region,
                    VirtualTextureDirty dirty, uint64 frame) noexcept {
        system_.Invalidate(texture, region, dirty, frame);
    }

    void SetIncomplete(VirtualTextureId texture, const VirtualTexturePage& page,
                       bool isIncomplete) noexcept {
        system_.SetIncomplete(texture, page, isIncomplete);
    }

    void InvalidatePage(VirtualTextureId texture, const VirtualTexturePage& page,
                        VirtualTextureDirty dirty, uint64 frame) noexcept {
        system_.InvalidatePage(texture, page, dirty, frame);
    }

    Result<VirtualTexturePreloadId>
    Preload(VirtualTextureId texture, const VirtualTextureRegion& region, uint32 level) noexcept {
        return system_.Preload(texture, region, level);
    }

    void CancelPreload(VirtualTexturePreloadId preload) noexcept {
        system_.CancelPreload(preload);
    }

    void RestartCleanFeedback(const RenderSceneId& scene, uint64 frame) noexcept {
        system_.RestartCleanFeedback(scene, frame);
    }

    // 페이지의 상태와 통계를 묻는 데 쓴다.
    const VirtualTextureSystem& System() const noexcept {
        return system_;
    }

    // 피드백 칸 하나가 맡는 화면 타일의 한 변이다. 한 바퀴는 이것의 제곱 프레임이다. 칸이 모자란
    // 화면은 더 큰 타일을 쓴다.
    uint32 FeedbackTileSize() const noexcept {
        return settings_.feedbackTileSize;
    }

    usize PoolCount() const noexcept {
        return pools_.Size();
    }

    VirtualTexturePoolStatistics PoolStatistics(usize index) const noexcept;

    // 이 크기의 풀이 갖는 가로·세로 타일 수다. 정사각형에 가깝고 장치의 한도를 넘지 않는다. 타일이
    // 둘도 들어가지 않거나 layout이 틀렸으면 (0, 0)이다.
    static IntVec2 PoolTiles(const graphics::DeviceLimits& limits,
                             const VirtualTexturePoolLayout& layout, uint32 megabytes) noexcept;

private:
    struct PoolState {
        VirtualTexturePoolLayout layout;
        VirtualTexturePoolId id;
        IntVec2 tiles;
        // 크기를 맞춘 설정이다. 맞추지 못한 설정도 적어 두고 다시 시도하지 않는다.
        uint32 megabytes = 0;
        RenderHandle layers[VirtualTextureMaxLayers];
        // graphFrame의 그래프에 들인 것이다.
        GraphTexture graphLayers[VirtualTextureMaxLayers];
        uint64 graphFrame = 0;
        // 마지막으로 쓰는 가상 텍스처가 있던 프레임이다.
        uint64 usedFrame = 0;
    };

    struct TextureState {
        VirtualTextureId id;
        VirtualTextureDesc desc;
        RenderHandle pageTable;
        GraphTexture graphTable;
        uint64 graphFrame = 0;
    };

    struct SceneFeedback {
        explicit SceneFeedback(Allocator& allocator, const RenderSceneId& id) noexcept
            : scene(id), firstRows(allocator), cells(allocator) {
        }

        RenderSceneId scene;
        // 이 프레임의 판과 view마다의 첫 줄이다.
        GraphTexture board;
        uint64 boardFrame = 0;
        uint32 tileSize = 0;
        Array<uint32> firstRows;
        // 다음 프레임에 readback을 요청할 판이다.
        RenderHandle latest;
        usize latestBytes = 0;
        uint64 latestFrame = 0;
        SizedReadbackRing readbacks;
        // 고리의 칸마다 판을 그린 프레임이다.
        uint64 frames[ReadbackRingSize] = {};
        Array<uint32> cells;
    };

    // Update했고 Complete를 기다리는 장면이다.
    struct UpdatedScene {
        RenderSceneId scene;
        bool hasFailed = false;
    };

    UpdatedScene* FindUpdated(const RenderSceneId& scene) noexcept;
    GraphicsPipelineRequest PageTableRequest(ShaderSet& shaders) const noexcept;
    TextureState* FindTexture(VirtualTextureId texture) noexcept;
    PoolState* FindPool(VirtualTexturePoolId pool) noexcept;
    const SceneFeedback* FindFeedback(const RenderSceneId& scene) const noexcept;
    SceneFeedback* FindFeedback(const RenderSceneId& scene) noexcept;
    Result<PoolState*> PoolFor(const graphics::Device& device,
                               const VirtualTexturePoolLayout& layout, uint64 frame) noexcept;
    void ReleaseLayers(PoolState& pool, Array<RenderHandle>& retired) noexcept;
    void ReleaseFeedback(graphics::Device& device, SceneFeedback& feedback,
                         Array<RenderHandle>& retired) noexcept;
    // 풀을 설정한 크기로 바꾼다. 비웠으면 참이다.
    bool ResizePool(const SceneGpuFrame& frame, PoolState& pool) noexcept;
    void RefreshPools(const SceneGpuFrame& frame) noexcept;
    void CollectFeedback(const SceneGpuFrame& frame, SceneFeedback& feedback) noexcept;
    void RequestFeedback(const SceneGpuFrame& frame, SceneFeedback& feedback) noexcept;
    // 이 프레임의 그래프에 풀의 텍스처를 들이거나 만든다. 만든 것은 KeepLayers가 내보낸다. 오류:
    // 잃은 텍스처 NotReady, 그래프의 오류.
    Result<void> OpenLayers(const SceneGpuFrame& frame, PoolState& pool) noexcept;
    Result<void> OpenPageTable(const SceneGpuFrame& frame, TextureState& texture) noexcept;
    Result<void> ProduceTiles(const SceneGpuFrame& frame, const RenderSceneId& scene) noexcept;
    Result<void> UpdatePageTable(const SceneGpuFrame& frame, TextureState& texture) noexcept;

    Allocator* allocator_;
    VirtualTextureSystem system_;
    VirtualTextureSettings settings_;
    Array<PoolState> pools_;
    Array<TextureState> textures_;
    Array<SceneFeedback> feedback_;
    Array<UpdatedScene> updatedScenes_;
    // updatedScenes_의 타일이다.
    Array<VirtualTexturePageTarget> targets_;
    // 아래는 프레임마다 다시 쓰는 작업 자리다.
    Array<VirtualTexturePageTarget> sceneTargets_;
    Array<VirtualTexturePageTarget> textureTargets_;
    VirtualTexturePageTableEdits edits_;
    Array<uint32> editWords_;
    uint32 vertexEntry_ = NoShaderSetEntry;
    uint32 pixelEntry_ = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> pageTableMap_;
    bool hasPipeline_ = false;
    // 파이프라인을 만들지 못한 까닭이다. 되풀이해도 같은 것만 적는다.
    ErrorCode pipelineError_ = ErrorCode::None;
    // 마지막 BeginFrame의 번호다.
    uint64 frame_ = 0;
    // 이 프레임의 그래프에서 페이지 테이블을 고치지 못한 pass의 수다. pass가 더하고 Complete가
    // 비운다.
    PassFailureStreak tableFailures_;
    bool updateFailureReported_ = false;
    bool resizeFailureReported_ = false;
    // 풀이 모자라다고 알렸는지다. 풀의 크기를 바꾸면 다시 알린다.
    bool poolShortageReported_ = false;
};

} // namespace rocks::render
