#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <World/SceneComponent.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor::detail {

// SceneComponent 하나의 부착 상태다(부모·socket·상대 Transform·부모 자식 목록 안 색인 — 17.11절
// c3, 색인은 c3 리뷰).
struct AttachState {
    explicit AttachState(Allocator& allocator) noexcept : socket(allocator) {
    }

    ObjectHandle parent{};
    Array<char> socket;
    Transform relative;
    // 부모가 없으면 0이다.
    usize index = 0;
};

// Attach의 색인 인자 기본값이다(AttachTo처럼 자식 목록 끝).
inline constexpr usize AttachAtEnd = NumericLimits<usize>::Max();

// 부착 변경 하나다(child의 전·뒤 상태).
struct AttachEntry {
    explicit AttachEntry(Allocator& allocator) noexcept : before(allocator), after(allocator) {
    }

    ObjectHandle child{};
    AttachState before;
    AttachState after;
};

// 부착 변경의 구조 기록이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 c3 —
// AttachRecorded·DetachRecorded, 삭제의 떼기·승격). 항목마다 전·뒤 상태를 쥐고 적용이 redo면
// 앞에서부터 뒤 상태로, undo면 뒤에서부터 전 상태로 옮긴다(SceneComponent::RestoreAttachment —
// 편집 통지 없음). 지금 상태가 목표와 같은 항목과, child·목표 부모가 살아 있지 않은 항목(Warning)은
// 건너뛴다(같은 방향을 다시 불러도 같다). 객체를 없애거나 되살리지 않아 덮개·통지 목록은 비어 있다.
// 소유 스레드 전용이고 World보다 먼저 부순다.
class AttachRecord final : public StructuralStep {
public:
    AttachRecord(Allocator& allocator, World& world) noexcept;

    // child를 parent의 socket에 rules로 붙이고 항목으로 더한다(SceneComponent::AttachTo). index가
    // AttachAtEnd가 아니면 붙인 뒤 parent 자식 목록의 그 자리로 옮긴다(ReorderChild — UE 승격).
    // 바뀐 것이 없으면 항목 없이 false다. 오류: AttachTo의 오류(바뀌지 않는다), 할당 실패
    // OutOfMemory(바꾸기 전 — 바뀌지 않는다).
    Result<bool> Attach(ObjectHandle child, ObjectHandle parent, const AttachmentRules& rules,
                        StringView socket, usize index = AttachAtEnd) noexcept;
    // child를 rule로 떼고 항목으로 더한다(SceneComponent::Detach). 부모가 없으면 항목 없이 false다.
    // 오류는 Attach와 같다.
    Result<bool> Detach(ObjectHandle child, AttachmentRule rule) noexcept;

    // 이미 붙어 있는 child의 지금 부착을 전 상태로, World의 자리를 지켜 뗀 것을 뒤 상태로 더한다
    // (바꾸지 않는다 — Docs/Design/RocksStrata/59-ActorDuplicate.ko.md STD428). 생성 기록이 쓴다:
    // 없애기는 떼고, 되살리기는 모두 되살린 뒤 붙인다. 한 부모의 자식 여럿은 자식 목록의 뒤에서부터
    // 더해야 색인이 맞는다. 부모가 없으면 더하지 않는다. 오류: SceneComponent가 아님 등 With의
    // 오류, 할당 실패.
    Result<void> AddCurrent(ObjectHandle child) noexcept;

    // AddCurrent로 더한 항목의 전·뒤 상태를 지금 부착에서 다시 읽는다(생성 기록이 떼기 직전에
    // 부른다). 살아 있지 않은 child는 건너뛴다. 오류: 할당 실패.
    Result<void> RefreshCurrent() noexcept;

    bool IsEmpty() const noexcept {
        return entries_.IsEmpty();
    }

    // 항목 수다(예산 계수).
    usize EntryCount() const noexcept {
        return entries_.Size();
    }

    // 쪽(true면 뒤 상태)으로 모든 항목을 옮긴다(Apply와 같다 — 삭제 기록이 안에서 부른다). 실패한
    // 항목은 Warning 뒤 계속하고 첫 오류다. 옮긴 항목 수는 MovedCount다.
    Result<void> MoveAll(bool toAfter) noexcept;

    usize MovedCount() const noexcept {
        return moved_;
    }

    // 옮긴 수를 0으로 둔다(실패 경로가 되돌린 뒤 — 순변경 없음은 쓴 것이 아니다, 17.11절 c3
    // 재확인).
    void ResetMoved() noexcept {
        moved_ = 0;
    }

    // CheckSettle이다(Tick·hook 안 Busy).
    Result<void> CheckApply() const noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    // 옮긴 항목 수만 낸다(통지 목록에 싣지 않는다 — 부착 통지는 SceneComponent 경로다).
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;
    // 항목의 child·전·뒤 부모를 바꾼다(15장 15.13절 4). 하나라도 끝났으면 그 항목을 뺀다. 지금 없는
    // child의 전 부모만 끝났으면 부모 없이 그 World 자리로 되살아나게 바꾼다. 실패하지 않는다.
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    bool HasEffect() const noexcept override {
        return !entries_.IsEmpty();
    }

    usize BoxCount() const noexcept override;
    Span<const ObjectHandle> Objects() const noexcept override;
    // 항목마다 child와 전·뒤 부모다(19장 19.3절 — 부모 null은 건너뛴다).
    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;
    // 항목마다 child의 부착 자리와 relativeTransform을 쓰고 전·뒤 부모에 기댄다.
    Result<void> VisitClaims(StepClaimVisitor& visitor) const noexcept override;

private:
    // table을 따르면 entry를 빼야 하는지다. 전 부모만 잃은 없는 child는 전 상태를 고치고 거짓이다.
    bool DropsEntry(AttachEntry& entry, const ObjectRemapTable& table) noexcept;
    // entry.child의 지금 부착을 전 상태로, World 자리를 지켜 뗀 것을 뒤 상태로 읽는다.
    Result<void> ReadCurrent(AttachEntry& entry) noexcept;
    // child의 지금 상태를 out에 읽는다. 오류: SceneComponent가 아님 등 With의 오류, 할당 실패.
    Result<void> Read(ObjectHandle child, AttachState& out) noexcept;
    // parent 자식 목록 안 child의 색인이다(없으면 InvalidArgument — 계층이 어긋났다).
    Result<usize> IndexIn(ObjectHandle parent, ObjectHandle child) noexcept;
    // 기록을 하나 더한다(change()가 World를 바꾼다 — 바꾼 뒤 뒤 상태를 읽는다).
    template <class Change>
    Result<bool> Record(ObjectHandle child, StringView afterSocket, Change&& change) noexcept;
    // child를 state로 옮긴다(통지 없는 되쓰기). 이미 그 상태면 false다.
    Result<bool> MoveTo(ObjectHandle child, const AttachState& state) noexcept;

    Allocator& allocator_;
    World& world_;
    Array<UniquePtr<AttachEntry>> entries_;
    usize moved_ = 0;
};

} // namespace rocks::editor::detail
