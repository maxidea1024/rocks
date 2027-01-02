#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigChainPanel.h"

#include "../../AssetName.h"
#include "../../EditorAnimationLog.h"
#include "../IkRigBoneSource.h"
#include "../IkRigEdits.h"
#include "../IkRigIssueTexts.h"
#include "../IkRigState.h"
#include "IkRigBoneCombo.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_chain_panel {

constexpr TextLiteral PelvisText = Loc("IkRigEditor.Chains.Pelvis", "Pelvis:");
constexpr TextLiteral RootText = Loc("IkRigEditor.Chains.Root", "Root Motion:");
constexpr TextLiteral AddText = Loc("IkRigEditor.Chains.Add", "Add New Chain");
constexpr TextLiteral AddToolTip =
    Loc("IkRigEditor.Chains.AddToolTip", "Add a new retarget bone chain.");
constexpr TextLiteral SearchHint = Loc("IkRigEditor.Chains.Search", "Filter Chain List...");
constexpr TextLiteral FilterHeading = Loc("IkRigEditor.Chains.Filter", "Filter");
constexpr TextLiteral ClearHeading = Loc("IkRigEditor.Chains.Clear", "Clear");
constexpr TextLiteral ClearText = Loc("IkRigEditor.Chains.ClearFilters", "Clear Filters");
constexpr TextLiteral ClearToolTip =
    Loc("IkRigEditor.Chains.ClearFiltersToolTip", "Clear all filters to show all chains.");

struct FilterRow {
    TextLiteral text;
    TextLiteral toolTip;
    bool IkRigChainFilter::* option;
};

constexpr FilterRow FilterRows[] = {
    {Loc("IkRigEditor.Chains.HideSingleBone", "Hide Single Bone Chains"),
     Loc("IkRigEditor.Chains.HideSingleBoneToolTip",
         "Show only chains that contain multiple bones."),
     &IkRigChainFilter::hidesSingleBone},
    {Loc("IkRigEditor.Chains.ShowOnlyIk", "Show Only IK Chains"),
     Loc("IkRigEditor.Chains.ShowOnlyIkToolTip", "Show only chains that have an IK Goal."),
     &IkRigChainFilter::showsOnlyIk},
    {Loc("IkRigEditor.Chains.ShowOnlyMissing", "Show Only Chains Missing Bones"),
     Loc("IkRigEditor.Chains.ShowOnlyMissingToolTip",
         "Show only chains that are missing either a Start or End bone."),
     &IkRigChainFilter::showsOnlyMissingBone}};

// UE SIKRigRetargetChainList의 여백이다.
constexpr float PartPadding = 3.0f;
constexpr float BonePadding = 1.0f;
constexpr float BarPadding = 2.0f;
constexpr float ButtonPadding = 6.0f;
constexpr float MinimumSearchWidth = 60.0f;

void WarnPanel(const Result<void>& done, StringView action) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The retarget chain list could not {Action} ({Error})",
                     action, ErrorCodeName(done.Error()));
    }
}

} // namespace ik_rig_chain_panel

IkRigChainPanel::IkRigChainPanel(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator) {
}

IkRigChainPanel::~IkRigChainPanel() noexcept = default;

// ---- 짓기 ----

Result<void> IkRigChainPanel::Initialize(Args&& args) noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto list = SharedPtr<IkRigChainList>::TryMake(allocator_, allocator_);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    onAdd_ = Move(args.onAdd);
    list_ = Move(list.Value());
    Result<void> ready = list_->Initialize(Move(args.list));
    ready = ready ? BuildAddButton() : Move(ready);
    ready = ready ? BuildSearch() : Move(ready);
    ready = ready ? BuildFilterButton() : Move(ready);
    return ready ? BuildColumn() : Move(ready);
}

Result<SharedPtr<IkRigBoneCombo>> IkRigChainPanel::MakeBoneCombo(BoneEdit edit) noexcept {
    using Made = Result<SharedPtr<IkRigBoneCombo>>;
    const IkRigChainList::Args& services = list_->Services();
    auto combo = SharedPtr<IkRigBoneCombo>::TryMake(allocator_, allocator_);
    if (!combo) {
        return combo;
    }

    // 목록은 이 패널이 쥐므로 콤보보다 오래 산다.
    auto ready = combo.Value()->Initialize(
        {.source = services.bones,
         .shaper = services.shaper,
         .platform = services.platform,
         .onPicked = Delegate<void(Name)>::CreateLambda([this, edit](Name bone) noexcept {
             if (IkRigEdits* const edits = list_->Edits()) {
                 (void)(edits->*edit)(bone);
             }
         })});
    return ready ? Move(combo) : Made::Failure(ready.Error());
}

