#include "AssetBrowserSourceArea.h"

#include "../AssetBrowserLog.h"
#include "AssetBrowserClipboard.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// UE SContentBrowserSourceTreeArea·SSearchToggleButton 수치다.
constexpr Vec4 HeaderPadding{10.0f, 4.0f, 10.0f, 4.0f};
constexpr Vec4 BodyPadding{0.0f, 1.0f, 0.0f, 0.0f};
constexpr Vec4 SearchPadding{10.0f, 2.0f, 10.0f, 2.0f};
constexpr float ToggleGap = 10.0f;
constexpr Vec4 TogglePadding{4.0f, 4.0f, 4.0f, 4.0f};
constexpr float TreeMargin = 1.0f;
constexpr float EmptyBodyHeight = 88.0f;
constexpr Vec4 EmptyBodyPadding{8.0f, 8.0f, 8.0f, 8.0f};

constexpr TextLiteral SearchToggleToolTipText =
    Loc("AssetBrowser.Sources.SearchToggle.ToolTip", "Expands or collapses the search text box");

} // namespace

AssetBrowserSourceArea::AssetBrowserSourceArea(Allocator& allocator,
                                               SharedPtr<ui::TextShaper> shaper) noexcept
    : SizeBox(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

Result<void> AssetBrowserSourceArea::Initialize(Args&& args) noexcept {
    if (area_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !args.body) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto header = MakeHeader(args.title);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    auto body = MakeBody(args.body, args.emptyText);
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    auto area = SharedPtr<ui::ExpandableArea>::TryMake(allocator_, allocator_, shaper_);
    if (!area) {
        return Result<void>::Failure(area.Error());
    }

    ui::ExpandableAreaStyle style = ui::DefaultExpandableAreaStyle();
    style.headerPadding = HeaderPadding;
    style.bodyPadding = BodyPadding;
    style.border = ui::StyleBrush::Color(ui::ThemeSlot::Panel);
    auto ready = area.Value()->SetStyle(style);
    if (ready) {
        ready =
            area.Value()->Initialize({.header = header.Value(),
                                      .body = body.Value(),
                                      .initiallyCollapsed = !args.expanded,
                                      .bodyBrush = ui::StyleBrush::Color(ui::ThemeSlot::Recessed),
                                      .fillBody = true});
    }

    if (ready) {
        ready = TryAddChild(area.Value());
    }

    if (!ready) {
        return ready;
    }

    area_ = area.Value();
    onSearch_ = Move(args.onSearch);
    onExpansionChanged_ = Move(args.onExpansionChanged);
    area_->SetOnExpansionChanged(ui::ExpandableArea::ExpansionHandler::CreateRaw(
        this, &AssetBrowserSourceArea::HandleExpansion));
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> AssetBrowserSourceArea::MakeHeader(const Text& title) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto toggle = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label =
        ui::MakeStyledLabel(allocator_, shaper_, title, {ui::Typeface::Bold, ui::NormalFontSize});
    if (!row || !toggle || !icon || !label) {
        return Made::Failure(label ? ErrorCode::OutOfMemory : label.Error());
    }

    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto ready = icon.Value()->SetStyleBrush(
        ui::StyleBrush::SvgForeground(ui::icons::Search, ui::icons::Icon16));
    if (ready) {
        ready = toggle.Value()->SetThemeCheckBoxStyle(ui::ToggleButtonCheckBoxStyleName,
                                                      ui::DefaultToggleButtonCheckBoxStyle);
    }

    if (ready) {
        ready = toggle.Value()->TryAddChild(icon.Value());
    }

    if (ready) {
        ready = icon.Value()->SetSlotPlacement({.padding = TogglePadding});
    }

    if (ready) {
        ready = ui::SetTextToolTip(*toggle.Value(), allocator_, shaper_, SearchToggleToolTipText);
    }

    if (ready) {
        ui::StackSlot slot = ui::Fill(1);
        slot.alignment = ui::StackAlignment::Center;
        ready = row.Value()->TryAddSlot(label.Value(), slot);
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(
            toggle.Value(), {.before = ToggleGap, .alignment = ui::StackAlignment::Center});
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    toggle.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState state) noexcept {
            SetSearching(state == ui::CheckState::Checked, toggle_->ActivatingUser());
        }));
    toggle_ = toggle.Value();
    return Made::Success(row.Value());
}

