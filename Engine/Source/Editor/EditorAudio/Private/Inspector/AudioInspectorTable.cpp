#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorTable.h"

#include <Core/Math/MathUtility.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

void LinkAudioInspectorColumns(ui::HeaderRow& header, ui::ListView& list) noexcept {
    ui::ListView* rows = &list;
    header.SetOnColumnsChanged(Delegate<void()>::CreateLambda([rows]() noexcept {
        for (usize at = 0; at < rows->RowCount(); ++at) {
            rows->ChildAt(at)->InvalidateArrangement();
            rows->ChildAt(at)->InvalidatePaint();
        }
    }));
}

void RefreshAudioInspectorList(ui::ListView& list, uint32 count) noexcept {
    const double offset = list.ScrollOffset();
    list.RefreshItems();
    if (count == 0) {
        return;
    }

    // 이미 온전히 보이는 첫 자리를 요청하면 목록이 항목을 따라가지 않고 자리를 지킨다.
    const auto first = static_cast<uint32>(math::Ceil(offset / AudioInspectorRowHeight));
    (void)list.ScrollIndexIntoView(math::Min(first, count - 1));
}

void ForEachAudioInspectorRow(ui::ListView& list,
                              const Delegate<void(AudioInspectorTableRow&)>& visit) noexcept {
    for (usize at = 0; at < list.ChildCount(); ++at) {
        if (auto* row = ui::ElementCast<AudioInspectorTableRow>(list.ChildAt(at)); row != nullptr) {
            visit.Execute(*row);
        }
    }
}

uint64 AudioInspectorKeyAt(ui::ListView& list, Vec2 position) noexcept {
    for (usize at = 0; at < list.ChildCount(); ++at) {
        const auto* row = ui::ElementCast<AudioInspectorTableRow>(list.ChildAt(at));
        if (row != nullptr && row->GetGeometry().Contains(position)) {
            return row->Key();
        }
    }

    return 0;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