Result<SharedPtr<ui::StackPanel>> IkRigChainPanel::MakeBoneLine() noexcept {
    using namespace ik_rig_chain_panel;
    using Made = Result<SharedPtr<ui::StackPanel>>;
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto pelvis = MakeBoneCombo(&IkRigEdits::SetPelvisBone);
    auto root = MakeBoneCombo(&IkRigEdits::SetRootBone);
    if (!line || !pelvis || !root) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    pelvis_ = Move(pelvis.Value());
    root_ = Move(root.Value());
    struct Part {
        TextLiteral label;
        SharedPtr<IkRigBoneCombo> combo;
    };
    const Part parts[] = {{PelvisText, pelvis_}, {RootText, root_}};
    for (const Part& part : parts) {
        auto label = ui::MakePlainLabel(allocator_, list_->Services().shaper, Text(part.label),
                                        ui::NormalFontSize);
        if (!label) {
            return Made::Failure(label.Error());
        }

        auto added =
            line.Value()->TryAddSlot(label.Value(), {.before = PartPadding,
                                                     .after = PartPadding,
                                                     .crossBefore = PartPadding,
                                                     .crossAfter = PartPadding,
                                                     .alignment = ui::StackAlignment::Center});
        added =
            added ? line.Value()->TryAddSlot(part.combo, {.before = PartPadding,
                                                          .after = PartPadding,
                                                          .crossBefore = BonePadding,
                                                          .crossAfter = BonePadding,
                                                          .alignment = ui::StackAlignment::Center})
                  : Move(added);
        if (!added) {
            return Made::Failure(added.Error());
        }
    }

    return line;
}

Result<void> IkRigChainPanel::BuildAddButton() noexcept {
    using namespace ik_rig_chain_panel;
    const SharedPtr<ui::TextShaper>& shaper = list_->Services().shaper;
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    add_ = Move(button.Value());
    Result<void> ready = add_->Initialize({.kind = ui::ActionButtonKind::Positive,
                                           .text = Text(AddText),
                                           .onClicked = Delegate<void()>::CreateLambda(
                                               [this]() noexcept { onAdd_.ExecuteIfBound(); })});
    ready = ready ? ui::SetTextToolTip(*add_, allocator_, shaper, Text(AddToolTip)) : Move(ready);
    return ready ? add_->BindEnabled(Delegate<bool()>::CreateLambda([this]() noexcept {
        return onAdd_.IsBound() && list_->CanEdit() && State()->Mesh();
    }))
                 : Move(ready);
}

Result<void> IkRigChainPanel::BuildSearch() noexcept {
    const IkRigChainList::Args& services = list_->Services();
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, services.shaper,
                                                    services.platform);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    search_ = Move(search.Value());
    return search_->Initialize(
        {.hint = Text(ik_rig_chain_panel::SearchHint),
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
                 ik_rig_chain_panel::WarnPanel(list_->SetSearchText(text), "be searched");
             })});
}

Result<void> IkRigChainPanel::BuildFilterButton() noexcept {
    using namespace ik_rig_chain_panel;
    auto button = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!button || !icon) {
        return Result<void>::Failure(!button ? button.Error() : icon.Error());
    }

    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    filter_ = Move(button.Value());
    Result<void> ready = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Settings, ui::icons::Icon16, ui::ThemeSlot::Foreground));
    ready = ready ? filter_->Construct({.content = icon.Value(),
                                        .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                            this, &IkRigChainPanel::MakeFilterMenu)})
                  : Move(ready);
    return ready ? filter_->SetThemeComboStyle(ui::SimpleComboBoxStyleName,
                                               ui::DefaultSimpleComboBoxStyle)
                 : Move(ready);
}

Result<SharedPtr<ui::StackPanel>> IkRigChainPanel::MakeBar() noexcept {
    using namespace ik_rig_chain_panel;
    auto bar =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!bar) {
        return bar;
    }

    const ui::StackSlot button{
        .before = ButtonPadding, .after = ButtonPadding, .alignment = ui::StackAlignment::Center};
    Result<void> ready = bar.Value()->TryAddSlot(add_, button);
    ready = ready ? bar.Value()->TryAddSlot(search_, {.rule = ui::StackSizeRule::Fill,
                                                      .minSize = MinimumSearchWidth,
                                                      .alignment = ui::StackAlignment::Center})
                  : Move(ready);
    ready = ready ? bar.Value()->TryAddSlot(filter_, button) : Move(ready);
    return ready ? Move(bar) : Result<SharedPtr<ui::StackPanel>>::Failure(ready.Error());
}

