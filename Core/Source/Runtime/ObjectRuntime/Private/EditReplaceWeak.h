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

// weak를 바꾼 최상위 필드 하나다: owner의 field 값 기록 상자(weak를 to로 바꾼 값 — ApplyUndo가
// 객체 값과 맞바꾼다)와 바꾼 weak 수다.
struct WeakFieldEdit {
    ObjectHandle owner{};
    Guid field{};
    UniquePtr<DetachedValue> box;
    uint32 count = 0;
};

// 살아 있는 객체(ObjectRegistry::CollectObjects — 슬롯 순서)마다 weak를 담을 수 있는 최상위 필드를
// 상자로 분리해 table의 from을 가리키는 weak를 to로 바꾸고, 바뀐 필드를 out 끝에 owner 슬롯 순서로
// 붙인다(c2c-D2·D3). table은 from으로 정렬했고 검사를 마쳤다. from 집합 owner·filter가 거른 필드·
// 이벤트 필드·객체 밖 필드는 보지 않는다. 기록할 수 없는 필드(강한 참조를 담은 struct —
// CaptureUndoValue Unsupported)가 from을 가리키면 Warning 로그를 남기고 unsupported를 세운다
// (c2c-D4 — 상자는 만들지 않는다). 객체에는 아무것도 쓰지 않는다.
//
// 오류: CollectObjects·타입 조회·CaptureUndoValue(Unsupported 제외)·경로 연산의 오류(to가 그
// 자리의 기대 타입이 아니면 TypeMismatch), 할당 실패. 실패하면 out은 호출 전 길이다.
Result<void> CollectWeakEdits(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const ObjectReplacement> table, ReferenceFieldFilter filter,
                              void* user, Array<WeakFieldEdit>& out, bool& unsupported) noexcept;

} // namespace rocks::detail

#endif
