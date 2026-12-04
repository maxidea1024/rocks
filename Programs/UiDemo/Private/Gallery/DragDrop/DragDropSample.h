#pragma once

#include "DragChip.h"
#include "DragDropStatus.h"
#include "DropZone.h"
#include "ReorderList.h"

// 끌어 놓기 탭의 견본 묶음이다(Docs/Design/UiToolkit 29.6절): 칩 셋, 놓을 곳 둘(색만·모두), 순서
// 바꾸기 목록, 상태 글자. Reset이 처음 상태로 되돌리고, self-test가 요소를 찾는다.
namespace rocks::ui::gallery {

// 색 칩 수다.
inline constexpr usize DragChipCount = 3;

class DragDropSample {
public:
    // 칩을 다시 보이고 놓을 곳을 비우고 목록 순서를 되돌린다.
    void Reset() noexcept {
        for (const SharedPtr<DragChip>& chip : chips) {
            if (chip) {
                chip->SetVisibility(Visibility::Visible);
            }
        }

        if (colorZone) {
            colorZone->Clear();
        }

        if (anyZone) {
            anyZone->Clear();
        }

        if (fileZone) {
            fileZone->Clear();
        }

        if (list) {
            (void)list->Reset();
        }

        if (status) {
            status->Report("Reset");
        }
    }

    SharedPtr<DragDropStatus> status;
    SharedPtr<DragChip> chips[DragChipCount];
    SharedPtr<DropZone> colorZone;
    SharedPtr<DropZone> anyZone;
    SharedPtr<DropZone> fileZone;
    SharedPtr<ReorderList> list;
};

} // namespace rocks::ui::gallery
