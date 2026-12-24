#include "ClothCreatePanel.h"

#include "../EditorMeshLog.h"
#include "ClothFieldRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Inspector/InspectorObjectEntryBox.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 범주와 칸의 글이다(UE FSkeletalMeshClothBuildParams의 범주·속성 이름과 도움말).
constexpr TextLiteral ClothCreateTargetText = Loc("MeshEditor.ClothCreate.Target", "Target");
constexpr TextLiteral ClothCreateBasicText = Loc("MeshEditor.ClothCreate.Basic", "Basic");
constexpr TextLiteral ClothCreateCollisionText =
    Loc("MeshEditor.ClothCreate.Collision", "Collision");
constexpr TextLiteral ClothCreateTargetAssetText =
    Loc("MeshEditor.ClothCreate.TargetAsset", "Target Asset");
constexpr TextLiteral ClothCreateTargetAssetToolTipText =
    Loc("MeshEditor.ClothCreate.TargetAssetToolTip", "Target asset when importing LODs");
constexpr TextLiteral ClothCreateTargetLodText =
    Loc("MeshEditor.ClothCreate.TargetLod", "Target LOD");
constexpr TextLiteral ClothCreateTargetLodToolTipText =
    Loc("MeshEditor.ClothCreate.TargetLodToolTip", "Target LOD to import to when importing LODs");
constexpr TextLiteral ClothCreateRemapText =
    Loc("MeshEditor.ClothCreate.RemapParameters", "Remap Parameters");
constexpr TextLiteral ClothCreateRemapToolTipText =
    Loc("MeshEditor.ClothCreate.RemapParametersToolTip",
        "If reimporting, this will map the old LOD parameters to the new LOD mesh. If adding a new "
        "LOD this will map the parameters from the preceeding LOD.");
constexpr TextLiteral ClothCreateNameText = Loc("MeshEditor.ClothCreate.Name", "Asset Name");
constexpr TextLiteral ClothCreateNameToolTipText =
    Loc("MeshEditor.ClothCreate.NameToolTip", "Name of the clothing asset");
constexpr TextLiteral ClothCreateRemoveText =
    Loc("MeshEditor.ClothCreate.RemoveFromMesh", "Remove from Mesh");
constexpr TextLiteral ClothCreateRemoveToolTipText =
    Loc("MeshEditor.ClothCreate.RemoveFromMeshToolTip",
        "Whether or not to leave this section behind (if driving a mesh with itself). Enable this "
        "if driving a high poly mesh with a low poly");
constexpr TextLiteral ClothCreatePhysicsText =
    Loc("MeshEditor.ClothCreate.PhysicsAsset", "Physics Asset");
constexpr TextLiteral ClothCreatePhysicsToolTipText =
    Loc("MeshEditor.ClothCreate.PhysicsAssetToolTip",
        "Physics asset to extract collisions from, note this will only extract spheres and "
        "capsules, as that is what the simulation supports.");

// 대상 콤보다(UE FClothCreateSettingsCustomization).
constexpr TextLiteral ClothCreateAssetsText =
    Loc("MeshEditor.ClothCreate.AvailableAssets", "Available Assets");
constexpr TextLiteral ClothCreateLodsText =
    Loc("MeshEditor.ClothCreate.AvailableLods", "Available LODs");
constexpr TextLiteral ClothCreatePickAssetText =
    Loc("MeshEditor.ClothCreate.PickAsset", "Select target clothing...");
constexpr TextLiteral ClothCreatePickAssetToolTipText = Loc(
    "MeshEditor.ClothCreate.PickAssetToolTip", "Select this clothing as the target to import to.");
constexpr TextLiteral ClothCreateLodNeedsAssetText =
    Loc("MeshEditor.ClothCreate.LodNeedsAsset", "Select an Asset");
constexpr TextLiteral ClothCreatePickLodText =
    Loc("MeshEditor.ClothCreate.PickLod", "Select a LOD");
constexpr TextLiteral ClothCreateLodText = Loc("MeshEditor.ClothCreate.Lod", "LOD {ClothLod}");
constexpr TextLiteral ClothCreateReplaceLodText =
    Loc("MeshEditor.ClothCreate.ReplaceLod", "Replace LOD {ClothLod}");
constexpr TextLiteral ClothCreateReplaceLodToolTipText =
    Loc("MeshEditor.ClothCreate.ReplaceLodToolTip",
        "Replace the simulation mesh in LOD {ClothLod} of {Name} with this section.");
constexpr TextLiteral ClothCreateAddLodText =
    Loc("MeshEditor.ClothCreate.AddLod", "Add LOD {ClothLod}");
