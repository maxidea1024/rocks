#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderVolumeLightmapDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/VolumeLightmapLayout.h>
#include <Renderer/VolumeLightmapSamples.h>
#include <Renderer/VolumeLightmapUploadPlan.h>

namespace rocks::render {

// 장면의 볼륨 라이트맵 테이블이다(Docs/Design/Renderer 30.6.10절 RS7e4 — UE
// FPrecomputedVolumetricLightmapData::AddToSceneData와 FVolumetricLightmapSceneData). 바탕 하나와
// 조각들의 벽돌에 자리를 하나씩 배정하고, 켜진 볼륨의 색인을 CPU에서 합친다. 장치는 모른다.
//
// 볼륨은 받은 뒤 여러 프레임에 걸쳐 올라가고(Uploading), 다 올라가면 Ready를 게시한다. 테이블은
// 스스로 켜지 않는다. 게임 lane이 RenderVolumeLightmapUse로 켠다(결정 RL14).
//
// 굽는 중의 미리보기 바탕(RenderVolumeLightmapDesc::isPreview)은 게시된 바탕과 함께 올라 있을 수
// 있다. 켜져 있는 동안 화면은 그것만 쓴다. 게시된 바탕과 조각의 켜기·끄기는 기록만 하고, 미리보기를
// 끄면 기록대로 돌아온다(Docs/Design/Ignis 14.20.6절).
// 게시된 볼륨이 들 자리가 없으면 미리보기를 먼저 거부한다.
//
// 잘못된 자료와 한도를 넘는 볼륨은 Rejected로 남는다. id는 살아 있으므로 제거를 받는다. 죽은 id와
// 오래된 generation처럼 id 자체가 틀린 명령은 Error 로그 뒤 무시하고 센다.
//
// 스레드: 렌더 lane 전용이다.
//
// 사용 예(프레임마다):
//   table.Apply(changes);
//   render::VolumeLightmapUploadPlan plan(allocator);
//   if (table.Plan(limits, plan)) {
//       ... plan을 GPU 명령으로 기록하고 실행한다 ...
//       table.Commit(plan);   // 실패했으면 부르지 않는다(다음 Plan이 같은 일을 준다)
//   }
class ROCKS_RENDERER_API RenderVolumeLightmapTable {
public:
    explicit RenderVolumeLightmapTable(Allocator& allocator) noexcept;

    RenderVolumeLightmapTable(const RenderVolumeLightmapTable&) = delete;
    RenderVolumeLightmapTable& operator=(const RenderVolumeLightmapTable&) = delete;

    // 추가 id의 행까지 용량을 확보한다(Apply 전에 부른다). 오류: 할당 실패(테이블은 그대로).
    Result<void> Reserve(const SceneChangeList& changes) noexcept;

    // 조각 제거 → 바탕 제거 → 바탕 추가 → 조각 추가 → 켜기 순으로 적용한다. 벽돌 byte를 복사한다.
    // 복사할 메모리가 없으면 그 볼륨을 OutOfMemory로 거부한다.
    void Apply(const SceneChangeList& changes) noexcept;

    // 이번 프레임에 할 일을 out에 담는다. 새 볼륨에 자리를 배정하고(들지 않으면 거부한다) 한도
    // 안에서 올릴 벽돌을 고른다. 오류: 할당 실패(다음 프레임에 다시 부른다).
    Result<void> Plan(const VolumeLightmapUploadLimits& limits,
                      VolumeLightmapUploadPlan& out) noexcept;

    // plan을 GPU가 실행했음을 알린다. 다 올라간 볼륨은 Ready가 되고 CPU의 texel을 놓는다.
    void Commit(const VolumeLightmapUploadPlan& plan) noexcept;

    // GPU 텍스처의 내용을 잃었다. CPU에 남은 것이 없으므로 준비된 볼륨까지 모두 거부하고 끈다.
    void RejectAll(ErrorCode error, const char* reason) noexcept;

    // 이 장치가 볼륨을 올릴 수 없다. 올리는 중인 볼륨만 거부한다.
    void RejectUploading(ErrorCode error, const char* reason) noexcept;

