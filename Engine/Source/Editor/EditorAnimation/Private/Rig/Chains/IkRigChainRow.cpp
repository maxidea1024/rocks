#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigChainRow.h"

#include "../../AssetName.h"
#include "../../Details/AnimationNameListCell.h"
#include "../IkRigBoneSource.h"
#include "../IkRigEdits.h"
#include "../IkRigState.h"
#include "IkRigBoneCombo.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/IconButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_chain_row {

constexpr TextLiteral RemoveToolTip =
    Loc("IkRigEditor.Chains.RemoveToolTip", "Remove retarget bone chain from list.");

// UE SIKRigRetargetChainRow의 칸 여백이다.
constexpr Vec2 CellPadding{3.0f, 1.0f};
// 이름이 짧아도 누를 수 있는 폭이다.
constexpr float MinimumNameWidth = 40.0f;

} // namespace ik_rig_chain_row

IkRigChainRow::IkRigChainRow(Allocator& allocator, IkRigChainList& list) noexcept
    : ui::Element(allocator), allocator_(allocator), list_(list) {
}

IkRigChainRow::~IkRigChainRow() noexcept {
    if (target_) {
        target_->list = nullptr;
    }
}

// ---- 짓기 ----

Result<void> IkRigChainRow::Initialize() noexcept {
    if (target_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto target = SharedPtr<Target>::TryMake(allocator_);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    target_ = Move(target.Value());
    target_->list = &list_;
    Result<void> ready = BuildName();
    ready = ready ? BuildBone(IkRigChainList::BoneField::Start) : Move(ready);
    ready = ready ? BuildBone(IkRigChainList::BoneField::End) : Move(ready);
    ready = ready ? BuildGoal() : Move(ready);
    return ready ? BuildRemoveButton() : Move(ready);
}

Result<void> IkRigChainRow::BuildName() noexcept {
    const IkRigChainList::Args& services = list_.Services();
    auto box = list_.Cells().MakeTextBox(
        allocator_,
        {.shaper = services.shaper, .platform = services.platform, .fontSize = ui::NormalFontSize},
        {.read = Delegate<Result<void>(String&)>::CreateLambda([target =
                                                                    target_](String& out) noexcept {
             if (target->list == nullptr || target->list->State() == nullptr ||
                 target->chain.IsNone()) {
                 return Result<void>::Success();
             }

             const auto lease =
                 target->list->State()->Args().packages->Registry().Names()->Acquire(target->chain);
             return lease ? out.TryAssign(lease.Value().View())
                          : Result<void>::Failure(lease.Error());
         }),
         .write =
             Delegate<void(StringView)>::CreateLambda([target = target_](StringView text) noexcept {
                 if (target->list == nullptr || target->list->Edits() == nullptr) {
                     return;
                 }

                 // 확정하자마자 새 이름을 보인다. 목록은 다음 Update가 맞춘다.
                 if (const auto renamed = target->list->Edits()->RenameChain(target->chain, text)) {
                     target->chain = renamed.Value();
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([target = target_]() noexcept {
             return target->list != nullptr && target->list->CanEdit();
         }),
         .isBold = true});
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    name_ = Move(box.Value());
    return TryAddChild(name_);
}

Result<void> IkRigChainRow::BuildBone(IkRigChainList::BoneField field) noexcept {
    const IkRigChainList::Args& services = list_.Services();
    auto combo = SharedPtr<IkRigBoneCombo>::TryMake(allocator_, allocator_);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    Result<void> ready = combo.Value()->Initialize(
        {.source = services.bones,
         .shaper = services.shaper,
         .platform = services.platform,
         .onPicked =
             Delegate<void(Name)>::CreateLambda([target = target_, field](Name bone) noexcept {
                 if (target->list == nullptr || target->list->Edits() == nullptr) {
                     return;
                 }

                 IkRigEdits& edits = *target->list->Edits();
                 (void)(field == IkRigChainList::BoneField::Start
                            ? edits.SetChainStartBone(target->chain, bone)
                            : edits.SetChainEndBone(target->chain, bone));
             })});
    ready = ready ? TryAddChild(combo.Value()) : Move(ready);
    if (ready) {
        BoneSlot(field) = Move(combo.Value());
    }

    return ready;
}

Result<void> IkRigChainRow::BuildGoal() noexcept {
    const IkRigChainList::Args& services = list_.Services();
    auto combo = MakeNameListCell(
        list_.Cells(), allocator_,
        {.shaper = services.shaper, .platform = services.platform, .fontSize = ui::NormalFontSize},
        {.names = services.state->Args().packages->Registry().Names(),
         .list = Delegate<Result<void>(Array<Name>&)>::CreateLambda(
             [target = target_](Array<Name>& out) noexcept {
                 if (target->list == nullptr || target->list->State() == nullptr) {
                     return Result<void>::Success();
                 }

                 for (const Name goal : target->list->State()->Snapshot().goals) {
                     if (goal.IsNone() || out.Contains(goal)) {
                         continue;
                     }

                     if (auto added = out.TryPushBack(goal); !added) {
                         return added;
                     }
                 }

                 return Result<void>::Success();
             }),
         .read = Delegate<Optional<Name>()>::CreateLambda([target = target_]() noexcept {
             if (target->list == nullptr || target->list->State() == nullptr) {
                 return Optional<Name>(Name{});
             }

             const IkRigSnapshot& rig = target->list->State()->Snapshot();
             const usize chain = rig.chains.Find(target->chain);
             return Optional<Name>(chain < rig.chainGoals.Size() ? rig.chainGoals[chain] : Name{});
         }),
         .write = Delegate<void(Name)>::CreateLambda([target = target_](Name goal) noexcept {
             if (target->list != nullptr && target->list->Edits() != nullptr) {
                 (void)target->list->Edits()->SetChainGoal(target->chain, goal);
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([target = target_]() noexcept {
             return target->list != nullptr && target->list->CanEdit();
         }),
         .allowsNone = true});
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    goal_ = Move(combo.Value());
    return TryAddChild(goal_);
}

Result<void> IkRigChainRow::BuildRemoveButton() noexcept {
    auto button = ui::MakeIconButton(
        allocator_, list_.Services().shaper, ui::icons::Delete,
        Text(ik_rig_chain_row::RemoveToolTip),
        Delegate<void()>::CreateLambda([target = target_]() noexcept {
            if (target->list != nullptr && target->list->Edits() != nullptr) {
                const Name chain = target->chain;
                (void)target->list->Edits()->RemoveChains(Span<const Name>(&chain, 1));
            }
        }));
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    remove_ = Move(button.Value());
    return TryAddChild(remove_);
}

// ---- 보이기 ----

Result<void> IkRigChainRow::Bind(ui::TableItem item) noexcept {
    const Optional<usize> chain = list_.ChainOf(item.key);
    if (!remove_ || !chain) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    remove_->SetEnabled(list_.CanEdit());
    InvalidateLayout();
    Result<void> shown = ShowBones(*chain);
    const Name name = list_.State()->Snapshot().chains[*chain];
    if (shown && target_->chain != name) {
        target_->chain = name;
        // 앞 사슬에 치던 이름이 새 사슬에 적히지 않게 글을 먼저 바꾼다.
        shown = ui::StaticElementCast<ui::EditableTextBox>(*name_).Editor().SetText(
            ReadNameText(*list_.State()->Args().packages, name).SourcePattern());
    }

    return shown;
}

Result<void> IkRigChainRow::ShowBones(usize chain) noexcept {
    using Field = IkRigChainList::BoneField;
    const IkRigSnapshot& rig = list_.State()->Snapshot();
    EditorPackageSet& packages = *list_.State()->Args().packages;
    const bool canEdit = list_.CanEdit();
    start_->SetEnabled(canEdit);
    end_->SetEnabled(canEdit);
    Result<void> shown = start_->Show(ReadNameText(packages, rig.chainStartBones[chain]),
                                      list_.BoneProblem(chain, Field::Start));
    return shown ? end_->Show(ReadNameText(packages, rig.chainEndBones[chain]),
                              list_.BoneProblem(chain, Field::End))
                 : Move(shown);
}

Name IkRigChainRow::Chain() const noexcept {
    return target_ ? target_->chain : Name{};
}

ui::Element* IkRigChainRow::NameBox() const noexcept {
    return name_.Get();
}

IkRigBoneCombo* IkRigChainRow::BoneCombo(IkRigChainList::BoneField field) const noexcept {
    return field == IkRigChainList::BoneField::Start ? start_.Get() : end_.Get();
}

ui::Element* IkRigChainRow::GoalCombo() const noexcept {
    return goal_.Get();
}

ui::Button* IkRigChainRow::RemoveButton() const noexcept {
    return remove_.Get();
}

// ---- 배치 ----

Vec2 IkRigChainRow::ComputeDesiredSize(float) const noexcept {
    // 높이는 목록이 정하고 폭은 열이 정한다.
    return {};
}

Result<void> IkRigChainRow::PlaceCell(ui::Element& cell, usize column, float minWidth,
                                      bool isAtEnd) noexcept {
    using namespace ik_rig_chain_row;
    const ui::Geometry& row = GetGeometry();
    const ui::HeaderColumnLayout layout = list_.Header()->ColumnLayout(column);
    const Vec2 room{math::Max(layout.width - 2.0f * CellPadding.x, 0.0f),
                    math::Max(row.size.y - 2.0f * CellPadding.y, 0.0f)};
    const Vec2 desired = cell.GetDesiredSize();
    const Vec2 size{math::Min(math::Max(desired.x, minWidth), room.x),
                    math::Min(desired.y, room.y)};
    const float x = layout.x + CellPadding.x + (isAtEnd ? room.x - size.x : 0.0f);
    return cell.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

Result<void> IkRigChainRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!remove_) {
        return Result<void>::Success();
    }

    Result<void> placed =
        PlaceCell(*name_, IkRigChainNameColumn, ik_rig_chain_row::MinimumNameWidth, false);
    placed = placed ? PlaceCell(*start_, IkRigChainStartColumn, 0.0f, false) : Move(placed);
    placed = placed ? PlaceCell(*end_, IkRigChainEndColumn, 0.0f, false) : Move(placed);
    placed = placed ? PlaceCell(*goal_, IkRigChainGoalColumn, 0.0f, false) : Move(placed);
    return placed ? PlaceCell(*remove_, IkRigChainRemoveColumn, 0.0f, true) : Move(placed);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
