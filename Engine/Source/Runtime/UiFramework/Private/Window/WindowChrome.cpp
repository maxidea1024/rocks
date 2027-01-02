#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Window/WindowChrome.h>

namespace rocks::ui {

WindowChrome::WindowChrome(Allocator& allocator, const WindowStyle& style) noexcept
    : Overlay(allocator), style_(style) {
}

Result<void> WindowChrome::Construct(Args&& args) noexcept {
    if (!args.titleBar || !args.content) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    titleBar_ = Move(args.titleBar);
    content_ = Move(args.content);
    auto added = TryAddChild(titleBar_);
    if (!added) {
        return added;
    }

    added = TryAddChild(content_);
    // 큰 앱 아이콘은 내용의 첫 줄(탭 줄) 위에 그린다(UE 창 overlay의 제목 막대 층).
    largeIcon_ = titleBar_->LargeAppIcon();
    return added && largeIcon_ ? TryAddChild(largeIcon_) : Move(added);
}

void WindowChrome::SetMaximized(bool maximized) noexcept {
    if (maximized_ != maximized) {
        maximized_ = maximized;
        InvalidateLayout();
        InvalidatePaint();
    }

    if (titleBar_) {
        titleBar_->SetMaximized(maximized);
    }
}

void WindowChrome::SetFullscreen(bool fullscreen) noexcept {
    if (fullscreen_ != fullscreen) {
        fullscreen_ = fullscreen;
        InvalidateLayout();
        InvalidatePaint();
    }

    if (titleBar_) {
        titleBar_->SetFullscreen(fullscreen);
    }
}

void WindowChrome::SetActive(bool active) noexcept {
    if (titleBar_) {
        titleBar_->SetActive(active);
    }
}

bool WindowChrome::IsMaximized() const noexcept {
    return maximized_;
}

const SharedPtr<WindowTitleBar>& WindowChrome::TitleBar() const noexcept {
    return titleBar_;
}

const SharedPtr<Element>& WindowChrome::Content() const noexcept {
    return content_;
}

Vec4 WindowChrome::Inset() const noexcept {
    return maximized_ || fullscreen_ ? Vec4{} : style_.borderPadding;
}

Vec2 WindowChrome::ComputeDesiredSize(float) const noexcept {
    const Vec4 inset = Inset();
    const Vec2 bar = titleBar_ ? titleBar_->GetDesiredSize() : Vec2{};
    const Vec2 body = content_ ? content_->GetDesiredSize() : Vec2{};
    return {math::Max(bar.x, body.x) + inset.x + inset.z, bar.y + body.y + inset.y + inset.w};
}

Result<void> WindowChrome::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    // 숨은 anchor의 팝업을 먼저 정리한다(Overlay::Arrange와 같다 — 22.6절). 창 루트라 탭 전환이
    // 여기까지 올라온다(2026-11-28 사용자 보고: 오류 팝업이 다른 탭에서도 남음).
    SyncPopupVisibility();
    const Vec4 inset = Inset();
    const float width = math::Max(0.0f, geometry.size.x - inset.x - inset.z);
    const float height = math::Max(0.0f, geometry.size.y - inset.y - inset.w);
    const float barHeight = titleBar_ ? math::Min(height, titleBar_->GetDesiredSize().y) : 0.0f;
    if (titleBar_) {
        auto placed = titleBar_->ArrangeIfNeeded(
            GetGeometry().MakeChild({width, barHeight}, {1, 0, 0, 1, inset.x, inset.y}, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    if (content_) {
        // 내용은 제목 막대 아래를 채운다. 둘레 여백은 내용의 몫이다(UE SWindow도 두지 않는다).
        const Vec2 body{width, height - barHeight};
        auto placed = content_->ArrangeIfNeeded(
            GetGeometry().MakeChild(body, {1, 0, 0, 1, inset.x, inset.y + barHeight}, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    if (largeIcon_) {
        auto placed = largeIcon_->ArrangeIfNeeded(GetGeometry().MakeChild(
            largeIcon_->GetDesiredSize(), {1, 0, 0, 1, inset.x, inset.y}, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    // 나머지 자식은 팝업 층이다 — 창 전체를 덮는다(층이 메뉴를 anchor 옆에 놓는다).
    for (usize i = 0; i < ChildCount(); ++i) {
        Element* child = ChildAt(i);
        if (child == titleBar_.Get() || child == content_.Get() || child == largeIcon_.Get() ||
            child->GetVisibility() == Visibility::Collapsed) {
            continue;
        }

        // 팝업이 모니터 작업 영역을 넘지 않게 한다(UW7d — Overlay::Arrange와 같다, 19.5절).
        if (IsHostedPopupLayer(*child)) {
            child->SetPopupArea(PopupLayerArea(*child));
        }

        auto placed = child->ArrangeIfNeeded(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> WindowChrome::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 바탕 → 틀 → 2 안쪽 외곽선 순이다(최대화 중에는 바탕만).
    const auto draw = [&](const StyleBrush& brush, const Geometry& at) noexcept {
        if (brush.mode == BrushMode::None) {
            return Result<void>::Success();
        }

        return list.TryAddBrush(at, brush.Resolve(list.Theme(), list.ColorContext()),
                                LinearColor{1, 1, 1, 1}, layer);
    };
    const Geometry& whole = GetGeometry();
    auto painted = draw(style_.background, whole);
    if (!painted || maximized_ || fullscreen_) {
        return painted;
    }

    painted = draw(style_.border, whole);
    if (!painted) {
        return painted;
    }

    const float inset = style_.outlineInset;
    const Vec2 inner{math::Max(0.0f, whole.size.x - 2 * inset),
                     math::Max(0.0f, whole.size.y - 2 * inset)};
    return draw(style_.outline, whole.MakeChild(inner, {1, 0, 0, 1, inset, inset}, {}, {}));
}

} // namespace rocks::ui
