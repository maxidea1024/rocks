#pragma once

#include <Core/Containers/Array.h>
#include <EditorBackend/AssetEditing/AssetOperationStep.h>

namespace rocks::editor {

// 에셋 조작 기록 하나 — 사용자 동작 하나(여러 개 삭제·복제·이동)다(Docs/Design/RocksStrata/
// 22-AssetBrowser.ko.md 22.5절 ST8a5a 1). 단계는 한 순서대로다.
//
// applied는 지금 적용된 앞쪽 단계 수다: undo 목록의 온전한 기록은 steps.Size(), redo 목록의 온전한
// 기록은 0이다. 사이 값은 되돌리기·다시 하기가 중간에 실패한 기록이다(다음 Undo·Redo가 남은
// 단계부터 이어서 한다).
struct AssetOperationRecord {
    explicit AssetOperationRecord(Allocator& allocator) noexcept : steps(allocator) {
    }

    AssetOperationRecord(AssetOperationRecord&&) noexcept = default;
    AssetOperationRecord& operator=(AssetOperationRecord&&) noexcept = default;

    // 모든 단계가 적용됐는지다.
    bool IsApplied() const noexcept {
        return applied == steps.Size();
    }

    Array<AssetOperationStep> steps;
    usize applied = 0;
};

} // namespace rocks::editor
