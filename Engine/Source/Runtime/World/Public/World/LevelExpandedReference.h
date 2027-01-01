#pragma once

#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <World/SoftEntityId.h>

namespace rocks {

// Level 하나의 펼친 노드 참조 행 수 한도다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절 — Prefab
// 3.8절 MaxPlacementNodeReferences와 같은 값). Level::expandedReferences_의 MaxElements와 같다.
inline constexpr uint32 MaxLevelExpandedReferences = 65536;

// 펼친 노드 참조 행 경로의 한 단계다(14.8절): 필드(struct 멤버) ID와 배열 원소 index(indexed면
// PathSelector::Index 단계). Map·Set 항목 단계는 두지 않는다(행으로 담을 수 없는 자리다).
ROCKS_STRUCT()
struct LevelExpandedReferenceStep {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Guid field;
    ROCKS_PROPERTY() uint32 index = 0;
    ROCKS_PROPERTY() bool indexed = false;
};

// 레벨에 저장하는 객체(referrer)의 weak 참조 자리가 같은 Level 배치 인스턴스의 펼친 노드를
// 가리킨다는 기록이다(Prefab D22 — 14.8절). 펼친 객체는 본문에 없어 인코더가 그 자리를 0으로
// 쓰므로, 저장 검증(ValidateLevelForSave(EditorSave, …, references))이 행을 만들고 레벨 인코딩이
// Level 필드 expandedReferences에 잠시 넣어 저장한다. 로드는 배치를 펼친 뒤
// World::ApplyLevelExpandedReferences로 weak 값을 되살리고 행을 비운다.
//
// - referrer: 참조 주체다(weak — 본문 인코딩이 노드 번호로 쓴다).
// - path: referrer 안 weak 자리의 경로다(최대 MaxPropertyPathSteps(17) 단계).
// - target: 대상이다(펼친 Actor의 지역 entityGuid와 Actor 아래 이름 사슬 — World::Resolve로
//   푼다).
// - editorOnly: 쿠킹에 없는 행이다(경로가 EditorOnly 필드를 지나거나 대상에서 Actor까지 EditorOnly
//   클래스가 있다 — 쿠킹 Strip이 뺀다).
ROCKS_STRUCT()
struct LevelExpandedReference {
    ROCKS_GENERATED_BODY()

    explicit LevelExpandedReference(Allocator& allocator) noexcept
        : path(allocator), target(allocator) {
    }

    ROCKS_PROPERTY() WeakObjectRef<Object> referrer;
    ROCKS_PROPERTY(MaxElements = 17) Array<LevelExpandedReferenceStep> path;
    ROCKS_PROPERTY() SoftEntityId target;
    ROCKS_PROPERTY() bool editorOnly = false;
};

// World::ApplyLevelExpandedReferences의 결과다.
struct LevelExpandedReferenceResult {
    // 되살린 행 수다.
    uint32 applied = 0;
    // 대상을 찾지 못했거나 되살리지 못해 null로 둔 행 수다.
    uint32 orphaned = 0;
    // orphaned 가운데 World가 보관해 저장할 때 다시 내는 수다.
    uint32 kept = 0;
};

// rows를 level의 expandedReferences 필드와 맞바꿔 두는 구간이다(14.8절 — 레벨 인코딩이 저장 검증이
// 만든 행을 저장하는 동안). Begin이 맞바꾸고 End(또는 소멸 — 실패 경로 포함)가 되돌린다: 끝나면
// Level 필드와 rows가 Begin 전 내용으로 돌아온다. 배열을 allocator째 맞바꾸므로 할당하지 않는다.
// 변경 통지·dirty·Transaction 기록을 남기지 않는다(저장은 Game 스레드 동기이고 weak는 GC 추적
// 대상이 아니다). 소유 스레드 전용이고, 구간 동안 level을 파괴하거나 rows를 옮기지 않는다.
//
// 사용 예(EncodeLevelBody):
//   LevelExpandedReferenceSwap swap;
//   if (auto begun = swap.Begin(objects, access, level, rows); !begun) { return begun; }
//   ...   // level 인코딩 — 필드에 rows가 있다
//   // 범위 끝에서 되돌린다
class ROCKS_WORLD_API LevelExpandedReferenceSwap {
public:
    LevelExpandedReferenceSwap() noexcept = default;

    ~LevelExpandedReferenceSwap();

    LevelExpandedReferenceSwap(const LevelExpandedReferenceSwap&) = delete;
    LevelExpandedReferenceSwap& operator=(const LevelExpandedReferenceSwap&) = delete;

    // rows를 level 필드와 맞바꾼다. 오류: 이미 맞바꾼 구간 InvalidArgument, level이 Level이 아님
    // TypeMismatch, 객체 접근 오류(StaleHandle·Destroyed·Busy·WrongThread)는 그 오류. 실패하면
    // 아무것도 바꾸지 않는다.
    Result<void> Begin(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle level, Array<LevelExpandedReference>& rows) noexcept;

    // 맞바꾼 것을 되돌린다(구간이 없으면 아무것도 하지 않는다). Level에 다시 닿지 못하면(계약
    // 위반 — 구간 동안 파괴·다른 borrow) 호출자 allocator의 배열이 Level에 남으므로 Fatal이다.
    void End() noexcept;

private:
    ObjectRegistry* registry_ = nullptr;
    const ObjectAccessContext* access_ = nullptr;
    ObjectHandle level_;
    Array<LevelExpandedReference>* rows_ = nullptr;
};

} // namespace rocks
