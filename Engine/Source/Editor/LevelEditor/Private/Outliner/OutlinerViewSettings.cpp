#include "OutlinerView.h"

#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"

#include <Config/ConfigContext.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Worlds/EditorWorldView.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>

// Outliner 본체의 현재 폴더와 보기 설정이다(Docs/Design/RocksStrata 46.6절 — UE FActorBrowsingMode·
// SSceneOutliner 설정 단추): 새 Actor가 들어갈 폴더 정하기, 모두 펼치고 접기, 빈 폴더 감추기.
namespace rocks::editor {

namespace {

// 단추·메뉴 글이다(UE ActorBrowsingMode.cpp·SSceneOutliner.cpp).
constexpr TextLiteral SettingsToolTipText = Loc("Outliner.Settings.ToolTip", "Outliner settings");
constexpr TextLiteral ExpandAllText = Loc("Outliner.Settings.ExpandAll", "Expand All");
constexpr TextLiteral ExpandAllToolTipText =
    Loc("Outliner.Settings.ExpandAll.ToolTip", "Expand all items in the hierarchy");
constexpr TextLiteral CollapseAllText = Loc("Outliner.Settings.CollapseAll", "Collapse All");
constexpr TextLiteral CollapseAllToolTipText =
    Loc("Outliner.Settings.CollapseAll.ToolTip", "Collapse all items in the hierarchy");
constexpr TextLiteral HideEmptyFoldersText =
    Loc("Outliner.Settings.HideEmptyFolders", "Hide Empty Folders");
constexpr TextLiteral HideEmptyFoldersToolTipText =
    Loc("Outliner.Settings.HideEmptyFolders.ToolTip", "When enabled, hides all empty folders.");
constexpr TextLiteral MakeCurrentText = Loc("Outliner.CurrentFolder.Make", "Make Current Folder");
constexpr TextLiteral MakeCurrentToolTipText =
    Loc("Outliner.CurrentFolder.Make.ToolTip", "New actors you create will appear in this folder");
constexpr TextLiteral ClearCurrentText =
    Loc("Outliner.CurrentFolder.Clear", "Clear Current Folder");
constexpr TextLiteral ClearCurrentToolTipText =
    Loc("Outliner.CurrentFolder.Clear.ToolTip", "New actors you create will appear at the root");
// World 고르기다(UE FActorMode::BuildWorldPickerMenu).
constexpr TextLiteral WorldsHeadingText = Loc("Outliner.Settings.Worlds", "Worlds");
constexpr TextLiteral AutoWorldText = Loc("Outliner.Settings.Worlds.Auto", "Auto");
constexpr TextLiteral AutoWorldToolTipText =
    Loc("Outliner.Settings.Worlds.Auto.ToolTip",
        "Automatically pick the world to display based on context.");
constexpr TextLiteral ChooseWorldToolTipText =
    Loc("Outliner.Settings.Worlds.Choose.ToolTip", "Display actors for this world.");

constexpr Vec2 SettingsIconSize{16.0f, 16.0f};

} // namespace

ui::MenuAnchor* OutlinerView::SettingsButton() const noexcept {
    return settings_.Get();
}

Result<SharedPtr<ui::MenuAnchor>> OutlinerView::MakeSettingsButton() noexcept {
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    if (!icon || !anchor) {
        return Result<SharedPtr<ui::MenuAnchor>>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(SettingsIconSize);
    auto ready = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Settings, SettingsIconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready = anchor.Value()->Construct({.content = icon.Value(),
                                           .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                               this, &OutlinerView::MakeSettingsMenu),
                                           .placement = ui::MenuPlacement::BelowRight});
    }

    if (ready) {
        ready = anchor.Value()->SetStyle(ui::SimpleButtonStyle());
    }

    if (ready) {
        ready = anchor.Value()->SetContentPadding(OutlinerBarButtonPadding);
        anchor.Value()->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*anchor.Value(), allocator_, shaper_, SettingsToolTipText);
    }

    return ready ? Move(anchor) : Result<SharedPtr<ui::MenuAnchor>>::Failure(ready.Error());
}

Result<SharedPtr<ui::Element>> OutlinerView::MakeSettingsMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *settings_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    OutlinerView* self = this;
    const auto hasLevel = [self]() noexcept { return self->worldSource_.IsOpen(); };
    ui::MenuBuilder menu(context.Value(), settings_.Get());
    menu.AddEntry(Text(ExpandAllText),
                  {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                       WarnOutlinerFailure(self->tree_->ExpandAll(), "expand all items");
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda(hasLevel),
                   .toolTip = Text(ExpandAllToolTipText)});
    menu.AddEntry(Text(CollapseAllText), {.execute = Delegate<void()>::CreateLambda(
                                              [self]() noexcept { self->tree_->CollapseAll(); }),
                                          .canExecute = Delegate<bool()>::CreateLambda(hasLevel),
                                          .toolTip = Text(CollapseAllToolTipText)});
    menu.AddSeparator();
    menu.AddEntry(Text(HideEmptyFoldersText),
                  {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                       self->SetHideEmptyFolders(!self->preferences_.Values().hideEmptyFolders);
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->preferences_.Values().hideEmptyFolders; }),
                   .check = ui::MenuCheckKind::Check,
                   .toolTip = Text(HideEmptyFoldersToolTipText)});
    FillWorldChoices(menu);
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

