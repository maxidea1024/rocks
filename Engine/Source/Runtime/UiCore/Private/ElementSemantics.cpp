#include "EnabledAttribute.h"
#include "VisibilityAttribute.h"

#include <Core/Memory/UniquePtr.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ElementSemantics {
public:
    explicit ElementSemantics(Allocator&) noexcept {
    }

    NavigationBoundary rules[NavigationDirectionCount]{};
    SharedPtr<NavigationHandler> navigation;
    // 화면 판독기 이름·요약·툴팁 설명 문구다(질의 때 푼다 — Localization 9.2b절).
    Text name, summary, tipText;
    AccessibleBehavior behavior = AccessibleBehavior::Auto;
    AccessibleBehavior summaryBehavior = AccessibleBehavior::Auto;
    bool allowChildren = true;
    bool interactive = false;
    uint64 tipRevision = 0;
    SharedPtr<Element::ToolTipFactory> tip;
    // 부품이 스스로 단 툴팁이다(tip이 없을 때 쓴다).
    SharedPtr<Element::ToolTipFactory> ownTip;

    // 지금 쓰는 툴팁이다. 없으면 null이다.
    const SharedPtr<Element::ToolTipFactory>& ShownTip() const noexcept {
        return tip ? tip : ownTip;
    }
    SharedPtr<UiHostServices> host;
    UniquePtr<VisibilityAttribute> visibility;
    // 평가 중에 풀린 묶음이다(그 갱신이 끝나면 해제한다 — 루프가 잡은 다음 묶음일 수 있다).
    UniquePtr<VisibilityAttribute> retiredVisibility;
    UniquePtr<EnabledAttribute> enabled;
    UniquePtr<EnabledAttribute> retiredEnabled;
    Optional<SlotPlacement> slot{};
};

