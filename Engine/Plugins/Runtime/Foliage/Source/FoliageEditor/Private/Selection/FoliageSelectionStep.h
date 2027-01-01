#pragma once

#include "FoliageSelectionState.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/StructuralStep.h>

namespace rocks {

namespace editor {

class TransactionHistory;

} // namespace editor

// 고른 식생의 되돌리기 단계다(Docs/Design/Foliage 11.4절). 레벨의 내용이 아니므로 레벨을 고친
// 것으로 표시하지 않는다.
//
// 사용 예(열린 Transaction 안):
//   auto chosen = FoliageSelectionStep::Change(history, state, Move(next));
class FoliageSelectionStep final : public editor::StructuralStep {
public:
    FoliageSelectionStep(SharedPtr<FoliageSelectionState> state, FoliageSelection before,
                         FoliageSelection after) noexcept;

    // 열린 Transaction에 기록하고 state의 고른 것을 next로 바꾼다. 이미 같으면 기록하지 않는다.
    // 오류(Error 로그, 아무것도 바꾸지 않는다): 열린 Transaction이 없음 NotFound, 적용 중 Busy,
    // 할당 실패.
    static Result<void> Change(editor::TransactionHistory& history,
                               const SharedPtr<FoliageSelectionState>& state,
                               FoliageSelection next) noexcept;

    Result<void> CheckApply() const noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;

    bool ChangesContent() const noexcept override {
        return false;
    }

    bool TouchesObjects() const noexcept override {
        return false;
    }

    // 두 집합의 칸을 바꾸고 끝난 칸의 식생을 뺀다. 오류: 할당 실패.
    Result<bool> RemapObjects(const editor::ObjectRemapTable& table) noexcept override;

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override;

private:
    SharedPtr<FoliageSelectionState> state_;
    FoliageSelection before_;
    FoliageSelection after_;
    // 지금 before_ 쪽인지다. 되돌리면 참이다.
    bool isUndone_ = false;
    // 마지막 Apply가 고른 것을 바꿨는지다.
    bool hasChanged_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
