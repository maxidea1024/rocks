#include "ClothMaskList.h"

#include "../EditorMeshLog.h"
#include "../NoneName.h"
#include "ClothVertexColorPanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.generated.h>
#include <Object/EditorDisplayText.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MaskListEmptyText =
    Loc("MeshEditor.Clothing.Masks.Empty", "No masks available");
constexpr TextLiteral MaskNameColumnText = Loc("MeshEditor.Clothing.Masks.Name", "Name");
constexpr TextLiteral MaskTargetColumnText = Loc("MeshEditor.Clothing.Masks.Target", "Target");
constexpr TextLiteral MaskNameEmptyText =
    Loc("MeshEditor.Clothing.Masks.NameEmpty", "A mask must have a name.");
constexpr TextLiteral MaskNameNoneText =
    Loc("MeshEditor.Clothing.Masks.NameNone", "\"None\" cannot be used as a name.");
constexpr TextLiteral MaskSetTargetText = Loc("MeshEditor.Clothing.Masks.SetTarget", "Set Target");
constexpr TextLiteral MaskSetTargetToolTipText =
    Loc("MeshEditor.Clothing.Masks.SetTargetToolTip", "Choose the target for this mask");
constexpr TextLiteral MaskTargetsText = Loc("MeshEditor.Clothing.Masks.Targets", "Targets");
constexpr TextLiteral MaskCopyFromText =
    Loc("MeshEditor.Clothing.Masks.CopyFrom", "Copy From Mask");
constexpr TextLiteral MaskCopyFromToolTipText =
    Loc("MeshEditor.Clothing.Masks.CopyFromToolTip",
        "Replace this mask with values from another mask on this cloth");
constexpr TextLiteral MaskVertexColorText =
    Loc("MeshEditor.Clothing.Masks.CopyFromVertexColor", "Copy From Vertex Color");
constexpr TextLiteral MaskVertexColorToolTipText =
    Loc("MeshEditor.Clothing.Masks.CopyFromVertexColorToolTip",
        "Replace this mask with values from vertex color channel on sim mesh");
constexpr TextLiteral MaskNoVertexColorToolTipText =
    Loc("MeshEditor.Clothing.Masks.NoVertexColorToolTip",
        "This clothing LOD has no vertex colors. Create it from its section again to read them.");
constexpr TextLiteral MaskSourcesText = Loc("MeshEditor.Clothing.Masks.Sources", "Masks");

// 열 너비다(UE SMaskListRow — 켜기 고정 40, 이름 0.5, 대상 0.3).
constexpr float MaskEnabledColumnWidth = 40.0f;
constexpr float MaskNameColumnShare = 0.5f;
constexpr float MaskTargetColumnShare = 0.3f;

const EnumSchema& WeightTargets() noexcept {
    return GeneratedType<ClothWeightTarget>::Schema();
}

} // namespace

ClothMaskList::ClothMaskList(Allocator& allocator, Args&& args) noexcept
    : ClothList(allocator, Move(args)) {
}

bool ClothMaskList::CanAddMask() const noexcept {
    return State().CanEdit() && State().SelectedLod() != nullptr;
}

void ClothMaskList::AddMask() noexcept {
    if (!CanAddMask()) {
        return;
    }

    const Optional<uint32> mask =
        State().Editing().AddMask(State().ClothIndex(), State().LodIndex());
    if (mask) {
        State().SelectMask(*mask);
        BeginRename(*mask, InputUser());
    }
}

