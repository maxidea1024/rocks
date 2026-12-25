#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorTable.h"

#include "../EditorAudioLog.h"
#include "AudioInspectorPreferences.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

namespace {

// 테이블 하나에서 남기는 열의 상한이다(Playbacks가 16개로 가장 많다).
constexpr usize MaxStoredColumns = 32;

// 창 좌표에 있는 행의 키다(없으면 0).
uint64 KeyAt(ui::ListView& list, Vec2 position) noexcept {
    for (usize at = 0; at < list.ChildCount(); ++at) {
        const auto* row = ui::ElementCast<AudioInspectorTableRow>(list.ChildAt(at));
        if (row != nullptr && row->GetGeometry().Contains(position)) {
            return row->Key();
        }
    }

    return 0;
}

// 처음과 다르게 보이거나 숨은 열을 남긴다.
void SaveColumns(const ui::HeaderRow& header, const AudioInspectorColumnStore& store) noexcept {
    StringView toggled[MaxStoredColumns];
    usize count = 0;
    for (usize column = 0; column < header.ColumnCount() && count < MaxStoredColumns; ++column) {
        const bool first = store.shownAtFirst == nullptr || store.shownAtFirst(column);
        if (header.IsColumnVisible(column) != first) {
            toggled[count++] = header.ColumnId(column);
        }
    }

    store.preferences.SetToggledColumns(store.table, Span<const StringView>(toggled, count));
}

} // namespace

bool AudioInspectorColumnStore::Shows(usize column, StringView id) const noexcept {
    const bool first = shownAtFirst == nullptr || shownAtFirst(column);
    return first != (!table.IsEmpty() && preferences.IsColumnToggled(table, id));
}

void LinkAudioInspectorColumns(ui::HeaderRow& header, ui::ListView& list,
                               const AudioInspectorColumnStore& store) noexcept {
    ui::ListView* rows = &list;
    ui::HeaderRow* columns = &header;
    header.SetOnColumnsChanged(Delegate<void()>::CreateLambda([rows, columns, store]() noexcept {
        for (usize at = 0; at < rows->RowCount(); ++at) {
            rows->ChildAt(at)->InvalidateArrangement();
            rows->ChildAt(at)->InvalidatePaint();
        }

        if (!store.table.IsEmpty()) {
            SaveColumns(*columns, store);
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

AudioInspectorTableRow* FindAudioInspectorRow(const ui::ListView& list, uint64 key) noexcept {
    for (usize at = 0; at < list.ChildCount(); ++at) {
        auto* row = ui::ElementCast<AudioInspectorTableRow>(list.ChildAt(at));
        if (row != nullptr && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

bool OpenAudioInspectorRowMenu(const ui::Element& view, ui::ListView& list, ui::MenuAnchor& menu,
                               const ui::PointerEvent& event) noexcept {
    if (event.button != input::MouseButton::Right || event.type != ui::PointerEventType::Up ||
        !list.GetGeometry().Contains(event.position)) {
        return false;
    }

    const uint64 key = KeyAt(list, event.position);
    if (key == 0) {
        return false;
    }

    if (!list.IsSelected(key)) {
        list.ClearSelection();
        (void)list.SetItemSelection(key, true);
    }

    ui::AffineTransform2D inverse;
    if (view.GetGeometry().render.TryInverse(inverse)) {
        auto opened =
            menu.OpenAt(inverse.Apply(event.position), event.userId, ui::FocusCause::Pointer);
        if (!opened) {
            Log::Warning(LogEditorAudio, "The Audio Inspector menu could not open ({Error})",
                         ErrorCodeName(opened.Error()));
        }
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
