#pragma once

#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 배치 목록 항목 하나다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 14). 메뉴·Place
// Actors 패널이 같은 항목을 그린다. iconName은 클래스 아이콘 표의 정적 문자열이라 늘 산다.
struct PlacementItem {
    explicit PlacementItem(Allocator& allocator) noexcept
        : typeName(allocator), displayName(allocator), help(allocator) {
    }

    TypeId type{};
    // 타입 도구 이름이다(PlaceActor의 label 바탕·Recent 설정에 쓴다).
    String typeName;
    // 타입 표시 이름이다(TypeDisplayName).
    String displayName;
    // 타입 도움말이다(편집 블록 Help — 없으면 비었다, 메뉴 항목 툴팁 — 36.3절 17).
    String help;
    // 클래스 아이콘 이름(`Editor/Icons/ClassIcons/<이름>.svg`)과 그 그림 키다.
    StringView iconName{};
    ui::VectorImageKey icon{};
};

} // namespace rocks::editor
