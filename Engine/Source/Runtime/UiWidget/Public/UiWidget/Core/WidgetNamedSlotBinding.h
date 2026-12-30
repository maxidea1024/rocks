#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks::ui {

class Widget;

// 파생 WidgetAsset이 부모 트리의 이름 있는 slot에 넣을 내용 하나다(UE
// UWidgetTree::NamedSlotBindings 원소 —
// Docs/Design/UiToolkit/51-Ut5Completion/51.08-Ug4Design.ko.md UG4a 1항). content는 이 트리에서
// 만든 Widget이고 root 아래에 붙지 않는다. 이름은 NamedSlotWidget 이름이다(ASCII 대소문자를 무시해
// 맞춘다 — WidgetTree::FindWidget과 같다).
//
// 참조 struct다(ObjectRef — Hard): WidgetTree::namedSlotBindings(StructRefArray)의 원소로만 둔다.
ROCKS_STRUCT()
struct WidgetNamedSlotBinding {
    ROCKS_GENERATED_BODY()

    explicit WidgetNamedSlotBinding(Allocator& allocator) noexcept : slotName(allocator) {
    }

    ROCKS_PROPERTY() String slotName;
    ROCKS_PROPERTY() ObjectRef<Widget> content;
};

} // namespace rocks::ui
