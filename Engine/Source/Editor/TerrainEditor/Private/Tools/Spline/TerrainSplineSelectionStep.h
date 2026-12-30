#pragma once

#include "TerrainSplineSelection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Object/ObjectHandle.h>

namespace rocks {

namespace editor {

class TransactionHistory;

} // namespace editor

// Splines 도구가 고른 것의 undo 기록 단계다(Docs/Design/Terrain 8.12.5절). 레벨 내용이 아니므로
// 문서 revision을 올리지 않고 패키지를 dirty로 두지 않는다. 선택을 나눠 쥐므로 편집 모드가
// 끝나거나 부서진 뒤에 적용해도 된다. 없어진 객체는 도구가 다음에 화면을 맞출 때 빠진다.
//
// 고른 것을 지우는 Transaction에서는 지우기 전에, 만든 것을 고르는 Transaction에서는 만든 뒤에
// 기록한다.
//
// 사용 예(열린 Transaction 안):
//   auto chosen = TerrainSplineSelectionStep::Change(history, selection, Move(next));
class TerrainSplineSelectionStep final : public editor::StructuralStep {
public:
    TerrainSplineSelectionStep(SharedPtr<TerrainSplineSelection> selection,
                               TerrainSplineSelection&& before,
                               TerrainSplineSelection&& after) noexcept;

    // 열린 Transaction에 기록하고 selection을 next로 바꾼다. 오류(Error 로그, 아무것도 바뀌지
    // 않는다): 열린 Transaction이 없음 NotFound, 적용 중 Busy, 할당 실패 OutOfMemory.
    static Result<void> Change(editor::TransactionHistory& history,
                               const SharedPtr<TerrainSplineSelection>& selection,
                               TerrainSplineSelection&& next) noexcept;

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

    // 두 목록의 handle을 바꾸고 끝난 것을 뺀다. 할당하지 않는다.
    Result<bool> RemapObjects(const editor::ObjectRemapTable& table) noexcept override;

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override;

private:
    SharedPtr<TerrainSplineSelection> selection_;
    TerrainSplineSelection before_;
    TerrainSplineSelection after_;
    // 지금 앞 목록 쪽인지다(undo를 적용하면 참 — 기록 직후는 거짓).
    bool redoSide_ = false;
    // 마지막 Apply가 선택을 바꿨는지다.
    bool changed_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
