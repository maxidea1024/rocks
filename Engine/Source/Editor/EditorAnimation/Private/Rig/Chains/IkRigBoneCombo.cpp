#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigBoneCombo.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonBonePicker.h>
#include <SkeletonView/SkeletonModelSource.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_bone_combo {

constexpr TextLiteral NoneText = Loc("IkRigEditor.Bone.None", "None");
constexpr TextLiteral PickText = Loc("IkRigEditor.Bone.Pick", "Select...");
constexpr TextLiteral ToolTipText =
    Loc("IkRigEditor.Bone.ToolTip", "Bone: {Bone}\n\nClick to choose a different bone");
constexpr TextLiteral ProblemToolTipText =
    Loc("IkRigEditor.Bone.ProblemToolTip",
        "Bone: {Bone}\n\n{Problem}\nClick to choose a different bone");

} // namespace ik_rig_bone_combo

IkRigBoneCombo::IkRigBoneCombo(Allocator& allocator) noexcept
    : ui::ComboButton(allocator), allocator_(allocator) {
}

IkRigBoneCombo::~IkRigBoneCombo() noexcept = default;

Result<void> IkRigBoneCombo::Initialize(PickerArgs&& args) noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.source || !args.shaper || !args.onPicked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = ui::MakePlainLabel(allocator_, args.shaper, Text(ik_rig_bone_combo::NoneText),
                                    ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    // 좁은 열에서 긴 이름이 화살표 위로 나가지 않는다.
    Result<void> ready =
        ui::EnableEllipsis(*label.Value(), allocator_, args.shaper, ui::NormalFontSize);
    ready = ready ? Construct({.content = label.Value(),
                               .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                   this, &IkRigBoneCombo::MakePicker)})
                  : Move(ready);
    if (ready) {
        args_ = Move(args);
        label_ = Move(label.Value());
    }

    return ready;
}

Result<void> IkRigBoneCombo::Show(const Text& bone, const Text& problem) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    using namespace ik_rig_bone_combo;
    const Text shown = bone.IsEmpty() ? Text(NoneText) : bone.Clone();
    label_->SetColor(problem.IsEmpty() ? ui::ColorRef{ui::ColorSource::Foreground}
                                       : ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
    Result<void> done = ui::BindPlainLabel(*label_, args_.shaper, shown, ui::NormalFontSize);
    const Text toolTip =
        problem.IsEmpty() ? Text::Format(ToolTipText, {{"Bone", shown.Clone()}})
                          : Text::Format(ProblemToolTipText,
                                         {{"Bone", shown.Clone()}, {"Problem", problem.Clone()}});
    return done ? ui::SetTextToolTip(*this, allocator_, args_.shaper, toolTip) : Move(done);
}

Result<SharedPtr<ui::Element>> IkRigBoneCombo::MakePicker() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *this);
    auto picker = SharedPtr<SkeletonBonePicker>::TryMake(allocator_, allocator_);
    if (!context || !picker) {
        return Made::Failure(!context ? context.Error() : picker.Error());
    }

    // 모델에는 메시의 본만 있다.
    if (auto ready = picker.Value()->Initialize(
            {.source = args_.source,
             .shaper = args_.shaper,
             .platform = args_.platform,
             .title = Text(ik_rig_bone_combo::PickText),
             .showsMeshOnlyBones = true,
             .onPicked = Delegate<void(Name)>::CreateRaw(this, &IkRigBoneCombo::Pick)});
        !ready) {
        return Made::Failure(ready.Error());
    }

    ui::MenuBuilder menu(context.Value(), this);
    menu.AddWidget(Text(), picker.Value());
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void IkRigBoneCombo::Pick(Name bone) noexcept {
    Close();
    args_.onPicked.ExecuteIfBound(bone);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
