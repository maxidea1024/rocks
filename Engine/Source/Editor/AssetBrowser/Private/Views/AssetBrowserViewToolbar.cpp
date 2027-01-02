#include "../AssetBrowserLog.h"
#include "AssetBrowserClipboard.h"
#include "AssetBrowserTexts.h"
#include "AssetBrowserView.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/ShellContentSaving.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextLabel.h>

// 에셋 보기 위의 도구 막대와 아래 막대다(Docs/Design/RocksStrata 22.5.1절).
namespace rocks::editor {

namespace {

// 도구 막대 판의 여백과, 막대 왼쪽 간격이다(UE SContentBrowser Construct).
constexpr Vec4 BarPanelPadding{3.0f, 4.0f, 3.0f, 4.0f};
constexpr float BarIndent = 5.0f;
// 막대 안쪽 여백, 부품 좌우 여백, 줄 높이와 줄 사이다(UE "ContentBrowser.ToolBar").
constexpr Vec4 BarInnerPadding{4.0f, 2.0f, 4.0f, 2.0f};
constexpr float BarItemGap = 2.0f;
constexpr float BarRowHeight = 24.0f;
constexpr float BarRowGap = 4.0f;
// 검색 상자의 폭이다(UE ContentBrowserMenus의 SWidgetSizeSwitcher).
constexpr float SearchMinimumWidth = 180.0f;
constexpr float SearchMaximumWidth = 640.0f;
// 오른쪽 위 단추(배치 단추·설정)의 자리다.
constexpr float BarEndTop = 2.0f;
constexpr float SettingsGap = 5.0f;
// 아래 막대다: 위 간격, 판 여백, 글 좌우 여백.
constexpr float FooterGap = 2.0f;
constexpr Vec4 FooterPanelPadding{3.0f, 3.0f, 3.0f, 3.0f};
constexpr float FooterTextPadding = 4.0f;

constexpr Vec2 ToolIconSize{16, 16};
// 그림만 있는 단추의 그림 둘레 여백이다(단순 버튼 여백에 더한다).
constexpr Vec4 ToolIconPadding{2.0f, 1.0f, 2.0f, 1.0f};
constexpr Vec4 FilterIconPadding{1.0f, 0.0f, 1.0f, 0.0f};

constexpr TextLiteral SettingsText = Loc("AssetBrowser.Settings", "Settings");
constexpr TextLiteral SaveAllText = Loc("AssetBrowser.SaveAll", "Save All");
constexpr TextLiteral SaveAllToolTipText =
    Loc("AssetBrowser.SaveAll.ToolTip", "Save all modified assets.");
constexpr TextLiteral BackToolTipText = Loc("AssetBrowser.Back.ToolTip", "Back to {Folder}");
constexpr TextLiteral ForwardToolTipText =
    Loc("AssetBrowser.Forward.ToolTip", "Forward to {Folder}");
constexpr TextLiteral FiltersToolTipText =
    Loc("AssetBrowser.Filters.ToolTip", "Choose which asset types to show.");
constexpr TextLiteral ManageSectionText = Loc("AssetBrowser.Settings.Manage", "Manage");
constexpr TextLiteral LockText = Loc("AssetBrowser.Settings.Lock", "Lock Asset Browser");
constexpr TextLiteral UnlockText = Loc("AssetBrowser.Settings.Unlock", "Unlock Asset Browser");
constexpr TextLiteral LockToolTipText =
    Loc("AssetBrowser.Lock.ToolTip",
        "Toggle lock. If locked, this browser will ignore Browse to Asset requests.");

void WarnToolbarFailure(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

ui::StackSlot BarItemSlot() noexcept {
    return {.before = BarItemGap, .after = BarItemGap, .alignment = ui::StackAlignment::Center};
}

ui::StackSlot BarFillSlot() noexcept {
    ui::StackSlot slot = BarItemSlot();
    slot.rule = ui::StackSizeRule::Fill;
    return slot;
}

Result<SharedPtr<ui::Frame>> MakeToolIcon(Allocator& allocator, ui::VectorImageKey icon) noexcept {
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!image) {
        return image;
    }

    image.Value()->SetDesiredSize(ToolIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto set = image.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(icon, ToolIconSize));
    return set ? Move(image) : Result<SharedPtr<ui::Frame>>::Failure(set.Error());
}

// 줄 높이를 정한 도구 줄이다.
Result<SharedPtr<ui::Element>> MakeToolRow(Allocator& allocator,
                                           const SharedPtr<ui::HorizontalStack>& row) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!box) {
        return Made::Failure(box.Error());
    }