constexpr TextLiteral ClothCreateAddLodToolTipText =
    Loc("MeshEditor.ClothCreate.AddLodToolTip", "Use the selected section to add a new LOD");

// Create 단추다(UE SCreateClothingSettingsPanel).
constexpr TextLiteral ClothCreateButtonText = Loc("MeshEditor.ClothCreate.Create", "Create");
constexpr TextLiteral ClothCreateClothToolTipText =
    Loc("MeshEditor.ClothCreate.CreateToolTip", "Create new clothing asset from selected section.");
constexpr TextLiteral ClothCreateLodToolTipText =
    Loc("MeshEditor.ClothCreate.CreateLodToolTip",
        "Create new simulation mesh for the specified asset and LOD.");
constexpr TextLiteral ClothCreateLodDisabledToolTipText =
    Loc("MeshEditor.ClothCreate.CreateLodDisabledToolTip",
        "Select an asset and LOD level to create a simulation mesh.");

// UE 크기와 여백이다(MinDesiredWidth 300, Padding 2).
constexpr float ClothCreateMinWidth = 300.0f;
constexpr float ClothCreatePadding = 2.0f;
constexpr float ClothCreateHeadingGap = 4.0f;

} // namespace

ClothCreatePanel::ClothCreatePanel(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator), args_(allocator) {
}

ClothCreatePanel::~ClothCreatePanel() noexcept {
    // 메뉴 함수는 이 판을 가리킨다.
    if (targetCombo_) {
        targetCombo_->DisconnectMenu();
    }

    if (lodCombo_) {
        lodCombo_->DisconnectMenu();
    }
}

Result<SharedPtr<ClothCreatePanel>> ClothCreatePanel::Make(Allocator& allocator,
                                                           Args&& args) noexcept {
    using PanelResult = Result<SharedPtr<ClothCreatePanel>>;
    if (!args.ui.shaper || !args.onCreate.IsBound()) {
        return PanelResult::Failure(ErrorCode::InvalidArgument);
    }

    auto panel = SharedPtr<ClothCreatePanel>::TryMake(allocator, allocator);
    if (!panel) {
        return PanelResult::Failure(panel.Error());
    }

    panel.Value()->args_ = Move(args);
    if (auto built = panel.Value()->Build(); !built) {
        return PanelResult::Failure(built.Error());
    }

    return PanelResult::Success(Move(panel.Value()));
}

Result<void> ClothCreatePanel::Build() noexcept {
    const bool lod = args_.kind == Kind::Lod;
    auto made = lod ? AddTargetRows() : Result<void>::Success();
    if (made) {
        made = AddHeading(Text(ClothCreateBasicText));
    }

    if (made && !lod) {
        made = AddNameRow();
    }

    if (made) {
        made =
            AddCheckRow(Text(ClothCreateRemoveText), Text(ClothCreateRemoveToolTipText), remove_);
    }

    if (made && !lod) {
        made = AddPhysicsRow();
    }

    if (made) {
        made = AddCreateRow();
    }

    if (made) {
        Sync();
    }

    return made;
}

Result<void> ClothCreatePanel::AddHeading(const Text& text) noexcept {
    auto label = ui::MakeStyledLabel(allocator_, args_.ui.shaper, text,
                                     {.typeface = ui::Typeface::Bold, .size = ui::SmallFontSize});
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    return TryAddSlot(label.Value(), {.before = ClothCreateHeadingGap,
                                      .after = ClothCreatePadding,
                                      .crossBefore = ClothCreateHeadingGap});
}

Result<SharedPtr<ui::ComboButton>> ClothCreatePanel::MakeCombo(
    const Text& text, SharedPtr<ui::TextLabel>& label,
    Result<SharedPtr<ui::Element>> (ClothCreatePanel::*makeMenu)() noexcept) noexcept {
    using ComboResult = Result<SharedPtr<ui::ComboButton>>;
    auto shown = ui::MakePlainLabel(allocator_, args_.ui.shaper, text, ui::NormalFontSize);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!shown || !combo) {
        return ComboResult::Failure(!shown ? shown.Error() : combo.Error());
    }

    ClothCreatePanel* self = this;
    auto constructed = combo.Value()->Construct(
        {.content = shown.Value(),
         .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
             [self, makeMenu]() noexcept { return (self->*makeMenu)(); })});
    if (!constructed) {
        return ComboResult::Failure(constructed.Error());
    }

    label = shown.Value();
    return combo;
}

