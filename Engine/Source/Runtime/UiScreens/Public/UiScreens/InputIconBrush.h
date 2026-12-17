#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks::ui {

// 입력 아이콘 하나의 그림이다(UE FCommonInputKeyBrushConfiguration::KeyBrush의 FSlateBrush 중 Image
// 그리기 칸 — Docs/Design/UiToolkit 51.7절 UG3a 1항). WidgetBrush에 이미지 resource가 생기면
// 그쪽으로 옮긴다(51.4절).
//
// 참조 struct다(ObjectRef — Hard): 객체 필드·참조 struct 멤버·StructRefArray 원소로만 둔다. 값으로
// 넘기지 않는다 — 조회 결과는 InputIconSubsystem의 InputIcon 값이다.
//
// 사용 예(아이콘 자료 원소 — Registry로 그림을 잇는다):
//   (void)registry.SetElementReference(access, iconSet, set.keyIcons, index, entry.icon.image,
//                                      texture);
//   entry.icon.imageSize = Vec2{48, 48};
ROCKS_STRUCT()
struct InputIconBrush {
    ROCKS_GENERATED_BODY()

    explicit InputIconBrush(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 그림 에셋이다(Texture2D·Material·MaterialInstance — UE ResourceObject, 강한 참조라 자료와
    // 함께 상주한다). 비어 있으면 그 항목은 쓰이지 않는다(진단 대상).
    ROCKS_PROPERTY(Edit, Category = "Brush") ObjectRef<Object> image;
    // 그리는 크기(Slate 단위 — UE ImageSize, 기본 32 × 32)다.
    ROCKS_PROPERTY(Edit, Category = "Brush", Min = 0) Vec2 imageSize { 32.0f, 32.0f };
    // 색 곱이다(UE TintColor).
    ROCKS_PROPERTY(Edit, Category = "Brush") LinearColor tint { 1.0f, 1.0f, 1.0f, 1.0f };
};

} // namespace rocks::ui
