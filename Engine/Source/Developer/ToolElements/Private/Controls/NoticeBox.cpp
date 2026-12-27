#include <UiFramework/Text/PlainLabel.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogNoticeBox{"ToolElements.NoticeBox"};
constexpr LinearColor NoticeTextColor{1, 1, 1, 1};
constexpr LinearColor TransparentFill{0, 0, 0, 0};

VectorImageKey KindIcon(NoticeKind kind) noexcept {
    switch (kind) {
    case NoticeKind::Error:
        return icons::Error;
    case NoticeKind::Info:
        return icons::Info;
    case NoticeKind::Warning:
        break;
    }

    return icons::Warning;
}

} // namespace

NoticeBox::NoticeBox(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

NoticeBox::~NoticeBox() noexcept = default;

Result<void> NoticeBox::Initialize(Args&& args) noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize > 0 ? args.fontSize : NormalFontSize;
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto label = MakePlainLabel(allocator_, shaper_, Text::FromValue(args.message), fontSize_);
    if (!icon || !label) {
        return Result<void>::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    label.Value()->SetColor(NoticeTextColor);
    icon.Value()->SetDesiredSize(IconSize());
    auto built = label.Value()->SetLayoutOptions(0, text::TextAlignment::Left, args.autoWrap);
    if (built) {
        built = TryAddChild(icon.Value());
    }

    if (built) {
        built = TryAddChild(label.Value());
    }

    if (built && args.content) {
        built = TryAddChild(args.content);
    }

    if (!built) {
        return built;
    }

    icon_ = icon.Value();
    label_ = label.Value();
    content_ = Move(args.content);
    kind_ = args.kind;
    return ApplyKind();
}

Result<void> NoticeBox::ApplyKind() noexcept {
    InvalidatePaint();
    return icon_->SetStyleBrush(StyleBrush::Svg(KindIcon(kind_), IconSize(), KindSlot()));
}

Result<void> NoticeBox::SetMessage(StringView message) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return BindPlainLabel(*label_, shaper_, Text::FromValue(message), fontSize_);
}

Result<void> NoticeBox::BindMessage(const Text& message) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return BindPlainLabel(*label_, shaper_, message, fontSize_);
}

StringView NoticeBox::Message() const noexcept {
    return label_ ? label_->GetText() : StringView{};
}

Result<void> NoticeBox::SetKind(NoticeKind kind) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    kind_ = kind;
    return ApplyKind();
}

NoticeKind NoticeBox::Kind() const noexcept {
    return kind_;
}

Element* NoticeBox::Content() const noexcept {
    return content_.Get();
}

float NoticeBox::ContentWidth() const noexcept {
    return content_ && content_->GetVisibility() != Visibility::Collapsed
               ? content_->SlotDesiredSize().x
               : 0.0f;
}

Vec2 NoticeBox::ComputeDesiredSize(float) const noexcept {
    if (!label_) {
        return {};
    }

    const Vec2 text = label_->SlotDesiredSize();
    const float content = ContentWidth();
    const float contentHeight = content > 0 ? content_->SlotDesiredSize().y : 0.0f;
    return {style_.leadingInset + style_.padding * 2 + style_.iconSize + style_.iconGap + text.x +
                content,
            style_.padding * 2 + math::Max(style_.iconSize, math::Max(text.y, contentHeight))};
}

Result<void> NoticeBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!label_) {
        return Result<void>::Success();
    }

    const float inner = geometry.size.y - style_.padding * 2;
    const float content = ContentWidth();
    const float iconX = style_.leadingInset + style_.padding;
    const float textX = iconX + style_.iconSize + style_.iconGap;
    const float textWidth = math::Max(0.0f, geometry.size.x - textX - style_.padding - content);
    const float textHeight = label_->MeasureText(textWidth).y;
    const auto centered = [&](float height) noexcept {
        return style_.padding + (inner - height) * 0.5f;
    };
    auto arranged = icon_->ArrangeInSlot(GetGeometry().MakeChild(
        IconSize(), {1, 0, 0, 1, iconX, centered(style_.iconSize)}, {}, {}));
    if (arranged) {
        arranged = label_->ArrangeInSlot(GetGeometry().MakeChild(
            {textWidth, textHeight}, {1, 0, 0, 1, textX, centered(textHeight)}, {}, {}));
    }

    if (arranged && content > 0) {
        const Vec2 size = content_->SlotDesiredSize();
        arranged = content_->ArrangeInSlot(GetGeometry().MakeChild(
            size, {1, 0, 0, 1, geometry.size.x - style_.padding - size.x, centered(size.y)}, {},
            {}));
    }

    return arranged;
}

Result<void> NoticeBox::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 투명 바탕 + 종류 색 외곽선 둥근 상자다(UE RoundedWarning·RoundedError).
    StyleBrush frame =
        StyleBrush::RoundedBox(KindSlot(), style_.cornerRadius, KindSlot(), style_.outline);
    frame.fill = ColorRef::Specified(TransparentFill);
    return list.TryAddBrush(GetGeometry(), frame.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor(1, 1, 1, 1), layer);
}

ThemeSlot NoticeBox::KindSlot() const noexcept {
    switch (kind_) {
    case NoticeKind::Error:
        return style_.error;
    case NoticeKind::Info:
        return style_.info;
    case NoticeKind::Warning:
        break;
    }

    return style_.warning;
}

Result<void> NoticeBox::SetStyle(const NoticeBoxStyle& style) noexcept {
    auto applied = ApplyNoticeStyle(style);
    if (applied) {
        styleExplicit_ = true;
    }

    return applied;
}

const NoticeBoxStyle& NoticeBox::GetStyle() const noexcept {
    return style_;
}

void NoticeBox::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (styleExplicit_) {
        return;
    }

    // 활성 집합에 키가 없으면(등록부 없음 포함) 내장 기본값이다(20.11절).
    const NoticeBoxStyle* style = host.FindStyle<NoticeBoxStyle>("NoticeBox");
    if (auto applied = ApplyNoticeStyle(style ? *style : DefaultNoticeBoxStyle()); !applied) {
        Log::Warning(LogNoticeBox, "The app notice box style is invalid: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> NoticeBox::ApplyNoticeStyle(const NoticeBoxStyle& style) noexcept {
    const float lengths[] = {style.padding, style.leadingInset, style.iconSize,
                             style.iconGap, style.cornerRadius, style.outline};
    for (float length : lengths) {
        if (!math::IsFinite(length) || length < 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (style_ == style) {
        return Result<void>::Success();
    }

    // 아이콘 색이 종류 색을 따른다. 아이콘 brush를 바꾸지 못하면 앞 스타일로 되돌린다.
    const NoticeBoxStyle previous = style_;
    style_ = style;
    if (icon_) {
        icon_->SetDesiredSize(IconSize());
        if (auto kind = ApplyKind(); !kind) {
            style_ = previous;
            icon_->SetDesiredSize(IconSize());
            return kind;
        }
    }

    InvalidateLayout();
    return Result<void>::Success();
}

AccessibleRole NoticeBox::GetAccessibleRole() const noexcept {
    return AccessibleRole::Text;
}

Text NoticeBox::DefaultAccessibleText() const noexcept {
    return Text::FromValue(Message());
}

} // namespace rocks::ui
