#pragma once

#include <UiCore/Styles/GlassStyle.h>
#include <UiWidget/Core/ContentWidget.h>

namespace rocks::ui {

// Liquid glass 판 위젯이다(Docs/Design/UiToolkit 43.6절 — UiFramework GlassSurface). 뒤 화면을
// 흐리고 가장자리에서 굴절한 다음 자식을 선명하게 그린다. 겉모습은 명시 스타일(SetStyle)이 없으면
// 활성 앱 스타일 "Glass"를 따른다. 스타일은 UButton::WidgetStyle처럼 실행 중 값이다(애셋에 싣지
// 않는다).
ROCKS_CLASS()
class ROCKS_UIWIDGET_API GlassSurfaceWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit GlassSurfaceWidget(Allocator& allocator) noexcept;

    // 음수·유한하지 않은 반경은 InvalidArgument이고 그대로다.
    Result<void> SetCornerRadius(Vec4 corners) noexcept;
    // IsValidGlassStyle이 아니면 InvalidArgument이고 그대로다.
    Result<void> SetStyle(const GlassStyle& style) noexcept;
    void UseThemeStyle() noexcept;
    void SetLowQuality(bool enabled) noexcept;
    Result<void> SetLowQualityFallbackBrush(const Brush& brush) noexcept;

protected:
    TypeId SlotType() const noexcept override;
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    void ApplyProperties(Element& element) noexcept override;

private:
    ROCKS_PROPERTY(Name = "cornerRadius") Vec4 cornerRadius_ {};
    ROCKS_PROPERTY(Name = "lowQuality") bool lowQuality_ = false;
    ROCKS_PROPERTY(Name = "fallbackTint") LinearColor fallbackTint_ { 0, 0, 0, 0 };
    ROCKS_NATIVE() Brush fallback_ {};
    ROCKS_NATIVE() GlassStyle style_ {};
    ROCKS_NATIVE() bool styleExplicit_ = false;
};

} // namespace rocks::ui