Result<void> Element::SetSlotPlacement(const SlotPlacement& placement) noexcept {
    if (!placement.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SlotPlacement* current = GetSlotPlacement();
    if (placement.IsIdentity() ? !current : (current && *current == placement)) {
        return Result<void>::Success();
    }

    if (placement.IsIdentity()) {
        semantics_->slot = {};
    } else {
        auto ready = EnsureSemantics();
        if (!ready) {
            return ready;
        }

        semantics_->slot = placement;
    }

    if (parent_) {
        parent_->InvalidateLayout();
    }

    InvalidateArrangement();
    return Result<void>::Success();
}

const SlotPlacement* Element::GetSlotPlacement() const noexcept {
    return semantics_ && semantics_->slot ? &*semantics_->slot : nullptr;
}

Vec2 Element::SlotDesiredSize() const noexcept {
    // 접힌 자식은 여백도 차지하지 않는다(옛 SlotPresenter·UE SBox의 Collapsed 처리).
    if (GetVisibility() == Visibility::Collapsed) {
        return {};
    }

    const SlotPlacement* slot = GetSlotPlacement();
    return slot ? slot->PaddedSize(GetDesiredSize()) : GetDesiredSize();
}

Vec2 Element::MeasureInSlot(float width, bool fillsWidth) noexcept {
    if (GetVisibility() == Visibility::Collapsed) {
        return {};
    }

    const SlotPlacement* slot = GetSlotPlacement();
    if (!slot) {
        return MeasureToPlace(width, fillsWidth);
    }

    const float inner = math::Max(0.0f, width - slot->padding.x - slot->padding.z);
    return slot->PaddedSize(
        MeasureToPlace(inner, fillsWidth && slot->horizontal == StackAlignment::Fill));
}

Vec2 Element::MeasureToPlace(float width, bool fillsWidth) noexcept {
    for (const WidthMeasurement& known : measurements_) {
        if (known.width == width && known.filling == fillsWidth) {
            return known.size;
        }
    }

    const Vec2 size = fillsWidth ? MeasureFillingWidth(width) : MeasureForWidth(width);
    measurements_[1] = measurements_[0];
    measurements_[0] = {.size = size, .width = width, .filling = fillsWidth};
    return size;
}

void Element::ForgetMeasurements() noexcept {
    measurements_[0].width = -1;
    measurements_[1].width = -1;
}

Result<void> Element::ArrangeInSlot(const Geometry& area) noexcept {
    const SlotPlacement* slot = GetSlotPlacement();
    if (!slot) {
        return ArrangeIfNeeded(area);
    }

    // 좌우 뒤집기는 이 slot을 가진 호스트가 정한다(UE ArrangeSingleChild(GSlateFlowDirection) —
    // 47.3.2절).
    const FlowDirection flow = parent_ ? parent_->SlotFlowDirection() : ComputeFlowDirection();
    return slot->ArrangeChild(*this, area, flow);
}

Result<void> Element::BindVisibility(Delegate<Visibility()>&& getter) noexcept {
    if (!getter.IsBound()) {
        UnbindVisibility();
        return Result<void>::Success();
    }

    auto ready = EnsureSemantics();
    if (!ready) {
        return ready;
    }

    auto made =
        UniquePtr<VisibilityAttribute>::TryMake(children_.GetAllocator(), *this, Move(getter));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    UnbindVisibility();
    semantics_->visibility = Move(made.Value());
    return Result<void>::Success();
}

void Element::UnbindVisibility() noexcept {
    if (!semantics_ || !semantics_->visibility) {
        return;
    }

    if (updatingBindings_) {
        // 갱신 루프가 이 묶음을 다음으로 잡았거나 지금 실행 중일 수 있다 — 목록에서만 빼고 미룬다.
        semantics_->visibility->Retire();
        semantics_->retiredVisibility = Move(semantics_->visibility);
        return;
    }

    semantics_->visibility.Reset();
}

Result<void> Element::BindEnabled(Delegate<bool()>&& getter) noexcept {
    if (!getter.IsBound()) {
        UnbindEnabled();
        return Result<void>::Success();
    }

    auto ready = EnsureSemantics();
    if (!ready) {
        return ready;
    }

    auto made = UniquePtr<EnabledAttribute>::TryMake(children_.GetAllocator(), *this, Move(getter));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    UnbindEnabled();
    semantics_->enabled = Move(made.Value());
    return Result<void>::Success();
}

void Element::UnbindEnabled() noexcept {
    if (!semantics_ || !semantics_->enabled) {
        return;
    }

    if (updatingBindings_) {
        // 갱신 루프가 이 묶음을 다음으로 잡았거나 지금 실행 중일 수 있다 — 목록에서만 빼고 미룬다.
        semantics_->enabled->Retire();
        semantics_->retiredEnabled = Move(semantics_->enabled);
        return;
    }

    semantics_->enabled.Reset();
}

bool Element::HasEnabledBinding() const noexcept {
    return semantics_ && semantics_->enabled;
}

void Element::ReleaseRetiredBindings() noexcept {
    if (semantics_) {
        semantics_->retiredVisibility.Reset();
        semantics_->retiredEnabled.Reset();
    }
}

void Element::EvaluateVisibilityBinding(uint64 pass) noexcept {
    if (semantics_ && semantics_->visibility) {
        semantics_->visibility->Evaluate(pass);
    }
}

Result<void> Element::SetUiHostServices(const SharedPtr<UiHostServices>& services) noexcept {
    if (!semantics_ && !services) {
        return Result<void>::Success();
    }

    auto ready = EnsureSemantics();
    if (ready) {
        const bool changed = semantics_->host.Get() != services.Get();
        semantics_->host = services;
        // 묶음을 단 루트가 되면 하위 트리에 알린다(21.4절).
        if (changed && services) {
            NotifyUiHostAttached();
        }
    }

    return ready;
}

const UiHostServices* Element::GetUiHostServices() const noexcept {
    return semantics_ ? semantics_->host.Get() : nullptr;
}

const UiHostServices* Element::FindUiHostServices() const noexcept {
    for (const Element* current = this; current; current = current->parent_) {
        if (current->semantics_ && current->semantics_->host) {
            return current->semantics_->host.Get();
        }
    }

    return nullptr;
}

SharedPtr<UiHostServices> Element::FindUiHostServicesRef() const noexcept {
    for (const Element* current = this; current; current = current->parent_) {
        if (current->semantics_ && current->semantics_->host) {
            return current->semantics_->host;
        }
    }

    return {};
}

bool Element::QueryPopupWorkArea(Vec2 window, Box2<float>& area) const noexcept {
    const UiHostServices* host = FindUiHostServices();
    return host && host->QueryPopupWorkArea(window, area);
}

SharedPtr<TextInputService> Element::FindTextInputService() const noexcept {
    const UiHostServices* host = FindUiHostServices();
    return host ? host->TextInput() : SharedPtr<TextInputService>{};
}

SharedPtr<TextInputService> Element::FindTextInputService(uint32 user) const noexcept {
    const UiHostServices* host = FindUiHostServices();
    return host && host->AllowsTextInput(user) ? host->TextInput() : SharedPtr<TextInputService>{};
}

FrameTime Element::FindFrameTime() const noexcept {
    const UiHostServices* host = FindUiHostServices();
    return host ? host->Time() : FrameTime{};
}

const ThemeColors& Element::FindTheme(uint64& revision) const noexcept {
    const UiHostServices* host = FindUiHostServices();
    if (host && host->Theme()) {
        revision = host->ThemeRevision();
        return *host->Theme();
    }

    revision = 0;
    return DefaultThemeColors();
}

Result<void> Element::EnsureSemantics() noexcept {
    if (!semantics_) {
        auto& alloc = children_.GetAllocator();
        auto made = SharedPtr<ElementSemantics>::TryMake(alloc, alloc);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        semantics_ = Move(made.Value());
    }

    return Result<void>::Success();
}

void Element::SetNavigationIdentity(Guid domain, Guid identity) noexcept {
    navigationDomain_ = domain;
    navigationIdentity_ = identity;
}

Guid Element::NavigationIdentity() const noexcept {
    return navigationIdentity_;
}

Guid Element::NavigationDomain() const noexcept {
    return navigationDomain_;
}

Result<void> Element::SetNavigationRule(FocusDirection direction,
                                        NavigationBoundary boundary) noexcept {
    if (direction > FocusDirection::Previous || boundary.rule > NavigationRule::CustomBoundary ||
        (boundary.rule == NavigationRule::Explicit && boundary.target == Guid{})) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!semantics_ && boundary.rule == NavigationRule::Escape) {
        return Result<void>::Success();
    }

    auto ready = EnsureSemantics();
    if (!ready) {
        return ready;
    }

    semantics_->rules[static_cast<usize>(direction)] = boundary;
    return Result<void>::Success();
}

