// 파일의 경로를 치거나 고르는 칸(Docs/Design/Terrain 7.9.6절, 8.9.8절, 8.10.6절).
#include "TerrainPathCell.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Move.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/ErrorHint.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr float PathCellGap = 4;

constexpr TextLiteral PathCellHint =
    Loc("TerrainEditor.Panel.File.Hint", "(Please specify a file)");
constexpr TextLiteral PathCellBrowse = Invariant("...");

// 좁은 칸에서도 경로 전체를 볼 수 있다.
Result<void> SetPathToolTip(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                            StringView path, ui::EditableTextBox& box) noexcept {
    return ui::SetTextToolTip(box, allocator, shaper,
                              path.IsEmpty() ? Text(PathCellHint) : Text::FromValue(path));
}

Result<void> AddPathHint(Allocator& allocator, const editor::InspectorRowUi& ui,
                         TerrainPathCell& cell) noexcept {
    auto hint = SharedPtr<ui::ErrorHint>::TryMake(allocator, allocator, ui.shaper);
    if (!hint) {
        return Result<void>::Failure(hint.Error());
    }

    auto made = hint.Value()->Initialize();
    if (made) {
        made = cell.box->SetErrorReporter(hint.Value());
    }

    return made ? cell.line->TryAddSlot(hint.Value(), {.alignment = ui::StackAlignment::Center})
                : Move(made);
}

} // namespace

Result<TerrainPathCell> MakeTerrainPathCell(Allocator& allocator, const editor::InspectorRowUi& ui,
                                            TerrainPathCell::Args&& args) noexcept {
    using Made = Result<TerrainPathCell>;
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, ui.shaper, ui.platform,
                                                       false);
    auto browse = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, ui.shaper, Text(PathCellBrowse), ui.fontSize);
    if (!line || !box || !browse || !label) {
        return Made::Failure(!line     ? line.Error()
                             : !box    ? box.Error()
                             : !browse ? browse.Error()
                                       : label.Error());
    }

    TerrainPathCell cell{
        .line = Move(line.Value()), .box = Move(box.Value()), .browse = Move(browse.Value())};
    auto made = cell.box->Initialize(args.path, ui.fontSize);
    if (made) {
        made = cell.box->Editor().SetHintText(Text(PathCellHint));
    }

    if (made) {
        made = SetPathToolTip(allocator, ui.shaper, args.path, *cell.box);
    }

    if (made && args.showsError) {
        made = AddPathHint(allocator, ui, cell);
    }

    if (made) {
        made = cell.browse->Construct({.content = label.Value(),
                                       .horizontalAlignment = ui::StackAlignment::Center,
                                       .verticalAlignment = ui::StackAlignment::Center,
                                       .onClicked = Move(args.onBrowse)});
    }

    if (made) {
        made = ui::SetTextToolTip(*cell.browse, allocator, ui.shaper, args.browseTip);
    }

    if (made) {
        made = cell.line->TryAddSlot(
            cell.box, {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = cell.line->TryAddSlot(
            cell.browse, {.before = PathCellGap, .alignment = ui::StackAlignment::Center});
    }

    return made ? Made::Success(Move(cell)) : Made::Failure(made.Error());
}

Result<void> ShowTerrainPath(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                             StringView path, String& shown, ui::EditableTextBox& box) noexcept {
    if (path == shown.View()) {
        return Result<void>::Success();
    }

    auto synced = shown.TryAssign(path);
    if (synced) {
        synced = box.Editor().SetText(shown.View());
    }

    return synced ? SetPathToolTip(allocator, shaper, shown.View(), box) : Move(synced);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
