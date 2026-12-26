#include "SkeletonTree.h"

#include "../EditorMeshLog.h"
#include "SkeletonBlendCell.h"
#include "SkeletonBlendHeader.h"
#include "SkeletonBlendProfiles.h"
#include "SkeletonEditing.h"
#include "SkeletonModel.h"
#include "SkeletonState.h"
#include "SkeletonTreeRow.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

// Skeleton 트리의 블렌드 프로필 부분이다(Docs/Design/MeshEditor 17.9절 MX9e3): 고른 프로필,
// 머리글의 이름과 메뉴, 본마다의 값.
namespace rocks::editor {

namespace skeleton_tree_blend_file {

namespace {

constexpr TextLiteral BlendColumnText = Loc("SkeletonTree.Column.BlendProfile", "Blend Profile");
constexpr float BlendColumnWeight = 0.25f;

constexpr TextLiteral TimeProfilesHeading =
    Loc("SkeletonTree.BlendProfile.TimeHeading", "Blend Profiles - Time");
constexpr TextLiteral WeightProfilesHeading =
    Loc("SkeletonTree.BlendProfile.WeightHeading", "Blend Profiles - Weight");
constexpr TextLiteral SelectProfileToolTip =
    Loc("SkeletonTree.BlendProfile.SelectToolTip", "Select this blend profile for editing.");
constexpr TextLiteral EditHeading = Loc("SkeletonTree.BlendProfile.EditHeading", "Edit");
constexpr TextLiteral ClearText = Loc("SkeletonTree.BlendProfile.Clear", "Clear Selected");
constexpr TextLiteral ClearToolTip =
    Loc("SkeletonTree.BlendProfile.ClearToolTip", "Clear the selected blend profile/mask.");
constexpr TextLiteral RenameText = Loc("SkeletonTree.BlendProfile.Rename", "Rename {Profile}");
constexpr TextLiteral RenameToolTip = Loc("SkeletonTree.BlendProfile.RenameToolTip",
                                          "Rename the active blend profile for this skeleton");
constexpr TextLiteral DeleteText = Loc("SkeletonTree.BlendProfile.Delete", "Delete {Profile}");
constexpr TextLiteral DeleteToolTip = Loc("SkeletonTree.BlendProfile.DeleteToolTip",
                                          "Delete the active blend profile for this skeleton");
constexpr TextLiteral NewHeading = Loc("SkeletonTree.BlendProfile.NewHeading", "New");
constexpr TextLiteral AddTimeText =
    Loc("SkeletonTree.BlendProfile.AddTime", "Add Time Blend Profile");
constexpr TextLiteral AddTimeToolTip = Loc("SkeletonTree.BlendProfile.AddTimeToolTip",
                                           "Add a new time blend profile for this skeleton");
constexpr TextLiteral AddWeightText =
    Loc("SkeletonTree.BlendProfile.AddWeight", "Add Weight Blend Profile");
constexpr TextLiteral AddWeightToolTip = Loc("SkeletonTree.BlendProfile.AddWeightToolTip",
                                             "Add a new weight blend profile for this skeleton");
constexpr TextLiteral RecursiveHeading =
    Loc("SkeletonTree.BlendProfile.RecursiveHeading", "Blend Profile");
constexpr TextLiteral RecursiveText =
    Loc("SkeletonTree.BlendProfile.Recursive", "Recursively Set Blend Scales To {Scale}");
constexpr TextLiteral RecursiveToolTip =
    Loc("SkeletonTree.BlendProfile.RecursiveToolTip",
        "Sets all child bones to use the same blend profile scale as the selected bone");

void WarnBlend(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The skeleton tree could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace skeleton_tree_blend_file

using namespace skeleton_tree_blend_file;

Result<void> SkeletonTree::AddBlendColumn(ui::HeaderRow& row) noexcept {
    auto name = SharedPtr<SkeletonBlendHeader>::TryMake(allocator_, allocator_);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto ready = name.Value()->Initialize(
        {.shaper = args_.shaper,
         .platform = args_.platform,
         .onVerify = Delegate<bool(StringView, Text&)>::CreateLambda(
             [this](StringView text, Text& error) noexcept {
                 return Editing().ValidateBlendProfileName(blendProfile_, text, error);
             }),
         .onCommitted =
             Delegate<void(StringView)>::CreateRaw(this, &SkeletonTree::HandleBlendNamed)});
    if (!ready) {
        return ready;
    }

    const auto column = row.AddColumn({.id = "BlendProfile",
                                       .label = Text(BlendColumnText),
                                       .width = BlendColumnWeight,
                                       .sortable = false,
                                       .visible = false,
                                       .content = name.Value()});
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    ready = row.SetColumnMenu(
        column.Value(), ui::MenuAnchor::MenuFactory::CreateRaw(this, &SkeletonTree::MakeBlendMenu));
    if (ready) {
        blendHeader_ = Move(name.Value());
    }

    return ready;
}

// ---- 고른 프로필 ----

const BoneBlendProfile* SkeletonTree::PickedBlendProfile() const noexcept {
    return blendProfile_.IsNone()
               ? nullptr
               : FindBlendProfile(State().Model().BlendProfiles(), blendProfile_);
}

void SkeletonTree::PickBlendProfile(Name profile) noexcept {
    // 앞에 고른 프로필의 이름 칸을 기다리고 있었으면 열지 않는다.
    blendRename_.Cancel();
    blendProfile_ = profile;
    if (!profile.IsNone()) {
        ShowBlendColumn();
    }

    SyncBlendHeader();
    SyncBlendCells();
}

void SkeletonTree::SyncBlendCells() noexcept {
    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        if (auto* row = ui::ElementCast<SkeletonTreeRow>(tree_->ChildAt(index)); row != nullptr) {
            row->SyncBlendProfile();
        }
    }
}

void SkeletonTree::HandleModelChanged() noexcept {
    if (!tree_ || State().ItemsRevision() != itemsRevision_) {
        Sync();
        return;
    }

    // 이름 칸은 실행 취소로 없어진 프로필의 것일 수 있어 버린다. 남은 프로필의 치던 값은 그대로
    // 두고 사용자가 확정한다.
    blendHeader_->Cancel();
    DropMissingBlendProfile();
    SyncBlendHeader();
    SyncBlendCells();
}

void SkeletonTree::DropMissingBlendProfile() noexcept {
    if (!blendProfile_.IsNone() && PickedBlendProfile() == nullptr) {
        blendRename_.Cancel();
        CancelBlendCells();
    }
}

void SkeletonTree::CancelBlendCells() noexcept {
    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        if (auto* row = ui::ElementCast<SkeletonTreeRow>(tree_->ChildAt(index)); row != nullptr) {
            row->CancelBlend();
        }
    }
}

bool SkeletonTree::IsTypingBlend() const noexcept {
    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        const auto* row = ui::ElementCast<SkeletonTreeRow>(tree_->ChildAt(index));
        if (row != nullptr && row->Blend() != nullptr && row->Blend()->IsTyping()) {
            return true;
        }
    }