    auto ready = box.Value()->SetHeightOverride(BarRowHeight);
    if (ready) {
        ready = box.Value()->TryAddChild(row);
    }

    return ready ? Made::Success(box.Value()) : Made::Failure(ready.Error());
}

} // namespace

Result<SharedPtr<ui::Element>> AssetBrowserView::MakeBarPanel(const SharedPtr<ui::Element>& content,
                                                              Vec4 padding) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto panel = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Made::Failure(panel.Error());
    }

    auto ready = panel.Value()->Construct({.content = content, .padding = padding});
    if (ready) {
        // 서랍은 바탕을 스스로 칠한다(UE bIsDrawer — 막대 바탕이 없다).
        ready = panel.Value()->SetStyleBrush(barEnd_ ? ui::StyleBrush::None()
                                                     : ui::StyleBrush::Color(ui::ThemeSlot::Panel));
    }

    return ready ? Made::Success(panel.Value()) : Made::Failure(ready.Error());
}

Result<SharedPtr<ui::ActionButton>>
AssetBrowserView::MakeToolButton(ui::ActionButtonKind kind, ui::VectorImageKey icon,
                                 const Text& label, Delegate<void()>&& clicked) noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return button;
    }

    auto ready = button.Value()->Initialize(
        {.kind = kind, .text = label.Clone(), .icon = icon, .onClicked = Move(clicked)});
    return ready ? Move(button) : Result<SharedPtr<ui::ActionButton>>::Failure(ready.Error());
}

Result<SharedPtr<ui::MenuAnchor>> AssetBrowserView::MakeSettingsButton() noexcept {
    using Made = Result<SharedPtr<ui::MenuAnchor>>;
    // 톱니만 보인다(44.4.5절). 이름은 툴팁과 접근 이름이다.
    auto icon = MakeToolIcon(allocator_, ui::icons::Settings);
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    if (!icon || !anchor) {
        return Made::Failure(icon ? anchor.Error() : icon.Error());
    }

    auto ready = anchor.Value()->Construct({.content = icon.Value()});
    if (ready) {
        ready = anchor.Value()->SetStyle(ui::SimpleButtonStyle());
    }

    if (ready) {
        ready = anchor.Value()->SetContentPadding(ToolIconPadding);
        anchor.Value()->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    }

    if (ready) {
        ready = anchor.Value()->SetAccessibility(SettingsText, {}, ui::AccessibleBehavior::Custom,
                                                 ui::AccessibleBehavior::Auto, false);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*anchor.Value(), allocator_, shaper_, SettingsText);
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    anchor.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &AssetBrowserView::MakeSettingsMenu));
    anchor.Value()->SetPlacement(ui::MenuPlacement::BelowRight);
    return anchor;
}

Result<SharedPtr<ui::MenuAnchor>> AssetBrowserView::MakeFilterButton() noexcept {
    using Made = Result<SharedPtr<ui::MenuAnchor>>;
    auto icon = MakeToolIcon(allocator_, ui::icons::Filter);
    auto button = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Made::Failure(icon ? button.Error() : icon.Error());
    }

    // UE "SimpleComboButtonWithIcon": 단순 콤보의 버튼을 아이콘 단추의 것으로 바꾼 모양이다.
    ui::ComboBoxStyle style = ui::DefaultSimpleComboBoxStyle();
    style.comboButton.button = ui::SimpleButtonStyle();
    style.contentPadding = FilterIconPadding;
    auto ready = button.Value()->Construct({.content = icon.Value(),
                                            .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                                this, &AssetBrowserView::MakeFiltersMenu)});
    if (ready) {
        ready = button.Value()->SetComboStyle(style);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, FiltersToolTipText);
    }

    return ready ? Made::Success(button.Value()) : Made::Failure(ready.Error());
}

