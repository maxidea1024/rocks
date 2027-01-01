#include <UiCore/TimeUnits.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

namespace {

// 커서 기준 위치(커서 그림을 피하는 오른쪽 아래 (12, 16) — UE SlateApplication.cpp 619행
// ToolTipOffsetFromMouse(12, 8)은 5.8에서 쓰이지 않아 이전 Rocks 값을 유지한다)와 키보드·대화형
// 툴팁과 소유자 사이 간격 2는 테마 키("ToolTip.CursorOffsetX/Y"·"ToolTip.OwnerGap" — Docs/Design/
// UiToolkit 42.7절)다. 층이 배치할 때 읽는다.
// 대화형 툴팁에서 포인터가 나간 뒤 닫기까지의 유예(초)다.
constexpr double InteractiveToolTipLeaveDelay = 0.15;

// 호스트 Overlay의 전체 크기를 받되 내용만 커서 또는 소유 요소 옆에 배치한다.
class ToolTipLayer final : public Element {
    ROCKS_UI_ELEMENT(ToolTipLayer, Element)

public:
    ToolTipLayer(Allocator& allocator, Vec2 point, const SharedPtr<Element>& owner,
                 bool interactive, bool belowOwner) noexcept
        : Element(allocator), point_(point), owner_(owner), interactive_(interactive),
          belowOwner_(belowOwner) {
        SetVisibility(interactive ? Visibility::SelfHitTestInvisible
                                  : Visibility::HitTestInvisible);
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {};
    }

