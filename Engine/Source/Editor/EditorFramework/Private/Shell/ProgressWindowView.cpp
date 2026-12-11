#include "ProgressWindowView.h"

#include "../Text/ShellTexts.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/LocalizedTextDesc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// "{Percent}%" 서식이다(UE SSlowTaskWidget GetPercentageText — 백분율 기호 자리는 언어마다 다르다).
constexpr LocalizedTextDesc ProgressPercentFormatText{ShellTextNamespace, "Progress.PercentFormat",
                                                      "{Percent}%"};
// 주 글·백분율 글자 크기다(UE NormalFont 14 — UE는 넘치면 9까지 줄이고, Rocks는 말줄임과 툴팁).
constexpr float ProgressWindowMainFontSize = 14.0f;
// UE SSlowTaskWidget 간격: 주 글과 백분율 사이 5, 주 글 아래 5, 보조 위 8 + 16, 보조 글 아래 4,
// Cancel 위 7. 작업 사이는 보조 위 간격과 같게 둔다(UE는 작업 하나).
constexpr float ProgressWindowPercentGap = 5.0f;
constexpr float ProgressWindowMessageGap = 5.0f;
constexpr float ProgressWindowSecondaryGap = 24.0f;
constexpr float ProgressWindowSecondaryMessageGap = 4.0f;
constexpr float ProgressWindowCancelGap = 7.0f;
constexpr float ProgressWindowItemGap = 24.0f;
// 비율을 백분율 정수로 바꾸는 배수다.
constexpr float PercentScale = 100.0f;

ui::FontStyle MainFont() noexcept {
    return ui::FontStyle{
        .typeface = ui::Typeface::Regular, .size = ProgressWindowMainFontSize, .letterSpacing = 0};
}

// text를 빈 글자도 보이게 묶는다. 실패는 Warning이고 앞 글자를 둔다.
void BindItemText(ui::TextLabel& label, const SharedPtr<ui::TextShaper>& shaper, const Text& text,
                  const ui::FontStyle& font) noexcept {
    if (auto bound = label.BindText(ui::BlankIfEmpty(text), shaper, font); !bound) {
        Log::Warning(LogEditorFramework, "A progress window text could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

void SetBar(ui::ProgressBar& bar, bool marquee, float fraction) noexcept {
    bar.SetMarquee(marquee);
    if (!marquee) {
        (void)bar.SetValue(fraction);
    }
}

} // namespace

ProgressWindowView::ProgressWindowView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                       const ProgressWindowStyle& style, StringView cancelText,
                                       CancelAction&& onCancel) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), style_(style), cancelText_(cancelText),
      onCancel_(Move(onCancel)), items_(allocator) {
}

Result<SharedPtr<ui::Element>> ProgressWindowView::Build() noexcept {
    if (!shaper_ || !(style_.width > 0.0f) || !(style_.mainBarHeight > 0.0f) ||
        !(style_.secondaryBarHeight > 0.0f)) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto size = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!stack || !size || !frame) {
        return Result<SharedPtr<ui::Element>>::Failure(!stack  ? stack.Error()
                                                       : !size ? size.Error()
                                                               : frame.Error());
    }

    Result<void> built = size.Value()->TryAddChild(stack.Value());
    if (built) {
        built = size.Value()->SetWidthOverride(style_.width);
    }

    if (built) {
        built = frame.Value()->Construct(
            ui::Frame::Args{.content = size.Value(), .padding = style_.padding});
    }

    if (built) {
        built = frame.Value()->SetStyleBrush(style_.background);
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    if (auto format = MakeLocalizedText(ProgressPercentFormatText); format) {
        percentFormat_ = Move(format.Value());
    } else {
        Log::Warning(LogEditorFramework,
                     "The progress percent format could not be made ({Error}); the progress "
                     "window shows no percent",
                     ErrorCodeName(format.Error()));
    }

    stack_ = stack.Value();
    root_ = frame.Value();
    return Result<SharedPtr<ui::Element>>::Success(frame.Value());
}

ProgressTaskId ProgressWindowView::ItemTask(usize index) const noexcept {
    return index < items_.Size() ? items_[index].id : NoProgressTask;
}

bool ProgressWindowView::CanCancel(usize index) const noexcept {
    return index < items_.Size() && items_[index].cancel && items_[index].cancel->IsEnabled();
}

bool ProgressWindowView::PressCancel(usize index) noexcept {
    if (!CanCancel(index)) {
        return false;
    }

    onCancel_.ExecuteIfBound(items_[index].id);
    return true;
}

