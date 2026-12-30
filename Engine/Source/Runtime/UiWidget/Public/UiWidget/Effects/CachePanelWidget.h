#pragma once

#include <UiWidget/Core/ContentWidget.h>

namespace rocks::ui {

// 자식 하나의 그리기 기록을 재사용한다(UE UInvalidationBox). 자식의 레이아웃이나 그리기 속성이
// 바뀌면 캐시가 갱신된다. 규칙은 UiFramework CachePanel에 있다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API CachePanelWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit CachePanelWidget(Allocator& allocator) noexcept;

    // 기록을 재사용하는지다(CachePanel::SetCanCache). 화면에 있는 요소에는 바로 넣는다.
    void SetCanCache(bool canCache) noexcept;
    bool CanCache() const noexcept;

protected:
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;

private:
    ROCKS_PROPERTY(Name = "canCache", Edit, Category = "Caching",
                   Help = "Reuse the recorded drawing of the content while it does not change.")
    bool canCache_ = true;
};

} // namespace rocks::ui