Result<SharedPtr<ui::Element>> AssetBrowserView::MakePathRow() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    AssetBrowserView* self = this;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto add = MakeAddButton();
    auto save =
        MakeToolButton(ui::ActionButtonKind::Default, ui::icons::SaveAll, SaveAllText,
                       Delegate<void()>::CreateLambda([self]() noexcept { self->SaveModified(); }));
    auto back =
        MakeToolButton(ui::ActionButtonKind::Simple, ui::icons::CircleArrowLeft, {},
                       Delegate<void()>::CreateLambda([self]() noexcept { (void)self->Back(); }));
    auto forward = MakeToolButton(
        ui::ActionButtonKind::Simple, ui::icons::CircleArrowRight, {},
        Delegate<void()>::CreateLambda([self]() noexcept { (void)self->Forward(); }));
    auto path = SharedPtr<ui::Breadcrumb>::TryMake(allocator_, allocator_, shaper_);
    if (!row || !path) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    const Result<SharedPtr<ui::ActionButton>>* const buttons[] = {&add, &save, &back, &forward};
    for (const auto* button : buttons) {
        if (!*button) {
            return Made::Failure(button->Error());
        }
    }

    auto ready = path.Value()->Initialize(ui::NormalFontSize);
    if (ready) {
        ready = ui::SetTextToolTip(*save.Value(), allocator_, shaper_, SaveAllToolTipText);
    }

    save.Value()->SetEnabled(saving_ != nullptr);
    path.Value()->SetOnCrumbClicked(
        Delegate<void(uint64)>::CreateLambda([self](uint64 key) noexcept {
            self->Navigate(key == AssetBrowserAllViewKey ? AssetBrowserNoFolder
                                                         : self->model_.FindFolderByViewKey(key),
                           true);
        }));
    path.Value()->SetCrumbMenu(
        ui::Breadcrumb::CrumbMenu::CreateRaw(this, &AssetBrowserView::MakePathMenu));
    const SharedPtr<ui::Element> fixed[] = {add.Value(), save.Value(), back.Value(),
                                            forward.Value()};
    for (const SharedPtr<ui::Element>& part : fixed) {
        if (ready) {
            ready = row.Value()->TryAddSlot(part, BarItemSlot());
        }
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(path.Value(), BarFillSlot());
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    add_ = add.Value();
    back_ = back.Value();
    forward_ = forward.Value();
    path_ = path.Value();
    return MakeToolRow(allocator_, row.Value());
}

Result<SharedPtr<ui::Element>> AssetBrowserView::MakePathMenu(usize crumb) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    ui::MenuAnchor* const anchor = path_->DelimiterButton(crumb);
    if (anchor == nullptr) {
        return Made::Failure(ErrorCode::NotFound);
    }

    const uint64 parent = path_->CrumbData(crumb);
    const uint32 count = FolderChildCount(parent);
    if (count == 0) {
        return Made::Failure(ErrorCode::NotFound);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *anchor);
    if (!context) {
        return Made::Failure(context.Error());
    }

    AssetBrowserView* self = this;
    ui::MenuBuilder menu(context.Value(), anchor);
    for (uint32 index = 0; index < count; ++index) {
        // 메뉴가 열린 동안 폴더가 사라질 수 있어 키로 찾는다(없어졌으면 Navigate가 알린다).
        const uint64 key = FolderChildKey(parent, index);
        menu.AddEntry(FolderText(model_.FindFolderByViewKey(key)),
                      {.execute = Delegate<void()>::CreateLambda([self, key]() noexcept {
                           if (const uint32 folder = self->model_.FindFolderByViewKey(key);
                               folder != AssetBrowserNoFolder) {
                               self->Navigate(folder, true);
                           }
                       }),
                       .icon = AssetFolderIcon});
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>> AssetBrowserView::MakeSearchRow() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    AssetBrowserView* self = this;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto filters = MakeFilterButton();
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, AssetBrowserClipboard());
    auto lock = MakeToolButton(
        ui::ActionButtonKind::Simple, ui::icons::Unlock, {},
        Delegate<void()>::CreateLambda([self]() noexcept { self->SetLocked(!self->locked_); }));
    if (!row || !search) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    if (!filters || !lock) {
        return Made::Failure(filters ? lock.Error() : filters.Error());
    }

    auto ready = search.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [self](StringView text) noexcept { self->SetSearch(text); })});
    if (ready) {
        ready = ui::SetTextToolTip(*lock.Value(), allocator_, shaper_, LockToolTipText);
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(filters.Value(), BarItemSlot());
    }

    if (ready) {
        ui::StackSlot slot = BarFillSlot();
        slot.minSize = SearchMinimumWidth;
        slot.maxSize = SearchMaximumWidth;
        ready = row.Value()->TryAddSlot(search.Value(), slot);
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(lock.Value(), BarItemSlot());
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    filters_ = filters.Value();
    search_ = search.Value();
    lock_ = lock.Value();
    return MakeToolRow(allocator_, row.Value());
}

