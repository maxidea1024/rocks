#pragma once

#include <UiCore/Styles/GlassStyle.h>
#include <UiWidget/Core/ContentWidget.h>

namespace rocks::ui {

// 합쳐지는 유리 그룹 위젯이다(Docs/Design/UiToolkit 43.7절 5 — UiFramework GlassGroup). 안에 든
// GlassSurfaceWidget들을 그룹 스타일 하나로 그리고, 가까워지면 이어 붙인다. 겉모습은 명시
// 스타일(SetStyle)이 없으면 활성 앱 스타일 "Glass"를 따른다. 스타일은 실행 중 값이다(애셋에 싣지
// 않는다 — GlassSurfaceWidget과 같다).
ROCKS_CLASS()
class ROCKS_UIWIDGET_API GlassGroupWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit GlassGroupWidget(Allocator& allocator) noexcept;

    // IsValidGlassStyle이 아니면 InvalidArgument이고 그대로다.
    Result<void> SetStyle(const GlassStyle& style) noexcept;
    void UseThemeStyle() noexcept;

protected:
    TypeId SlotType() const noexcept override;
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;

private:
    ROCKS_NATIVE() GlassStyle style_ {};
    ROCKS_NATIVE() bool styleExplicit_ = false;
};

} // namespace rocks::ui
