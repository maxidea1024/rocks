#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionOutcome.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 고른 거래의 변경 하나를 되돌리지 않고 남기는 까닭이다.
enum class ReversalKeep : uint8 {
    // 남기지 않는다(되돌린다).
    None,
    // 고르지 않은 뒤의 거래가 같은 자리를 바꿨다.
    EditedLater,
    // 고르지 않은 뒤의 거래가 그 객체를 없앴다.
    RemovedLater,
    // 앞서 되돌렸다.
    AlreadyReversed,
    // 부르는 쪽이 뺐다(ReversalFilter).
    Excluded,
    // 만든 객체를 남기므로 그 안의 변경과 그것을 담은 목록도 남긴다.
    CreatedObjectKept
};

// 고른 거래가 바꾼 자리 하나다. 같은 자리를 여러 거래가 바꿨으면 가장 늦은 것이 정한다.
struct ReversalItem {
    ObjectHandle object{};
    // 값이면 최상위 필드, 부착이면 AttachmentClaimField, 루트 지정이면 RootClaimField, 만들기와
    // 지우기는 0이다.
    Guid field{};
    ReversalKeep keep = ReversalKeep::None;
    // 이 객체를 만든 변경이다(거짓이고 field가 0이면 지운 변경).
    bool created = false;
};

// 고른 거래를 되돌릴 수 없는 까닭이다.
enum class ReversalRefusal : uint8 {
    // 기록에 없다(예산으로 밀려났거나 기록이 비워졌다).
    NotRecorded,
    // 지금 되돌려져 있다(redo 쪽).
    Undone,
    // undo 장벽 앞이다.
    Barrier
};

struct RefusedReversal {
    uint64 transaction = 0;
    ReversalRefusal reason = ReversalRefusal::NotRecorded;
};

// 되돌릴 변경만 고른다. 거짓이면 남긴다. field는 ReversalItem::field와 같다. 비우면 모두 되돌린다.
struct ReversalFilter {
    bool (*includes)(void* user, ObjectHandle object, Guid field) noexcept = nullptr;
    void* user = nullptr;
};

// 거래 몇을 거꾸로 쓰면 무엇이 되돌아가고 무엇이 남는지다(TransactionHistory::PlanReversal).
struct ReversalPlan {
    explicit ReversalPlan(Allocator& allocator) noexcept : items(allocator), refused(allocator) {
    }

    // object의 field 자리다. 고른 거래가 바꾸지 않았으면 nullptr이다.
    const ReversalItem* Find(ObjectHandle object, Guid field) const noexcept {
        for (const ReversalItem& item : items) {
            if (item.object == object && item.field == field) {
                return &item;
            }
        }

        return nullptr;
    }

    Array<ReversalItem> items;
    Array<RefusedReversal> refused;
    // items 가운데 되돌리는 것의 수다.
    usize reversible = 0;
};

// 거꾸로 쓴 결과다(TransactionHistory::Reverse).
struct ReversalOutcome {
    // 새 거래의 번호다. 되돌릴 것이 없었거나 취소했으면 0이다.
    uint64 transaction = 0;
    // 되돌린 자리와 남긴 자리의 수다(ReversalPlan::items). 취소했으면 되돌린 것이 0이다.
    usize reversed = 0;
    usize kept = 0;
    // 일부를 쓰지 못해 모두 되돌려 놓았다. 까닭은 applied의 오류다.
    bool canceled = false;
    // 취소까지 일부 실패해 새 거래가 기록에 남았다(Transaction으로 undo할 수 있다).
    bool stuck = false;
    TransactionOutcome applied;
};

} // namespace rocks::editor
