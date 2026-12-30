#pragma once

#include "MenuRecords.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor::detail {

// 자리 풀이다(Docs/Design/RocksStrata 25장 25.5절 1 — UE UToolMenu::FindInsertIndex·
// AssembleMenuSection). 묶음(MenuGeneratedSection)과 항목(SharedPtr<MenuEntryRecord>)이 같은 규칙을
// 쓴다.

inline StringView PlacedName(const MenuGeneratedSection& section) noexcept {
    return section.name;
}

inline const StoredInsert& PlacedInsert(const MenuGeneratedSection& section) noexcept {
    return *section.insert;
}

inline StringView PlacedName(const SharedPtr<MenuEntryRecord>& entry) noexcept {
    return entry->name.View();
}

inline const StoredInsert& PlacedInsert(const SharedPtr<MenuEntryRecord>& entry) noexcept {
    return entry->insert;
}

inline bool SameInsert(const StoredInsert& left, const StoredInsert& right) noexcept {
    return left.position == right.position && left.target.View() == right.target.View();
}

// insert를 placed 안 어디에 둘지다. Before·After 대상이 아직 없으면 IndexNone이다.
template <class T>
usize FindInsertIndex(const Array<T>& placed, const StoredInsert& insert) noexcept {
    const usize count = placed.Size();
    switch (insert.position) {
    case MenuInsertPosition::Default:
        for (usize index = 0; index < count; ++index) {
            if (PlacedInsert(placed[index]).position == MenuInsertPosition::Last) {
                return index;
            }
        }

        return count;
    case MenuInsertPosition::First:
        for (usize index = 0; index < count; ++index) {
            if (PlacedInsert(placed[index]).position != MenuInsertPosition::First) {
                return index;
            }
        }

        return count;
    case MenuInsertPosition::Last:
        return count;
    case MenuInsertPosition::Before:
    case MenuInsertPosition::After:
        break;
    }

    usize target = IndexNone;
    for (usize index = 0; index < count; ++index) {
        if (PlacedName(placed[index]) == insert.target.View()) {
            target = index;
            break;
        }
    }

    if (target == IndexNone) {
        return IndexNone;
    }

    if (insert.position == MenuInsertPosition::After) {
        ++target;
        // 같은 자리 지정으로 이미 놓인 것들의 뒤다(등록 순서 — UE와 같다).
        for (usize index = target; index < count; ++index) {
            if (SameInsert(PlacedInsert(placed[index]), insert)) {
                target = index + 1;
            }
        }
    }

    for (usize index = target; index < count; ++index) {
        if (!SameInsert(PlacedInsert(placed[index]), insert)) {
            return index;
        }
    }

    return count;
}

// pending을 순서대로 placed에 놓는다. 대상이 아직 없는 것은 미뤘다가 다른 것을 놓은 뒤 다시 본다.
// 끝까지 못 놓은 것은 Warning 뒤 끝에 둔다. pending은 비워진다.
//
// 이름이 있고 placed에 같은 이름이 있으면(부모 사슬의 아래 메뉴가 같은 이름 항목을 더함) 나중 것이
// 앞 것을 대신한다(UE AssembleMenuSection "Children blocks override parent blocks"): 자리가
// Default면 그 자리에서 바꾸고, 아니면 앞 것을 빼고 새 자리 규칙으로 놓는다.
template <class T>
Result<void> PlaceAll(Array<T>& placed, Array<T>& pending, StringView menu) noexcept {
    for (usize index = pending.Size(); index-- > 0;) {
        const StringView name = PlacedName(pending[index]);
        if (name.IsEmpty()) {
            continue;
        }

        for (usize old = 0; old < placed.Size(); ++old) {
            if (PlacedName(placed[old]) != name) {
                continue;
            }

            if (PlacedInsert(pending[index]).position == MenuInsertPosition::Default) {
                placed[old] = Move(pending[index]);
                (void)pending.TryRemoveAt(index);
            } else {
                (void)placed.TryRemoveAt(old);
            }

            break;
        }
    }

    while (!pending.IsEmpty()) {
        bool progressed = false;
        for (usize index = 0; index < pending.Size(); ++index) {
            const usize at = FindInsertIndex(placed, PlacedInsert(pending[index]));
            if (at == IndexNone) {
                continue;
            }

            if (auto inserted = placed.TryInsert(Move(pending[index]), at); !inserted) {
                return inserted;
            }

            (void)pending.TryRemoveAt(index);
            progressed = true;
            break;
        }

        if (!progressed) {
            Log::Warning(LogEditorFramework,
                         "Menu '{Menu}' insert target '{Target}' for '{Name}' was not found; it is "
                         "placed at the end",
                         menu, PlacedInsert(pending[0]).target.View(), PlacedName(pending[0]));
            if (auto appended = placed.TryPushBack(Move(pending[0])); !appended) {
                return appended;
            }

            (void)pending.TryRemoveAt(0);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor::detail
