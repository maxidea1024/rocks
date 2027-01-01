#include "GraphCommentRules.h"
#include "GraphNodePaintTools.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphNodeElement.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/WholePixels.h>

// 테두리 노드와 연결 노드의 그림이다(Docs/Design/NodeGraph 11.4.23절 GD-V168·GD-V169). 제목·띠·오류
// 글자는 자식 레이블이다.
namespace rocks::editor {

namespace {

// 온 바퀴의 호를 나누는 수다.
constexpr usize LinkProgressSteps = 32;

} // namespace

void GraphNodeElement::SetActivity(float level, const Optional<float>& progress) noexcept {
    if (level == activityLevel_ && progress == activityProgress_) {
        return;
    }

    activityLevel_ = level;
    activityProgress_ = progress;
    // 상자와 재경유 점의 그림에는 쓰지 않는다.
    if (content_.form != GraphNodeForm::Box) {
        InvalidatePaint();
    }
}

void GraphNodeElement::SetLinkDirection(Vec2 direction) noexcept {
    if (direction == linkDirection_) {
        return;
    }

    linkDirection_ = direction;
    InvalidatePaint();
}

void GraphNodeElement::SetLinkLit(bool lit) noexcept {
    if (lit == linkLit_) {
        return;
    }

    linkLit_ = lit;
    InvalidatePaint();
}

float GraphNodeElement::FormAlpha() const noexcept {
    return content_.disabled || content_.presentation.translucent ? style_.disabledBodyAlpha : 1.0f;
}

float GraphNodeElement::BodyCornerRadius() const noexcept {
    return content_.form == GraphNodeForm::Border
               ? math::Max(layout_.cornerRadius - style_.borderNodeWidth,
                           style_.borderNodeInnerRadius)
               : style_.bodyCornerRadius;
}

bool GraphNodeElement::BorderLit() const noexcept {
    const auto own = [this](const Optional<GraphPinRef>& cue) noexcept {
        return cue && cue->node == content_.node;
    };
    return content_.form == GraphNodeForm::Border && (own(hoveredPinCue_) || own(markedPinCue_));
}

Result<void> GraphNodeElement::PaintNodeIcon(ui::PaintList& list, int32 layer,
                                             const ui::Geometry& geometry,
                                             const ui::VectorImageKey& icon,
                                             LinearColor color) const noexcept {
    if (icon.IsNull()) {
        return Result<void>::Success();
    }

    ui::StyleBrush brush = ui::StyleBrush::SvgForeground(icon, geometry.size);
    brush.fill = ui::ColorRef::Specified(color);
    return list.TryAddBrush(geometry, brush.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> GraphNodeElement::PaintBorderNode(ui::PaintList& list, int32 layer,
                                               const ui::Geometry& geometry) const noexcept {
    const float alpha = FormAlpha();
    const float radius = BodyCornerRadius();
    const ui::Geometry whole = BoxGeometry(geometry, Box2<float>({0, 0}, layout_.size));
    const ui::Geometry inside = BoxGeometry(geometry, layout_.inside);
    const LinearColor border =
        BorderLit()
            ? style_.borderNodeHoverColor
            : LinearColor::Lerp(style_.borderNodeColor, style_.activityColor, activityLevel_);
    const LinearColor fill =
        LinearColor::Lerp(style_.titleBackgroundColor, style_.activityBodyColor, activityLevel_);
    if (auto painted = list.TryAddBrush(whole, FillBrush(AllCorners(layout_.cornerRadius)),
                                        WithAlpha(border, alpha), layer);
        !painted) {
        return painted;
    }

    const ui::Brush body = FillBrush(AllCorners(radius));
    if (auto painted = list.TryAddBrush(inside, body, WithAlpha(fill, alpha), layer); !painted) {
        return painted;
    }

    if (layout_.hasBanner) {
        const float corner = math::Max(radius - style_.bannerHorizontalPadding, 0.0f);
        const Vec4 corners = layout_.hasError ? Vec4{} : Vec4{0.0f, 0.0f, corner, corner};
        if (auto painted = list.TryAddBrush(BoxGeometry(geometry, layout_.banner),
                                            FillBrush(corners), style_.disabledBannerColor, layer);
            !painted) {
            return painted;
        }
    }

    if (auto painted = PaintIssueRow(list, layer, geometry); !painted) {
        return painted;
    }

    // 안팎의 외곽선이다.
    if (style_.bodyBorderWidth > 0.0f) {
        const LinearColor line = WithAlpha(style_.bodyBorderColor, alpha);
        if (auto painted = list.TryAddBrush(
                inside, OutlineBrush(radius, line, style_.bodyBorderWidth), {1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }

        if (auto painted = list.TryAddBrush(
                whole, OutlineBrush(layout_.cornerRadius, line, style_.bodyBorderWidth),
                {1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }
    }

    // 상자의 제목 띠처럼 본문의 위 가장자리에 종류의 색을 둔다. 외곽선보다 나중에 그려야 축소한
    // 화면에서 가려지지 않는다.
    if (style_.titleStripeHeight > 0.0f) {
        const float height =
            math::Min(ui::WholePixels(geometry, style_.titleStripeHeight), layout_.title.Size().y);
        const Box2<float> band({0.0f, 0.0f}, {layout_.inside.Size().x, height});
        if (auto painted = list.TryAddBrushRegion(
                inside, body,
                alpha < 1.0f ? WithAlpha(content_.titleColor, style_.disabledTitleTextAlpha)
                             : content_.titleColor,
                layer, band);
            !painted) {
            return painted;
        }
    }

    // 제목 글자처럼 Lowest에서는 그리지 않는다.
    if (!layout_.hasIcon || detail_ == GraphDetail::Lowest) {
        return Result<void>::Success();
    }

    return PaintNodeIcon(list, layer, BoxGeometry(geometry, layout_.icon),
                         content_.presentation.icon, TitleTextColor());
}

Result<void> GraphNodeElement::PaintLinkBadge(ui::PaintList& list, int32 layer,
                                              const ui::Geometry& geometry, LinearColor fill,
                                              LinearColor color) const noexcept {
    if (content_.presentation.badge.IsNull()) {
        return Result<void>::Success();
    }

    // 돌아간 화살표와 겹치지 않게 원 밖으로 조금 나가고, 노드와 같은 바탕을 깐다.
    const float alpha = FormAlpha();
    const float size = style_.linkBadgeSize;
    const Vec2 corner = layout_.size + Vec2{style_.linkBadgeOverhang, style_.linkBadgeOverhang};
    const Box2<float> box(corner - Vec2{size, size}, corner);
    const Box2<float> back = box.ExpandedBy({style_.linkBadgePadding, style_.linkBadgePadding});
    const float radius = back.Size().x * 0.5f;
    if (auto painted = list.TryAddBrush(BoxGeometry(geometry, back), FillBrush(AllCorners(radius)),
                                        WithAlpha(fill, alpha), layer);
        !painted) {
        return painted;
    }

    if (style_.bodyBorderWidth > 0.0f) {
        const ui::Brush outline =
            OutlineBrush(radius, WithAlpha(style_.bodyBorderColor, alpha), style_.bodyBorderWidth);
        if (auto painted =
                list.TryAddBrush(BoxGeometry(geometry, back), outline, {1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }
    }

    return PaintNodeIcon(list, layer, BoxGeometry(geometry, box), content_.presentation.badge,
                         color);
}

Result<void> GraphNodeElement::PaintLinkProgress(ui::PaintList& list, int32 layer,
                                                 const ui::Geometry& geometry) const noexcept {
    if (!activityProgress_ || *activityProgress_ <= 0.0f) {
        return Result<void>::Success();
    }

    const float progress = math::Min(*activityProgress_, 1.0f);
    const usize steps = math::Clamp(
        static_cast<usize>(math::Ceil(progress * static_cast<float>(LinkProgressSteps))), usize{1},
        LinkProgressSteps);
    const Vec2 center = layout_.size * 0.5f;
    const float radius =
        layout_.cornerRadius + style_.linkProgressGap + style_.linkProgressWidth * 0.5f;
    Vec2 points[LinkProgressSteps + 1];
    for (usize step = 0; step <= steps; ++step) {
        const float turn = progress * static_cast<float>(step) / static_cast<float>(steps);
        const float angle = turn * math::TwoPi<float>;
        points[step] = center + Vec2{math::Sin(angle), -math::Cos(angle)} * radius;
    }

    ui::LineStyle line;
    line.color = WithAlpha(style_.activityColor, FormAlpha());
    line.thickness = style_.linkProgressWidth;
    line.antialias = true;
    return list.TryAddLines(geometry, Span<const Vec2>(points, steps + 1), line, layer);
}

Result<void> GraphNodeElement::PaintLinkNode(ui::PaintList& list, int32 layer,
                                             const ui::Geometry& geometry) const noexcept {
    const float alpha = FormAlpha();
    const bool showsActivity = !linkLit_ && activityLevel_ > 0.0f;
    const LinearColor fill =
        linkLit_ ? style_.selectionColor
                 : LinearColor::Lerp(style_.linkNodeColor, style_.activityColor, activityLevel_);
    const ui::Geometry whole = BoxGeometry(geometry, Box2<float>({0, 0}, layout_.size));
    if (auto painted = list.TryAddBrush(whole, FillBrush(AllCorners(layout_.cornerRadius)),
                                        WithAlpha(fill, alpha), layer);
        !painted) {
        return painted;
    }

    if (style_.bodyBorderWidth > 0.0f) {
        const ui::Brush outline = OutlineBrush(
            layout_.cornerRadius, WithAlpha(style_.bodyBorderColor, alpha), style_.bodyBorderWidth);
        if (auto painted = list.TryAddBrush(whole, outline, {1, 1, 1, 1}, layer); !painted) {
            return painted;
        }
    }

    if (auto painted = PaintLinkProgress(list, layer, geometry); !painted) {
        return painted;
    }

    // 활동의 색 위에서도 그림이 읽히게 한다.
    const LinearColor color =
        WithAlpha(showsActivity ? GraphCommentTextColor(fill) : style_.titleTextColor, alpha);
    if (layout_.hasIcon) {
        // 그림만 원의 가운데에서 돌린다.
        const ui::Geometry turned = geometry.MakeChild(
            layout_.icon.Size(),
            ui::AffineTransform2D{1, 0, 0, 1, layout_.icon.min.x, layout_.icon.min.y},
            RotationTo(linkDirection_), {0.5f, 0.5f});
        if (auto painted = PaintNodeIcon(list, layer, turned, content_.presentation.icon, color);
            !painted) {
            return painted;
        }
    }

    if (auto painted = PaintLinkBadge(list, layer, geometry, fill, color); !painted) {
        return painted;
    }

    return PaintIssueRow(list, layer, geometry);
}

} // namespace rocks::editor
