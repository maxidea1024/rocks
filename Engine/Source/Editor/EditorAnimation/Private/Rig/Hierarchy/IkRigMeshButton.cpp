#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigMeshButton.h"

#include "../IkRigEdits.h"
#include "../IkRigState.h"

#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_mesh_button {

constexpr TextLiteral ButtonText = Loc("IkRigEditor.Hierarchy.SelectMesh", "Select Preview Mesh");
constexpr TextLiteral ChooseHeading =
    Loc("IkRigEditor.Hierarchy.ChooseMesh", "Choose Preview Mesh");
// 메뉴 안 에셋 선택기의 크기다(Inspector 에셋 칸의 선택기와 같다).
constexpr Vec2 PickerSize{300.0f, 300.0f};

// UE FlatButton.Success다: 색 하나를 0.8, 1, 0.6배로 쓴다.
ui::StyleBrush SuccessBrush(float scale) noexcept {
    return ui::StyleBrush::Color(
        LinearColor{0.10616f * scale, 0.48777f * scale, 0.10616f * scale, 1.0f});
}

ui::ButtonStyle SuccessStyle() noexcept {
    ui::ButtonStyle style = ui::DefaultButtonStyle();
    const ui::ColorRef white = ui::ColorRef::Specified({1.0f, 1.0f, 1.0f, 1.0f});
    style.normal = SuccessBrush(0.8f);
    style.hovered = SuccessBrush(1.0f);
    style.pressed = SuccessBrush(0.6f);
    style.normalForeground = white;
    style.hoveredForeground = white;
    style.pressedForeground = white;
    return style;
}

} // namespace ik_rig_mesh_button

IkRigMeshButton::IkRigMeshButton(Allocator& allocator) noexcept
    : ui::MenuAnchor(allocator), allocator_(allocator) {
}

IkRigMeshButton::~IkRigMeshButton() noexcept = default;

Result<void> IkRigMeshButton::Initialize(InitializeArgs&& args) noexcept {
    using namespace ik_rig_mesh_button;
    if (args.state == nullptr || args.edits == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = ui::MakePlainLabel(allocator_, args.shaper, Text(ButtonText), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    args_ = Move(args);
    Result<void> ready =
        Construct({.content = label.Value(),
                   .makeMenu = MenuFactory::CreateRaw(this, &IkRigMeshButton::MakePicker)});
    ready = ready ? SetStyle(SuccessStyle()) : Move(ready);
    return ready ? BindEnabled(Delegate<bool()>::CreateRaw(this, &IkRigMeshButton::CanPick))
                 : Move(ready);
}

void IkRigMeshButton::Release() noexcept {
    DisconnectMenu();
    args_.state = nullptr;
    args_.edits = nullptr;
    args_.browsing = nullptr;
}

bool IkRigMeshButton::CanPick() const noexcept {
    return args_.state != nullptr && args_.state->CanEdit() && args_.browsing != nullptr &&
           args_.browsing->CanMakeAssetPicker();
}

void IkRigMeshButton::Pick(Span<const AssetId> chosen) noexcept {
    if (!CanPick() || chosen.IsEmpty()) {
        return;
    }

    Close();
    (void)args_.edits->SetPreviewMesh(chosen[0]);
}

Result<SharedPtr<ui::Element>> IkRigMeshButton::MakePicker() noexcept {
    using namespace ik_rig_mesh_button;
    using Made = Result<SharedPtr<ui::Element>>;
    if (!CanPick()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *this);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!context || !box) {
        return Made::Failure(!context ? context.Error() : box.Error());
    }

    const TypeId types[] = {ObjectTypeIdOf<SkeletalMesh>()};
    auto picker = args_.browsing->MakeAssetPicker(
        {.types = types,
         .selection = AssetPickerSelectionMode::Single,
         .view = AssetPickerViewMode::List,
         .onSelected = AssetPickerCallback::CreateRaw(this, &IkRigMeshButton::Pick),
         .onConfirmed = AssetPickerCallback::CreateRaw(this, &IkRigMeshButton::Pick)});
    if (!picker) {
        return Made::Failure(picker.Error());
    }

    Result<void> ready = box.Value()->TryAddChild(picker.Value());
    ready = ready ? box.Value()->SetWidthOverride(PickerSize.x) : Move(ready);
    ready = ready ? box.Value()->SetHeightOverride(PickerSize.y) : Move(ready);
    if (!ready) {
        return Made::Failure(ready.Error());
    }

    ui::MenuBuilder menu(context.Value(), this);
    menu.BeginSection(Text(ChooseHeading));
    menu.AddWidget(Text(), SharedPtr<ui::Element>(box.Value()));
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