    Result<void> Arrange(const Geometry& area) noexcept override {
        SetGeometry(area);
        auto* child = ChildAt(0);
        if (!child) {
            return Result<void>::Success();
        }

        AffineTransform2D inverse;
        if (!area.render.TryInverse(inverse)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 배치 경계는 호스트가 알린 팝업 허용 영역(UW7d)이고, 없으면 층 전체다. 그보다 넓으면 그
        // 폭에서 줄을 다시 나눈 높이를 같은 프레임에 쓴다.
        const Vec2 areaMin = popupArea_ ? popupArea_->min : Vec2{};
        const Vec2 areaMax = popupArea_ ? popupArea_->max : area.size;
        const Vec2 areaSize{math::Max(0.0f, areaMax.x - areaMin.x),
                            math::Max(0.0f, areaMax.y - areaMin.y)};
        Vec2 desired = child->GetDesiredSize();
        if (desired.x > areaSize.x) {
            desired = child->MeasureForWidth(areaSize.x);
        }

        const Vec2 size{math::Min(areaSize.x, desired.x), math::Min(areaSize.y, desired.y)};
        Vec2 local;
        const auto owner = owner_.Lock();
        if ((interactive_ || belowOwner_) && owner) {
            // 소유자 아래 왼쪽, 아래가 모자라면 소유자 위로 뒤집는다(소유자를 덮지 않는다).
            auto bounds = Geometry::Root(owner->GetGeometry().size,
                                         inverse.Compose(owner->GetGeometry().render))
                              .WindowBounds();
            if (!bounds) {
                return Result<void>::Failure(bounds.Error());
            }

            const float gap = belowOwner_ ? FindMetric(ToolTipOwnerGapMetric) : 0.0f;
            local = {bounds.Value().min.x, bounds.Value().max.y + gap};
            if (local.y + size.y > areaMax.y) {
                local.y = bounds.Value().min.y - gap - size.y;
            }
        } else {
            // 커서 오른쪽 아래, 아래가 모자라면 커서 위로 뒤집는다(UE
            // CalculateTooltipWindowPosition처럼 커서를 덮지 않는다).
            const Vec2 cursor = inverse.Apply(point_);
            local = cursor + Vec2{FindMetric(ToolTipCursorOffsetXMetric),
                                  FindMetric(ToolTipCursorOffsetYMetric)};
            if (local.y + size.y > areaMax.y) {
                local.y = cursor.y - size.y;
            }
        }

        const float x = math::Clamp(local.x, areaMin.x, math::Max(areaMin.x, areaMax.x - size.x));
        const float y = math::Clamp(local.y, areaMin.y, math::Max(areaMin.y, areaMax.y - size.y));
        return child->ArrangeIfNeeded(area.MakeChild(size, {1, 0, 0, 1, x, y}, {}, {}));
    }

    // 커서를 따라 옮긴다(Docs/Design/UiToolkit 20.17절).
    void MoveTo(Vec2 point) noexcept {
        if (point_ != point) {
            point_ = point;
            InvalidateArrangement();
        }
    }

    // 커서에 붙는 툴팁은 커서가 놓인 모니터 안에 놓는다(UE CalculateTooltipWindowPosition). 소유자
    // 아래 툴팁(키보드·상호작용)은 소유자의 왼쪽 위를 쓴다(호스트 기본).
    void SetPopupArea(const Optional<Box2<float>>& area) noexcept override {
        const bool same = area.HasValue() == popupArea_.HasValue() &&
                          (!area || (area->min == popupArea_->min && area->max == popupArea_->max));
        if (!same) {
            popupArea_ = area;
            InvalidateArrangement();
        }
    }

    Optional<Vec2> PopupWorkAreaPoint() const noexcept override {
        if (interactive_ || belowOwner_) {
            return {};
        }

        return point_;
    }

private:
    Vec2 point_;
    Optional<Box2<float>> popupArea_;
    WeakPtr<Element> owner_;
    bool interactive_;
    // 키보드 초점 툴팁은 커서가 아니라 소유자 아래 왼쪽에 놓는다.
    bool belowOwner_;
};

bool IsOpenMenuAnchor(const Element& element) noexcept {
    const auto* anchor = ElementCast<MenuAnchor>(&element);
    return anchor && anchor->IsOpen();
}

// 메뉴가 열린 MenuAnchor와 그 안의 요소는 툴팁의 소유자가 되지 않는다. 열린 메뉴를 가리기
// 때문이다(Docs/Design/UiToolkit 20.16절).
bool OffersToolTip(const Element& element) noexcept {
    if (!element.HasToolTip()) {
        return false;
    }

    for (const Element* node = &element; node; node = node->Parent()) {
        if (IsOpenMenuAnchor(*node)) {
            return false;
        }
    }

    return true;
}

// leaf에서 root까지 가며 처음 툴팁을 가진 요소다. 그 길에 메뉴가 열린 MenuAnchor가 있으면 부모의
// 툴팁도 메뉴를 가리므로 아무도 아니다.
Element* FindToolTipSource(Element* leaf, const Element* root) noexcept {
    Element* found = nullptr;
    for (Element* node = leaf; node; node = node->Parent()) {
        if (IsOpenMenuAnchor(*node)) {
            return nullptr;
        }

        if (!found && node->HasToolTip()) {
            found = node;
        }

        if (node == root) {
            break;
        }
    }

    return found;
}
} // namespace

double Application::ToolTipTime() const noexcept {
    // 프레임 시각이다(20.3절 — UE도 툴팁 지연을 프레임 시각으로 잰다).
    return frameTime_.current;
}

usize Application::FindToolTip(uint32 user) const noexcept {
    for (usize i = 0; i < toolTips_.Size(); ++i) {
        if (toolTips_[i].user == user) {
            return i;
        }
    }

    return toolTips_.Size();
}

Result<void> Application::SetToolTipTiming(double delay, double fade) noexcept {
    if (!math::IsFinite(delay) || !math::IsFinite(fade) || delay < 0 || fade < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    toolTipDelay_ = delay;
    toolTipFade_ = fade;
    return Result<void>::Success();
}

double Application::ToolTipDelay() const noexcept {
    return toolTipDelay_;
}

double Application::ToolTipFade() const noexcept {
    return toolTipFade_;
}

bool Application::IsToolTipOpen(uint32 user) const noexcept {
    auto i = FindToolTip(user);
    return i < toolTips_.Size() && toolTips_[i].layer && toolTips_[i].layer->Parent();
}

void Application::CloseToolTip(uint32 user) noexcept {
    auto i = FindToolTip(user);
    if (i == toolTips_.Size()) {
        return;
    }

    auto layer = Move(toolTips_[i].layer);
    (void)toolTips_.TryRemoveAt(i);
    if (layer) {
        if (auto* parent = layer->Parent()) {
            (void)parent->RemoveChild(*layer);
        }

        if (auto* content = layer->ChildAt(0)) {
            (void)layer->RemoveChild(*content);
        }
    }

    ReleaseIdleRootHost();
}

Element* Application::GetContentRoot() const noexcept {
    // 감싼 호스트의 첫 자식이 원래 루트다(WrapRootForPopup이 팝업 층보다 먼저 붙인다).
    if (auto host = toolTipHost_.Lock(); host && host == root_ && host->ChildCount() > 0) {
        return host->ChildAt(0);
    }

    return root_.Get();
}

void Application::ReleaseIdleRootHost() noexcept {
    // 툴팁·끌기 장식이 모두 떨어져 원래 루트만 남았으면 감싸기를 푼다.
    if (auto host = toolTipHost_.Lock(); host && host == root_ && host->ChildCount() == 1) {
        auto original = host->ChildRefAt(0);
        (void)host->RemoveChild(*original);
        root_ = Move(original);
        toolTipHost_.Reset();
        cache_.Reset();
        hitGrid_.Reset();
    }
}

void Application::ObserveToolTip(const PointerEvent& event, Element* hit,
                                 const SharedPtr<Element>& scope) noexcept {
    const auto user = event.userId;
    auto i = FindToolTip(user);
    if (event.type != PointerEventType::Move) {
        bool interacting =
            i < toolTips_.Size() && hit && toolTips_[i].layer && hit->IsWithin(*toolTips_[i].layer);
        if (!interacting || event.type == PointerEventType::Cancel) {
            CloseToolTip(user);
        }

        return;
    }

    if (i < toolTips_.Size() && hit && toolTips_[i].layer && hit->IsWithin(*toolTips_[i].layer)) {
        toolTips_[i].leaveDue = 0;
        return;
    }

    // 자리에 연 툴팁(ShowToolTipAt)은 그 자리를 떠날 때 닫는다. 같은 자리의 합성 이동(배치가 바뀐
    // 뒤 hover 다시 구함)으로는 닫지 않는다.
    if (i < toolTips_.Size() && toolTips_[i].placed) {
        if (event.position == toolTips_[i].point) {
            return;
        }

        CloseToolTip(user);
        i = FindToolTip(user);
    }

    Element* const owner = FindToolTipSource(hit, scope.Get());

    if (i < toolTips_.Size()) {
        auto& state = toolTips_[i];
        // 키보드 툴팁은 다른 툴팁 소유자에 올라갈 때만 hover 툴팁으로 바뀐다(포인터 흔들림으로 닫지
        // 않는다).
        if (state.keyboard && (!owner || state.owner.Lock().Get() == owner)) {
            return;
        }

        if (owner && state.owner.Lock().Get() == owner &&
            state.revision == owner->ToolTipRevision()) {
            state.point = event.position;
            state.leaveDue = 0;
            // 상호작용하는 툴팁은 포인터가 들어갈 수 있게 제자리에 둔다.
            auto* layer = ElementCast<ToolTipLayer>(state.layer.Get());
            if (layer != nullptr && !owner->IsToolTipInteractive()) {
                layer->MoveTo(event.position);
            }

            return;
        }

        auto previous = state.owner.Lock();
        if (!owner && state.layer && previous && previous->IsToolTipInteractive()) {
            if (state.leaveDue == 0) {
                state.leaveDue = ToolTipTime() + InteractiveToolTipLeaveDelay;
            }

            return;
        }

        CloseToolTip(user);
    }

    if (owner) {
        auto ref = owner == scope.Get() ? scope
                                        : (owner->Parent() ? owner->Parent()->FindChild(owner)
                                                           : SharedPtr<Element>{});
        if (ref) {
            (void)toolTips_.TryPushBack({user,
                                         WeakPtr<Element>(ref),
                                         {},
                                         event.position,
                                         ToolTipTime() + toolTipDelay_,
                                         0,
                                         0,
                                         owner->ToolTipRevision(),
                                         false,
                                         false,
                                         false});
        }
    }
}

SharedPtr<Element> Application::FindToolTipOwner(const SharedPtr<Element>& focus) const noexcept {
    // hover 경로처럼 초점 잎에서 루트 방향으로 처음 툴팁을 가진 요소다(편집 칸을 담은 상자의 툴팁).
    if (!focus || !root_) {
        return {};
    }

    Element* const node = FindToolTipSource(focus.Get(), root_.Get());
    if (!node || node == focus.Get()) {
        return node ? focus : SharedPtr<Element>{};
    }

    return node == root_.Get()
               ? root_
               : (node->Parent() ? node->Parent()->FindChild(node) : SharedPtr<Element>{});
}

bool Application::ShowFocusToolTip(uint32 user) noexcept {
    auto target = GetFocus(user);
    auto owner =
        target && IsFocusablePath(target.Get()) ? FindToolTipOwner(target) : SharedPtr<Element>{};
    if (!owner) {
        return false;
    }

    CloseToolTip(user);
    auto added = toolTips_.TryPushBack({user,
                                        WeakPtr<Element>(owner),
                                        {},
                                        Vec2{},
                                        ToolTipTime(),
                                        0,
                                        0,
                                        owner->ToolTipRevision(),
                                        false,
                                        true,
                                        false});
    return static_cast<bool>(added);
}

void Application::ObserveFocusToolTip(uint32 user, const SharedPtr<Element>& target,
                                      FocusCause cause) noexcept {
    // 초점이 키보드 툴팁 소유자 밖으로 나가면 닫는다.
    const usize i = FindToolTip(user);
    if (i < toolTips_.Size() && toolTips_[i].keyboard) {
        auto owner = toolTips_[i].owner.Lock();
        if (!owner || !target || !target->IsWithin(*owner)) {
            CloseToolTip(user);
        }
    }

    // UE는 툴팁을 마우스 hover로만 연다. Rocks는 키보드·게임패드로 옮긴 초점에도 같은 지연 뒤에
    // 연다(9.1절 UW4t — 키보드 사용자도 설명을 볼 수 있게). 소유자는 hover처럼 조상까지 찾는다.
    auto owner =
        target && cause == FocusCause::Navigation ? FindToolTipOwner(target) : SharedPtr<Element>{};
    if (!owner) {
        return;
    }

    const usize open = FindToolTip(user);
    if (open < toolTips_.Size() && toolTips_[open].keyboard &&
        toolTips_[open].owner.Lock() == owner) {
        return;
    }

    CloseToolTip(user);
    (void)toolTips_.TryPushBack({user,
                                 WeakPtr<Element>(owner),
                                 {},
                                 Vec2{},
                                 ToolTipTime() + toolTipDelay_,
                                 0,
                                 0,
                                 owner->ToolTipRevision(),
                                 false,
                                 true,
                                 false});
}

Result<void> Application::ShowToolTipAt(uint32 user, const SharedPtr<Element>& content,
                                        Vec2 position) noexcept {
    if (!content || content->Parent() || !math::IsFinite(position.x) ||
        !math::IsFinite(position.y)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    EnsureFrame();
    CloseToolTip(user);
    // 닫기가 임시 루트를 풀었을 수 있으므로 닫은 뒤의 루트에 붙인다.
    if (!root_) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const SharedPtr<Element> anchor = root_;
    auto layer =
        SharedPtr<ToolTipLayer>::TryMake(allocator_, allocator_, position, anchor, false, false);
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    auto added = layer.Value()->TryAddChild(content);
    if (!added) {
        return added;
    }

    const double now = ToolTipTime();
    auto pushed = toolTips_.TryPushBack({user,
                                         WeakPtr<Element>(anchor),
                                         {},
                                         position,
                                         now,
                                         now,
                                         0,
                                         anchor->ToolTipRevision(),
                                         true,
                                         false,
                                         true});
    if (!pushed) {
        (void)layer.Value()->RemoveChild(*content);
        return pushed;
    }

    // 툴팁은 메뉴로 세지 않는다(44.6절).
    auto attached = AttachToolTip({.layer = layer.Value(),
                                   .anchor = anchor,
                                   .close = [](Element&) noexcept {},
                                   .countsAsMenu = false});
    if (!attached) {
        (void)layer.Value()->RemoveChild(*content);
        CloseToolTip(user);
        return attached;
    }

    toolTips_[FindToolTip(user)].layer = Move(layer.Value());
    return Result<void>::Success();
}

Result<void> Application::AttachToolTip(const PopupRequest& popup) noexcept {
    auto added = popup.anchor->AttachPopupLayer(popup);
    if (added || added.Error() != ErrorCode::NotFound || !root_ || root_->Parent()) {
        return added;
    }

    return WrapRootForPopup(popup);
}

Result<void> Application::WrapRootForPopup(const PopupRequest& popup) noexcept {
    if (!root_ || root_->Parent()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 캔버스나 단일 컨트롤 자체가 창의 루트여도 팝업은 측정과 클리핑을 벗어나야 한다.
    // 첫 팝업에서만 투명 호스트를 만들고 기존 루트와 그 자식의 주소는 그대로 둔다.
    auto host = SharedPtr<Overlay>::TryMake(allocator_, allocator_);
    if (!host) {
        return Result<void>::Failure(host.Error());
    }

    host.Value()->SetVisibility(Visibility::SelfHitTestInvisible);
    auto attached = host.Value()->TryAddChild(root_);
    if (!attached) {
        return attached;
    }

    auto added = host.Value()->AttachPopupLayer(popup);
    if (!added) {
        (void)host.Value()->RemoveChild(*root_);
        return added;
    }

    root_ = host.Value();
    toolTipHost_ = WeakPtr<Element>(root_);
    ApplyHostServices();
    cache_.Reset();
    hitGrid_.Reset();
    return Result<void>::Success();
}

double Application::SecondsUntilNextToolTip() const noexcept {
    double wait = NoTimerDeadline;
    // 대기 시간은 지금 시계로 잰다(프레임 시각 뒤로 흐른 시간을 뺀다 — 20.3절).
    const double now = WaitClock();
    for (const ToolTipState& state : toolTips_) {
        if (!state.attempted) {
            wait = math::Min(wait, math::Max(0.0, state.due - now));
        }

        if (state.layer && toolTipFade_ > 0 && now - state.opened < toolTipFade_) {
            return 0;
        }

        if (state.leaveDue != 0) {
            wait = math::Min(wait, math::Max(0.0, state.leaveDue - now));
        }
    }

    return wait;
}

void Application::AdvanceToolTips() noexcept {
    const double now = ToolTipTime();
    for (usize i = 0; i < toolTips_.Size();) {
        const uint32 user = toolTips_[i].user;
        auto owner = toolTips_[i].owner.Lock();
        const bool ownerChanged =
            !toolTips_[i].placed &&
            (!owner || !OffersToolTip(*owner) || owner->ToolTipRevision() != toolTips_[i].revision);
        if (!root_ || !owner || !owner->IsInputPathActive(*root_, true, false) || ownerChanged ||
            (toolTips_[i].leaveDue != 0 && now >= toolTips_[i].leaveDue)) {
            CloseToolTip(user);
            continue;
        }

        if (!toolTips_[i].attempted && now >= toolTips_[i].due) {
            toolTips_[i].attempted = true;
            const Vec2 point = toolTips_[i].point;
            auto tip = owner->MakeToolTip();
            // 사용자 팩토리가 입력을 초기화하거나 화면을 교체했을 수 있다.
            auto current = FindToolTip(user);
            if (current == toolTips_.Size() || current != i || toolTips_[i].owner.Lock() != owner) {
                continue;
            }

            if (owner->ToolTipRevision() != toolTips_[i].revision || !root_ ||
                !owner->IsInputPathActive(*root_, true, false)) {
                CloseToolTip(user);
                continue;
            }

            if (tip && tip.Value() && !tip.Value()->Parent() && !owner->IsWithin(*tip.Value())) {
                auto layer = SharedPtr<ToolTipLayer>::TryMake(allocator_, allocator_, point, owner,
                                                              owner->IsToolTipInteractive(),
                                                              toolTips_[i].keyboard);
                if (layer && layer.Value()->TryAddChild(tip.Value())) {
                    // 툴팁은 메뉴로 세지 않는다(UE MenuStack에 들지 않는다 — 44.6절).
                    auto attached = AttachToolTip({.layer = layer.Value(),
                                                   .anchor = owner,
                                                   .close = [](Element&) noexcept {},
                                                   .countsAsMenu = false});
                    if (attached) {
                        toolTips_[i].layer = Move(layer.Value());
                        toolTips_[i].opened = now;
                    }
                }
            }
        }

        if (toolTips_[i].layer) {
            const float alpha = toolTipFade_ == 0
                                    ? 1.f
                                    : static_cast<float>(math::Clamp(
                                          (now - toolTips_[i].opened) / toolTipFade_, 0.0, 1.0));
            (void)toolTips_[i].layer->SetRenderOpacity(alpha);
        }

        ++i;
    }
}
} // namespace rocks::ui