NavigationBoundary Element::GetNavigationRule(FocusDirection direction) const noexcept {
    return semantics_ && direction <= FocusDirection::Previous
               ? semantics_->rules[static_cast<usize>(direction)]
               : NavigationBoundary{};
}

Result<void> Element::SetNavigationHandler(NavigationHandler&& handler) noexcept {
    auto ready = EnsureSemantics();
    if (!ready) {
        return ready;
    }

    if (!handler) {
        semantics_->navigation.Reset();
        return Result<void>::Success();
    }

    auto retained = SharedPtr<NavigationHandler>::TryMake(children_.GetAllocator(), Move(handler));
    if (!retained) {
        return Result<void>::Failure(retained.Error());
    }

    semantics_->navigation = Move(retained.Value());
    return Result<void>::Success();
}

Guid Element::ResolveCustomNavigation(uint32 user, FocusDirection direction) noexcept {
    auto handler = semantics_ ? semantics_->navigation : SharedPtr<NavigationHandler>{};
    return handler && handler->IsBound() ? handler->Execute(user, direction) : Guid{};
}

Result<void> Element::SetAccessibility(const Text& name, const Text& summary,
                                       AccessibleBehavior behavior,
                                       AccessibleBehavior summaryBehavior,
                                       bool allowChildren) noexcept {
    if (behavior > AccessibleBehavior::Excluded || summaryBehavior > AccessibleBehavior::Excluded) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!semantics_ && !name.IsValid() && !summary.IsValid() &&
        behavior == AccessibleBehavior::Auto && summaryBehavior == AccessibleBehavior::Auto &&
        allowChildren) {
        return Result<void>::Success();
    }

    auto ready = EnsureSemantics();
    if (!ready) {
        return ready;
    }

    semantics_->name = name.Clone();
    semantics_->summary = summary.Clone();
    semantics_->behavior = behavior;
    semantics_->summaryBehavior = summaryBehavior;
    semantics_->allowChildren = allowChildren;
    // 화면은 그대로여도 접근성 스냅샷을 다시 만들게 한다(그리기 revision이 신호다 — 53.14.5절).
    InvalidatePaint();
    return Result<void>::Success();
}

