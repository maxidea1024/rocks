#include "GraphCommentElement.h"

#include "GraphCommentRules.h"
#include "GraphViewIcons.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 손잡이 그림은 제목 글자색을 이만큼 흐리게 칠한다(제목보다 앞에 나서지 않게).
constexpr float CommentHandleAlpha = 0.5f;

LinearColor CommentTitleColor(const LinearColor& color) noexcept {
    return {color.r * GraphCommentTitleTint, color.g * GraphCommentTitleTint,
            color.b * GraphCommentTitleTint, 1.0f};
}

// 문서 밖 글자를 접는 레이블 하나를 만든다. 오류: 할당·셰이핑 실패.
Result<SharedPtr<ui::TextLabel>> MakeCommentLabel(Allocator& allocator,
                                                  const SharedPtr<ui::TextShaper>& shaper,
                                                  StringView text, const ui::FontStyle& font,
                                                  const LinearColor& color, float wrap) noexcept {
    auto made =
        ui::MakeStyledLabel(allocator, shaper, ui::BlankIfEmpty(Text::FromValue(text)), font);
    if (!made) {
        return Result<SharedPtr<ui::TextLabel>>::Failure(made.Error());
    }

    made.Value()->SetColor(color);
    made.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    if (auto wrapped =
            made.Value()->SetLayoutOptions(math::Max(wrap, 1.0f), text::TextAlignment::Left, false);
        !wrapped) {
        return Result<SharedPtr<ui::TextLabel>>::Failure(wrapped.Error());
    }

    return Result<SharedPtr<ui::TextLabel>>::Success(made.Value());
}

ui::Geometry CommentPart(const ui::Geometry& parent, const Box2<float>& box) noexcept {
    return parent.MakeChild(box.Size(), ui::AffineTransform2D{1, 0, 0, 1, box.min.x, box.min.y}, {},
                            {});
}

ui::Brush CommentFill(Vec4 radii) noexcept {
    return ui::Brush::RoundedBox(LinearColor{1, 1, 1, 1}, radii, LinearColor{0, 0, 0, 0}, 0.0f);
}

} // namespace

GraphCommentElement::GraphCommentElement(Allocator& allocator,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator),
      shaper_(static_cast<SharedPtr<ui::TextShaper>&&>(shaper)), text_(allocator) {
    // 포인터는 캔버스가 받는다.
    SetVisibility(ui::Visibility::HitTestInvisible);
}

Result<void> GraphCommentElement::SetContent(const nodegraph::CommentBox& comment,
                                             const GraphNodeStyle& style) noexcept {
    const Vec2 size{math::Max(comment.size.x, 0.0f), math::Max(comment.size.y, 0.0f)};
    const bool widthChanged = size.x != size_.x;
    const bool titleChanged = title_.Get() == nullptr || comment.fontSize != fontSize_ ||
                              !(comment.color == color_) || !(comment.text.View() == text_.View());
    const bool bubbleChanged =
        titleChanged || comment.showBubble != showBubble_ || comment.colorBubble != colorBubble_;
    id_ = comment.id;
    position_ = comment.position;
    size_ = size;
    color_ = comment.color;
    fontSize_ = comment.fontSize;
    movesContents_ = comment.moveContents;
    showBubble_ = comment.showBubble;
    colorBubble_ = comment.colorBubble;
    style_ = style;
    InvalidateLayout();
    InvalidatePaint();
    if (titleChanged) {
        if (auto copied = text_.TryAssign(comment.text.View()); !copied) {
            return copied;
        }

        if (auto rebuilt = RebuildTitle(); !rebuilt) {
            return rebuilt;
        }
    } else if (widthChanged) {
        if (auto wrapped = title_->SetLayoutOptions(
                math::Max(size_.x - GraphCommentWrapInset, 1.0f), text::TextAlignment::Left, false);
            !wrapped) {
            return wrapped;
        }
    }

    return bubbleChanged ? RebuildBubble() : Result<void>::Success();
}

