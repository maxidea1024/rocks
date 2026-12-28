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

    // 켜진 바탕의 범위다(IsEnabled일 때만 뜻이 있다).
    const Box<double>& Bounds() const noexcept {
        return bounds_;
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
    // 켠 차례로 조각의 벽돌이 온다. 꺼져 있으면 비어 있다. 합친 색인이 바뀐 뒤 처음 부를 때
    // 만들고, 다음 Apply나 Plan까지 유효하다. Plan 뒤에 부른다. 오류: 할당 실패.
    Result<Span<const VolumeLightmapSampleBrick>> SampleBricks() noexcept;

    // 살아 있는 볼륨의 상태다. 죽은 id는 Rejected다.
    RenderVolumeLightmapState StateOf(RenderVolumeLightmapId id) const noexcept;

    // 쓰는 벽돌 자리 수와 아직 올리지 않은 벽돌 수다(통계).
    uint32 UsedSlotCount() const noexcept {
        return usedSlotCount_;
    }

    uint32 PendingBrickCount() const noexcept;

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
        bool isBase = false;
        bool isUsed = false;
        // 자리를 배정받았는가다.
        bool isPlaced = false;
        RenderVolumeLightmapState state = RenderVolumeLightmapState::Rejected;
        RenderVolumeLightmapStatus* status = nullptr;
        // 추가한 차례와 켠 차례다.
        uint64 addSerial = 0;
        uint64 useSerial = 0;
        Box<double> bounds;
        IntVec3 indirectionDimensions;
        uint32 brickSize = 0;
        uint32 brickCount = 0;
        uint32 uploadedBricks = 0;
        // 바탕의 색인이다(칸마다 자기 벽돌 번호와 칸 수).
        Array<uint32> indirection;
        // 조각의 벽돌마다 바탕 색인의 칸 번호다.
        Array<uint32> positions;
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
    void ReleaseSlots(Row& row) noexcept;
    // 거부되지 않은 조각의 수다.
    uint32 AcceptedParts() const noexcept;
    // 차례가 afterSerial보다 뒤인 첫 행이다(없으면 NoRow): 올리는 중인 볼륨은 추가한 차례, 켜진
    // 조각은 켠 차례다.
    uint32 NextUploading(uint64 afterSerial) const noexcept;
    uint32 NextUsedPart(uint64 afterSerial) const noexcept;
    Result<void> CopyBricks(Row& row, const RenderVolumeLightmapDesc& desc) noexcept;
    Result<void> Place(uint32 row, const VolumeLightmapUploadLimits& limits) noexcept;
    Result<void> MergeIndirection() noexcept;

    Array<Row> rows_;
    // 벽돌 자리마다 쓰는가다.
    Array<bool> slotUsed_;
    Array<uint32> merged_;
    // 표본 구 보기의 벽돌 목록이다.
    Array<VolumeLightmapSampleBrick> sampleBricks_;
    VolumeLightmapLayout layout_;
    // GPU 텍스처에 마지막으로 기록한 배치다.
    VolumeLightmapLayout residentLayout_;
    Box<double> bounds_;
    // 거부되지 않은 바탕의 행이다(없으면 NoRow).
    uint32 baseRow_;
    uint32 usedSlotCount_ = 0;
    uint64 nextSerial_ = 1;
    uint64 contractViolations_ = 0;
    // 합친 색인을 다시 만들어야 하는가와, 만든 것을 아직 올리지 않았는가다.
    bool isMergeDirty_ = false;
    bool isIndirectionPending_ = false;
    // 벽돌 목록이 합친 색인보다 오래됐는가다.
    bool areSampleBricksDirty_ = false;
};

} // namespace rocks::render