bool Element::IsAccessible() const noexcept {
    return (!semantics_ || semantics_->behavior != AccessibleBehavior::Excluded) &&
           GetVisibility() != Visibility::Hidden && GetVisibility() != Visibility::Collapsed;
}

bool Element::AllowsAccessibleChildren() const noexcept {
    return !semantics_ || semantics_->allowChildren;
}

AccessibleRole Element::GetAccessibleRole() const noexcept {
    return AccessibleRole::Group;
}

AccessibleState Element::GetAccessibleState() const noexcept {
    return {};
}

Text Element::DefaultAccessibleText() const noexcept {
    return Text();
}

bool Element::HasOwnAccessibleText(bool summary) const noexcept {
    const AccessibleBehavior behavior =
        semantics_ ? (summary ? semantics_->summaryBehavior : semantics_->behavior)
                   : AccessibleBehavior::Auto;
    switch (behavior) {
    case AccessibleBehavior::Custom:
        return (summary ? semantics_->summary : semantics_->name).IsValid();
    case AccessibleBehavior::ToolTip:
        return semantics_->tipText.IsValid();
    case AccessibleBehavior::Auto:
        return DefaultAccessibleText().IsValid();
    case AccessibleBehavior::Summary:
        return true;
    case AccessibleBehavior::Excluded:
        break;
    }

    return false;
}

Result<void> Element::GetToolTipText(String& output) const noexcept {
    if (!semantics_ || !semantics_->tipText.IsValid()) {
        output.Clear();
        return Result<void>::Success();
    }

    return ResolveAccessibleText(semantics_->tipText, output);
}

Result<void> Element::GetAccessibleValue(AccessibleValue&) const noexcept {
    return Result<void>::Success();
}

Result<bool> Element::GetAccessibleTextContent(AccessibleTextContent&) const noexcept {
    return Result<bool>::Success(false);
}

uint64 Element::AccessibleTextRevision() const noexcept {
    return 0;
}

AccessibleActions Element::GetAccessibleActions() const noexcept {
    return {};
}

bool Element::PerformAccessibleAction(AccessibleAction, const AccessibleArgument&) noexcept {
    return false;
}

void Element::DescribeAccessibleChild(const Element&, AccessibleItem&) const noexcept {
}

bool Element::PerformAccessibleChildAction(Element&, AccessibleAction,
                                           const AccessibleArgument&) noexcept {
    return false;
}

bool Element::RevealDescendant(const SharedPtr<Element>&) noexcept {
    return false;
}

bool Element::ScrollsAlong(FocusDirection) const noexcept {
    return false;
}

Result<void> Element::ResolveAccessibleText(const Text& text, String& output) const noexcept {
    // 해석 실패(한도 초과)는 ResolveDisplayText가 Error를 남기고 원문 패턴을 담았다 — 요소 하나
    // 때문에 접근성 트리 전체가 끊기지 않게 질의는 성공으로 둔다(Docs/Design/Localization 9.2b절).
    // 할당 실패만 돌려준다.
    auto resolved = ResolveDisplayText(text, output);
    if (!resolved && resolved.Error() == ErrorCode::OutOfMemory) {
        return resolved;
    }

    return Result<void>::Success();
}

