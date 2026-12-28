#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/VirtualTextureCells.h>
#include <Renderer/VirtualTexturePage.h>
#include <Renderer/VirtualTexturePageMap.h>
#include <Renderer/VirtualTexturePool.h>
#include <Renderer/VirtualTextureSettings.h>

namespace rocks::render {

class VirtualTextureProducer;

// 가상 텍스처의 모양이다.
struct VirtualTextureDesc {
    RenderSceneId scene;
    VirtualTexturePoolId pool;
    // level 0의 페이지 수다. 2의 거듭제곱이고 VirtualTextureMaxTableSide까지다. isAdaptive면
    // VirtualTextureMaxPagesPerAxis까지다.
    uint32 columns = 1;
    uint32 rows = 1;
    // 가장 거친 level이다. 긴 축의 log2 이하다. 칸으로 나누면 칸의 level 수 이상이어야 한다. 이
    // level의 페이지는 모두 잠근다.
    uint32 maxLevel = 0;
    // 페이지 바깥의 테두리다(테두리 texel ÷ 타일 크기). 다시 그릴 페이지를 고를 때 쓴다.
    float border = 0.0f;
    // 클수록 먼저 만든다.
    uint8 priority = 0;
    // 예산이 남으면 쓰는 페이지를 계속 다시 그린다.
    bool continuousUpdate = false;
    // 긴 축의 페이지가 2^11개 이상이면 페이지 테이블을 칸으로 나눈다(11장). 그보다 작으면 뜻이
    // 없다.
    bool isAdaptive = false;
    // 내용을 그리는 쪽이다. 가상 텍스처보다 오래 산다. 없으면 모든 페이지가 늘 준비된 것으로 본다.
    VirtualTextureProducer* producer = nullptr;
};

// UV 사각형이다. 가상 텍스처 전체가 [0, 1]²이다.
struct VirtualTextureRegion {
    Vec2d min{0.0, 0.0};
    Vec2d max{1.0, 1.0};
    // Invalidate는 level마다 그 level의 페이지 크기의 이 비율만큼 축마다 더 넓힌다. 다른 함수는
    // 읽지 않는다.
    Vec2 pageMargin{0.0f, 0.0f};
};

// 이 프레임에 그릴 타일 하나다. 생산자가 page의 내용을 pool의 tile에 놓는다.
struct VirtualTexturePageTarget {
    VirtualTextureId texture;
    VirtualTexturePoolId pool;
    uint32 tile = 0;
    VirtualTexturePage page;

    bool operator==(const VirtualTexturePageTarget&) const noexcept = default;
};

// 마지막 Update의 수다.
struct VirtualTextureStatistics {
    // 피드백과 미리 부르기가 원한 페이지와, 그 가운데 없던 페이지다.
    uint32 requested = 0;
    uint32 missing = 0;
    // 새로 만든 타일(잠근 것 포함), 다시 그린 타일, 이어 고친 타일이다.
    uint32 produced = 0;
    uint32 redrawn = 0;
    uint32 continuous = 0;
    // 다시 그리지 않고 푼 타일과, 자리를 내준 타일이다.
    uint32 dropped = 0;
    uint32 evicted = 0;
    // 풀에 자리가 없어 만들지 못한 페이지다.
    uint32 rejected = 0;
    // 생산자가 아직 준비하지 못해 넘긴 페이지다.
    uint32 pending = 0;
    // 아직 기다리는 다시 그리기다.
    uint32 dirty = 0;
    // 페이지 테이블에 자리가 있는 칸과, 키운 칸, 자리를 내주려고 줄이거나 없앤 칸, 자리가 없어
    // 키우지 못한 칸이다(11.5절).
    uint32 cells = 0;
    uint32 cellsGrown = 0;
    uint32 cellsShrunk = 0;
    uint32 cellsRefused = 0;
    // 칸으로 나눈 페이지 테이블의 texel 수와 그 가운데 자리를 준 것이다. 그런 테이블이 없으면
    // 0이다.
    uint64 cellTableTexels = 0;
    uint64 cellTableTexelsUsed = 0;
};

// 가상 텍스처의 페이지를 관리한다(Docs/Design/VirtualTexture 3장 — UE FVirtualTextureSystem). 풀과
// 공간을 갖고, 피드백을 읽어 이 프레임에 그릴 타일을 고르고, 페이지 테이블 고치기를 만든다. GPU
// 자원과 내용을 그리는 일은 모른다. 풀은 모든 장면이 함께 쓰고 공간 번호는 장면마다 따로다.
//
// 사용 예:
//   auto pool = system.AddPool(22, 22);
//   VirtualTextureDesc desc;
//   desc.scene = scene; desc.pool = pool.Value(); desc.columns = desc.rows = 256; desc.maxLevel =
//   8; auto texture = system.Add(desc, frame);
//   // 프레임마다
//   (void)system.AddFeedback(scene, cells, boardFrame);
//   (void)system.Update(scene, budget, frame, targets);   // 실패하면 targets가 빌 뿐이다
//   ... // targets를 그리고, 장면의 텍스처마다 system.BuildEdits로 테이블을 고친다
//   system.Complete(scene, graphSucceeded);
//
// 한 그래프에서 여러 장면을 그리면 장면마다 Update와 BuildEdits와 그리기를 끝내고 다음 장면으로
// 간다. 뒤의 장면은 앞 장면의 오래된 타일만 가져간다. 그 변화는 BuildEdits 뒤의
// 것이라 Complete가 지우지 않고, 앞 장면의 다음 BuildEdits에 나온다. 앞 장면은 이미 기록한 테이블로
// 옛 내용을 읽으므로, 그래프는 가져간 타일을 그 뒤에 채워야 한다. Complete는 그래프가 끝난 뒤
// 장면마다 부른다. 장면의 Update부터 Complete까지 그 장면의 것을 Remove하지 않는다.
//
// frame은 모든 장면이 함께 쓰는 렌더러의 프레임 번호이고 줄지 않는다. 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API VirtualTextureSystem {
public:
    explicit VirtualTextureSystem(Allocator& allocator) noexcept;

