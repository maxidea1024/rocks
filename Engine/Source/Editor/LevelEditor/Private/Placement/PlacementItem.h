#pragma once

#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 배치 목록 항목 하나다(Docs/Design/RocksStrata 36.3절 14). 메뉴·Place
// Actors 패널이 같은 항목을 그린다. iconName·asset은 배치 목록 표의 정적 문자열이라 늘 산다. 이름·
// 도움말은 메타데이터 Text라 그리는 창의 언어로 풀린다(Docs/Design/Localization 6.2절 LZ5a3c).
// 이동만 된다(Text).
struct PlacementItem {
    explicit PlacementItem(Allocator& allocator) noexcept : typeName(allocator) {
    }

    TypeId type{};
    // 타입 도구 이름이다(PlaceActor의 label 바탕·Recent 설정·검색에 쓴다 — 번역하지 않는다).
    String typeName;
    // 타입 표시 이름 Text다(TypeDisplayName — 정렬은 그 원문 SourcePattern).
    Text displayName{};
    // 타입 도움말 Text다(TypeHelp — 편집 블록 Help가 없으면 빈 Text, 메뉴 항목 툴팁 — 36.3절 17).
    Text help{};
    // 클래스 아이콘 이름(`Editor/Icons/ClassIcons/<이름>.svg`)과 그 그림 키다.
    StringView iconName{};
    ui::VectorImageKey icon{};
    // 놓을 에셋의 논리 경로다(36.3절 24 STD230 — 기본 도형 `/Engine/BasicShapes/Cube`, 비면 타입
    // 항목). 있으면 type(StaticMeshActor)의 루트 메시로 쓰고, label 바탕·Recent 이름은 이 경로다.
    StringView asset{};
    // 놓을 에셋의 id다(36.3절 25 — Recent의 에셋 항목. null이면 타입 항목이나 기본 도형이다).
    // displayName은 그 에셋의 지금 이름이고, 놓을 Actor와 필드는 누를 때 다시 찾는다.
    AssetId assetId{};
};

} // namespace rocks::editor