    // 바탕이 켜져 있는가다. 거짓이면 볼륨 정책으로 그리지 않는다.
    bool IsEnabled() const noexcept;

    // 화면이 쓰는 바탕의 격자다(IsEnabled일 때만 뜻이 있다).
    const VolumeLightmapGrid& Grid() const noexcept {
        return grid_;
    }

    // 지금 계획한 배치다(볼륨이 없으면 빈 배치).
    const VolumeLightmapLayout& Layout() const noexcept {
        return layout_;
    }

    // GPU 텍스처에 올라가 있다고 아는 배치다(마지막 Commit — 없으면 빈 배치).
    const VolumeLightmapLayout& ResidentLayout() const noexcept {
        return residentLayout_;
    }

    // 합친 색인이다(꺼져 있으면 비어 있다). 다음 Apply나 Plan까지 유효하다.
    Span<const uint32> Indirection() const noexcept {
        return merged_.View();
    }

    // 켜진 볼륨의 벽돌 목록이다(표본 구 보기 — Docs/Design/Ignis 14.19.5절). 바탕의 벽돌 다음에
    // 덮는 차례로 조각의 벽돌이 온다. 꺼져 있으면 비어 있다. 합친 색인이 바뀐 뒤 처음 부를 때
    // 만들고, 다음 Apply나 Plan까지 유효하다. Plan 뒤에 부른다. 오류: 할당 실패.
    Result<Span<const VolumeLightmapSampleBrick>> SampleBricks() noexcept;

    // 살아 있는 볼륨의 상태다. 죽은 id는 Rejected다.
    RenderVolumeLightmapState StateOf(RenderVolumeLightmapId id) const noexcept;

    // 쓰는 벽돌 자리 수와 아직 올리지 않은 벽돌 수다(통계).
    uint32 UsedSlotCount() const noexcept {
        return usedSlotCount_;
    }

    uint32 PendingBrickCount() const noexcept;

    // 켜진 조각의 수와, 그 가운데 스트리밍 셀의 조각 수다(통계). 미리보기가 켜져 화면이 쓰지 않는
    // 동안에도 센다.
    uint32 UsedPartCount() const noexcept {
        return static_cast<uint32>(usedParts_.Size());
    }

    uint32 UsedCellPartCount() const noexcept {
        return usedCellPartCount_;
    }

    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    // desc가 렌더러 계약에 맞는지 본다(맞으면 null, 아니면 이유 — 영어 상수).
    static const char* ValidateDesc(const RenderVolumeLightmapDesc& desc) noexcept;

private:
    struct Row {
        explicit Row(Allocator& allocator) noexcept
            : indirection(allocator), positions(allocator), texels(allocator), slots(allocator) {
        }

        uint32 generation = 0;
        bool alive = false;
        // 게시된 바탕이나 미리보기 바탕이다.
        bool isBase = false;
        bool isPreview = false;
        // 스트리밍 셀의 조각인가다(RenderVolumeLightmapDesc::isCell).
        bool isCell = false;
        bool isUsed = false;
        // 자리를 배정받았는가다.
        bool isPlaced = false;
        RenderVolumeLightmapState state = RenderVolumeLightmapState::Rejected;
        RenderVolumeLightmapStatus* status = nullptr;
        VolumeLightmapGrid grid;
        uint32 brickSize = 0;
        uint32 brickCount = 0;
        uint32 uploadedBricks = 0;
        // 바탕의 색인이다(칸마다 자기 벽돌 번호와 칸 수).
        Array<uint32> indirection;
        // 조각의 벽돌마다 바탕 색인의 칸 번호다. 커지는 순서이고 겹치지 않는다.
        Array<uint32> positions;
        // 조각의 칸을 모두 담는 상자다(양 끝을 포함한다).
        IntVec3 firstCell;
        IntVec3 lastCell;
        // 올리지 않은 벽돌의 texel이다(다 올리면 비운다).
        Array<uint32> texels;
        Array<uint32> slots;
    };

