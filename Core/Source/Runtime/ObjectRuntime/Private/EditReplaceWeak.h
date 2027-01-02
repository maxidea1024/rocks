#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>

// 참조 교체(ReplaceReferences)의 weak 단계다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.36절
// EI6c2c). EditReplaceReferences.cpp가 쓴다.
namespace rocks::detail {

// from으로 정렬한 교체 표에서 handle의 자리다(없으면 표 크기).
inline usize FindReplacement(Span<const ObjectReplacement> table, ObjectHandle handle) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ObjectHandleLess(table[middle].from, handle)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < table.Size() && table[low].from == handle ? low : table.Size();
}

// 교체 표 조회 replace다(user는 from으로 정렬한 표의 Span): from이면 to, 아니면 그대로다.
inline ObjectHandle ReplaceFromSortedTable(void* user, ObjectHandle handle) noexcept {
    const auto& table = *static_cast<const Span<const ObjectReplacement>*>(user);
    const usize at = FindReplacement(table, handle);
    return at == table.Size() ? handle : table[at].to;
}

} // namespace rocks::detail

#endif