Result<void> ClothCreatePanel::AddTargetRows() noexcept {
    auto target =
        MakeCombo(Text(ClothCreatePickAssetText), targetText_, &ClothCreatePanel::MakeTargetMenu);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    targetCombo_ = target.Value();
    auto lod =
        MakeCombo(Text(ClothCreateLodNeedsAssetText), lodText_, &ClothCreatePanel::MakeLodMenu);
    if (!lod) {
        return Result<void>::Failure(lod.Error());
    }

    lodCombo_ = lod.Value();
    auto made = AddHeading(Text(ClothCreateTargetText));
    if (made) {
        made = AddClothFieldRow(
            *this, allocator_, args_.ui.shaper, Text(ClothCreateTargetAssetText),
            Text(ClothCreateTargetAssetToolTipText), SharedPtr<ui::Element>(targetCombo_));
    }

    if (made) {
        made = AddClothFieldRow(*this, allocator_, args_.ui.shaper, Text(ClothCreateTargetLodText),
                                Text(ClothCreateTargetLodToolTipText),
                                SharedPtr<ui::Element>(lodCombo_));
    }

    if (made) {
        made = AddCheckRow(Text(ClothCreateRemapText), Text(ClothCreateRemapToolTipText), remap_);
    }

    return made;
}

Result<void> ClothCreatePanel::AddNameRow() noexcept {
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, args_.ui.shaper,
                                                       args_.ui.platform, false);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    if (auto ready = box.Value()->Initialize(args_.name.View(), ui::NormalFontSize); !ready) {
        return ready;
    }

    name_ = box.Value();
    return AddClothFieldRow(*this, allocator_, args_.ui.shaper, Text(ClothCreateNameText),
                            Text(ClothCreateNameToolTipText), SharedPtr<ui::Element>(name_), true);
}

Result<void> ClothCreatePanel::AddCheckRow(const Text& text, const Text& toolTip,
                                           SharedPtr<ui::CheckBox>& box) noexcept {
    auto made = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    box = made.Value();
    return AddClothFieldRow(*this, allocator_, args_.ui.shaper, text, toolTip,
                            SharedPtr<ui::Element>(box));
}

Result<void> ClothCreatePanel::AddPhysicsRow() noexcept {
    ClothCreatePanel* self = this;
    auto box = InspectorObjectEntryBox::Make(
        allocator_, args_.ui,
        {.allowedType = ObjectTypeIdOf<rocks::PhysicsAsset>(),
         .current = Delegate<ObjectHandle()>::CreateLambda(
             [self]() noexcept { return self->args_.physicsAsset; }),
         .onChanged =
             Delegate<void(ObjectHandle)>::CreateLambda([self](ObjectHandle asset) noexcept {
                 self->args_.physicsAsset = asset;
                 if (auto shown = self->physics_->Refresh(); !shown) {
                     Log::Warning(LogEditorMesh,
                                  "The chosen physics asset could not be shown: {Error}",
                                  ErrorCodeName(shown.Error()));
                 }
             })});
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    physics_ = box.Value();
    auto made = AddHeading(Text(ClothCreateCollisionText));
    if (!made) {
        return made;
    }

    return AddClothFieldRow(*this, allocator_, args_.ui.shaper, Text(ClothCreatePhysicsText),
                            Text(ClothCreatePhysicsToolTipText), SharedPtr<ui::Element>(physics_),
                            true);
}

Result<void> ClothCreatePanel::AddCreateRow() noexcept {
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, args_.ui.shaper, Text(ClothCreateButtonText),
                                    ui::NormalFontSize);
    if (!button || !label) {
        return Result<void>::Failure(!button ? button.Error() : label.Error());
    }

    ClothCreatePanel* self = this;
    auto made = button.Value()->Construct(
        {.content = label.Value(),
         .horizontalAlignment = ui::StackAlignment::Center,
         .verticalAlignment = ui::StackAlignment::Center,
         .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { self->Create(); })});
    if (!made) {
        return made;
    }

    create_ = button.Value();
    return TryAddSlot(create_, {.before = ClothCreateHeadingGap,
                                .after = ClothCreatePadding,
                                .crossAfter = ClothCreatePadding,
                                .alignment = ui::StackAlignment::End});
}

