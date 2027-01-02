#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RootNodes.h"
#include "WorldLedgerFields.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor::detail {

class DuplicateEntityIds;

// 옮길 수 없는 참조의 종류다.
enum class ReferenceMoveRefusal : uint8 {
    None,
    // 가진 객체가 읽기 전용 Level에 있다.
    ReadOnlyLevel,
    // 기록할 수 없는 자리가 가리킨다(정적 배열, 강한 참조와 함께 담긴 weak나 SoftEntityId).
    FixedReference
};

// 지울 객체를 밖에서 가리키는 참조를 새 객체로 옮기고 기록한다(Docs/Design/Prefab/
// 42-Pf10gMakePrefab.ko.md M2). 강한 참조, weak 참조, SoftEntityId를 본다. 지울 객체가 가진
// 참조, World 장부, 부착, Transient 필드는 건드리지 않는다. 부착은 지우기와 놓기의 기록이 맡는다.
//
// 이벤트 연결은 보지 않는다. Level의 배치 기록도 보지 않는다. 펼친 인스턴스의 값은 저장할 때
// 객체에서 다시 뜬다. 펼치지 못한 인스턴스의 기록이 가리키던 것은 옮겨지지 않는다.
//
// 사용 예:
//   ReferenceMove references(history, world);
//   if (auto movable = references.Check(doomed, sameIds); !movable) { ... references.Blocked() }
//   ... 새 객체를 놓고 기록한다 ...
//   if (auto moved = references.Move(doomed, pairs, newIds); !moved) { ... }
//   if (auto deleted = DeleteRecorded(...); !deleted) { (void)references.Revert(); }
class ReferenceMove {
public:
    ReferenceMove(TransactionHistory& history, World& world) noexcept;
    ReferenceMove(const ReferenceMove&) = delete;
    ReferenceMove& operator=(const ReferenceMove&) = delete;

    // doomed(handle 순)를 가리키는 참조를 모두 옮길 수 있는지 본다. 아무것도 쓰지 않는다. ids는
    // from과 to가 같은 표여도 된다. 옮길 수 없으면 Unsupported이고 Refusal과 Blocked가 이유와 그
    // 참조를 가진 객체를 준다.
    Result<void> Check(Span<const RootNode> doomed, const DuplicateEntityIds& ids) noexcept;

    // pairs의 from(모두 doomed 안)을 가리키는 참조를 to로 옮긴다. 쓴 것은 열린 Transaction의 값
    // 단계에 기록된다. 짝이 없는 대상의 강한 참조는 두고, DeleteRecorded가 끊는다. 한 번만
    // 부른다. 실패하면 쓴 것을 되돌린다. 오류: Check의 거부, CutStrongReferences와 SwapRecorded의
    // 오류, 할당 실패.
    Result<void> Move(Span<const RootNode> doomed, Span<const ObjectReplacement> pairs,
                      const DuplicateEntityIds& ids) noexcept;

    // Move가 쓴 것을 되돌린다. 같은 Transaction이 열려 있고 to의 객체가 아직 살아 있을 때 부른다.
    Result<void> Revert() noexcept;

    ReferenceMoveRefusal Refusal() const noexcept {
        return refusal_;
    }

    // 거부한 참조를 가진 객체다. 알 수 없으면 null이다.
    ObjectHandle Blocked() const noexcept {
        return blocked_;
    }

private:
    static bool MovesStrong(void* user, const StrongReferenceField& entry) noexcept;
    static bool MovesWeak(void* user, ObjectHandle owner, Guid field) noexcept;

    Result<void> Refuse(ReferenceMoveRefusal refusal, ObjectHandle owner) noexcept;
    // targets를 가리키는 강한 참조가 모두 쓸 수 있는 자리인지 본다.
    Result<void> CheckStrong(Span<const ObjectHandle> targets) noexcept;
    // table(from 순)과 ids로 바꿀 weak와 SoftEntityId 값을 edits_에 준비한다.
    Result<void> PrepareValues(Span<const ObjectReplacement> table,
                               const DuplicateEntityIds& ids) noexcept;
    Result<void> PrepareEntityIds(const DuplicateEntityIds& ids) noexcept;
    // object가 든 Level이다. Level에 들지 않은 객체면 null이다.
    ObjectHandle LevelOf(ObjectHandle object) const noexcept;
    bool IsReadOnly(ObjectHandle object) const noexcept;

    TransactionHistory& history_;
    World& world_;
    Allocator& allocator_;
    WorldLedgerFields ledger_;
    Guid attachParent_;
    Span<const RootNode> doomed_{};
    Array<FieldValueEdit> edits_;
    CutReceipt receipt_;
    bool valuesMoved_ = false;
    ReferenceMoveRefusal refusal_ = ReferenceMoveRefusal::None;
    ObjectHandle blocked_{};
};

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