    VirtualTextureSystem(const VirtualTextureSystem&) = delete;
    VirtualTextureSystem& operator=(const VirtualTextureSystem&) = delete;

    // 타일이 columns × rows인 풀을 더한다. 오류: 크기가 맞지 않으면 InvalidArgument, 할당 실패.
    Result<VirtualTexturePoolId> AddPool(uint32 columns, uint32 rows) noexcept;

    // 풀을 없앤다. 오류: 없는 풀이면 StaleHandle, 쓰는 가상 텍스처가 있으면 Busy.
    Result<void> RemovePool(VirtualTexturePoolId pool) noexcept;

    // 풀을 비우고 타일 수를 바꾼다. 풀의 텍스처를 잃었거나 크기를 바꿀 때 부른다. 이 풀을 쓰는 가상
    // 텍스처는 페이지를 모두 놓고, 잠근 페이지를 다시 그릴 때까지 준비되지 않은 상태가 된다. 오류:
    // 없는 풀이면 StaleHandle, Update한 타일이 Complete를 기다리면 Busy, 크기가 맞지 않거나 잠글
    // 페이지가 들어가지 않으면 InvalidArgument, 할당 실패. 실패하면 바뀌지 않는다.
    Result<void> ResetPool(VirtualTexturePoolId pool, uint32 columns, uint32 rows) noexcept;

    // 없으면 null이다.
    const VirtualTexturePool* Pool(VirtualTexturePoolId pool) const noexcept;

    // 잠글 페이지가 풀에 들어가는지다. 아니면 가상 텍스처가 끝내 준비되지 않으므로 Add가 받지
    // 않는다. 풀은 있어야 한다.
    static uint32 LockedPageCount(const VirtualTextureDesc& desc) noexcept;
    // 타일이 capacity개인 풀이 페이지 locked개를 잠글 수 있는지다.
    static bool LocksFit(uint64 locked, uint32 capacity) noexcept;
    bool LockedPagesFit(const VirtualTextureDesc& desc) const noexcept;

    // 이 장면에 가상 텍스처를 하나 더할 공간이 남았는지다.
    bool HasFreeSpace(const RenderSceneId& scene) const noexcept;

    // 가상 텍스처를 더한다. 가장 거친 페이지가 모두 그려질 때까지 IsReady가 거짓이다. 오류: 모양이
    // 맞지 않거나 잠글 페이지가 풀에 들어가지 않으면 InvalidArgument, 풀이 없으면 StaleHandle, 이
    // 장면의 공간이 모자라면 CapacityExceeded, 할당 실패.
    Result<VirtualTextureId> Add(const VirtualTextureDesc& desc, uint64 frame) noexcept;

    // 타일을 모두 놓고 없앤다. 미리 부르기도 끝난다. 없으면 아무것도 하지 않는다.
    void Remove(VirtualTextureId texture) noexcept;

    bool Contains(VirtualTextureId texture) const noexcept {
        return textures_.IsValid(texture.slot);
    }

    // 셰이더에 보여도 되는지다.
    bool IsReady(VirtualTextureId texture) const noexcept;

