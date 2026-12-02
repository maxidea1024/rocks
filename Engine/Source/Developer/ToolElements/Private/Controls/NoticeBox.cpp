#include <UiFramework/Text/PlainLabel.h>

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

constexpr LinearColor NoticeTextColor{1, 1, 1, 1};
constexpr LinearColor TransparentFill{0, 0, 0, 0};

ThemeSlot KindSlot(NoticeKind kind) noexcept {
    switch (kind) {
    case NoticeKind::Error:
        return ThemeSlot::Error;
    case NoticeKind::Info:
        return ThemeSlot::Primary;
    case NoticeKind::Warning:
        break;
    }

    return ThemeSlot::Warning;
}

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
    auto label = MakePlainLabel(allocator_, *shaper_, args.message, fontSize_);
    if (!icon || !label) {
        return Result<void>::Failure(!label ? label.Error() : ErrorCode::OutOfMemory);
    }

    label.Value()->SetColor(NoticeTextColor);
    icon.Value()->SetDesiredSize(icons::Icon24);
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
    return icon_->SetStyleBrush(StyleBrush::Svg(KindIcon(kind_), icons::Icon24, KindSlot(kind_)));
}

Result<void> NoticeBox::SetMessage(StringView message) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return ShapePlainLabel(allocator_, *shaper_, *label_, message, fontSize_);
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
    return {NoticeBoxPadding * 2 + icons::Icon24.x + NoticeBoxIconGap + text.x + content,
            NoticeBoxPadding * 2 + math::Max(icons::Icon24.y, math::Max(text.y, contentHeight))};
}

Result<void> NoticeBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!label_) {
        return Result<void>::Success();
    }

    const float inner = geometry.size.y - NoticeBoxPadding * 2;
    const float content = ContentWidth();
    const float textX = NoticeBoxPadding + icons::Icon24.x + NoticeBoxIconGap;
    const float textWidth = math::Max(0.0f, geometry.size.x - textX - NoticeBoxPadding - content);
    const float textHeight = label_->MeasureText(textWidth).y;
    const auto centered = [&](float height) noexcept {
        return NoticeBoxPadding + (inner - height) * 0.5f;
    };
    auto arranged = icon_->ArrangeInSlot(GetGeometry().MakeChild(
        icons::Icon24, {1, 0, 0, 1, NoticeBoxPadding, centered(icons::Icon24.y)}, {}, {}));
    if (arranged) {
        arranged = label_->ArrangeInSlot(GetGeometry().MakeChild(
            {textWidth, textHeight}, {1, 0, 0, 1, textX, centered(textHeight)}, {}, {}));
    }

    if (arranged && content > 0) {
        const Vec2 size = content_->SlotDesiredSize();
        arranged = content_->ArrangeInSlot(GetGeometry().MakeChild(
            size, {1, 0, 0, 1, geometry.size.x - NoticeBoxPadding - size.x, centered(size.y)}, {},
            {}));
    }

    return arranged;
}

Result<void> NoticeBox::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 투명 바탕 + 종류 색 외곽선 둥근 상자다(UE RoundedWarning·RoundedError).
    StyleBrush frame = StyleBrush::RoundedBox(KindSlot(kind_), NoticeBoxCornerRadius,
                                              KindSlot(kind_), NoticeBoxOutline);
    frame.fill = ColorRef::Specified(TransparentFill);
    return list.TryAddBrush(GetGeometry(), frame.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor(1, 1, 1, 1), layer);
}

AccessibleRole NoticeBox::GetAccessibleRole() const noexcept {
    return AccessibleRole::Text;
}

StringView NoticeBox::DefaultAccessibleText() const noexcept {
    return Message();
}

} // namespace rocks::ui
