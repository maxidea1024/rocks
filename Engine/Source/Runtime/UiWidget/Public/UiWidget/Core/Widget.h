#pragma once

#include <Object/Event.h>
#include <Meta/Annotations.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Element.h>
#include <UiWidget/Core/PropertyApplyReport.h>
#include <UiWidget/Core/WidgetAccessibleBehavior.h>
#include <UiWidget/Core/WidgetClipping.h>
#include <UiWidget/Core/WidgetPixelSnapping.h>
#include <UiWidget/Core/WidgetMouseCursor.h>
#include <UiWidget/Core/WidgetTransform.h>
#include <UiWidget/Core/WidgetVisibility.h>
#include <UiWidget/Core/WidgetNavigationRule.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Application;
class MaterialBrush;
class PanelWidget;
class WidgetSlot;

// 게임 스레드의 Borrow 범위에서 사용한다. TakeElement는 화면에 붙일 트리를 만들거나 재사용한다.
ROCKS_CLASS(Abstract, ScriptType)
class ROCKS_UIWIDGET_API Widget : public Object {
    ROCKS_GENERATED_BODY()

public:
    Result<SharedPtr<Element>> TakeElement(ObjectRegistry& objects) noexcept;
    virtual void ReleaseElements() noexcept;
    void SetEnabled(bool enabled) noexcept;
    bool IsEnabled() const noexcept;
    // Collapsed는 배치 공간까지 회수하고 Hidden은 배치 공간을 유지한다. 기본값은 Widget 클래스가
    // 정한다(패널은 SelfHitTestInvisible — UE 생성자 값, Docs/Design/UiToolkit 46.2절).
    Result<void> SetVisibility(Visibility visibility) noexcept;
    // 리플렉션 값으로 정한다(ViewModel 결합 대상 `visibility` — 53.5.3절 7항). 뜻은 위와 같다.
    Result<void> SetVisibility(WidgetVisibility visibility) noexcept;
    Visibility GetVisibility() const noexcept;
    // 매 프레임 그려야 하는 서브트리에만 지정한다. 자체 애니메이션은 별도로 갱신된다.
    void SetForceVolatile(bool enabled) noexcept;
    bool IsForceVolatile() const noexcept;
    // 자르기 방식이다(UE UWidget::SetClipping — Docs/Design/UiToolkit 48.2.1절). 만든 Element가
    // 있으면 바로 넘긴다.
    //   badge->SetClipping(WidgetClipping::ClipToBoundsWithoutIntersecting);
    void SetClipping(WidgetClipping clipping) noexcept;
    WidgetClipping GetClipping() const noexcept;
    // SetClipping의 줄임이다. 참이면 ClipToBounds, 거짓이면 Inherit다.
    void SetClipToBounds(bool enabled) noexcept;
    // 그리기 정점을 창 픽셀에 맞출지다(UE UWidget::SetPixelSnapping — Docs/Design/UiToolkit
    // 52.2절 7항). 만든 Element가 있으면 바로 넘기고, 자손은 Inherit로 물려받는다.
    //   movingMarker->SetPixelSnapping(WidgetPixelSnapping::Disabled);
    void SetPixelSnapping(WidgetPixelSnapping snapping) noexcept;
    WidgetPixelSnapping GetPixelSnapping() const noexcept;
    bool IsVisible() const noexcept;
    bool IsRendered() const noexcept;
    bool ClipsToBounds() const noexcept;
    float GetRenderOpacity() const noexcept;
    Result<void> SetRenderOpacity(float opacity) noexcept;

    // 애셋으로 저장한 변환을 화면 재생성 시 복원한다. 원하는 크기는 유지하고 히트 테스트에는
    // 반영한다.
    const WidgetTransform& GetRenderTransform() const noexcept;
    Result<void> SetRenderTransform(const WidgetTransform& transform) noexcept;
    Result<void> SetRenderScale(Vec2 scale) noexcept;
    Result<void> SetRenderShear(Vec2 shear) noexcept;
    Result<void> SetRenderTranslation(Vec2 translation) noexcept;
    Result<void> SetRenderTransformAngle(float degrees) noexcept;
    Vec2 GetRenderTransformPivot() const noexcept;
    Result<void> SetRenderTransformPivot(Vec2 pivot) noexcept;