    // 장면 안의 공간 번호(0–15)다. 있는 가상 텍스처여야 한다.
    uint32 Space(VirtualTextureId texture) const noexcept;

    // 없으면 null이다. 다음 Add나 Remove까지 유효하다.
    const VirtualTexturePageMap* Pages(VirtualTextureId texture) const noexcept;

    // 칸으로 나누는 가상 텍스처의 배치다. 없거나 나누지 않으면 null이다. 다음 Add나 Remove까지
    // 유효하다.
    const VirtualTextureCells* Cells(VirtualTextureId texture) const noexcept;

    // 페이지 테이블이 낡았는지다. 페이지나 칸이 바뀐 뒤 아직 GPU에 반영되지 않았다. 없으면
    // 거짓이다.
    bool HasTableChanges(VirtualTextureId texture) const noexcept;

    // 바뀐 페이지의 테이블 고치기 목록을 만든다. Update가 실패했어도 부른다. 고르다 만 타일이 이미
    // 풀렸을 수 있다. 오류: 없으면 StaleHandle, 할당 실패(그래프가 실패한 것과 같이 다룬다).
    Result<void> BuildEdits(VirtualTextureId texture, VirtualTexturePageTableEdits& out) noexcept;

    // 페이지 테이블 텍스처를 새로 만들었을 때 부른다. 다음 고치기가 전체를 다시 만든다.
    void RequestTableRebuild(VirtualTextureId texture) noexcept;

    // region에 닿는(테두리 포함) 있는 페이지를 다시 그리게 한다. dirty가 None이거나 region이
    // 비었으면 아무것도 하지 않는다.
    void Invalidate(VirtualTextureId texture, const VirtualTextureRegion& region,
                    VirtualTextureDirty dirty, uint64 frame) noexcept;

    // 페이지 하나만 다시 그리게 한다. 풀에 없으면 아무것도 하지 않는다.
    void InvalidatePage(VirtualTextureId texture, const VirtualTexturePage& page,
                        VirtualTextureDirty dirty, uint64 frame) noexcept;

    // 페이지를 덜 그렸는지 적는다. 덜 그린 페이지의 미리 부르기는 끝나지 않으므로, 보이지 않아도
    // 다시 그릴 때까지 풀에 남는다. 풀에 없으면 아무것도 하지 않는다.
    void SetIncomplete(VirtualTextureId texture, const VirtualTexturePage& page,
                       bool isIncomplete) noexcept;

    // region을 덮는 level의 페이지를 미리 만든다. 페이지마다 온전히 한 번씩 만들면 끝난다. 만든
    // 페이지는 붙잡지 않으므로, 풀이 모자라면 끝날 때 이미 빠진 것이 있을 수 있다. 붙잡으면 뒤에
    // 더한 가상 텍스처의 잠글 페이지와 서로 막혀 둘 다 끝나지 않는다. 오류: 없는 가상 텍스처면
    // StaleHandle, level이나 region이 맞지 않으면 InvalidArgument, 끝나지 않은 다른 미리 부르기와
    // 합쳐 잠그지 않은 타일보다 많으면 CapacityExceeded, 할당 실패.
    Result<VirtualTexturePreloadId>
    Preload(VirtualTextureId texture, const VirtualTextureRegion& region, uint32 level) noexcept;

    // 아직 만드는 중인지다. 끝났거나 취소했거나 가상 텍스처가 없어졌으면 거짓이다.
    bool IsPreloading(VirtualTexturePreloadId preload) const noexcept {
        return preloads_.IsValid(preload.slot);
    }

    void CancelPreload(VirtualTexturePreloadId preload) noexcept;

    // 피드백 판 하나를 더한다. boardFrame은 판을 그린 프레임이다. Update 전에 여러 번 부를 수 있다.
    // 오류: 할당 실패(그 판의 나머지 요청을 잃는다).
    Result<void> AddFeedback(const RenderSceneId& scene, Span<const uint32> cells,
                             uint64 boardFrame) noexcept;

    // 이 프레임에 그릴 타일을 고르고 맵에 잇는다. targets는 비우고 채운다. 같은 상태와 입력은 늘
    // 같은 순서를 낸다. 예산은 이 장면의 것이다. 오류: 할당 실패(고른 것을 모두 물리고 targets가
    // 빈다). 실패해도 자리를 내준 타일이 있을 수 있으므로, 이 장면을 그리면 BuildEdits와 Complete를
    // 부른다.
    Result<void> Update(const RenderSceneId& scene, const VirtualTextureBudget& budget,
                        uint64 frame, Array<VirtualTexturePageTarget>& targets) noexcept;

