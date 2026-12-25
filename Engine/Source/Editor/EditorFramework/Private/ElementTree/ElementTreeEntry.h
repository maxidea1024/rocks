#pragma once

#include <Base/NumericLimits.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiCore/ElementType.h>

namespace rocks::editor {

// 부모가 없는 행(루트)의 부모 자리 표지다.
inline constexpr uint32 ElementTreeNoParent = NumericLimits<uint32>::Max();

// Element Tree가 뜬 행 하나다(Docs/Design/RocksStrata 28장 28.5절 7 — UE FWidgetReflectorNodeBase).
// 뜬 때의 값이라 요소가 바뀌어도 다시 뜨기 전까지 그대로다. element는 약한 참조라 요소가 사라지면
// Lock이 비어 세부가 "(released)"를 보인다. type은 ROCKS_UI_ELEMENT 정적 형식 정보다(부모 사슬이
// 형식 계보).
struct ElementTreeEntry {
    WeakPtr<ui::Element> element{};
    const ui::ElementType* type = nullptr;
    uint32 depth = 0;
    uint32 parent = ElementTreeNoParent;
    // 행으로 든 자식 수다(상한으로 잘렸으면 든 것만).
    uint32 childCount = 0;
    ui::Visibility visibility = ui::Visibility::Visible;
    Vec2 desiredSize{};
    // 창 좌표의 요소 원점이다(geometry render 이동).
    Vec2 position{};
    Vec2 size{};
};

} // namespace rocks::editor