Result<void> GraphCommentElement::RebuildTitle() noexcept {
    if (title_.Get() != nullptr) {
        (void)RemoveChild(*title_);
        title_ = {};
    }

    const LinearColor text = GraphCommentTextColor(CommentTitleColor(color_));
    auto made = MakeCommentLabel(allocator_, shaper_, text_.View(),
                                 ui::FontStyle{ui::Typeface::Bold, static_cast<float>(fontSize_)},
                                 text, size_.x - GraphCommentWrapInset);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 밝은 바탕의 어두운 글자에는 검은 그림자가 번져 보이므로 두지 않는다.
    if (text.Luminance() > GraphCommentShadowTextLuminance) {
        if (auto shaded = made.Value()->SetParagraphStyle({}, GraphCommentTitleShadowOffset,
                                                          GraphCommentTitleShadowColor);
            !shaded) {
            return shaded;
        }
    }

    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    title_ = made.Value();
    return Result<void>::Success();
}

LinearColor GraphCommentElement::BubbleColor() const noexcept {
    if (colorBubble_) {
        return CommentTitleColor(color_);
    }

    LinearColor color = nodegraph::NewCommentColor;
    color.a = 1.0f;
    return color;
}

Result<void> GraphCommentElement::RebuildBubble() noexcept {
    if (bubble_.Get() != nullptr) {
        (void)RemoveChild(*bubble_);
        bubble_ = {};
    }

    if (!showBubble_ || text_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto made = MakeCommentLabel(allocator_, shaper_, text_.View(), style_.bubbleFont,
                                 GraphCommentTextColor(BubbleColor()), GraphCommentBubbleWrap);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    bubble_ = made.Value();
    ApplyBubbleVisibility();
    return Result<void>::Success();
}

void GraphCommentElement::ApplyBubbleVisibility() noexcept {
    if (bubble_.Get() == nullptr) {
        return;
    }

    // 숨긴 동안에도 크기는 잰다(배치 도중에 보이게 되어도 그 배치가 맞는 크기를 쓴다).
    bubble_->SetVisibility(zoomedOut_ ? ui::Visibility::HitTestInvisible : ui::Visibility::Hidden);
}

void GraphCommentElement::SetBubbleView(float zoom, bool zoomedOut) noexcept {
    zoom_ = zoom;
    if (zoomedOut == zoomedOut_) {
        return;
    }

    zoomedOut_ = zoomedOut;
    ApplyBubbleVisibility();
    InvalidatePaint();
}

Vec2 GraphCommentElement::BubbleSize() const noexcept {
    if (bubble_.Get() == nullptr || !zoomedOut_) {
        return {};
    }

    const float padding = style_.bubblePadding * 2.0f;
    return bubble_->GetDesiredSize() + Vec2{padding, padding};
}

void GraphCommentElement::SetSelected(bool selected) noexcept {
    if (selected == selected_) {
        return;
    }

    selected_ = selected;
    InvalidatePaint();
}

float GraphCommentElement::TitleHeight() const noexcept {
    const float text = title_.Get() != nullptr ? title_->GetDesiredSize().y : 0.0f;
    return math::Min(GraphCommentTitlePadding.top + text + GraphCommentTitlePadding.bottom,
                     size_.y);
}

Vec2 GraphCommentElement::ComputeDesiredSize(float) const noexcept {
    return size_;
}

Result<void> GraphCommentElement::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (title_.Get() == nullptr) {
        return Result<void>::Success();
    }

    const Vec2 origin{GraphCommentTitlePadding.left, GraphCommentTitlePadding.top};
    if (auto arranged = title_->Arrange(
            CommentPart(geometry, Box2<float>(origin, origin + title_->GetDesiredSize())));
        !arranged) {
        return arranged;
    }

    const Vec2 bubble = BubbleSize();
    if (bubble.y <= 0.0f || zoom_ <= 0.0f) {
        return Result<void>::Success();
    }

    // 배율을 되돌려 화면 크기 그대로 둔다.
    const float pixel = 1.0f / zoom_;
    const Vec2 text{style_.bubblePadding, style_.bubblePadding - BubbleLift() - bubble.y};
    return bubble_->Arrange(geometry.MakeChild(
        bubble_->GetDesiredSize(),
        ui::AffineTransform2D{pixel, 0, 0, pixel, text.x * pixel, text.y * pixel}, {}, {}));
}