Result<SharedPtr<ui::Element>> AssetBrowserView::MakeToolbar() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto rows = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto inner = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto settingsBox = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!bar || !rows || !inner || !settingsBox) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    auto first = MakePathRow();
    auto second = MakeSearchRow();
    auto settings = MakeSettingsButton();
    if (!first || !second || !settings) {
        return Made::Failure(!first ? first.Error() : !second ? second.Error() : settings.Error());
    }

    auto ready = rows.Value()->TryAddSlot(first.Value(), {});
    if (ready) {
        ready = rows.Value()->TryAddSlot(second.Value(), {.before = BarRowGap});
    }

    if (ready) {
        ready = inner.Value()->Construct({.content = rows.Value(), .padding = BarInnerPadding});
    }

    if (ready) {
        ready = inner.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (ready) {
        ready = bar.Value()->TryAddSlot(inner.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .before = BarIndent,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (ready && barEnd_) {
        ready = bar.Value()->TryAddSlot(
            barEnd_, {.crossBefore = BarEndTop, .alignment = ui::StackAlignment::Start});
    }

    if (ready) {
        ready = settingsBox.Value()->SetHeightOverride(BarRowHeight);
    }

    if (ready) {
        ready = settingsBox.Value()->TryAddChild(settings.Value());
    }

    if (ready) {
        ready =
            bar.Value()->TryAddSlot(settingsBox.Value(), {.before = SettingsGap,
                                                          .crossBefore = BarEndTop,
                                                          .alignment = ui::StackAlignment::Start});
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    settings_ = settings.Value();
    return MakeBarPanel(bar.Value(), BarPanelPadding);
}

Result<void> AssetBrowserView::AddFooter(ui::VerticalStack& column,
                                         const SharedPtr<ui::TextLabel>& label) noexcept {
    auto inner = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!inner) {
        return Result<void>::Failure(inner.Error());
    }

    // 도구 막대와 같은 안쪽 여백에 부품 여백과 글 여백을 더한다.
    Vec4 padding = BarInnerPadding;
    padding.x += BarItemGap + FooterTextPadding;
    padding.z += BarItemGap + FooterTextPadding;
    auto ready = inner.Value()->Construct({.content = label, .padding = padding});
    if (ready) {
        ready = inner.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (!ready) {
        return ready;
    }

    auto panel = MakeBarPanel(inner.Value(), FooterPanelPadding);
    return panel ? column.TryAddSlot(panel.Value(), {.before = FooterGap})
                 : Result<void>::Failure(panel.Error());
}

void AssetBrowserView::UpdateHistoryButtons() noexcept {
    const bool hasBack = historyIndex_ > 0;
    const bool hasForward = historyIndex_ + 1 < history_.Size();
    back_->SetEnabled(hasBack);
    forward_->SetEnabled(hasForward);
    // 갈 곳이 없으면 툴팁도 없다(UE GetHistoryBackTooltip·GetHistoryForwardTooltip).
    const auto describe = [this](ui::ActionButton& button, const TextLiteral& pattern,
                                 bool available, usize index) noexcept {
        if (!available) {
            WarnToolbarFailure(button.SetToolTipFactory({}), "clear the history tooltip");
            return;
        }

        bool found = false;
        const uint32 folder = ResolveFolderKey(history_[index].View(), found);
        const Text tip =
            Text::Format(pattern, {{"Folder", FolderText(found ? folder : AssetBrowserNoFolder)}});
        WarnToolbarFailure(ui::SetTextToolTip(button, allocator_, shaper_, tip),
                           "set the history tooltip");
    };
    describe(*back_, BackToolTipText, hasBack, hasBack ? historyIndex_ - 1 : 0);
    describe(*forward_, ForwardToolTipText, hasForward, historyIndex_ + 1);
}

void AssetBrowserView::SaveModified() noexcept {
    // 바뀐 레벨과 에셋을 묻고 저장한다(UE OnSaveClicked — SaveDirtyPackages).
    if (saving_ != nullptr) {
        saving_->ConfirmSaveDirty(ShellContentSaving::Continuation::CreateLambda([]() noexcept {}));
    }
}

void AssetBrowserView::SetLocked(bool locked) noexcept {
    if (locked_ == locked) {
        return;
    }

    locked_ = locked;
    WarnToolbarFailure(lock_->SetIcon(locked_ ? ui::icons::Lock : ui::icons::Unlock),
                       "show the lock state");
}

void AssetBrowserView::AddLockMenu(ui::MenuBuilder& menu) noexcept {
    AssetBrowserView* self = this;
    menu.BeginSection(ManageSectionText);
    menu.AddEntry(locked_ ? UnlockText : LockText,
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->SetLocked(!self->locked_); }),
                   .icon = locked_ ? ui::icons::Lock : ui::icons::Unlock,
                   .toolTip = Text(LockToolTipText)});
}

} // namespace rocks::editor