bool ProgressWindowView::ShowsSecondary(usize index) const noexcept {
    return index < items_.Size() &&
           items_[index].secondary->GetVisibility() == ui::Visibility::Visible;
}

void ProgressWindowView::Update(Span<const ProgressWindowItem> items) noexcept {
    if (!stack_) {
        return;
    }

    if (!SameItems(items)) {
        if (auto rebuilt = Rebuild(items); !rebuilt) {
            Log::Warning(LogEditorFramework,
                         "The progress window could not list every task ({Error})",
                         ErrorCodeName(rebuilt.Error()));
        }

        return;
    }

    for (usize index = 0; index < items_.Size(); ++index) {
        Refresh(items_[index], items[index]);
    }
}

bool ProgressWindowView::SameItems(Span<const ProgressWindowItem> items) const noexcept {
    if (items.Size() != items_.Size()) {
        return false;
    }

    for (usize index = 0; index < items.Size(); ++index) {
        // 취소 가능 여부가 바뀌면 단추 유무가 바뀌므로 다시 짓는다.
        if (items[index].id != items_[index].id ||
            items[index].cancellable != static_cast<bool>(items_[index].cancel)) {
            return false;
        }
    }

    return true;
}

Result<void> ProgressWindowView::Rebuild(Span<const ProgressWindowItem> items) noexcept {
    for (ItemParts& parts : items_) {
        (void)stack_->RemoveSlot(*parts.root);
    }

    items_.Clear();
    for (usize index = 0; index < items.Size(); ++index) {
        auto parts = MakeItem(items[index]);
        if (!parts) {
            return Result<void>::Failure(parts.Error());
        }

        ui::StackSlot slot = ui::Auto;
        slot.before = index == 0 ? 0.0f : ProgressWindowItemGap;
        if (auto added = stack_->TryAddSlot(parts.Value().root, slot); !added) {
            return added;
        }

        if (auto kept = items_.TryPushBack(Move(parts.Value())); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

Result<ProgressWindowView::ItemParts>
ProgressWindowView::MakeItem(const ProgressWindowItem& item) noexcept {
    ItemParts parts;
    parts.id = item.id;
    auto message =
        ui::MakeStyledLabel(allocator_, shaper_, ui::BlankIfEmpty(item.message), MainFont());
    auto percent = ui::MakeStyledLabel(allocator_, shaper_, ui::BlankIfEmpty(Text{}), MainFont());
    auto bar = SharedPtr<ui::ProgressBar>::TryMake(allocator_, allocator_);
    auto textRow = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!message || !percent || !bar || !textRow || !column) {
        const ErrorCode error = !message   ? message.Error()
                                : !percent ? percent.Error()
                                : !bar     ? bar.Error()
                                : !textRow ? textRow.Error()
                                           : column.Error();
        return Result<ItemParts>::Failure(error);
    }

    // 주 글은 넘치면 말줄임과 전체 글 툴팁이다(UE는 줄바꿈·글자 줄임).
    auto marker = shaper_->ShapeEllipsis(allocator_, ProgressWindowMainFontSize);
    if (!marker) {
        return Result<ItemParts>::Failure(marker.Error());
    }

    message.Value()->SetEllipsisMarker(marker.Value());
    message.Value()->SetOverflow(ui::TextOverflow::End);
    message.Value()->SetClipToBounds(true);
    Result<void> built = message.Value()->SetFullTextToolTip(true);
    if (built) {
        built = textRow.Value()->TryAddSlot(message.Value(), ui::Fill(1));
    }

    if (built) {
        ui::StackSlot percentSlot = ui::Auto;
        percentSlot.before = ProgressWindowPercentGap;
        built = textRow.Value()->TryAddSlot(percent.Value(), percentSlot);
    }

    if (built) {
        built = bar.Value()->Construct(
            ui::ProgressBar::Args{.desiredSize = Vec2{0.0f, style_.mainBarHeight}});
    }

    if (built) {
        built = column.Value()->TryAddSlot(textRow.Value(), ui::Auto);
    }

    if (built) {
        ui::StackSlot barSlot = ui::Auto;
        barSlot.before = ProgressWindowMessageGap;
        built = column.Value()->TryAddSlot(bar.Value(), barSlot);
    }

    if (!built) {
        return Result<ItemParts>::Failure(built.Error());
    }

    auto secondary = MakeSecondary(parts);
    if (!secondary) {
        return Result<ItemParts>::Failure(secondary.Error());
    }

    ui::StackSlot secondarySlot = ui::Auto;
    secondarySlot.before = ProgressWindowSecondaryGap;
    built = column.Value()->TryAddSlot(secondary.Value(), secondarySlot);
    if (built && item.cancellable) {
        auto label =
            ui::MakeStyledLabel(allocator_, shaper_, Text::FromValue(cancelText_), ui::FontStyle{});
        auto cancel = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
        if (!label || !cancel) {
            return Result<ItemParts>::Failure(!label ? label.Error() : cancel.Error());
        }

        const ProgressTaskId id = item.id;
        CancelAction* action = &onCancel_;
        built = cancel.Value()->Construct(
            ui::Button::Args{.content = label.Value(),
                             .onClicked = Delegate<void()>::CreateLambda(
                                 [action, id]() noexcept { action->ExecuteIfBound(id); })});
        if (built) {
            ui::StackSlot cancelSlot = ui::Auto;
            cancelSlot.before = ProgressWindowCancelGap;
            cancelSlot.alignment = ui::StackAlignment::Center;
            built = column.Value()->TryAddSlot(cancel.Value(), cancelSlot);
        }

        parts.cancel = cancel.Value();
    }

    if (!built) {
        return Result<ItemParts>::Failure(built.Error());
    }

    parts.root = column.Value();
    parts.message = message.Value();
    parts.percent = percent.Value();
    parts.bar = bar.Value();
    parts.secondary = secondary.Value();
    Refresh(parts, item);
    return Result<ItemParts>::Success(Move(parts));
}

Result<SharedPtr<ui::Element>> ProgressWindowView::MakeSecondary(ItemParts& parts) noexcept {
    auto message =
        ui::MakeStyledLabel(allocator_, shaper_, ui::BlankIfEmpty(Text{}), ui::FontStyle{});
    auto bar = SharedPtr<ui::ProgressBar>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!message || !bar || !column) {
        return Result<SharedPtr<ui::Element>>::Failure(!message ? message.Error()
                                                       : !bar   ? bar.Error()
                                                                : column.Error());
    }

    // 보조 글은 흐린 전경색이다(UE FSlateColor::UseSubduedForeground).
    message.Value()->SetColor(ui::ColorRef{.source = ui::ColorSource::SubduedForeground,
                                           .slot = ui::ThemeSlot::White,
                                           .value = LinearColor{1, 1, 1, 1}});
    Result<void> built = bar.Value()->Construct(
        ui::ProgressBar::Args{.desiredSize = Vec2{0.0f, style_.secondaryBarHeight}});
    if (built) {
        built = column.Value()->TryAddSlot(message.Value(), ui::Auto);
    }

    if (built) {
        ui::StackSlot barSlot = ui::Auto;
        barSlot.before = ProgressWindowSecondaryMessageGap;
        built = column.Value()->TryAddSlot(bar.Value(), barSlot);
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    parts.secondaryMessage = message.Value();
    parts.secondaryBar = bar.Value();
    return Result<SharedPtr<ui::Element>>::Success(column.Value());
}

void ProgressWindowView::Refresh(ItemParts& parts, const ProgressWindowItem& item) noexcept {
    BindItemText(*parts.message, shaper_, item.message, MainFont());
    SetBar(*parts.bar, item.marquee, item.fraction);
    // 정해진 비율만 백분율을 보인다(UE는 늘 보이지만 marquee에 0%는 틀린 값이다).
    const bool showPercent = !item.marquee && percentFormat_.IsValid();
    parts.percent->SetVisibility(showPercent ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (showPercent) {
        const int32 percent = static_cast<int32>(item.fraction * PercentScale);
        BindItemText(*parts.percent, shaper_, Text::Format(percentFormat_, {{"Percent", percent}}),
                     MainFont());
    }

    parts.secondary->SetVisibility(item.hasSecondary ? ui::Visibility::Visible
                                                     : ui::Visibility::Collapsed);
    if (item.hasSecondary) {
        BindItemText(*parts.secondaryMessage, shaper_, item.secondaryMessage, ui::FontStyle{});
        SetBar(*parts.secondaryBar, item.secondaryMarquee, item.secondaryFraction);
    }

    // 취소를 요청한 뒤에는 다시 누를 수 없다(UE GetCancelEnabledState).
    if (parts.cancel) {
        parts.cancel->SetEnabled(!item.cancelRequested);
    }
}

} // namespace rocks::editor