    // 포커스와 캡처는 창과 사용자마다 독립적이다. 화면이 부착된 Application을 전달한다.
    Result<void> SetCursor(input::MouseCursor cursor) noexcept;
    void ResetCursor() noexcept;
    bool IsHovered(const Application& app, uint32 user = 0) const noexcept;
    bool SupportsKeyboardFocus() const noexcept;
    bool HasUserFocus(const Application& app, uint32 user = 0) const noexcept;
    bool HasFocusedDescendants(const Application& app, uint32 user = 0) const noexcept;
    bool HasAnyUserFocus(const Application& app) const noexcept;
    bool HasMouseCapture(const Application& app, uint32 user = 0,
                         uint32 pointer = 0) const noexcept;
    Result<void> SetUserFocus(Application& app, uint32 user = 0) noexcept;
    Vec2 GetDesiredSize() const noexcept;
    Result<Geometry> GetCachedGeometry() const noexcept;
    Result<void> ForceLayoutPrepass(float scale = 1) noexcept;
    void InvalidateLayout() noexcept;

    // 패널 슬롯의 소유자를 조회한다. 루트 위젯은 빈 핸들을 반환한다.
    Result<ObjectHandle> GetParent(ObjectRegistry& objects) const noexcept;
    virtual Result<void> RemoveFromParent(ObjectRegistry& objects) noexcept;
    ObjectHandle Slot() const noexcept;

    // 명시 대상은 같은 WidgetTree의 안정 ID다. 모달 경계와 다른 템플릿 인스턴스를 넘어가지 않는다.
    Result<void> SetNavigationRule(FocusDirection direction, NavigationRule rule,
                                   Guid target = {}) noexcept;
    Result<void> SetAllNavigationRules(NavigationRule rule) noexcept;
    Result<void> SetNavigationHandler(ObjectRegistry& objects,
                                      NavigationHandler&& handler) noexcept;
    NavigationBoundary GetNavigationRule(FocusDirection direction) const noexcept;

    // 툴팁 내용은 지연 후에 열린다. 명시적 위젯이 있으면 본문보다 먼저 표시한다.
    Result<void> SetToolTipText(ObjectRegistry& objects, const Text& text) noexcept;
    Result<void> SetToolTip(ObjectRegistry& objects, ObjectHandle content) noexcept;
    const Text& ToolTipText() const noexcept;
    ObjectHandle ToolTipWidget() const noexcept;