    // 이 장면의 마지막 Update의 결과를 알린다. 실패면 고른 타일을 물리고, 다음 고치기가 테이블
    // 전체를 다시 만든다.
    void Complete(const RenderSceneId& scene, bool succeeded) noexcept;

    const VirtualTextureStatistics& Statistics() const noexcept {
        return statistics_;
    }

    // 깨끗한 판을 frame부터 다시 센다. 카메라를 옮긴 뒤에 자리 잡음을 기다릴 때 부른다. 그 전에
    // 그린 판은 세지 않는다.
    void RestartCleanFeedback(const RenderSceneId& scene, uint64 frame) noexcept;

    // 없는 페이지가 나오지 않은 채 이어진 피드백 판의 수다. 이 장면의 타일이 빠지면 0부터 다시
    // 센다. 가상 텍스처가 없는 장면이면 0이다.
    uint32 CleanFeedbackCount(const RenderSceneId& scene) const noexcept;

    // 이 장면에 지금까지 새로 그리거나 다시 그린 페이지의 수다. 늘 갱신하는 것과 실패한 프레임의
    // 것은 세지 않는다. 이 수가 멈추면 자리 잡는 일이 나아가지 않는 것이다. 가상 텍스처를 모두 뺀
    // 장면이면 0이다.
    uint64 DrawnPageCount(const RenderSceneId& scene) const noexcept;

    // 장면의 모든 가상 텍스처가 준비되었고, 다시 그릴 것과 미리 부르기가 없고, 깨끗한 판이
    // cleanBoards번 이어졌는지다.
    bool IsSettled(const RenderSceneId& scene, uint32 cleanBoards) const noexcept;

private:
    struct Texture {
        Texture(Allocator& allocator, const VirtualTextureDesc& description) noexcept
            : desc(description), pages(allocator, description.maxLevel), cells(allocator) {
        }

        VirtualTextureDesc desc;
        VirtualTexturePageMap pages;
        // 칸으로 나누지 않으면 IsActive가 거짓이다.
        VirtualTextureCells cells;
        uint64 createdFrame = 0;
        uint32 space = 0;
        bool ready = false;
    };

    struct SceneState {
        RenderSceneId scene;
        VirtualTextureId spaces[VirtualTextureSpaceCount];
        // 이 프레임보다 앞의 판은 깨끗한 판으로 세지 않는다.
        uint64 cleanSince = 0;
        uint32 cleanFeedback = 0;
        uint64 drawnPages = 0;
        // 마지막 Update가 고른 것이다. Complete가 drawnPages에 더한다.
        uint32 updatedPages = 0;
    };

    // level의 페이지 사각형이다. 끝은 넣지 않는다.
    struct PageRange {
        uint32 firstX = 0;
        uint32 firstY = 0;
        uint32 endX = 0;
        uint32 endY = 0;

        uint64 Count() const noexcept {
            return uint64{endX - firstX} * (endY - firstY);
        }

        bool Contains(const VirtualTexturePage& page) const noexcept {
            return page.x >= firstX && page.x < endX && page.y >= firstY && page.y < endY;
        }
    };

    struct PreloadState {
        explicit PreloadState(Allocator& allocator) noexcept
            : remaining(allocator), cells(allocator) {
        }

        bool Contains(VirtualTextureId owner, const VirtualTexturePage& page) const noexcept {
            return owner == texture && page.level == level && range.Contains(page);
        }

        VirtualTextureId texture;
        uint32 level = 0;
        PageRange range;
        // 아직 한 번도 만들지 않은 페이지의 키다.
        Array<uint64> remaining;
        // 아직 키우지 않은 칸이다. 자리가 없어도 한 번만 해 본다.
        Array<uint32> cells;
    };

    // 만들 페이지 후보다.
    struct Candidate {
        VirtualTextureId texture;
        VirtualTexturePage page;
        uint64 count = 0;
        uint64 score = 0;
        uint8 priority = 0;
    };

    // 다시 그릴 타일 후보다.
    struct DirtyTile {
        VirtualTexturePoolId pool;
        uint32 tile = 0;
        uint64 since = 0;
        VirtualTextureDirty dirty = VirtualTextureDirty::None;
    };

    // Update가 고르고 Complete를 기다리는 타일이다. 실패하면 되돌리는 데 쓴다.
    struct Pending {
        VirtualTexturePageTarget target;
        // 새로 이은 페이지인지다. 아니면 다시 그리는 타일이다.
        bool mapped = false;
        // 다시 그리기를 물릴 때 되돌릴 것이다.
        bool isIncomplete = false;
        VirtualTextureDirty dirty = VirtualTextureDirty::None;
        uint64 dirtyFrame = 0;
    };

