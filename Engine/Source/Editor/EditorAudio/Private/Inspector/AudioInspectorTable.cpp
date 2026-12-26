#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorTable.h"

#include "../EditorAudioLog.h"
#include "AudioInspectorPreferences.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

namespace {

// 테이블 하나의 열 상한이다(보이는 열을 비트로 센다. Playbacks가 16개로 가장 많다).
constexpr usize MaxTableColumns = 64;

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

uint64 VisibleColumns(const ui::HeaderRow& header) noexcept {
    uint64 visible = 0;
    for (usize column = 0; column < header.ColumnCount(); ++column) {
        visible |= header.IsColumnVisible(column) ? uint64{1} << column : 0;
    }

    return visible;
}

} // namespace

bool AudioInspectorColumnStore::Shows(usize column, StringView id) const noexcept {
    const bool first = shownAtFirst == nullptr || shownAtFirst(column);
    return table.IsEmpty() ? first : preferences.StoredColumnVisibility(table, id).ValueOr(first);
}

Result<void> LinkAudioInspectorColumns(Allocator& allocator, ui::HeaderRow& header,
                                       ui::ListView& list,
                                       const AudioInspectorColumnStore& store) noexcept {
    if (header.ColumnCount() > MaxTableColumns) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ui::ListView* rows = &list;
    ui::HeaderRow* columns = &header;
    // 너비를 끌거나 스크롤 막대가 생겨도 불리므로, 앞과 견줘 보이거나 숨은 열만 남긴다. 같은 설정을
    // 쓰는 다른 화면이 바꾼 열을 되돌리지 않는다.
    auto changed = Delegate<void()>::TryCreateLambda(
        allocator, [rows, columns, store, visible = VisibleColumns(header)]() mutable noexcept {
            for (usize at = 0; at < rows->RowCount(); ++at) {
                rows->ChildAt(at)->InvalidateArrangement();
                rows->ChildAt(at)->InvalidatePaint();
            }

            const uint64 next = VisibleColumns(*columns);
            const uint64 toggled = next ^ visible;
            visible = next;
            for (usize column = 0; toggled != 0 && column < columns->ColumnCount(); ++column) {
                if (((toggled >> column) & 1) != 0 && !store.table.IsEmpty()) {
                    store.preferences.SetColumnVisible(
                        store.table, columns->ColumnId(column), ((next >> column) & 1) != 0,
                        store.shownAtFirst == nullptr || store.shownAtFirst(column));
                }
            }
        });
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    header.SetOnColumnsChanged(Move(changed.Value()));
    return Result<void>::Success();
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