Result<void> ClothMaskList::Describe(uint32 row, RowContent& out) noexcept {
    const ClothSnapshot::Lod* lod = State().SelectedLod();
    if (lod == nullptr || row >= lod->masks.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ClothSnapshot::Mask& mask = lod->masks[row];
    out.enabled = mask.enabled;
    out.canEnable = mask.target != ClothWeightTarget::None;
    const EnumSchema& targets = WeightTargets();
    for (usize index = 0; index < targets.values.Size(); ++index) {
        if (targets.values[index].value == static_cast<int64>(mask.target)) {
            auto name = EnumeratorDisplayName(targets, index);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            out.target = Move(name.Value());
            return State().NameText(mask.name, out.name);
        }
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool ClothMaskList::ValidateName(StringView text, Text& error) const noexcept {
    if (text.IsEmpty()) {
        error = Text(MaskNameEmptyText);
        return false;
    }

    if (IsNoneName(text)) {
        error = Text(MaskNameNoneText);
        return false;
    }

    return true;
}

void ClothMaskList::Rename(uint32 row, StringView name) noexcept {
    (void)State().Editing().RenameMask(State().ClothIndex(), State().LodIndex(), row, name);
    // 고치지 못했으면 칸을 되돌린다.
    Sync();
}

void ClothMaskList::SetEnabledFlag(uint32 row, bool enabled) noexcept {
    (void)State().Editing().SetMaskEnabled(State().ClothIndex(), State().LodIndex(), row, enabled);
    // 고치지 못했으면 체크를 되돌린다.
    Sync();
}

uint32 ClothMaskList::ItemCount() const noexcept {
    const ClothSnapshot::Lod* lod = State().SelectedLod();
    return lod != nullptr ? static_cast<uint32>(lod->masks.Size()) : 0;
}

uint32 ClothMaskList::SelectedItem() const noexcept {
    return State().MaskIndex();
}

void ClothMaskList::SelectItem(uint32 item) noexcept {
    State().SelectMask(item);
}

void ClothMaskList::Delete(uint32 item) noexcept {
    (void)State().Editing().DeleteMask(State().ClothIndex(), State().LodIndex(), item);
}

uint64 ClothMaskList::Owner() const noexcept {
    return static_cast<uint64>(State().ClothIndex()) << 32 | State().LodIndex();
}

TextLiteral ClothMaskList::EmptyText() const noexcept {
    return MaskListEmptyText;
}

Result<SharedPtr<ui::HeaderRow>> ClothMaskList::MakeHeader() noexcept {
    using HeaderResult = Result<SharedPtr<ui::HeaderRow>>;
    auto made = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, Shaper());
    if (!made) {
        return HeaderResult::Failure(made.Error());
    }

    ui::HeaderRow& header = *made.Value();
    if (auto ready = header.Initialize(ui::NormalFontSize); !ready) {
        return HeaderResult::Failure(ready.Error());
    }

    // 행(ClothListRow)이 칸을 이 차례로 놓는다.
    const ui::HeaderColumnArgs columns[] = {
        {.id = "Enabled",
         .sizing = ui::HeaderColumnSizing::Fixed,
         .width = MaskEnabledColumnWidth,
         .sortable = false,
         .hideable = false},
        {.id = "Name",
         .label = Text(MaskNameColumnText),
         .width = MaskNameColumnShare,
         .sortable = false,
         .hideable = false},
        {.id = "Target",
         .label = Text(MaskTargetColumnText),
         .width = MaskTargetColumnShare,
         .sortable = false,
         .hideable = false},
    };
    for (const ui::HeaderColumnArgs& column : columns) {
        if (auto added = header.AddColumn(column); !added) {
            return HeaderResult::Failure(added.Error());
        }
    }

    return HeaderResult::Success(made.Value());
}

// ---- 문맥 메뉴 ----

void ClothMaskList::FillMenu(ui::MenuBuilder& menu) noexcept {
    AddRenameEntry(menu);
    menu.AddSeparator();
    menu.AddSubMenu(
        Text(MaskSetTargetText),
        ui::MenuFill::CreateLambda(
            [this](ui::MenuBuilder& targets) noexcept { return FillTargets(targets); }),
        {.canExecute = Delegate<bool()>::CreateLambda([this]() noexcept { return CanRename(); }),
         .toolTip = Text(MaskSetTargetToolTipText)});
    AddDeleteEntry(menu);
    menu.AddSubMenu(Text(MaskCopyFromText),
                    ui::MenuFill::CreateLambda(
                        [this](ui::MenuBuilder& sources) noexcept { return FillSources(sources); }),
                    {.canExecute = Delegate<bool()>::CreateLambda(
                         [this]() noexcept { return CanRename() && ItemCount() > 1; }),
                     .toolTip = Text(MaskCopyFromToolTipText)});
    menu.AddSubMenu(
        Text(MaskVertexColorText),
        ui::MenuFill::CreateLambda(
            [this](ui::MenuBuilder& colors) noexcept { return FillVertexColors(colors); }),
        {.canExecute = Delegate<bool()>::CreateLambda(
             [this]() noexcept { return CanRename() && HasColors(); }),
         .toolTip = Text(HasColors() ? MaskVertexColorToolTipText : MaskNoVertexColorToolTipText)});
}

Result<void> ClothMaskList::FillTargets(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Text(MaskTargetsText));
    const EnumSchema& targets = WeightTargets();
    for (usize index = 0; index < targets.values.Size(); ++index) {
        auto name = EnumeratorDisplayName(targets, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        const auto target = static_cast<ClothWeightTarget>(targets.values[index].value);
        menu.AddEntry(name.Value(), {.execute = Delegate<void()>::CreateLambda(
                                         [this, target]() noexcept { SetTarget(target); }),
                                     .canExecute = Delegate<bool()>::CreateLambda(
                                         [this]() noexcept { return CanRename(); })});
    }

    return Result<void>::Success();
}

Result<void> ClothMaskList::FillSources(ui::MenuBuilder& menu) noexcept {
    const ClothSnapshot::Lod* lod = State().SelectedLod();
    if (lod == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    menu.BeginSection(Text(MaskSourcesText));
    for (uint32 mask = 0; mask < lod->masks.Size(); ++mask) {
        if (mask == State().MaskIndex()) {
            continue;
        }

        String name(allocator_);
        if (auto read = State().NameText(lod->masks[mask].name, name); !read) {
            return read;
        }

        menu.AddEntry(
            Text::FromValue(name.View()),
            {.execute = Delegate<void()>::CreateLambda([this, mask]() noexcept { CopyFrom(mask); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([this]() noexcept { return CanRename(); })});
    }

    return Result<void>::Success();
}

Result<void> ClothMaskList::FillVertexColors(ui::MenuBuilder& menu) noexcept {
    auto panel = ClothVertexColorPanel::Make(
        allocator_, {.shaper = Shaper(),
                     .platform = PlatformServices(),
                     .onCopy = Delegate<void(ClothColorChannel, float)>::CreateLambda(
                         [this](ClothColorChannel channel, float scale) noexcept {
                             CopyFromVertexColor(channel, scale);
                         })});
    if (!panel) {
        Log::Warning(LogEditorMesh, "The vertex color settings could not be shown: {Error}",
                     ErrorCodeName(panel.Error()));
        return Result<void>::Failure(panel.Error());
    }

    menu.AddWidget(Text(), panel.Value());
    return Result<void>::Success();
}

bool ClothMaskList::HasColors() const noexcept {
    const ClothSnapshot::Lod* lod = State().SelectedLod();
    return lod != nullptr && lod->hasColors;
}

void ClothMaskList::SetTarget(ClothWeightTarget target) noexcept {
    if (IsMenuCurrent() && CanRename()) {
        (void)State().Editing().SetMaskTarget(State().ClothIndex(), State().LodIndex(),
                                              State().MaskIndex(), target);
    }
}

void ClothMaskList::CopyFrom(uint32 mask) noexcept {
    if (IsMenuCurrent() && CanRename()) {
        (void)State().Editing().CopyMask(State().ClothIndex(), State().LodIndex(), mask,
                                         State().MaskIndex());
    }
}

void ClothMaskList::CopyFromVertexColor(ClothColorChannel channel, float scale) noexcept {
    ContextMenu()->Close();
    if (IsMenuCurrent() && CanRename()) {
        (void)State().Editing().CopyMaskFromVertexColor(State().ClothIndex(), State().LodIndex(),
                                                        State().MaskIndex(), channel, scale);
    }
}

} // namespace rocks::editor
