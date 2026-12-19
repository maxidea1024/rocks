#include "OutlinerView.h"

#include "../LevelEditorLog.h"
#include "../Placement/PlacementCatalog.h"
#include "../Viewport/LevelViewportTracker.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>

// Outliner 본체의 World 줄 부분이다(Docs/Design/RocksStrata/41-WorldSettingsPanel.ko.md 41.4절 —
// UE FWorldTreeItem): 이름, 클래스 아이콘, 두 번 누르기, 문맥 메뉴 Hierarchy 묶음.
namespace rocks::editor {

namespace {

// World Settings 메뉴 항목 아이콘이다(Settings 메뉴 항목과 같은 그림 — UE
// LevelEditor.WorldProperties.Tab).
constexpr ui::VectorImageKey OutlinerWorldSettingsIcon =
    ui::VectorImageKey::FromPath("Toolbar/WorldSettings");
// 타입 등록부가 없거나 찾지 못한 Actor의 아이콘 이름이다(PlacementCatalog 표의 첫 이름).
constexpr StringView OutlinerFallbackClassIcon = "Actor";

} // namespace

void OutlinerView::LevelName(String& out) const noexcept {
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
    if (const StringView* known = classIcons_.Find(type)) {
        return PlacementCatalog::ClassIconKey(*known);
    }

    // 찾지 못한 경우는 기억하지 않는다(다음 행이 다시 찾는다 — 잠시의 실패를 굳히지 않는다).
    // Warning은 한 번이다(행마다 되풀이하지 않는다).
    const auto fallback = [this](StringView reason, ErrorCode error) noexcept {
        if (!classIconWarned_) {
            classIconWarned_ = true;
            Log::Warning(LogLevelEditor,
                         "The Outliner could not find an actor class icon ({Reason}: {Error}); "
                         "the Actor icon is shown",
                         reason, ErrorCodeName(error));
        }

        return PlacementCatalog::ClassIconKey(OutlinerFallbackClassIcon);
    };
    TypeRegistry* types = session_.Types();
    if (types == nullptr) {
        return fallback("no type registry", ErrorCode::NotReady);
    }

    if (type == TypeId{}) {
        return fallback("unknown actor type", ErrorCode::NotFound);
    }

    PlacementCatalog catalog(allocator_, *types);
    auto found = catalog.ClassIconName(type);
    if (!found) {
        return fallback("class lookup", found.Error());
    }

    // 기억하지 못해도 이번 행은 그린다(다음 행이 다시 찾는다).
    if (!classIcons_.Insert(type, found.Value())) {
        Log::Warning(LogLevelEditor, "The Outliner could not remember a class icon");
    }

    return PlacementCatalog::ClassIconKey(found.Value());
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
    return menuContext_.browsing != nullptr && menuContext_.assets != nullptr &&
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

    // Actor 줄 → 모든 레벨 viewport가 선택에 맞춘다(37.15절 3 — UE FActorBrowsingMode::
    // OnItemDoubleClick의 MoveViewportCamerasToActor, 첫 누름이 이미 그 줄을 골랐다).
    if (viewports_ != nullptr && model_.FindByKey(key) != OutlinerNoItem) {
        viewports_->FrameSelectionInAll();
    }
}

} // namespace rocks::editor
