#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Object/DetachedPath.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// undo 기록 하나의 (객체, 최상위 필드)
// 칸이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.4절).
struct TransactionField {
    Guid field{};
    // 기록 값 상자다(CaptureUndoValue — 교환 뒤에는 반대쪽 값을 담는다).
    UniquePtr<DetachedValue> box;
    // 기록을 만든 편집의 일련번호다(EditBatch::serial — 잠정 기록의 짝).
    uint64 serial = 0;
    // 편집이 이 객체를 실제로 써서 확정됐다(잠정이면 거짓).
    bool confirmed = false;
    // Interactive 갱신에서 쓰였다(Commit이 확정한다).
    bool written = false;
};

// 객체 하나의 기록이다(UndoTarget 하나). redoSide는 교환 상태다: 거짓이면 상자가 기록 당시
// 값(되돌릴 쪽), 참이면 적용 뒤 값(다시 할 쪽)을 담는다(15.5절).
struct TransactionTarget {
    explicit TransactionTarget(Allocator& allocator) noexcept : fields(allocator) {
    }

    ObjectHandle object{};
    Array<TransactionField> fields;
    bool redoSide = false;
};

// undo·redo 단위 하나다(UE FTransaction — 15.2절). TransactionHistory가 만들고 소유한다. 기록은
// 객체마다 최상위 필드 상자이고 적용은 상자와 객체 값의 교환이다(CN-D28).
class ROCKS_EDITORBACKEND_API Transaction {
public:
    Transaction(Allocator& allocator, uint64 id) noexcept;

    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;

    uint64 Id() const noexcept {
        return id_;
    }

    StringView Title() const noexcept {
        return title_.View();
    }

    StringView Context() const noexcept {
        return context_.View();
    }

    usize TargetCount() const noexcept {
        return targets_.Size();
    }

    // 상자 수(예산 단위 — 15.5절)와 확정된 기록 수다.
    usize BoxCount() const noexcept;
    usize ConfirmedCount() const noexcept;

    // 기록하지 못한 필드가 있었다(강한 참조·할당 실패 — 그 필드는 되돌리지 못한다).
    bool IsIncomplete() const noexcept {
        return incomplete_;
    }

private:
    friend class TransactionHistory;

    Allocator& allocator_;
    uint64 id_ = 0;
    String title_;
    String context_;
    Array<UniquePtr<TransactionTarget>> targets_;
    bool incomplete_ = false;
};

} // namespace rocks::editor
