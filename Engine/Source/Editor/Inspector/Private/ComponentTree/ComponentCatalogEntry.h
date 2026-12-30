#pragma once

#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 컴포넌트 더하기 목록의 묶음 차례다. 같은 차례 안에서는 묶음 이름순이다.
enum class ComponentCatalogRank : uint8 {
    Common,
    BasicShapes,
    Category
};

// 컴포넌트 더하기 목록의 항목 하나다(Docs/Design/RocksStrata 47.6.1절 6). 이동만 된다(Text).
struct ComponentCatalogEntry {
    ComponentCatalogRank rank = ComponentCatalogRank::Category;
    // 묶음 제목이다.
    Text group{};
    // 묶음의 문구 id다(CategoryTextId, 범주가 없으면 0). 글이 같은 다른 범주를 가른다.
    Guid groupId{};
    // 표시 이름이다(타입 표시 이름, 도형이면 도형 이름).
    Text name{};
    // 타입 도움말이다(없으면 빈 Text).
    Text help{};
    TypeId type{};
    ui::VectorImageKey icon{};
    // 기본 도형의 메시 경로와 이름 바탕이다(BasicShapes 표의 상수, 도형이 아니면 빈 글).
    StringView shapePath{};
    StringView shapeName{};
};

} // namespace rocks::editor