Result<void> IkRigChainPanel::BuildColumn() noexcept {
    using namespace ik_rig_chain_panel;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto bones = MakeBoneLine();
    auto bar = MakeBar();
    if (!column || !bones || !bar) {
        return Result<void>::Failure(!column  ? column.Error()
                                     : !bones ? bones.Error()
                                              : bar.Error());
    }

    Result<void> ready = column.Value()->TryAddSlot(bones.Value(), {});
    ready = ready ? column.Value()->TryAddSlot(bar.Value(), {.before = BarPadding,
                                                             .after = BarPadding,
                                                             .crossBefore = BarPadding,
                                                             .crossAfter = BarPadding})
                  : Move(ready);
    ready =
        ready ? column.Value()->TryAddSlot(list_, {.rule = ui::StackSizeRule::Fill}) : Move(ready);
    ready = ready ? TryAddChild(column.Value()) : Move(ready);
    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

void IkRigChainPanel::Release() noexcept {
    if (!list_) {
        return;
    }

    onAdd_.Unbind();
    list_->Release();
    if (search_) {
        search_->ResetCallbacks();
    }

    if (pelvis_ && root_) {
        pelvis_->DisconnectMenu();
        root_->DisconnectMenu();
    }

    if (filter_) {
        filter_->DisconnectMenu();
    }
}

// ---- 맞추기 ----

IkRigState* IkRigChainPanel::State() const noexcept {
    return list_ ? list_->State() : nullptr;
}

void IkRigChainPanel::Update() noexcept {
    const IkRigState* const state = State();
    if (state == nullptr || !column_) {
        return;
    }

    if (seenRig_ != state->Revision()) {
        seenRig_ = state->Revision();
        ik_rig_chain_panel::WarnPanel(ShowBones(), "show the pelvis and the root");
    }

    list_->Update();
}

Text IkRigChainPanel::BoneProblem(Name bone) const noexcept {
    const SharedPtr<const IkRigMesh>& mesh = State()->Mesh();
    return mesh && !bone.IsNone() && mesh->Hierarchy().FindBone(bone) < 0
               ? IkBindIssueText(IkBindIssue::MissingBone)
               : Text();
}

Result<void> IkRigChainPanel::ShowBones() noexcept {
    const IkRigSnapshot& rig = State()->Snapshot();
    EditorPackageSet& packages = *State()->Args().packages;
    // 메시가 없으면 고를 본이 없다.
    const bool canPick = list_->CanEdit() && State()->Mesh();
    pelvis_->SetEnabled(canPick);
    root_->SetEnabled(canPick);
    Result<void> shown =
        pelvis_->Show(ReadNameText(packages, rig.pelvisBone), BoneProblem(rig.pelvisBone));
    return shown ? root_->Show(ReadNameText(packages, rig.rootBone), BoneProblem(rig.rootBone))
                 : Move(shown);
}

Result<SharedPtr<ui::Element>> IkRigChainPanel::MakeFilterMenu() noexcept {
    using namespace ik_rig_chain_panel;
    using Made = Result<SharedPtr<ui::Element>>;
    auto context =
        ui::MenuContext::ForElement(allocator_, *filter_, list_->Services().shaper, *filter_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), filter_.Get());
    menu.BeginSection(Text(FilterHeading));
    for (const FilterRow& row : FilterRows) {
        menu.AddEntry(
            Text(row.text),
            {.execute = Delegate<void()>::CreateLambda([this, option = row.option]() noexcept {
                 IkRigChainFilter filter = list_->Filter();
                 filter.*option = !(filter.*option);
                 list_->SetFilter(filter);
             }),
             .isChecked = Delegate<bool()>::CreateLambda(
                 [this, option = row.option]() noexcept { return list_->Filter().*option; }),
             .check = ui::MenuCheckKind::Check,
             .toolTip = Text(row.toolTip)});
    }

    menu.BeginSection(Text(ClearHeading));
    menu.AddEntry(Text(ClearText), {.execute = Delegate<void()>::CreateLambda(
                                        [this]() noexcept { list_->SetFilter({}); }),
                                    .toolTip = Text(ClearToolTip)});
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

// ---- 부품과 배치 ----

IkRigChainList* IkRigChainPanel::List() const noexcept {
    return list_.Get();
}

IkRigBoneCombo* IkRigChainPanel::PelvisCombo() const noexcept {
    return pelvis_.Get();
}

IkRigBoneCombo* IkRigChainPanel::RootCombo() const noexcept {
    return root_.Get();
}

ui::ActionButton* IkRigChainPanel::AddButton() const noexcept {
    return add_.Get();
}

ui::SearchBox* IkRigChainPanel::Search() const noexcept {
    return search_.Get();
}

ui::ComboButton* IkRigChainPanel::FilterButton() const noexcept {
    return filter_.Get();
}

Vec2 IkRigChainPanel::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> IkRigChainPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
