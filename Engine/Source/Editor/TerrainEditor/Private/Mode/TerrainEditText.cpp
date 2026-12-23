// 지형 편집 모드의 화면 글(Docs/Design/Terrain 7.9.4절).
#include "TerrainEditText.h"

#include <Localization/Loc.h>

namespace rocks {

namespace {

constexpr TextLiteral EditBlockNoLevel =
    Loc("TerrainEditor.Blocked.NoLevel", "Open a level to edit terrain.");
constexpr TextLiteral EditBlockTryout =
    Loc("TerrainEditor.Blocked.Tryout", "Terrain cannot be edited during a Tryout.");
constexpr TextLiteral EditBlockNoTerrain =
    Loc("TerrainEditor.Blocked.NoTerrain", "There is no terrain in the level. Create one first.");
constexpr TextLiteral EditBlockNoOwner =
    Loc("TerrainEditor.Blocked.NoOwner",
        "The Terrain actor that owns this terrain is not loaded, so components cannot be added or "
        "deleted. Load the level that contains it.");

constexpr TextLiteral NewNoticeFileSize =
    Loc("TerrainEditor.New.FileSizeChanged",
        "The heightmap file now has a different size, so the terrain size was chosen again. Check "
        "it and import again.");
constexpr TextLiteral NewNoticeFailed =
    Loc("TerrainEditor.New.CreateFailed",
        "The terrain could not be created. The Output Log has the details.");

constexpr TextLiteral NewToolNameText = Loc("TerrainEditor.Tool.New", "New");
constexpr TextLiteral NewToolTipText =
    Loc("TerrainEditor.Tool.New.Description", "Create or import a new terrain.");
constexpr TextLiteral SelectToolNameText = Loc("TerrainEditor.Tool.Select", "Select");
constexpr TextLiteral SelectToolTipText =
    Loc("TerrainEditor.Tool.Select.Description",
        "Select terrain components to limit later tools, or to edit their details.");
constexpr TextLiteral AddToolNameText = Loc("TerrainEditor.Tool.Add", "Add");
constexpr TextLiteral AddToolTipText =
    Loc("TerrainEditor.Tool.Add.Description",
        "Add new components to the terrain. A green outline shows where they can be added.");
constexpr TextLiteral DeleteToolNameText = Loc("TerrainEditor.Tool.Delete", "Delete");
constexpr TextLiteral DeleteToolTipText =
    Loc("TerrainEditor.Tool.Delete.Description",
        "Delete the selected terrain components, or the ones under the brush.");

} // namespace

Text TerrainEditBlockText(TerrainEditBlock block) noexcept {
    switch (block) {
    case TerrainEditBlock::NoLevel:
        return Text(EditBlockNoLevel);
    case TerrainEditBlock::Tryout:
        return Text(EditBlockTryout);
    case TerrainEditBlock::NoTerrain:
        return Text(EditBlockNoTerrain);
    case TerrainEditBlock::NoOwner:
        return Text(EditBlockNoOwner);
    case TerrainEditBlock::None:
        break;
    }

    return Text();
}

Text TerrainNewNoticeText(TerrainNewNotice notice) noexcept {
    switch (notice) {
    case TerrainNewNotice::FileSizeChanged:
        return Text(NewNoticeFileSize);
    case TerrainNewNotice::CreateFailed:
        return Text(NewNoticeFailed);
    case TerrainNewNotice::None:
        break;
    }

    return Text();
}

Text TerrainToolName(TerrainToolKind kind) noexcept {
    switch (kind) {
    case TerrainToolKind::New:
        return Text(NewToolNameText);
    case TerrainToolKind::Select:
        return Text(SelectToolNameText);
    case TerrainToolKind::Add:
        return Text(AddToolNameText);
    case TerrainToolKind::Delete:
        return Text(DeleteToolNameText);
    }

    return Text();
}

Text TerrainToolDescription(TerrainToolKind kind) noexcept {
    switch (kind) {
    case TerrainToolKind::New:
        return Text(NewToolTipText);
    case TerrainToolKind::Select:
        return Text(SelectToolTipText);
    case TerrainToolKind::Add:
        return Text(AddToolTipText);
    case TerrainToolKind::Delete:
        return Text(DeleteToolTipText);
    }

    return Text();
}

} // namespace rocks
