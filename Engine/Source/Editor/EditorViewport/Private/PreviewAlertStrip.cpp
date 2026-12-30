#include "PreviewAlertStrip.h"

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr Vec4 AlertPadding{8.0f, 4.0f, 8.0f, 4.0f};
// 아이콘과 글, 글과 링크 사이다.
constexpr float AlertGap = 8.0f;

} // namespace

PreviewAlertStrip::PreviewAlertStrip(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)) {
}

PreviewAlertStrip::~PreviewAlertStrip() noexcept {
    // 요소는 트리가 더 쥘 수 있다.
    if (link_) {
        link_->SetOnNavigate({});
    }
}

Result<SharedPtr<ui::Element>> PreviewAlertStrip::BuildTexts() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    SharedPtr<ui::TextLabel>* const labels[] = {&message_, &detail_};
    for (SharedPtr<ui::TextLabel>* label : labels) {
        auto made = ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()),
                                       ui::NormalFontSize);
        if (!made) {
            return ElementResult::Failure(made.Error());
        }

        if (auto shortened =
                ui::EnableEllipsis(*made.Value(), allocator_, shaper_, ui::NormalFontSize);
            !shortened) {
            return ElementResult::Failure(shortened.Error());
        }

        *label = Move(made.Value());
    }

    message_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White));
    detail_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    auto lines =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!lines) {
        return ElementResult::Failure(lines.Error());
    }

    const ui::StackPanel::SlotArgs slots[] = {
        {.content = SharedPtr<ui::Element>(message_)},
        {.content = SharedPtr<ui::Element>(detail_)},
    };
    const Result<void> built = lines.Value()->Construct({.slots = slots});
    return built ? ElementResult::Success(SharedPtr<ui::Element>(lines.Value()))
                 : ElementResult::Failure(built.Error());
}

Result<void> PreviewAlertStrip::Build() noexcept {
    if (root_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto texts = BuildTexts();
    if (!texts) {
        return Result<void>::Failure(texts.Error());
    }

    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto link = SharedPtr<ui::Hyperlink>::TryMake(allocator_, allocator_, shaper_);
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto root = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!icon || !link || !line || !root) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    Result<void> built = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Error, ui::icons::Icon16, ui::ThemeSlot::Error));
    if (built) {
        // 링크는 만들 때 빈 글을 받지 않는다. 보이기 전에 바꾼다.
        built = link.Value()->Initialize({.text = Invariant("-")});
    }

    if (built) {
        const ui::StackPanel::SlotArgs slots[] = {
            {.align = ui::StackAlignment::Center, .content = SharedPtr<ui::Element>(icon.Value())},
            {.size = {.rule = ui::StackSizeRule::Fill, .before = AlertGap},
             .align = ui::StackAlignment::Center,
             .content = Move(texts.Value())},
            {.size = {.before = AlertGap},
             .align = ui::StackAlignment::Center,
             .content = SharedPtr<ui::Element>(link.Value())},
        };
        built = line.Value()->Construct({.slots = slots});
    }

    if (built) {
        built = root.Value()->Construct({.content = SharedPtr<ui::Element>(line.Value()),
                                         .padding = AlertPadding,
                                         .verticalAlignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = root.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Panel));
    }

    if (!built) {
        return built;
    }

    link_ = Move(link.Value());
    root_ = Move(root.Value());
    root_->SetVisibility(ui::Visibility::Collapsed);
    return Result<void>::Success();
}

Result<void> PreviewAlertStrip::Bind(EditorPreviewAlert& alert) noexcept {
    const bool hasDetail = !alert.detail.IsEmpty();
    const bool hasLink = !alert.link.IsEmpty();
    detail_->SetVisibility(hasDetail ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    link_->SetVisibility(hasLink ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    link_->SetOnNavigate(Move(alert.onLink));
    Result<void> bound = ui::SetTextToolTip(*root_, allocator_, shaper_, alert.detail);
    if (bound && hasLink) {
        bound = link_->SetText(alert.link);
    }

    if (bound && hasDetail) {
        bound = ui::BindPlainLabel(*detail_, shaper_, Move(alert.detail), ui::NormalFontSize);
    }

    return bound ? ui::BindPlainLabel(*message_, shaper_, Move(alert.message), ui::NormalFontSize)
                 : Move(bound);
}

Result<void> PreviewAlertStrip::Show(EditorPreviewAlert&& alert) noexcept {
    if (!root_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (alert.message.IsEmpty()) {
        root_->SetVisibility(ui::Visibility::Collapsed);
        link_->SetOnNavigate({});
        return Result<void>::Success();
    }

    Result<void> bound = Bind(alert);
    root_->SetVisibility(bound ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    return bound;
}

bool PreviewAlertStrip::IsShown() const noexcept {
    return root_ && root_->GetVisibility() != ui::Visibility::Collapsed;
}

} // namespace rocks::editor