    // 이름과 요약의 수집 방식은 각각 정한다. 화면 판독기는 자식 허용 여부와 가시성도 따른다.
    // 이름·요약 Text는 질의 때 붙은 창의 언어로 풀린다.
    Result<void> SetAccessibleText(const Text& name, const Text& summary) noexcept;
    Result<void> SetAccessibleBehavior(AccessibleBehavior name, AccessibleBehavior summary,
                                       bool allowChildren) noexcept;
    const Text& GetAccessibleText() const noexcept;
    const Text& GetAccessibleSummaryText() const noexcept;
    Guid StableId() const noexcept;
    SharedPtr<Element> CachedElement() const noexcept;
    // 애니메이션 머티리얼 트랙이 값을 넣는 동적 머티리얼이다(Docs/Design/UiToolkit 41.13절 2항 —
    // 위젯마다 하나, UE는 brush 속성 경로로 고른다). 기본은 null이다(머티리얼이 없는 위젯).
    virtual SharedPtr<MaterialBrush> AnimatedMaterial() const noexcept;

protected:
    // Notify 필드 통지(NotifyChanged — Docs/Design/UiToolkit 40.1절)가 실패하면 Warning을
    // 남긴다(필드 값은 이미 바뀌었다 — 통지만 빠진다). field는 로그용 도구 이름이다.
    void LogNotifyFailure(const Result<void>& result, StringView field) const noexcept;
    virtual Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept = 0;
    // 하위 클래스 생성자가 클래스 기본 가시성·자르기를 정한다(UE 생성자의 SetVisibilityInternal·
    // SetClipping — 통지 없이 값만 바꾼다, Docs/Design/UiToolkit 46.2절 2항).
    void InitDefaultVisibility(WidgetVisibility visibility) noexcept;
    void InitDefaultClipping(WidgetClipping clipping) noexcept;
    // 저장된 visibility 값이다(살아 있는 Element 값이 아니다).
    Visibility AssignedVisibility() const noexcept;
    // Element에 가시성을 넣는다. Element를 만들 때(ApplyProperties보다 먼저)와 SetVisibility가
    // 부른다. 기본은 저장 값이다. 실행 환경에 따라 가시성을 고르는 위젯(장치별 표시)이 재정의한다.
    virtual void ApplyVisibility(Element& element) noexcept;
    // 하위 클래스 필드를 Element에 넣는다. Element setter가 거부한 값과 규칙대로 다르게 읽은 값은
    // report에 적는다(Docs/Design/UiToolkit 46.7절). 기반 클래스 것을 부를 때 같은 report를 넘긴다.
    virtual void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept;
    // 실행 중 값이 바뀌었을 때 살아 있는 Element에 하위 클래스 필드를 다시 넣는다. 실패가 있으면
    // 위젯마다 Warning 한 번이다(다시 무장은 깨끗한 Element 만들기 때 — 46.7절 4항).
    void ReapplyProperties(Element& element) noexcept;
    virtual void OnRebuilt(ObjectRegistry& objects) noexcept;

private:
    // 적용 보고를 끝낸다: 실패가 있으면 Warning 한 번이다. complete(기반 값까지 본 Element
    // 만들기)가 깨끗하면 다시 무장한다.
    void FinishApply(const PropertyApplyReport& report, bool complete) noexcept;
    Result<ObjectHandle> PresentationTree(ObjectRegistry& objects) const noexcept;
    WidgetNavigationRule* NavigationEntry(FocusDirection direction) noexcept;
    Result<void> ApplySemantics(ObjectRegistry& objects, Element& element) noexcept;
    Result<void> ApplyToolTip(ObjectRegistry& objects, Element& element, const Text& text,
                              ObjectHandle custom) noexcept;
    Result<void> ApplyAccessibility(Element& element, const Text& name, const Text& summary,
                                    AccessibleBehavior behavior, AccessibleBehavior summaryBehavior,
                                    bool allowChildren) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "toolTipText", Notify, Edit, Category = "Behavior", MultiLine)
    Text toolTipText_;
    ROCKS_PROPERTY(ReadOnly, Name = "toolTipWidget", DisplayOnly, Category = "Behavior", Advanced)
    ObjectRef<Widget> toolTipWidget_;
    ROCKS_PROPERTY(ReadOnly, Name = "accessibleText", Edit, Category = "Accessibility", MultiLine)
    Text accessibleText_;
    ROCKS_PROPERTY(ReadOnly, Name = "accessibleSummaryText", Edit, Category = "Accessibility",
                   MultiLine, Advanced)
    Text accessibleSummaryText_;
    ROCKS_PROPERTY(ReadOnly, Name = "accessibleBehavior", Edit, Category = "Accessibility")
    WidgetAccessibleBehavior accessibleBehavior_ = WidgetAccessibleBehavior::Auto;
    ROCKS_PROPERTY(ReadOnly, Name = "accessibleSummaryBehavior", Edit, Category = "Accessibility",
                   Advanced)
    WidgetAccessibleBehavior accessibleSummaryBehavior_ = WidgetAccessibleBehavior::Auto;
    ROCKS_PROPERTY(ReadOnly, Name = "childrenAccessible", Edit, Category = "Accessibility",
                   DisplayName = "Can Children Be Accessible")
    bool childrenAccessible_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "navUp", Edit, Category = "Navigation", DisplayName = "Up")
    WidgetNavigationRule navUp_{};
    ROCKS_PROPERTY(ReadOnly, Name = "navDown", Edit, Category = "Navigation", DisplayName = "Down")
    WidgetNavigationRule navDown_{};
    ROCKS_PROPERTY(ReadOnly, Name = "navLeft", Edit, Category = "Navigation", DisplayName = "Left")
    WidgetNavigationRule navLeft_{};
    ROCKS_PROPERTY(ReadOnly, Name = "navRight", Edit, Category = "Navigation",
                   DisplayName = "Right")
    WidgetNavigationRule navRight_{};
    ROCKS_PROPERTY(ReadOnly, Name = "navNext", Edit, Category = "Navigation", DisplayName = "Next")
    WidgetNavigationRule navNext_{};
    ROCKS_PROPERTY(ReadOnly, Name = "navPrevious", Edit, Category = "Navigation",
                   DisplayName = "Previous")
    WidgetNavigationRule navPrevious_{};
    ROCKS_NATIVE() SharedPtr<NavigationHandler> navigationHandler_;
    friend class PanelWidget;
    friend class WidgetTree;
    ROCKS_PROPERTY(ReadOnly, Name = "stableId") Guid stableId_ {};
    ROCKS_PROPERTY(ReadOnly, Name = "slot") ObjectRef<WidgetSlot> slot_;
    ROCKS_PROPERTY(ReadOnly, Name = "enabled", Notify, Edit, Category = "Behavior",
                   DisplayName = "Is Enabled")
    bool enabled_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "visibility", Notify, Edit, Category = "Behavior")
    WidgetVisibility visibility_ = WidgetVisibility::Visible;
    ROCKS_PROPERTY(ReadOnly, Name = "forceVolatile", Notify, Edit, Category = "Performance",
                   DisplayName = "Is Volatile")
    bool forceVolatile_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "clipping", Edit, Category = "Rendering")
    WidgetClipping clipping_ = WidgetClipping::Inherit;
    ROCKS_PROPERTY(ReadOnly, Name = "pixelSnapping", Edit, Category = "Rendering",
                   DisplayName = "Pixel Snapping")
    WidgetPixelSnapping pixelSnapping_ = WidgetPixelSnapping::Inherit;
    ROCKS_PROPERTY(ReadOnly, Name = "overrideCursor", Edit, Category = "Behavior", InlineToggle)
    bool overrideCursor_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "cursor", Edit, Category = "Behavior", Advanced,
                   EnableIf = "overrideCursor")
    WidgetMouseCursor cursor_ = WidgetMouseCursor::Arrow;
    ROCKS_PROPERTY(ReadOnly, Name = "renderTransform", Edit, Category = "Render Transform",
                   DisplayName = "Transform")
    WidgetTransform transform_{};
    ROCKS_PROPERTY(ReadOnly, Name = "renderPivot", Edit, Category = "Render Transform",
                   DisplayName = "Pivot")
    Vec2 renderPivot_{0.5f, 0.5f};
    ROCKS_PROPERTY(ReadOnly, Name = "renderOpacity", Notify, Edit, Category = "Rendering", Min = 0,
                   Max = 1)
    float renderOpacity_ = 1;
    ROCKS_NATIVE() WeakPtr<Element> cached_;
    ROCKS_NATIVE() bool rebuilding_ = false;
    // 적용 실패를 알렸는지다(위젯마다 한 번, 깨끗하게 적용되면 다시 무장).
    ROCKS_NATIVE() bool applyWarned_ = false;
};

ROCKS_UIWIDGET_API Result<void> RegisterWidgetTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks::ui