Result<void> GraphCommentElement::PaintBubble(ui::PaintList& list, int32 layer) const noexcept {
    const Vec2 bubble = BubbleSize();
    if (bubble.y <= 0.0f || zoom_ <= 0.0f) {
        return Result<void>::Success();
    }

    // 노드 말풍선과 같은 모양이다(GD-V96).
    const float pixel = 1.0f / zoom_;
    const float corner = style_.bubbleCornerRadius;
    const ui::Geometry place = GetGeometry().MakeChild(
        bubble, ui::AffineTransform2D{pixel, 0, 0, pixel, 0.0f, (-BubbleLift() - bubble.y) * pixel},
        {}, {});
    return list.TryAddBrush(
        place,
        ui::Brush::RoundedBox(BubbleColor(), Vec4{corner, corner, corner, corner},
                              style_.bubbleBorderColor, style_.bubbleBorderWidth),
        LinearColor{1, 1, 1, 1}, layer);
}

Result<void> GraphCommentElement::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (size_.x <= 0.0f || size_.y <= 0.0f) {
        return Result<void>::Success();
    }

    const ui::Geometry& geometry = GetGeometry();
    const float radius = style_.bodyCornerRadius;
    const float titleHeight = TitleHeight();
    // 바탕은 제목 띠 아래만 칠한다(반투명 색이 띠 모서리에 비치지 않게).
    const bool fullTitle = titleHeight >= size_.y;
    if (!fullTitle) {
        if (auto painted =
                list.TryAddBrush(CommentPart(geometry, Box2<float>({0.0f, titleHeight}, size_)),
                                 CommentFill(Vec4{0.0f, 0.0f, radius, radius}), color_, layer);
            !painted) {
            return painted;
        }
    }

    const LinearColor title = CommentTitleColor(color_);
    const float lower = fullTitle ? radius : 0.0f;
    if (auto painted = list.TryAddBrush(
            CommentPart(geometry, Box2<float>({0.0f, 0.0f}, {size_.x, titleHeight})),
            CommentFill(Vec4{radius, radius, lower, lower}), title, layer);
        !painted) {
        return painted;
    }

    const float reach = GraphCommentHandleSize + GraphCommentHandleInset;
    if (size_.x > reach && size_.y - titleHeight >= reach) {
        const Vec2 at{size_.x - reach, size_.y - reach};
        LinearColor color = GraphCommentTextColor(color_);
        color.a = CommentHandleAlpha;
        ui::StyleBrush handle = ui::StyleBrush::SvgForeground(
            graph_icons::CommentHandle, Vec2{GraphCommentHandleSize, GraphCommentHandleSize});
        handle.fill = ui::ColorRef::Specified(color);
        if (auto painted = list.TryAddBrush(
                CommentPart(geometry, Box2<float>(at, at + Vec2{GraphCommentHandleSize,
                                                                GraphCommentHandleSize})),
                handle.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1}, layer);
            !painted) {
            return painted;
        }
    }

    if (auto painted = PaintBubble(list, layer); !painted || !selected_) {
        return painted;
    }

    // 노드와 같은 선택 테두리다(MEG6).
    const float spread = OutlineReach();
    const float corner = radius + spread;
    return list.TryAddBrush(
        CommentPart(geometry,
                    Box2<float>({-spread, -spread}, {size_.x + spread, size_.y + spread})),
        ui::Brush::RoundedBox(LinearColor{0, 0, 0, 0}, Vec4{corner, corner, corner, corner},
                              style_.selectionColor, style_.selectionOutlineWidth),
        LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::editor
