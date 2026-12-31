#pragma once

// 레벨의 식생 팔레트를 채우는 시험 도구다(Docs/Design/Foliage 11.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Palette/FoliagePalette.h"

#include <Core/Containers/Span.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>

namespace rocks::test::foliage_palette {

// type을 레벨의 팔레트에 넣고 되돌리기 기록을 비운다.
inline bool AddToPalette(World& world, editor::TransactionHistory& history,
                         const SoftObjectRef<FoliageType>& type) noexcept {
    {
        editor::TransactionScope scope(history, "Add Foliage Type");
        const auto edited = EditFoliagePalette(
            world, history, {.added = Span<const SoftObjectRef<FoliageType>>(&type, 1)});
        if (!edited || !edited.Value()) {
            return false;
        }
    }

    return history.Reset().IsOk();
}

} // namespace rocks::test::foliage_palette
#endif
