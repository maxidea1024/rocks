#include "ClothDataList.h"

#include "../NoneName.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ClothListEmptyText =
    Loc("MeshEditor.Clothing.Data.Empty", "No Assets Available");
constexpr TextLiteral ClothDeleteLodText =
    Loc("MeshEditor.Clothing.Data.DeleteLod", "Delete LOD{ClothLod}");
constexpr TextLiteral ClothRebuildMasksText =
    Loc("MeshEditor.Clothing.Data.RebuildMasks", "Rebuild Asset Parameter Masks");
constexpr TextLiteral ClothRebuildMasksToolTipText =
    Loc("MeshEditor.Clothing.Data.RebuildMasksToolTip",
        "Takes the parameter masks in LOD0 and creates masks in all lower LODs to match, casting "
        "those parameter masks to the new mesh.");
constexpr TextLiteral ClothNameEmptyText =
    Loc("MeshEditor.Clothing.Data.NameEmpty", "Clothing data must have a name.");
constexpr TextLiteral ClothNameNoneText =
    Loc("MeshEditor.Clothing.Data.NameNone", "\"None\" cannot be used as a name.");

} // namespace

ClothDataList::ClothDataList(Allocator& allocator, Args&& args) noexcept
    : ClothList(allocator, Move(args)) {
}

Result<void> ClothDataList::Describe(uint32 row, RowContent& out) noexcept {
    const Array<ClothSnapshot::Cloth>& cloths = State().Snapshot().cloths;
    return row < cloths.Size() ? State().NameText(cloths[row].name, out.name)
                               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool ClothDataList::ValidateName(StringView text, Text& error) const noexcept {
    const StringView name = text.TrimAscii();
    if (name.IsEmpty()) {
        error = Text(ClothNameEmptyText);
        return false;
    }

    if (IsNoneName(name)) {
        error = Text(ClothNameNoneText);
        return false;
    }

    return true;
}

void ClothDataList::Rename(uint32 row, StringView name) noexcept {
    (void)State().Editing().RenameCloth(row, name);
    // 실제 이름이 지금과 같거나 고치지 못했으면 문서가 바뀌지 않으므로 칸을 되돌린다.
    Sync();
}

uint32 ClothDataList::ItemCount() const noexcept {
    return static_cast<uint32>(State().Snapshot().cloths.Size());
}

uint32 ClothDataList::SelectedItem() const noexcept {
    return State().ClothIndex();
}

void ClothDataList::SelectItem(uint32 item) noexcept {
    State().SelectCloth(item);
}

void ClothDataList::Delete(uint32 item) noexcept {
    (void)State().Editing().DeleteCloth(item);
}

TextLiteral ClothDataList::EmptyText() const noexcept {
    return ClothListEmptyText;
}

void ClothDataList::FillMenu(ui::MenuBuilder& menu) noexcept {
    AddRenameEntry(menu);
    menu.AddSeparator();
    AddDeleteEntry(menu);
    const ClothSnapshot::Cloth* cloth = State().SelectedCloth();
    if (cloth != nullptr && cloth->lods.Size() >= 2) {
        menu.AddEntry(
            ClothDeleteLodText.Format({{"ClothLod", static_cast<uint32>(cloth->lods.Size() - 1)}}),
            {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                 if (IsMenuCurrent() && CanDelete()) {
                     (void)State().Editing().DeleteLastLod(State().ClothIndex());
                 }
             }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([this]() noexcept { return CanDelete(); })});
    }

    menu.AddEntry(Text(ClothRebuildMasksText),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       if (IsMenuCurrent() && CanRebuildMasks()) {
                           (void)State().Editing().RebuildMasks(State().ClothIndex());
                       }
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return CanRebuildMasks(); }),
                   .toolTip = Text(ClothRebuildMasksToolTipText)});
}

bool ClothDataList::CanRebuildMasks() const noexcept {
    const ClothSnapshot::Cloth* cloth = State().SelectedCloth();
    return CanDelete() && cloth != nullptr && cloth->lods.Size() >= 2;
}

} // namespace rocks::editor
