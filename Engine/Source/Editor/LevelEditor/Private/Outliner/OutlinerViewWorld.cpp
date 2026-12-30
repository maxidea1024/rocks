#include "OutlinerView.h"

#include "../LevelEditorLog.h"
#include "OutlinerViewWarnings.h"
#include "../Viewport/LevelViewportTracker.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorFramework/Worlds/EditorWorldView.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <World/World.h>

// Outliner 본체의 World 줄 부분이다(Docs/Design/RocksStrata/41-WorldSettingsPanel.ko.md 41.4절 —
// UE FWorldTreeItem): 이름, 클래스 아이콘, 두 번 누르기, 문맥 메뉴 Hierarchy 묶음.
namespace rocks::editor {

namespace {

// World Settings 메뉴 항목 아이콘이다(Settings 메뉴 항목과 같은 그림 — UE
// LevelEditor.WorldProperties.Tab).
constexpr ui::VectorImageKey OutlinerWorldSettingsIcon =
    ui::VectorImageKey::FromPath("Toolbar/WorldSettings");
} // namespace

void OutlinerView::LevelName(String& out) const noexcept {
    out.Clear();
    if (const World* world = worldSource_.GetWorld(); ShowsTryout() && world != nullptr) {
        if (!out.TryAssign(world->Name())) {
            Log::Warning(LogLevelEditor, "The World row name could not be stored");
        }

        return;
    }

    EditLevelName(out);
}

Text OutlinerView::WorldLabelText() const noexcept {
    const Text level = Text::FromValue(model_.WorldLabel());
    return ShowsTryout()
               ? MakeTryoutWorldLabel(worldView_->PlayerCount(), worldView_->ShownPlayer(), level)
               : Text::Format(OutlinerWorldLabelText, {{"Level", level.Clone()}});
}

Text MakeTryoutWorldLabel(usize players, usize player, const Text& level) noexcept {
    if (players < 2) {
        return Text::Format(OutlinerTryoutWorldLabelText, {{"Level", level.Clone()}});
    }

    return Text::Format(
        OutlinerTryoutPlayerWorldLabelText,
        {{"Level", level.Clone()}, {"Number", Text::Integer(static_cast<int64>(player))}});
}

void OutlinerView::EditLevelName(String& out) const noexcept {
    out.Clear();
    String path(allocator_);
    if (!session_.LevelPath(path)) {
        return;
    }

    auto parsed = ParseLogicalPath(allocator_, path.View());
    if (!parsed) {
        // 색인 경로는 늘 검증한 경로다(계약 위반) — 원인을 남기고 경로 전체를 보인다(셸
        // ShellLevels::LevelName과 같다).
        Log::Warning(LogLevelEditor, "The level path could not be parsed ({Error}): {Path}",
                     ErrorCodeName(parsed.Error()), path.View());
        if (!out.TryAssign(path.View())) {
            Log::Warning(LogLevelEditor, "The World row name could not be stored");
        }

        return;
    }

    if (!out.TryAssign(parsed.Value().Name())) {
        Log::Warning(LogLevelEditor, "The World row name could not be stored");
    }
}

ui::VectorImageKey OutlinerView::ClassIcon(TypeId type) noexcept {
    return classIcons_.Find(worldSource_.Types(), type);
}

bool OutlinerView::IsOnlyWorldSelected() const noexcept {
    return tree_ && tree_->SelectedKeys().Size() == 1 &&
           tree_->SelectedKeys()[0] == OutlinerWorldItemKey && model_.HasWorldItem();
}

void OutlinerView::FillWorldSection(ui::MenuBuilder& menu) noexcept {
    // World 줄 하나를 골랐을 때만이다(UE FillDefaultContextBaseMenu — 고른 항목 하나의
    // GenerateContextMenu).
    if (!IsOnlyWorldSelected()) {
        return;
    }

    OutlinerView* self = this;
    menu.AddEntry(
        Text(OutlinerBrowseToWorldText),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->BrowseToWorld(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanBrowseToWorld(); }),
         .icon = ui::icons::BrowseContent});
    menu.AddEntry(Text(OutlinerOpenWorldSettingsText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->OpenWorldSettings(); }),
                   .icon = OutlinerWorldSettingsIcon});
}

bool OutlinerView::CanBrowseToWorld() const noexcept {
    // 저장된 레벨만이다(UE CanBrowseToAsset — 색인에 있는 패키지).
    const AssetId level = session_.LevelId();
    return !ShowsTryout() && menuContext_.browsing != nullptr && menuContext_.assets != nullptr &&
           level != AssetId{} && menuContext_.assets->Service().Index().FindById(level).IsOk();
}

void OutlinerView::BrowseToWorld() noexcept {
    if (!CanBrowseToWorld()) {
        return;
    }

    const AssetId level[] = {session_.LevelId()};
    if (auto shown = menuContext_.browsing->ShowAssets(level); !shown) {
        Log::Warning(LogLevelEditor, "The Outliner could not browse to the level asset ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void OutlinerView::OpenWorldSettings() noexcept {
    if (extensions_ == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The Outliner cannot open World Settings without the shell extensions");
        return;
    }

    if (auto opened = extensions_->OpenPanel(ShellWorldSettingsPanelId); !opened) {
        Log::Warning(LogLevelEditor, "The World Settings panel could not be opened ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

void OutlinerView::OnItemDoubleClicked(uint64 key) noexcept {
    // World 줄 → World Settings(UE SWorldTreeLabel::HandleDoubleClick).
    if (key == OutlinerWorldItemKey) {
        if (model_.HasWorldItem()) {
            OpenWorldSettings();
        }

        return;
    }

    // 폴더 줄 → 펼치고 접는다(46.5절 — UE STreeView 기본).
    const uint32 index = model_.FindByKey(key);
    if (model_.IsFolder(index)) {
        WarnOutlinerFailure(tree_->SetExpanded(key, !tree_->IsExpanded(key)),
                            "expand or collapse the folder");
        return;
    }

    // 레벨 스크립트는 뷰포트에 볼 자리가 없다. 그 파일을 연다(LevelScript 11.10절).
    if (model_.IsLevelScript(index)) {
        EditLevelScript();
        return;
    }

    // Actor 줄 → 모든 레벨 viewport가 선택에 맞춘다(37.15절 3 — UE FActorBrowsingMode::
    // OnItemDoubleClick의 MoveViewportCamerasToActor, 첫 누름이 이미 그 줄을 골랐다).
    if (index != OutlinerNoItem) {
        worldSource_.RequestFrameSelection();
    }
}

} // namespace rocks::editor
