#include "AssistantParts.h"

#include "AssistantCode.h"
#include "AssistantPictureButton.h"
#include "AssistantStyle.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/Brush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Controls/ActivityIndicator.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/RichText/RichTextEscape.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr bool WrapsToWidth = true;
constexpr float SpinnerPeriod = 0.9f;
constexpr uint32 SpinnerPieces = 8;
constexpr float SpinnerPieceShare = 0.18f;

} // namespace

AssistantParts::AssistantParts(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                               ui::Platform platform, ui::UiRenderer* renderer) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), platform_(platform), renderer_(renderer) {
    if (!shaper_) {
        Fail(ErrorCode::InvalidArgument);
    }
}

AssistantParts::~AssistantParts() noexcept = default;

void AssistantParts::Fail(ErrorCode error) noexcept {
    if (good_) {
        good_ = false;
        error_ = error;
    }
}

bool AssistantParts::Check(Result<void> result) noexcept {
    if (!result) {
        Fail(result.Error());
    }

    return good_;
}

Result<void> AssistantParts::Take() noexcept {
    if (good_) {
        return Result<void>::Success();
    }

    good_ = true;
    return Result<void>::Failure(error_);
}

void AssistantParts::ApplyLook(ui::Frame& frame, const ui::GlassStyle& glass) noexcept {
    Check(frame.SetGlass(glass_ ? Optional<ui::GlassStyle>(glass) : Optional<ui::GlassStyle>{}));
}

SharedPtr<ui::VerticalStack> AssistantParts::Column(float spacing) noexcept {
    auto stack = Make<ui::VerticalStack>();
    if (stack) {
        Check(stack->SetSpacing(spacing));
    }

    return stack;
}

SharedPtr<ui::HorizontalStack> AssistantParts::Row(float spacing) noexcept {
    auto stack = Make<ui::HorizontalStack>();
    if (stack) {
        Check(stack->SetSpacing(spacing));
    }

    return stack;
}

void AssistantParts::Add(const SharedPtr<ui::StackPanel>& stack,
                         const SharedPtr<ui::Element>& child, const ui::StackSlot& slot) noexcept {
    if (good_ && stack && child) {
        Check(stack->TryAddSlot(child, slot));
    }
}

SharedPtr<ui::Frame> AssistantParts::Box(const ui::StyleBrush& brush, Vec4 padding,
                                         const SharedPtr<ui::Element>& child) noexcept {
    auto frame = Make<ui::Frame>();
    if (!frame) {
        return {};
    }

    Check(frame->SetStyleBrush(brush));
    Check(frame->SetPadding(padding));
    if (child) {
        Check(frame->TryAddChild(child));
    }

    return frame;
}

SharedPtr<ui::Frame> AssistantParts::AddBeside(const SharedPtr<ui::StackPanel>& row,
                                               const SharedPtr<ui::Element>& mark, float height,
                                               const SharedPtr<ui::TextLabel>& text) noexcept {
    if (!good_) {
        return {};
    }

    const float above = math::Max(0.0f, (text->LineStride() - height) * 0.5f);
    auto padded = Pad({0, above, 0, 0}, mark);
    Add(row, padded, {.alignment = ui::StackAlignment::Start});
    return padded;
}

SharedPtr<ui::Frame> AssistantParts::Pad(Vec4 padding,
                                         const SharedPtr<ui::Element>& child) noexcept {
    return Box(ui::StyleBrush::None(), padding, child);
}

SharedPtr<ui::SizeBox> AssistantParts::Sized(float width, float height,
                                             const SharedPtr<ui::Element>& child) noexcept {
    auto box = Make<ui::SizeBox>();
    if (!box) {
        return {};
    }

    if (width > 0) {
        Check(box->SetWidthOverride(width));
    }

    if (height > 0) {
        Check(box->SetHeightOverride(height));
    }

    if (child) {
        Check(box->TryAddChild(child));
    }

    return box;
}

SharedPtr<ui::Frame> AssistantParts::Line() noexcept {
    auto line = Box(ui::StyleBrush::Color(ui::ThemeSlot::Dropdown), {}, {});
    if (line) {
        line->SetDesiredSize({0, AssistantStyle::Outline});
        line->SetVisibility(ui::Visibility::HitTestInvisible);
    }

    return line;
}

SharedPtr<ui::TextLabel> AssistantParts::Label(const Text& text, const ui::FontStyle& font,
                                               ui::ColorRef color) noexcept {
    if (!good_) {
        return {};
    }

    auto label = ui::MakeStyledLabel(allocator_, shaper_, ui::BlankIfEmpty(text), font);
    if (!label) {
        Fail(label.Error());
        return {};
    }

    label.Value()->SetColor(color);
    Check(ui::EnableEllipsis(*label.Value(), allocator_, shaper_, font));
    return Move(label.Value());
}

