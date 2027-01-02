#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 컴포넌트 트리에 없는 항목 번호다.
inline constexpr uint32 ComponentTreeNoItem = NumericLimits<uint32>::Max();
// Actor 행의 항목 번호다(늘 첫 항목이다).
inline constexpr uint32 ComponentTreeActorItem = 0;

// 컴포넌트 트리 항목 하나다(Docs/Design/RocksStrata 47.4절 — Actor 행이거나 컴포넌트 행).
struct ComponentTreeItem {
    explicit ComponentTreeItem(Allocator& allocator) noexcept : children(allocator) {
    }

    // 트리 키다(0이 아니고 트리 안에서 유일하다. 같은 객체면 다시 지어도 같다).
    uint64 key = 0;
    ObjectHandle object{};
    TypeId type{};
    // 행 이름이다(Actor는 label, 선언 subobject는 "{타입} ({필드})", 더한 컴포넌트는
    // label, 비었으면 타입 이름).
    Text name;
    // 이름 뒤에 따로 보이는 글이다(Actor 행의 "(Instance)" — UE GetDisplayNameContextModifiers).
    // 없으면 비었다.
    Text note;
    // 이름을 바꿀 수 있는지다(클래스가 선언한 컴포넌트와 Actor 행은 아니다 — 47.6.1절 8).
    bool renamable = false;
    // 행 툴팁이다(Class·Source·Mobility·Editor Only — 47.1절).
    Text toolTip;
    uint32 parent = ComponentTreeNoItem;
    // 자식 항목 번호다(보이는 순서).
    Array<uint32> children;
};

} // namespace rocks::editor