    // 페이지 하나를 만들려 한 결과다.
    enum class ProduceOutcome : uint8 {
        Produced,
        // 생산자가 아직 준비하지 못했다. 자리를 건드리지 않는다.
        Pending,
        // 풀에 자리가 없다.
        NoRoom,
    };

    // region이 테두리까지 해서 닿는 페이지다. 경계에 닿기만 해도 넣는다.
    static PageRange TouchedRange(const VirtualTextureDesc& desc,
                                  const VirtualTextureRegion& region, uint32 level) noexcept;
    // region을 덮는 페이지다. 끝이 페이지의 경계면 다음 페이지는 넣지 않는다.
    static PageRange CoveringRange(const VirtualTextureDesc& desc,
                                   const VirtualTextureRegion& region, uint32 level) noexcept;
    static bool Covers(const VirtualTextureDesc& desc, const VirtualTexturePage& page) noexcept;
    // 풀을 쓰는 모든 가상 텍스처의 잠글 페이지 수다. 아직 만들지 않은 것도 센다.
    uint64 LockedPagesOf(VirtualTexturePoolId pool) const noexcept;

    SceneState* FindScene(const RenderSceneId& scene) noexcept;
    const SceneState* FindScene(const RenderSceneId& scene) const noexcept;
    // 있는 가상 텍스처의 풀은 없앨 수 없다(RemovePool).
    VirtualTexturePool& PoolOf(const Texture& texture) noexcept {
        return pools_[texture.desc.pool.slot];
    }

    Result<void> AddCandidate(VirtualTextureId texture, const VirtualTexturePage& page,
                              uint64 count) noexcept;
    // 피드백과 미리 부르기가 원한 칸을 예산만큼 키운다.
    Result<void> ChangeCells(SceneState& scene, const VirtualTextureBudget& budget,
                             uint64 frame) noexcept;
    Result<void> CollectRequests(const RenderSceneId& scene, uint64 frame) noexcept;
    Result<void> CollectPreloads(const RenderSceneId& scene, uint64 frame) noexcept;
    Result<void> ProduceLocked(const SceneState& scene, const VirtualTextureBudget& budget,
                               uint64 frame) noexcept;
    // 다시 그릴 타일을 순서대로 dirtyTiles_에 모은다. 보이지 않는 것은 푼다.
    Result<void> CollectDirty(const RenderSceneId& scene, const VirtualTextureBudget& budget,
                              uint64 frame) noexcept;
    // dirtyTiles_에서 많아야 allowance개를 그린다. next는 볼 차례이고 앞으로 나아간다.
    Result<void> RedrawDirty(uint32 allowance, uint64 frame, usize& next, uint32& used) noexcept;
    bool IsWaitingPreload(VirtualTextureId texture, const VirtualTexturePage& page) const noexcept;
    Result<void> RedrawContinuous(const SceneState& scene, uint32 allowance, uint32 threshold,
                                  uint64 frame) noexcept;
    // 생산자가 이 페이지를 지금 그릴 수 있는지다.
    static bool Prepare(const Texture& texture, const VirtualTexturePage& page) noexcept;
    // 생산자가 준비되었으면 타일을 정해 page를 잇는다.
    Result<ProduceOutcome> Produce(VirtualTextureId id, const VirtualTexturePage& page, bool locked,
                                   uint32 threshold, uint64 frame) noexcept;
    Result<void> Redraw(VirtualTexturePoolId pool, uint32 tile, uint64 frame) noexcept;
    Result<void> Select(const RenderSceneId& scene, const VirtualTextureBudget& budget,
                        uint64 frame) noexcept;
    void DropTile(VirtualTexturePool& pool, uint32 tile) noexcept;
    // 고른 타일 하나를 물린다.
    void Abandon(const Pending& pending) noexcept;

    Allocator* allocator_;
    SlotArray<VirtualTexturePool> pools_;
    SlotArray<Texture> textures_;
    SlotArray<PreloadState> preloads_;
    Array<SceneState> scenes_;
    // 피드백이 원한 페이지(가상 텍스처의 slot과 페이지 키)와 그 수다. Update가 비운다.
    HashMap<uint64, uint64> wanted_;
    // 아래는 프레임마다 다시 쓰는 작업 자리다.
    HashMap<uint32, uint32> cellCounts_;
    Array<uint64> wantedKeys_;
    Array<Candidate> candidates_;
    HashMap<uint64, uint32> candidateOfKey_;
    Array<DirtyTile> dirtyTiles_;
    Array<Pending> pending_;
    VirtualTextureStatistics statistics_;
};

} // namespace rocks::render