Result<void> Element::GetAccessibleText(String& output, bool summary) const noexcept {
    auto behavior = semantics_ ? (summary ? semantics_->summaryBehavior : semantics_->behavior)
                               : AccessibleBehavior::Auto;
    if (!IsAccessible() || behavior == AccessibleBehavior::Excluded) {
        output.Clear();
        return Result<void>::Success();
    }

    if (behavior == AccessibleBehavior::ToolTip || behavior == AccessibleBehavior::Custom) {
        const Text& held = behavior == AccessibleBehavior::ToolTip
                               ? semantics_->tipText
                               : (summary ? semantics_->summary : semantics_->name);
        if (!held.IsValid()) {
            output.Clear();
            return Result<void>::Success();
        }

        return ResolveAccessibleText(held, output);
    }

    if (behavior == AccessibleBehavior::Auto) {
        // 기본 텍스트가 있으면 그 창의 언어로 푼다. 비었으면 자식 글자를 잇는다.
        const Text shown = DefaultAccessibleText();
        if (shown.IsValid()) {
            auto resolved = ResolveAccessibleText(shown, output);
            if (!resolved || !output.IsEmpty()) {
                return resolved;
            }
        }
    }

    String combined(output.GetAllocator());
    if (AllowsAccessibleChildren()) {
        for (const auto& child : ActiveChildren()) {
            String part(output.GetAllocator());
            auto got = child->GetAccessibleText(part, true);
            if (!got) {
                return got;
            }

            if (part.IsEmpty()) {
                continue;
            }

            if (!combined.IsEmpty()) {
                auto space = combined.TryAppend(" ");
                if (!space) {
                    return space;
                }
            }

            auto added = combined.TryAppend(part.View());
            if (!added) {
                return added;
            }
        }
    }

    output = Move(combined);
    return Result<void>::Success();
}

Result<void> Element::SetToolTipFactory(ToolTipFactory&& factory, const Text& description,
                                        bool interactive) noexcept {
    if (!semantics_ && !factory && !description.IsValid()) {
        return Result<void>::Success();
    }

    auto ready = EnsureSemantics();
    if (!ready) {
        return ready;
    }

    SharedPtr<ToolTipFactory> retained;
    if (factory) {
        auto made = SharedPtr<ToolTipFactory>::TryMake(children_.GetAllocator(), Move(factory));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        retained = Move(made.Value());
    }

    semantics_->tipText = description.Clone();
    semantics_->interactive = interactive;
    semantics_->tip = Move(retained);
    ++semantics_->tipRevision;
    return Result<void>::Success();
}

Result<void> Element::SetOwnToolTipFactory(ToolTipFactory&& factory) noexcept {
    if (!semantics_ && !factory) {
        return Result<void>::Success();
    }

    if (auto ready = EnsureSemantics(); !ready) {
        return ready;
    }

    SharedPtr<ToolTipFactory> retained;
    if (factory) {
        auto made = SharedPtr<ToolTipFactory>::TryMake(children_.GetAllocator(), Move(factory));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        retained = Move(made.Value());
    }

    semantics_->ownTip = Move(retained);
    if (!semantics_->tip) {
        ++semantics_->tipRevision;
    }

    return Result<void>::Success();
}

bool Element::HasToolTip() const noexcept {
    return semantics_ && semantics_->ShownTip() && semantics_->ShownTip()->IsBound();
}

bool Element::IsToolTipInteractive() const noexcept {
    return semantics_ && semantics_->interactive;
}

uint64 Element::ToolTipRevision() const noexcept {
    return semantics_ ? semantics_->tipRevision : 0;
}

Result<SharedPtr<Element>> Element::MakeToolTip() noexcept {
    const SharedPtr<ToolTipFactory> factory =
        semantics_ ? semantics_->ShownTip() : SharedPtr<ToolTipFactory>{};
    return factory && factory->IsBound() ? factory->Execute()
                                         : Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
}
} // namespace rocks::ui