SharedPtr<ui::TextLabel> AssistantParts::Paragraph(const Text& text, const ui::FontStyle& font,
                                                   ui::ColorRef color) noexcept {
    if (!good_) {
        return {};
    }

    auto label = ui::MakeStyledLabel(allocator_, shaper_, ui::BlankIfEmpty(text), font);
    if (!label) {
        Fail(label.Error());
        return {};
    }

    label.Value()->SetColor(color);
    Check(label.Value()->SetLayoutOptions(0, rocks::text::TextAlignment::Left, WrapsToWidth));
    Check(label.Value()->SetParagraphStyle(
        {.lineHeightScale = AssistantStyle::LineHeight, .centersLines = true}, {},
        LinearColor{0, 0, 0, 0}));
    return Move(label.Value());
}

SharedPtr<ui::SizeBox> AssistantParts::Limited(const SharedPtr<ui::TextLabel>& paragraph,
                                               const ui::FontStyle& font, uint32 lines,
                                               float minHeight) noexcept {
    auto box = Sized(0, 0, paragraph);
    if (!good_) {
        return {};
    }

    Check(
        ui::EnableEllipsis(*paragraph, allocator_, shaper_, font, ui::TextOverflow::MultiLineEnd));
    // 배치에서 생기는 소수 차이로 마지막 줄이 숨지 않게 한다.
    constexpr float Slack = 0.5f;
    const float tallest = paragraph->LineStride() * static_cast<float>(lines) + Slack;
    Check(box->SetSizeRange({0, minHeight},
                            {NumericLimits<float>::Max(), math::Max(minHeight, tallest)}));
    return box;
}

SharedPtr<ui::EditableTextBox> AssistantParts::TextBox(const Text& hint) noexcept {
    auto box = Make<ui::EditableTextBox>(shaper_, platform_, /*multiline*/ false);
    if (box && Check(box->Initialize({}, AssistantStyle::Body()))) {
        Check(box->SetStyle(AssistantStyle::TextBox()));
        Check(box->Editor().SetHintText(hint));
    }

    return box;
}

SharedPtr<ui::RichText> AssistantParts::Selectable(StringView text, const ui::FontStyle& font,
                                                   ui::ColorRef color) noexcept {
    auto rich = Make<ui::RichText>(shaper_);
    if (!rich) {
        return {};
    }

    rich->SetPlatform(platform_);
    Check(rich->Initialize({.font = font, .color = color}));
    Check(rich->SetLayoutOptions(0, rocks::text::TextAlignment::Left, WrapsToWidth));
    if (rich->Label() != nullptr) {
        Check(rich->Label()->SetParagraphStyle(
            {.lineHeightScale = AssistantStyle::LineHeight, .centersLines = true}, {},
            LinearColor{0, 0, 0, 0}));
    }

    rich->SetSelectable(true);
    // 대화가 길면 글마다 Tab이 서는 것이 짐이 된다. 마우스로 고르고 Copy 단추로도 복사한다.
    rich->SetSelectionTabStop(false);
    SetSelectable(rich, text);
    return rich;
}

SharedPtr<ui::RichText> AssistantParts::Code(StringView text) noexcept {
    auto rich = Selectable(text, AssistantStyle::Mono(), ui::ColorRef{ui::ColorSource::Foreground});
    if (!rich) {
        return {};
    }

    const Result<bool> isJson = AssistantCode::LooksLikeJson(allocator_, text);
    if (!isJson) {
        Fail(isJson.Error());
        return {};
    }

    if (isJson.Value()) {
        Array<ui::RichTextColorRange> colors(allocator_);
        Check(AssistantCode::Colorize("json", text, colors));
        Check(rich->SetColorRanges(colors.View()));
    }

    return rich;
}

void AssistantParts::SetSelectable(const SharedPtr<ui::RichText>& target,
                                   StringView text) noexcept {
    if (!good_ || !target) {
        return;
    }

    StringBuilder<> markup(allocator_);
    if (Check(ui::AppendRichTextEscaped(markup, text))) {
        Check(target->SetText(Text::FromValue(markup.View())));
    }
}

void AssistantParts::SetText(const SharedPtr<ui::TextLabel>& label, const Text& text,
                             const ui::FontStyle& font) noexcept {
    if (good_ && label) {
        Check(label->BindText(ui::BlankIfEmpty(text), shaper_, font));
    }
}

SharedPtr<ui::Frame> AssistantParts::Icon(ui::VectorImageKey key, float size,
                                          ui::ColorRef color) noexcept {
    auto icon = Make<ui::Frame>();
    if (icon) {
        icon->SetVisibility(ui::Visibility::HitTestInvisible);
        SetIcon(icon, key, size, color);
    }

    return icon;
}