    bool IsLive(RenderVolumeLightmapId id) const noexcept;
    void Violation(const char* command, RenderVolumeLightmapId id, const char* reason) noexcept;
    void Remove(RenderVolumeLightmapId id) noexcept;
    void Add(const RenderVolumeLightmapAdd& add) noexcept;
    void Use(const RenderVolumeLightmapUse& use) noexcept;
    void Reject(uint32 row, ErrorCode error, const char* reason) noexcept;
    // 자리를 가진 미리보기를 모두 거부한다. 하나라도 있었으면 참이다.
    bool RejectPlacedPreviews() noexcept;
    void ReleaseSlots(Row& row) noexcept;
    // 켜거나 끈 볼륨을 목록과 고칠 칸에 반영한다. 끄기는 행의 칸과 자리를 비우기 전에 부른다.
    void StartUsing(uint32 row) noexcept;
    void StopUsing(uint32 row) noexcept;
    void StopUploading(uint32 row) noexcept;
    void MarkPartCells(const Row& row) noexcept;
    // 화면이 쓰는 바탕의 행이다(없으면 NoRow). 켜진 미리보기가 게시된 바탕보다 먼저다.
    uint32 ShownBase() const noexcept;
    // 바탕을 켜거나 끈 뒤에 부른다. previous는 바꾸기 전의 ShownBase다. 그대로면 할 일이 없다.
    void FollowShownBase(uint32 previous) noexcept;
    // 쓰고 있는 가장 뒤의 자리 다음 번호다.
    uint32 UsedSlotEnd() const noexcept;
    // 거부되지 않은 조각의 수다.
    uint32 AcceptedParts() const noexcept;
    Result<void> CopyBricks(Row& row, const RenderVolumeLightmapDesc& desc) noexcept;
    // volume까지 드는 배치를 next에 준다. 들지 않으면 error를 채우고 까닭을 돌려준다.
    const char* FindLayout(const Row& volume, const VolumeLightmapUploadLimits& limits,
                           VolumeLightmapLayout& next, ErrorCode& error) const noexcept;
    Result<void> Place(uint32 row, const VolumeLightmapUploadLimits& limits) noexcept;
    // 합친 색인을 지금 상태로 맞추고 올릴 것을 out에 담는다.
    Result<void> UpdateIndirection(VolumeLightmapUploadPlan& out) noexcept;
    Result<void> RebuildIndirection() noexcept;
    // 켜진 볼륨들에서 구한 칸 하나의 색인 값이다.
    uint32 EntryOf(uint32 cell) const noexcept;

    Array<Row> rows_;
    // 올리는 중인 행이다. 추가한 차례다.
    Array<uint32> uploading_;
    // 켜진 조각의 행이다. 뒤의 것이 앞의 것을 덮는다: 셀의 조각이 먼저이고, 그 안에서 켠 차례다.
    Array<uint32> usedParts_;
    uint32 usedCellPartCount_ = 0;
    // 벽돌 자리마다 쓰는가다.
    Array<bool> slotUsed_;
    Array<uint32> merged_;
    // GPU의 색인이 지금 상태와 다를 수 있는 곳이다: 전부이거나 칸의 목록이다. 색인을 올린 계획을
    // 확정할 때만 지운다. 그래서 실패한 프레임 뒤에도 고칠 곳을 잃지 않는다.
    bool isRebuildNeeded_ = true;
    Array<uint32> dirtyCells_;
    // 이번 계획이 올리는 칸이다.
    Array<VolumeLightmapCellEdit> edits_;
    // 표본 구 보기의 벽돌 목록이다.
    Array<VolumeLightmapSampleBrick> sampleBricks_;
    VolumeLightmapLayout layout_;
    // GPU 텍스처에 마지막으로 기록한 배치다.
    VolumeLightmapLayout residentLayout_;
    VolumeLightmapGrid grid_;
    // 거부되지 않은 게시된 바탕의 행이다(없으면 NoRow).
    uint32 baseRow_;
    // 켜진 미리보기 바탕의 행이다(없으면 NoRow).
    uint32 previewRow_;
    uint32 usedSlotCount_ = 0;
    uint64 contractViolations_ = 0;
    // 벽돌 목록이 합친 색인보다 오래됐는가다.
    bool areSampleBricksDirty_ = false;
};

} // namespace rocks::render
