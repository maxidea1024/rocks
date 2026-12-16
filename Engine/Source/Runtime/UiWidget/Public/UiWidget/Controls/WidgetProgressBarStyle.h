#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <UiCore/Styles/ProgressBarStyle.h>
#include <UiWidget/Core/WidgetBrush.h>

namespace rocks::ui {

// Widget 에셋에 저장하는 진행 막대 모양이다(UE FProgressBarStyle — Docs/Design/UiToolkit 51.5절
// "Widget 스타일 저장"). ProgressBarWidget.widgetStyle이 담는다.
//
// 예: 흰 채움으로 fillColor 색을 그대로 내는 HUD 막대 — fillImage를 WidgetBrush{} 그대로 두고
//     backgroundImage.tint만 어두운 색으로 정한다.
//
// UE EnableFillAnimation은 Rocks 진행 막대에 채움 애니메이션이 없어 두지 않는다.
ROCKS_STRUCT()
struct ROCKS_UIWIDGET_API WidgetProgressBarStyle {
    ROCKS_GENERATED_BODY()

    // 바탕이다. 막대 Frame 색(바탕 tint)과 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Style", DisplayName = "Background Image")
    WidgetBrush backgroundImage;
    // 채움이다. ProgressBarWidget.fillColor와 곱한다(UE SProgressBar와 같다).
    ROCKS_PROPERTY(Edit, Category = "Style", DisplayName = "Fill Image") WidgetBrush fillImage;
    // 불확정 표시다. imageSize가 막대 원하는 크기의 바닥이다(UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "Style", DisplayName = "Marquee Image")
    WidgetBrush marqueeImage;

    bool operator==(const WidgetProgressBarStyle&) const noexcept = default;
};

// 저장한 모양을 Element 층 ProgressBarStyle로 바꾼다. brush 하나라도 ToStyleBrush가 거부하면 그
// 오류(InvalidArgument)다.
ROCKS_UIWIDGET_API Result<ProgressBarStyle>
ToProgressBarStyle(const WidgetProgressBarStyle& style) noexcept;

} // namespace rocks::ui