Result<SharedPtr<ui::Element>> AssetBrowserSourceArea::MakeBody(const SharedPtr<ui::Element>& body,
                                                                const Text& emptyText) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, AssetBrowserClipboard());
    if (!column || !row || !search) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = search.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [this](StringView text) noexcept { onSearch_.ExecuteIfBound(text); })});
    if (ready) {
        ready = row.Value()->Construct({.content = search.Value(), .padding = SearchPadding});
    }

    if (ready) {
        ready = row.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Header));
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(row.Value(), {});
    }

    if (ready) {
        ui::StackSlot slot = ui::Fill(1);
        slot.before = TreeMargin;
        slot.after = TreeMargin;
        ready = column.Value()->TryAddSlot(body, slot);
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    row.Value()->SetVisibility(ui::Visibility::Collapsed);
    search_ = search.Value();
    searchRow_ = row.Value();
    content_ = column.Value();
    if (emptyText.IsEmpty()) {
        return Made::Success(content_);
    }

    auto stack = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto empty = MakeEmptyBody(emptyText);
    if (!stack || !empty) {
        return Made::Failure(empty ? stack.Error() : empty.Error());
    }

    ready = stack.Value()->TryAddChild(content_);
    if (ready) {
        ready = stack.Value()->TryAddChild(empty.Value());
    }

    empty_ = empty.Value();
    empty_->SetVisibility(ui::Visibility::Collapsed);
    return ready ? Made::Success(stack.Value()) : Made::Failure(ready.Error());
}

Result<SharedPtr<ui::Element>> AssetBrowserSourceArea::MakeEmptyBody(const Text& text) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto label =
        ui::MakeStyledLabel(allocator_, shaper_, text, {ui::Typeface::Italic, ui::NormalFontSize});
    if (!box || !label) {
        return Made::Failure(label ? box.Error() : label.Error());
    }

    auto ready = label.Value()->SetLayoutOptions(0, text::TextAlignment::Center, true);
    if (ready) {
        ready = box.Value()->SetHeightOverride(EmptyBodyHeight);
    }

    if (ready) {
        ready = box.Value()->TryAddChild(label.Value());
    }

    if (ready) {
        ready = label.Value()->SetSlotPlacement({.padding = EmptyBodyPadding});
    }

    return ready ? Made::Success(box.Value()) : Made::Failure(ready.Error());
}

void AssetBrowserSourceArea::SetEmpty(bool empty) noexcept {
    if (!empty_ || IsEmpty() == empty) {
        return;
    }

    empty_->SetVisibility(empty ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    content_->SetVisibility(empty ? ui::Visibility::Collapsed : ui::Visibility::Visible);
}

bool AssetBrowserSourceArea::IsEmpty() const noexcept {
    return empty_ && empty_->GetVisibility() != ui::Visibility::Collapsed;
}

bool AssetBrowserSourceArea::IsExpanded() const noexcept {
    return area_ && area_->IsExpanded();
}

bool AssetBrowserSourceArea::IsSearching() const noexcept {
    return searchRow_ && searchRow_->GetVisibility() != ui::Visibility::Collapsed;
}

ui::SearchBox* AssetBrowserSourceArea::Search() const noexcept {
    return search_.Get();
}

ui::ExpandableArea* AssetBrowserSourceArea::Area() const noexcept {
    return area_.Get();
}

void AssetBrowserSourceArea::SetSearching(bool searching, uint32 user) noexcept {
    if (!area_ || IsSearching() == searching) {
        return;
    }

    if (auto set =
            toggle_->SetState(searching ? ui::CheckState::Checked : ui::CheckState::Unchecked);
        !set) {
        Log::Warning(LogAssetBrowser, "The folder search button could not change ({Error})",
                     ErrorCodeName(set.Error()));
    }

    if (searching) {
        searchRow_->SetVisibility(ui::Visibility::Visible);
        area_->SetExpanded(true);
        ui::Application* app = ui::Application::Find(*this);
        if (app == nullptr) {
            return;
        }

        if (auto focused = app->SetFocus(user, *search_); !focused) {
            Log::Warning(LogAssetBrowser, "The folder search box could not take focus ({Error})",
                         ErrorCodeName(focused.Error()));
        }

        return;
    }

    // 글을 먼저 비우고 알린 뒤 감춘다(감춘 검색이 트리를 거르지 않는다). SetText는 기다리던
    // 바뀜도 버린다.
    if (auto cleared = search_->SetText(StringView()); !cleared) {
        Log::Warning(LogAssetBrowser, "The folder search text could not be cleared ({Error})",
                     ErrorCodeName(cleared.Error()));
    }

    searchRow_->SetVisibility(ui::Visibility::Collapsed);
    onSearch_.ExecuteIfBound(StringView());
}

void AssetBrowserSourceArea::HandleExpansion(bool expanded) noexcept {
    if (!expanded) {
        SetSearching(false, 0);
    }

    onExpansionChanged_.ExecuteIfBound(expanded);
}

} // namespace rocks::editor
