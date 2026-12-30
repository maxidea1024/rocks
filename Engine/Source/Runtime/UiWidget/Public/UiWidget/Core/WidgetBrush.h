#pragma once

#include <Core/Result.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <Meta/Annotations.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiWidget/Core/WidgetBrushDrawType.h>
#include <UiWidget/Core/WidgetBrushRounding.h>

namespace rocks::ui {

// Widget 에셋에 저장하는 brush다(UE FSlateBrush의 저장 형식 — Docs/Design/UiToolkit 51.5절
// "Widget 스타일 저장"). Widget 스타일 구조체(WidgetProgressBarStyle 등)가 담고, Element에 넘길 때
// ToStyleBrush로 UiCore StyleBrush가 된다.
//
// 예: 흰 단색 채움 — WidgetBrush{} 그대로(Image, 흰색, resource 없음).
//     둥근 상자 — drawAs = RoundedBox, rounding = FixedRadius, cornerRadii = {4, 4, 4, 4}.
//
// 아직 없는 것: 이미지 resource(UE ResourceObject — resource 없는 Image·Box·Border는 tint 단색),
// 테마 색 tint(UE FSlateColor 색 표 규칙 — tint는 고정 선형 색), Tiling·Mirroring·UVRegion·
// ImageType, 외곽선 bUseBrushTransparency.
ROCKS_STRUCT()
struct ROCKS_UIWIDGET_API WidgetBrush {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Brush", DisplayName = "Draw As")
    WidgetBrushDrawType drawAs = WidgetBrushDrawType::Image;
    ROCKS_PROPERTY(Edit, Category = "Brush", DisplayName = "Tint")
    LinearColor tint{1, 1, 1, 1};
    // 원본 이미지의 논리 크기다(UE SlateBrushDefs::DefaultImageSize 32×32).
    ROCKS_PROPERTY(Edit, Category = "Brush", DisplayName = "Image Size", Min = 0)
    Vec2 imageSize{32, 32};
    // 9분할 여백이다(원본 크기에 대한 왼쪽·위·오른쪽·아래 비율).
    ROCKS_PROPERTY(Edit, Category = "Brush", Min = 0, Max = 1) Vec4 margin {};
    // 둥근 상자 반경이다(왼쪽 위부터 시계 방향, 로컬 UI 단위). FixedRadius일 때만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Brush|Outline Settings", DisplayName = "Corner Radii", Min = 0)
    Vec4 cornerRadii{};
    ROCKS_PROPERTY(Edit, Category = "Brush|Outline Settings", DisplayName = "Color")
    LinearColor outlineColor{0, 0, 0, 0};
    ROCKS_PROPERTY(Edit, Category = "Brush|Outline Settings", DisplayName = "Width", Min = 0)
    float outlineWidth = 0;
    // UE FSlateBrushOutlineSettings 기본처럼 높이 절반이다.
    ROCKS_PROPERTY(Edit, Category = "Brush|Outline Settings", DisplayName = "Rounding Type")
    WidgetBrushRounding rounding = WidgetBrushRounding::HalfHeightRadius;

    bool operator==(const WidgetBrush&) const noexcept = default;
};

// 저장한 brush를 Element 층 스타일 brush(고정 색)로 바꾼다. 유한하지 않은 값, 음수 크기·여백·반경·
// 외곽선 두께, 범위 밖 enum은 InvalidArgument다.
ROCKS_UIWIDGET_API Result<StyleBrush> ToStyleBrush(const WidgetBrush& brush) noexcept;

} // namespace rocks::ui
