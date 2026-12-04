#include "BrowserDetails.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogDetails{"UiDemo.BrowserDetails"};
// 머리 형식 아이콘 크기다.
constexpr Vec2 DetailsIdentityIconSize{32, 32};
// 격자 보기 식별자(펼침 저장 키 앞)다.
constexpr StringView DetailsViewId = "ContentBrowserDetails";

// 실패한 결과를 원인과 함께 경고한다(버리지 않는다 — 조용한 실패 금지).
void WarnDetails(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogDetails, "The details panel could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

BrowserDetails::BrowserDetails(Allocator& allocator, GalleryContext& context,
                               SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), context_(context), shaper_(Move(shaper)) {
}

Result<void> BrowserDetails::Initialize() noexcept {
    const Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText};
    auto source = SharedPtr<BrowserDetailsSource>::TryMake(allocator_, allocator_, shaper_,
                                                           clipboard, context_.colorThemes);
    auto grid = SharedPtr<PropertyGrid>::TryMake(allocator_, allocator_, shaper_, clipboard);
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto title = MakeText(context_, "No selection", NormalBoldFont);
    auto identity = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto actions = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto actionButtons = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto actionSpacer = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto actionStatus = MakeText(context_, "", SmallFont, ColorRef::FromTheme(ThemeSlot::White25));
    auto reimport = MakeTextButton(context_, "Reimport", DefaultButtonStyle());
    auto findSource = MakeTextButton(context_, "Find Source", DefaultButtonStyle());
    if (const ErrorCode failed =
            FirstError(source, grid, stack, title, identity, icon, actions, actionButtons,
                       actionSpacer, actionStatus, reimport, findSource);
        failed != ErrorCode::None) {
        return Result<void>::Failure(failed);
    }

    source_ = source.Value();
    grid_ = grid.Value();
    stack_ = stack.Value();
    title_ = title.Value();
    title_->SetClipToBounds(true);
    icon_ = icon.Value();
    icon_->SetDesiredSize(DetailsIdentityIconSize);
    actions_ = actions.Value();
    actionStatus_ = actionStatus.Value();
    actionStatus_->SetClipToBounds(true);
    source_->SetGrid(grid_.Get());
    auto ready = grid_->Initialize({.source = source_.Get(), .viewId = DetailsViewId});
    if (ready) {
        ready =
            identity.Value()->TryAddSlot(icon_, {.after = 8, .alignment = StackAlignment::Center});
    }

    if (ready) {
        ready = identity.Value()->TryAddSlot(title_, Fill(1));
    }

    if (ready) {
        ready = stack_->TryAddSlot(identity.Value(), {.before = 8, .after = 8, .crossBefore = 10});
    }

    if (ready) {
        ready = stack_->TryAddSlot(grid_, Fill(1));
    }

    reimport.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept {
        WarnDetails(
            context_.text.SetText(*actionStatus_, "Reimport simulated (showcase)", SmallFont),
            "show the reimport status");
    }));
    findSource.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept {
        WarnDetails(context_.text.SetText(*actionStatus_, "No source file (showcase)", SmallFont),
                    "show the source file status");
    }));
    if (ready) {
        ready = actionSpacer.Value()->SetStyleBrush(StyleBrush::None());
    }

    if (ready) {
        ready = actionButtons.Value()->TryAddSlot(actionSpacer.Value(), Fill(1));
    }

    if (ready) {
        ready = actionButtons.Value()->TryAddSlot(reimport.Value(), {.after = 5});
    }

    if (ready) {
        ready = actionButtons.Value()->TryAddSlot(findSource.Value(), {});
    }

    if (ready) {
        ready =
            actions.Value()->TryAddSlot(actionStatus.Value(), {.crossBefore = 6, .crossAfter = 6});
    }

    if (ready) {
        ready = actions.Value()->TryAddSlot(
            actionButtons.Value(), {.before = 5, .after = 5, .crossBefore = 6, .crossAfter = 6});
    }

    if (ready) {
        ready = stack_->TryAddSlot(actions.Value(), {});
    }

    if (ready) {
        ready = TryAddChild(stack_);
    }

    if (!ready) {
        return ready;
    }

    return Show(nullptr, {}, 0);
}

Result<void> BrowserDetails::Show(const BrowserItem* item, StringView path, usize count) noexcept {
    StringBuilder<> title(allocator_);
    if (count > 1) {
        if (auto formatted = title.TryAppendFormat("{} items selected", count); !formatted) {
            return formatted;
        }
    } else if (auto appended = title.TryAppend(item ? item->name.View() : "No selection");
               !appended) {
        return appended;
    }

    auto result = context_.text.SetText(*title_, title.View(), NormalBoldFont);
    actions_->SetVisibility(item && !item->folder ? Visibility::Visible : Visibility::Collapsed);
    if (result) {
        result = context_.text.SetText(*actionStatus_, "", SmallFont);
    }

    icon_->SetVisibility(item ? Visibility::HitTestInvisible : Visibility::Collapsed);
    if (result && item) {
        result = icon_->SetStyleBrush(
            StyleBrush::Svg(item->type->icon, DetailsIdentityIconSize, item->type->tint));
    }

    if (result) {
        result = source_->SetItem(item, path);
    }

    if (result) {
        result = grid_->Refresh();
    }

    return result;
}

PropertyGrid* BrowserDetails::Grid() const noexcept {
    return grid_.Get();
}

const BrowserDetailsSource& BrowserDetails::Source() const noexcept {
    return *source_;
}

Vec2 BrowserDetails::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> BrowserDetails::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return stack_ ? stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::ui::gallery