    return false;
}

void SkeletonTree::ShowBlendColumn() noexcept {
    WarnBlend(header_->SetColumnVisible(SkeletonBlendColumn, true),
              "show its blend profile column");
}

bool SkeletonTree::IsBlendColumnShown() const noexcept {
    return header_ && header_->IsColumnVisible(SkeletonBlendColumn);
}

void SkeletonTree::SyncBlendHeader() noexcept {
    String name(allocator_);
    const BoneBlendProfile* const picked = PickedBlendProfile();
    auto shown =
        picked != nullptr ? Editing().CopyNameText(picked->name, name) : Result<void>::Success();
    if (shown) {
        shown = blendHeader_->Show(name.View(), Editing().CanEdit(SkeletonItemKind::Bone));
    }

    WarnBlend(shown, "show the name of its blend profile");
}

// ---- 만들기와 이름 바꾸기 ----

void SkeletonTree::BeginBlendName() noexcept {
    // 메뉴를 누른 마우스가 놓인 다음 프레임에 연다.
    const ui::Application* const application = ui::Application::Find(*this);
    blendRename_.Begin(tree_, 0, application != nullptr ? application->LastInputUser() : 0);
}

void SkeletonTree::BeginCreateBlendProfile(BoneBlendProfileMode mode) noexcept {
    if (!Editing().CanEdit(SkeletonItemKind::Bone)) {
        return;
    }

    newBlendMode_ = mode;
    PickBlendProfile({});
    ShowBlendColumn();
    BeginBlendName();
}

void SkeletonTree::BeginRenameBlendProfile() noexcept {
    if (PickedBlendProfile() != nullptr && Editing().CanEdit(SkeletonItemKind::Bone)) {
        ShowBlendColumn();
        BeginBlendName();
    }
}

void SkeletonTree::HandleBlendNamed(StringView text) noexcept {
    // 편집의 알림이 창을 닫을 수 있어 편집을 쥔다. 실패는 편집이 알린다.
    const SharedPtr<SkeletonEditing> editing = args_.editing;
    const auto named = blendProfile_.IsNone() ? editing->CreateBlendProfile(text, newBlendMode_)
                                              : editing->RenameBlendProfile(blendProfile_, text);
    if (named) {
        PickBlendProfile(named.Value());
    } else {
        SyncBlendHeader();
    }
}

void SkeletonTree::DeleteBlendProfile() noexcept {
    const SharedPtr<SkeletonEditing> editing = args_.editing;
    if (editing->RemoveBlendProfile(blendProfile_)) {
        PickBlendProfile({});
    }
}

bool SkeletonTree::SetBlendScale(Name profile, const SkeletonItemRef& joint, float scale,
                                 bool dragged) noexcept {
    const SharedPtr<SkeletonEditing> editing = args_.editing;
    return editing->SetBlendScale(profile, joint, scale, dragged).IsOk();
}

// ---- 메뉴 ----

Result<SharedPtr<ui::Element>> SkeletonTree::MakeBlendMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    ui::MenuAnchor* const button = header_->ColumnMenuButton(SkeletonBlendColumn);
    if (button == nullptr) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *button, args_.shaper, *button);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), button);
    if (auto filled = FillBlendMenu(menu); !filled) {
        return ElementResult::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

Result<void> SkeletonTree::FillBlendMenu(ui::MenuBuilder& menu) noexcept {
    for (const BoneBlendProfileMode mode :
         {BoneBlendProfileMode::TimeFactor, BoneBlendProfileMode::WeightFactor}) {
        if (auto added = AddBlendProfiles(menu, mode); !added) {
            return added;
        }
    }

    if (const BoneBlendProfile* const picked = PickedBlendProfile()) {
        String name(allocator_);
        if (auto read = Editing().CopyNameText(picked->name, name); !read) {
            return read;
        }

        const Text shown = Text::FromValue(name.View());
        const auto editable = [this]() noexcept {
            return Delegate<bool()>::CreateLambda(
                [this]() noexcept { return Editing().CanEdit(SkeletonItemKind::Bone); });
        };
        menu.BeginSection(Text(EditHeading));
        menu.AddEntry(Text(ClearText), {.execute = Delegate<void()>::CreateLambda(
                                            [this]() noexcept { PickBlendProfile({}); }),
                                        .toolTip = Text(ClearToolTip)});
        menu.AddEntry(
            RenameText.Format({{"Profile", shown}}),
            {.execute = Delegate<void()>::CreateRaw(this, &SkeletonTree::BeginRenameBlendProfile),
             .canExecute = editable(),
             .toolTip = Text(RenameToolTip)});
        menu.AddEntry(
            DeleteText.Format({{"Profile", shown}}),
            {.execute = Delegate<void()>::CreateRaw(this, &SkeletonTree::DeleteBlendProfile),
             .canExecute = editable(),
             .toolTip = Text(DeleteToolTip)});
    }

    menu.BeginSection(Text(NewHeading));
    AddNewBlendProfiles(menu);
    return Result<void>::Success();
}

Result<void> SkeletonTree::AddBlendProfiles(ui::MenuBuilder& menu,
                                            BoneBlendProfileMode mode) noexcept {
    bool any = false;
    for (const BoneBlendProfile& profile : State().Model().BlendProfiles()) {
        if (profile.mode != mode) {
            continue;
        }

        if (!any) {
            any = true;
            menu.BeginSection(Text(mode == BoneBlendProfileMode::TimeFactor
                                       ? TimeProfilesHeading
                                       : WeightProfilesHeading));
        }

        String name(allocator_);
        if (auto read = Editing().CopyNameText(profile.name, name); !read) {
            return read;
        }

        menu.AddEntry(
            Text::FromValue(name.View()),
            {.execute = Delegate<void()>::CreateLambda(
                 [this, picked = profile.name]() noexcept { PickBlendProfile(picked); }),
             .isChecked = Delegate<bool()>::CreateLambda([this, shown = profile.name]() noexcept {
                 return PickedBlendProfile() != nullptr && blendProfile_ == shown;
             }),
             .check = ui::MenuCheckKind::Radio,
             .toolTip = Text(SelectProfileToolTip)});
    }

    return Result<void>::Success();
}

void SkeletonTree::AddNewBlendProfiles(ui::MenuBuilder& menu) noexcept {
    for (const BoneBlendProfileMode mode :
         {BoneBlendProfileMode::TimeFactor, BoneBlendProfileMode::WeightFactor}) {
        const bool time = mode == BoneBlendProfileMode::TimeFactor;
        menu.AddEntry(Text(time ? AddTimeText : AddWeightText),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, mode]() noexcept { BeginCreateBlendProfile(mode); }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [this]() noexcept { return Editing().CanEdit(SkeletonItemKind::Bone); }),
                       .toolTip = Text(time ? AddTimeToolTip : AddWeightToolTip)});
    }
}

void SkeletonTree::AddRecursiveBlend(ui::MenuBuilder& menu) noexcept {
    const BoneBlendProfile* const picked = PickedBlendProfile();
    const Optional<Name> bone = Editing().SingleBlendBone();
    if (picked == nullptr || !bone.HasValue()) {
        return;
    }

    menu.BeginSection(Text(RecursiveHeading));
    menu.AddEntry(RecursiveText.Format({{"Scale", BlendScaleOf(*picked, bone.Value())}}),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       const SharedPtr<SkeletonEditing> editing = args_.editing;
                       (void)editing->SetBlendScaleRecursive(blendProfile_);
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept {
                       return Editing().CanSetBlendScaleRecursive(blendProfile_);
                   }),
                   .toolTip = Text(RecursiveToolTip)});
}

} // namespace rocks::editor