void AssistantParts::SetIcon(const SharedPtr<ui::Frame>& icon, ui::VectorImageKey key, float size,
                             ui::ColorRef color) noexcept {
    if (!good_ || !icon) {
        return;
    }

    ui::StyleBrush brush = ui::StyleBrush::SvgForeground(key, {size, size});
    brush.fill = color;
    icon->SetDesiredSize({size, size});
    Check(icon->SetStyleBrush(brush));
}

SharedPtr<AssistantPictureButton> AssistantParts::Picture(Span<const uint8> file,
                                                          Vec2 maxSize) noexcept {
    if (renderer_ == nullptr || file.IsEmpty()) {
        return {};
    }

    auto picture = Make<AssistantPictureButton>(*renderer_);
    if (!picture || !picture->Build(file, maxSize)) {
        return {};
    }

    ToolTip(picture, Loc("EditorAgent.Picture.Enlarge", "Show the picture larger"));
    return picture;
}

SharedPtr<ui::Element> AssistantParts::Spinner(float size) noexcept {
    auto spinner = Make<ui::ActivityIndicator>(/*circular*/ true);
    if (!spinner) {
        return {};
    }

    ui::Brush piece = ui::Brush::PillBox({1, 1, 1, 1});
    piece.imageSize = {size * SpinnerPieceShare, size * SpinnerPieceShare};
    Check(spinner->SetPieceBrush(piece));
    Check(spinner->SetPieceCount(SpinnerPieces));
    Check(spinner->SetRadius(size * 0.5f));
    Check(spinner->SetPeriod(SpinnerPeriod));
    return spinner;
}

SharedPtr<ui::Button> AssistantParts::ButtonOf(const SharedPtr<ui::Element>& content,
                                               const ui::ButtonStyle& style,
                                               Click&& onClicked) noexcept {
    auto button = Make<ui::Button>();
    if (button) {
        Check(button->Construct({.content = content,
                                 .style = style,
                                 .horizontalAlignment = ui::StackAlignment::Center,
                                 .verticalAlignment = ui::StackAlignment::Center,
                                 .onClicked = Move(onClicked)}));
    }

    return button;
}

SharedPtr<ui::Button> AssistantParts::IconButton(ui::VectorImageKey key, float iconSize,
                                                 float buttonSize, const Text& name,
                                                 Click&& onClicked) noexcept {
    auto button =
        ButtonOf(Icon(key, iconSize, ui::ColorRef{ui::ColorSource::Foreground}),
                 AssistantStyle::PlainButton(AssistantStyle::ChipRadius), Move(onClicked));
    if (button) {
        button->SetDesiredSize({buttonSize, buttonSize});
        Name(button, name);
        ToolTip(button, name);
    }

    return button;
}

SharedPtr<ui::Button> AssistantParts::TextButton(const Text& text, bool primary,
                                                 Click&& onClicked) noexcept {
    auto label = Label(text, AssistantStyle::Small(), ui::ColorRef{ui::ColorSource::Foreground});
    auto button = ButtonOf(label, AssistantStyle::CardButton(primary), Move(onClicked));
    Name(button, text);
    return button;
}

void AssistantParts::ToolTip(const SharedPtr<ui::Element>& target, const Text& text) noexcept {
    if (good_ && target) {
        Check(ui::SetTextToolTip(*target, allocator_, shaper_, text));
    }
}

void AssistantParts::Name(const SharedPtr<ui::Element>& target, const Text& name) noexcept {
    if (good_ && target) {
        Check(target->SetAccessibility(name, {}, ui::AccessibleBehavior::Custom,
                                       ui::AccessibleBehavior::Auto, false));
    }
}

SharedPtr<AssistantMenu> AssistantParts::MenuButton(const SharedPtr<ui::Element>& content,
                                                    const ui::ButtonStyle& style,
                                                    ui::MenuPlacement placement, bool checksAtEnd,
                                                    ui::MenuFill&& fill) noexcept {
    auto menu = Make<AssistantMenu>(*this);
    if (!menu) {
        return {};
    }

    Check(menu->Construct({.content = content, .placement = placement}));
    Check(menu->SetStyle(style));
    menu->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    menu->SetFocusMenuOnOpen(true);
    menu->SetMenuOffset({0, placement == ui::MenuPlacement::Above ? -AssistantStyle::MenuGap
                                                                  : AssistantStyle::MenuGap});
    menu->SetFill(Move(fill), checksAtEnd);
    return menu;
}

SharedPtr<AssistantMenu> AssistantParts::ContextMenu(ui::MenuFill&& fill) noexcept {
    auto menu = Make<AssistantMenu>(*this);
    if (!menu) {
        return {};
    }

    // 크기가 0이고 초점과 누름을 받지 않는다.
    Check(menu->SetStyle(ui::ButtonStyle{}));
    menu->SetFocusable(false);
    menu->SetVisibility(ui::Visibility::HitTestInvisible);
    menu->SetFill(Move(fill), /*checksAtEnd*/ false);
    return menu;
}

} // namespace rocks::editor