void OutlinerView::FillWorldChoices(ui::MenuBuilder& menu) noexcept {
    if (worldView_ == nullptr) {
        return;
    }

    EditorWorldView* view = worldView_;
    menu.BeginSection(Text(WorldsHeadingText));
    const auto add = [&menu, view](Text label, const TextLiteral& toolTip, EditorWorldChoice choice,
                                   usize player = 0) noexcept {
        menu.AddEntry(
            label, {.execute = Delegate<void()>::CreateLambda(
                        [view, choice, player]() noexcept { view->Choose(choice, player); }),
                    .isChecked = Delegate<bool()>::CreateLambda([view, choice, player]() noexcept {
                        return view->Choice() == choice && (choice != EditorWorldChoice::Tryout ||
                                                            view->ChosenPlayer() == player);
                    }),
                    .check = ui::MenuCheckKind::Radio,
                    .toolTip = Text(toolTip)});
    };
    add(Text(AutoWorldText), AutoWorldToolTipText, EditorWorldChoice::Auto);
    if (view->EditorSource().IsOpen()) {
        String name(allocator_);
        EditLevelName(name);
        add(Text::Format(OutlinerWorldLabelText, {{"Level", Text::FromValue(name.View())}}),
            ChooseWorldToolTipText, EditorWorldChoice::Editor);
    }

    for (usize player = 0; player < view->TryoutCount(); ++player) {
        if (const World* world = view->TryoutSourceAt(player).GetWorld(); world != nullptr) {
            add(MakeTryoutWorldLabel(view->PlayerCount(), player, Text::FromValue(world->Name())),
                ChooseWorldToolTipText, EditorWorldChoice::Tryout, player);
        }
    }
}

void OutlinerView::AttachPreferences() noexcept {
    // 설정 문맥이 없으면(셸 밖 시험) 자기 값을 쓴다. 붙이지 못한 까닭은 붙이기가 로그에 남긴다.
    if (menuContext_.settings != nullptr) {
        (void)preferences_.Attach(*menuContext_.settings, platform::PhysicalFileSystem());
    }

    WarnOutlinerFailure(model_.SetHideEmptyFolders(preferences_.Values().hideEmptyFolders),
                        "apply the empty folder setting");
}

void OutlinerView::SetHideEmptyFolders(bool hide) noexcept {
    // 저장하지 못해도 이번 실행의 값은 바뀐다(쓰기가 값을 먼저 적용하고 까닭을 로그에 남긴다). 메뉴
    // 표시와 트리가 어긋나지 않게 설정의 지금 값을 따른다.
    (void)preferences_.SetHideEmptyFolders(hide);
    // 미룬 다시 만들기가 있으면 앞 모델의 것이다.
    FlushRebuild();
    WarnOutlinerFailure(model_.SetHideEmptyFolders(preferences_.Values().hideEmptyFolders),
                        "apply the empty folder setting");
    if (tree_) {
        tree_->Refresh();
        // 검색 중이면 새로 맞는 폴더도 다 보이게 한다(다시 만들기·검색과 같다).
        if (model_.IsFiltering()) {
            WarnOutlinerFailure(tree_->ExpandAll(), "expand the matching folders");
        }

        SyncTreeSelection();
        UpdateFooter();
    }
}

bool OutlinerView::IsCurrentFolder(const Guid& folder) const noexcept {
    return folder != Guid{} && document_ != nullptr &&
           ActorFolders::Current(*document_, model_.Folders()) == folder;
}

void OutlinerView::OnCurrentFolderChanged(const EditDocument&) noexcept {
    // 다시 만들기가 밀려 있으면 그때 행을 다시 묶는다. 항목은 그대로라 목록은 행을 다시 묶지 않는다
    // — 행마다 표시를 맞춘다.
    if (rebuildPending_ || !tree_) {
        return;
    }

    for (usize i = 0; i < tree_->ChildCount(); ++i) {
        if (auto* row = ui::ElementCast<OutlinerRow>(tree_->ChildAt(i))) {
            row->UpdateCurrentMark();
        }
    }
}

void OutlinerView::SetCurrentFolder(const Guid& folder) noexcept {
    const WorldDocument* document = worldSource_.Document();
    if (document == nullptr) {
        return;
    }

    WarnOutlinerCommand(OutlinerFolderActions::SetCurrent(Target(), document->Revision(), folder),
                        folder == Guid{} ? "clear the current folder" : "set the current folder");
}

void OutlinerView::FillCurrentFolder(ui::MenuBuilder& menu) noexcept {
    if (!worldSource_.IsOpen()) {
        return;
    }

    OutlinerView* self = this;
    const uint32 only = OnlySelectedFolder();
    if (only != OutlinerNoItem) {
        const Guid folder = model_.Item(only).folder;
        const bool canMake = !IsCurrentFolder(folder);
        menu.AddEntry(Text(MakeCurrentText),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, folder]() noexcept { self->SetCurrentFolder(folder); }),
                       .canExecute = Delegate<bool()>::CreateLambda([self, canMake]() noexcept {
                           return canMake && self->AllowsStructure();
                       }),
                       .toolTip = Text(MakeCurrentToolTipText)});
    }

    const bool canClear =
        document_ != nullptr && ActorFolders::Current(*document_, model_.Folders()) != Guid{};
    menu.AddEntry(
        Text(ClearCurrentText),
        {.execute =
             Delegate<void()>::CreateLambda([self]() noexcept { self->SetCurrentFolder(Guid{}); }),
         .canExecute = Delegate<bool()>::CreateLambda([canClear]() noexcept { return canClear; }),
         .toolTip = Text(ClearCurrentToolTipText)});
}

} // namespace rocks::editor