Result<SharedPtr<ui::Element>> ClothCreatePanel::MakeTargetMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.ui.shaper, *targetCombo_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), targetCombo_.Get());
    menu.BeginSection(Text(ClothCreateAssetsText));
    ClothCreatePanel* self = this;
    for (uint32 cloth = 0; cloth < args_.targets.Size(); ++cloth) {
        menu.AddEntry(args_.targets[cloth].name,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, cloth]() noexcept { self->SelectTarget(cloth); }),
                       .toolTip = Text(ClothCreatePickAssetToolTipText)});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>> ClothCreatePanel::MakeLodMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!target_.HasValue()) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.ui.shaper, *lodCombo_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), lodCombo_.Get());
    menu.BeginSection(Text(ClothCreateLodsText));
    const Target& target = args_.targets[target_.Value()];
    ClothCreatePanel* self = this;
    // 마지막은 끝에 더하기다.
    for (uint32 lod = 0; lod <= target.lodCount; ++lod) {
        const bool replace = lod < target.lodCount;
        menu.AddEntry((replace ? ClothCreateReplaceLodText : ClothCreateAddLodText)
                          .Format({{"ClothLod", lod}}),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, lod]() noexcept { self->SelectTargetLod(lod); }),
                       .toolTip = replace ? ClothCreateReplaceLodToolTipText.Format(
                                                {{"ClothLod", lod}, {"Name", target.name}})
                                          : Text(ClothCreateAddLodToolTipText)});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void ClothCreatePanel::SelectTarget(uint32 cloth) noexcept {
    if (cloth >= args_.targets.Size() || (target_.HasValue() && target_.Value() == cloth)) {
        return;
    }

    target_ = cloth;
    targetLod_.Reset();
    Sync();
}

void ClothCreatePanel::SelectTargetLod(uint32 clothLod) noexcept {
    if (!target_.HasValue() || clothLod > args_.targets[target_.Value()].lodCount) {
        return;
    }

    targetLod_ = clothLod;
    Sync();
}

bool ClothCreatePanel::CanCreate() const noexcept {
    return args_.kind == Kind::Cloth || (target_.HasValue() && targetLod_.HasValue());
}

Text ClothCreatePanel::CreateToolTip() const noexcept {
    if (args_.kind == Kind::Cloth) {
        return Text(ClothCreateClothToolTipText);
    }

    return Text(CanCreate() ? ClothCreateLodToolTipText : ClothCreateLodDisabledToolTipText);
}

void ClothCreatePanel::Sync() noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args_.ui.shaper;
    Result<void> shown = Result<void>::Success();
    if (args_.kind == Kind::Lod) {
        const Target* target = target_.HasValue() ? &args_.targets[target_.Value()] : nullptr;
        shown = target != nullptr
                    ? ui::BindPlainLabel(*targetText_, shaper, target->name, ui::NormalFontSize)
                    : Result<void>::Success();
        if (shown && targetLod_.HasValue()) {
            shown = ui::BindPlainLabel(
                *lodText_, shaper, ClothCreateLodText.Format({{"ClothLod", targetLod_.Value()}}),
                ui::NormalFontSize);
        } else if (shown) {
            shown = ui::BindPlainLabel(
                *lodText_, shaper,
                Text(target != nullptr ? ClothCreatePickLodText : ClothCreateLodNeedsAssetText),
                ui::NormalFontSize);
        }

        lodCombo_->SetEnabled(target != nullptr);
    }

    if (shown) {
        shown = ui::SetTextToolTip(*create_, allocator_, shaper, CreateToolTip());
    }

    if (!shown) {
        Log::Warning(LogEditorMesh, "The clothing creation settings could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    create_->SetEnabled(CanCreate());
}

void ClothCreatePanel::Create() noexcept {
    if (!CanCreate()) {
        return;
    }

    Choice choice{.removeFromMesh = remove_->GetState() == ui::CheckState::Checked};
    if (args_.kind == Kind::Cloth) {
        // onCreate가 메뉴를 닫아도 부르는 동안에는 입력 경로가 이 판을 쥔다. 글도 그때까지다.
        choice.name = name_->Editor().GetText();
        choice.physicsAsset = args_.physicsAsset;
    } else {
        choice.cloth = target_.Value();
        choice.clothLod = targetLod_.Value();
        choice.remapMasks = remap_->GetState() == ui::CheckState::Checked;
    }

    args_.onCreate.Execute(choice);
}

Vec2 ClothCreatePanel::ComputeDesiredSize(float scale) const noexcept {
    const Vec2 size = StackPanel::ComputeDesiredSize(scale);
    return {math::Max(size.x, ClothCreateMinWidth), size.y};
}

ui::EditableTextBox* ClothCreatePanel::NameBox() const noexcept {
    return name_.Get();
}

ui::CheckBox* ClothCreatePanel::RemapParameters() const noexcept {
    return remap_.Get();
}

ui::CheckBox* ClothCreatePanel::RemoveFromMesh() const noexcept {
    return remove_.Get();
}

InspectorObjectEntryBox* ClothCreatePanel::PhysicsAsset() const noexcept {
    return physics_.Get();
}

ui::ComboButton* ClothCreatePanel::TargetCombo() const noexcept {
    return targetCombo_.Get();
}

ui::ComboButton* ClothCreatePanel::LodCombo() const noexcept {
    return lodCombo_.Get();
}

ui::Button* ClothCreatePanel::CreateButton() const noexcept {
    return create_.Get();
}

} // namespace rocks::editor
