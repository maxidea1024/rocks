#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../AssetName.h"
#include "../Details/AnimationCells.h"
#include "../Details/AnimationNameListCell.h"
#include "IkRigDetails.h"
#include "IkRigEdits.h"
#include "IkRigState.h"
#include "IkRigTransformRows.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkRigChain.generated.h>
#include <IkRig/IkRigGoal.generated.h>
#include <IkRig/IkRigGoalPreview.generated.h>
#include <IkRig/IkRigGoalPreviewMode.generated.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Object/EditorDisplayText.h>
#include <Object/NativeClass.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>

namespace rocks::editor {

namespace ik_rig_details_cells {

using ElementResult = Result<SharedPtr<ui::Element>>;

constexpr StringView BoneCategory = "Selection";
constexpr StringView GoalCategory = "Goal Settings";
constexpr StringView ViewportCategory = "Viewport Goal Settings";
constexpr StringView ChainCategory = "Bone Chain";
constexpr StringView PreviewCategory = "Preview Mesh";

constexpr TextLiteral BoneCategoryText = Loc("IkRigEditor.Details.Selection", "Selection");
constexpr TextLiteral SelectedBoneText = Loc("IkRigEditor.Details.SelectedBone", "Selected Bone");
constexpr TextLiteral GoalCategoryText = Loc("IkRigEditor.Details.GoalSettings", "Goal Settings");
constexpr TextLiteral ViewportCategoryText =
    Loc("IkRigEditor.Details.ViewportGoalSettings", "Viewport Goal Settings");
constexpr TextLiteral ChainCategoryText = Loc("IkRigEditor.Details.BoneChain", "Bone Chain");
constexpr TextLiteral PreviewCategoryText = Loc("IkRigEditor.Details.Preview", "Preview Mesh");
constexpr TextLiteral PreviewMeshText =
    Loc("IkRigEditor.Details.PreviewMesh", "Preview Skeletal Mesh");
constexpr TextLiteral PreviewMeshToolTip =
    Loc("IkRigEditor.Details.PreviewMeshToolTip",
        "The skeletal mesh that the editor runs this IK rig on. Its bones are offered when a "
        "bone is chosen.");

// 숫자 칸 하나의 모양이다. IkRigDetails::GoalNumber의 순서다.
struct NumberLook {
    float IkRigGoalPreview::* value;
    StringView field;
    StringView title;
    // 끄는 범위와 친 값의 상한이다.
    InspectorSliderRange slider;
    double minimum;
    double maximum;
};

// 크기와 굵기의 범위는 UE UIKRigEffectorGoal의 것이다.
constexpr NumberLook NumberLooks[] = {
    {&IkRigGoalPreview::positionAlpha,
     "positionAlpha",
     "Set Goal Position Alpha",
     {0.0, 1.0},
     0.0,
     1.0},
    {&IkRigGoalPreview::rotationAlpha,
     "rotationAlpha",
     "Set Goal Rotation Alpha",
     {0.0, 1.0},
     0.0,
     1.0},
    {&IkRigGoalPreview::sizeMultiplier,
     "sizeMultiplier",
     "Set Goal Size",
     {0.1, 100.0},
     0.1,
     1000.0},
    {&IkRigGoalPreview::thicknessMultiplier,
     "thicknessMultiplier",
     "Set Goal Thickness",
     {0.0, 5.0},
     0.0,
     10.0},
};

ElementResult NotReady() noexcept {
    return ElementResult::Failure(ErrorCode::NotReady);
}

const FieldSchema* FindField(const TypeSchema& type, StringView name) noexcept {
    for (const FieldSchema& field : type.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return &field;
        }
    }

    return nullptr;
}

// 처음이면 value를 담고, 앞의 것과 다르면 isMixed를 켠다.
template <class T>
void Share(const T& value, Optional<T>& shared, bool& isMixed) noexcept {
    if (!shared) {
        shared = value;
    } else if (!(*shared == value)) {
        isMixed = true;
    }
}

} // namespace ik_rig_details_cells

// ---- 값 ----

template <class Read>
void IkRigDetails::ReadGoals(const Items& items, Read&& read) const noexcept {
    if (args_.state == nullptr) {
        return;
    }

    const IkRigRecordArgs& record = args_.state->Args();
    (void)ReadObject<IkRig>(record.packages->Registry(), record.packages->Access(), record.rig,
                            [&](const IkRig& rig) noexcept {
                                for (const Name name : items.names) {
                                    for (const IkRigGoal& goal : rig.goals) {
                                        if (goal.name == name) {
                                            read(goal);
                                            break;
                                        }
                                    }
                                }

                                return Result<void>::Success();
                            });
}

template <class Read>
void IkRigDetails::ReadChains(const Items& items, Read&& read) const noexcept {
    if (args_.state == nullptr) {
        return;
    }

    const IkRigRecordArgs& record = args_.state->Args();
    (void)ReadObject<IkRig>(record.packages->Registry(), record.packages->Access(), record.rig,
                            [&](const IkRig& rig) noexcept {
                                for (const Name name : items.names) {
                                    for (const IkRigChain& chain : rig.chains) {
                                        if (chain.name == name) {
                                            read(chain);
                                            break;
                                        }
                                    }
                                }

                                return Result<void>::Success();
                            });
}

Optional<double> IkRigDetails::ReadNumber(const Items& items, GoalNumber number,
                                          bool& isMixed) const noexcept {
    const auto value = ik_rig_details_cells::NumberLooks[static_cast<usize>(number)].value;
    Optional<double> shared;
    isMixed = false;
    ReadGoals(items, [&](const IkRigGoal& goal) noexcept {
        ik_rig_details_cells::Share(static_cast<double>(goal.preview.*value), shared, isMixed);
    });
    return isMixed ? Optional<double>() : shared;
}

void IkRigDetails::WriteNumber(const Items& items, GoalNumber number, double value) noexcept {
    const auto& look = ik_rig_details_cells::NumberLooks[static_cast<usize>(number)];
    if (args_.edits == nullptr) {
        return;
    }

    const float next = static_cast<float>(value < look.maximum ? value : look.maximum);
    // 실패는 편집이 알린다.
    (void)args_.edits->EditGoals(items.names.View(), look.title, [&](IkRigGoal& goal) noexcept {
        float& target = goal.preview.*look.value;
        const bool isChanged = target != next;
        target = next;
        return Result<bool>::Success(isChanged);
    });
    RefreshCells();
}

void IkRigDetails::WriteName(const Items& items, StringView text) noexcept {
    // 이름을 바꾸면 고른 것은 IkRigSelection::Follow가 새 이름으로 잇는다.
    if (args_.edits != nullptr && items.names.Size() == 1) {
        if (items.view == View::Goals) {
            (void)args_.edits->RenameGoal(items.names[0], text);
        } else if (items.view == View::Chains) {
            (void)args_.edits->RenameChain(items.names[0], text);
        }
    }

    RefreshCells();
}

// ---- 배치 ----

Result<void> IkRigDetails::CustomizeRig(InspectorLayoutBuilder& layout) noexcept {
    if (args_.state == nullptr || !shown_) {
        return Result<void>::Success();
    }

    rowUi_ = layout.RowUi();
    refresh_ = layout.RefreshRequest();
    transforms_->Clear();
    for (const FieldSchema& field : GeneratedType<IkRig>::Schema().fields) {
        if (auto hidden = layout.HideField(StringView(field.name.Data(), field.name.Size()));
            !hidden) {
            return hidden;
        }
    }

    switch (shown_->view) {
    case View::Asset:
        return AddAssetRows(layout);
    case View::Bones:
        return AddBoneRows(layout);
    case View::Goals:
        return AddGoalRows(layout);
    case View::Chains:
        return AddChainRows(layout);
    case View::Solvers:
    case View::GoalSettings:
    case View::BoneSettings:
        break;
    }

    return Result<void>::Success();
}

template <class Make>
InspectorRowFactory IkRigDetails::MakeFactory(Make make) noexcept {
    return InspectorRowFactory::CreateLambda(
        [weak = WeakFromThis(), make](Allocator& allocator) noexcept {
            const SharedPtr<IkRigDetails> self = weak.Lock();
            return self && self->args_.cells != nullptr ? make(*self, allocator)
                                                        : ik_rig_details_cells::NotReady();
        });
}

Result<InspectorCustomRow> IkRigDetails::MakeRow(const TypeSchema& type, StringView field,
                                                 InspectorRowFactory&& make) noexcept {
    using namespace ik_rig_details_cells;
    using Made = Result<InspectorCustomRow>;
    const FieldSchema* const schema = FindField(type, field);
    if (schema == nullptr) {
        return Made::Failure(ErrorCode::NotFound);
    }

    auto name = FieldDisplayName(type, *schema);
    auto help = FieldHelp(type, *schema);
    if (!name || !help) {
        return Made::Failure(name ? help.Error() : name.Error());
    }

    InspectorCustomRow row;
    row.tag = field;
    row.filterText = name.Value().Clone();
    row.name = Move(name.Value());
    row.toolTip = Move(help.Value());
    row.makeValue = Move(make);
    return Made::Success(Move(row));
}

Result<InspectorCustomRow> IkRigDetails::MakeNumberRow(GoalNumber number) noexcept {
    using namespace ik_rig_details_cells;
    const NumberLook& look = NumberLooks[static_cast<usize>(number)];
    auto made = MakeRow(GeneratedType<IkRigGoalPreview>::Schema(), look.field,
                        MakeFactory([number](IkRigDetails& self, Allocator& allocator) noexcept {
                            return self.MakeNumberCell(number, allocator);
                        }));
    if (!made) {
        return made;
    }

    const WeakPtr<IkRigDetails> weak = WeakFromThis();
    const double standard = static_cast<double>(IkRigGoalPreview{}.*look.value);
    InspectorCustomRow& row = made.Value();
    row.reset = Delegate<void()>::CreateLambda([weak, number, standard, items = shown_]() noexcept {
        if (const SharedPtr<IkRigDetails> self = weak.Lock()) {
            self->WriteNumber(*items, number, standard);
        }
    });
    row.resetVisible =
        Delegate<bool()>::CreateLambda([weak, number, standard, items = shown_]() noexcept {
            const SharedPtr<IkRigDetails> self = weak.Lock();
            bool isMixed = false;
            const auto value =
                self ? self->ReadNumber(*items, number, isMixed) : Optional<double>();
            return isMixed || (value && *value != standard);
        });
    // 고칠 수 없는 에셋에서는 화살표도 꺼진다.
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<IkRigDetails> self = weak.Lock();
        return self && self->CanEdit();
    });
    return made;
}

Result<void> IkRigDetails::AddTransformRows(InspectorLayoutBuilder& layout) noexcept {
    // 이름만 나누어 쥔다. 행의 칸이 늦게 쓰는 값도 이 이름의 것에 쓴다.
    auto names = SharedPtr<Array<Name>>::TryMake(allocator_, allocator_);
    Result<void> made =
        names ? names.Value()->TryAppend(shown_->names) : Result<void>::Failure(names.Error());
    return made
               ? transforms_->AddRows(layout,
                                      shown_->view == View::Goals ? IkRigTransformRows::Kind::Goals
                                                                  : IkRigTransformRows::Kind::Bones,
                                      IkRigTransformRows::Names(Move(names.Value())))
               : Move(made);
}

Result<void> IkRigDetails::AddBoneRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace ik_rig_details_cells;
    InspectorCustomRow name;
    name.tag = "SelectedBone";
    name.name = Text(SelectedBoneText);
    name.filterText = Text(SelectedBoneText);
    name.makeValue = MakeFactory(
        [](IkRigDetails& self, Allocator& memory) noexcept { return self.MakeNameCell(memory); });
    auto done = layout.EditCategory(BoneCategory, InspectorCategoryPriority::TypeSpecific,
                                    Text(BoneCategoryText));
    done = done ? layout.AddCustomRow(BoneCategory, Move(name)) : Move(done);
    return done ? AddTransformRows(layout) : Move(done);
}

Result<void> IkRigDetails::AddGoalRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace ik_rig_details_cells;
    auto done = layout.EditCategory(GoalCategory, InspectorCategoryPriority::TypeSpecific,
                                    Text(GoalCategoryText));
    done = done ? layout.EditCategory(ViewportCategory, InspectorCategoryPriority::Default,
                                      Text(ViewportCategoryText))
                : Move(done);
    const auto add = [&](StringView category, Result<InspectorCustomRow> row) noexcept {
        if (done) {
            done = row ? layout.AddCustomRow(category, Move(row.Value()))
                       : Result<void>::Failure(row.Error());
        }
    };
    const TypeSchema& goal = GeneratedType<IkRigGoal>::Schema();
    add(GoalCategory,
        MakeRow(goal, "name", MakeFactory([](IkRigDetails& self, Allocator& memory) noexcept {
                    return self.MakeNameCell(memory);
                })));
    add(GoalCategory,
        MakeRow(goal, "bone", MakeFactory([](IkRigDetails& self, Allocator& memory) noexcept {
                    return self.MakeGoalBoneCell(memory);
                })));
    add(GoalCategory, MakeNumberRow(GoalNumber::PositionAlpha));
    add(GoalCategory, MakeNumberRow(GoalNumber::RotationAlpha));
    add(GoalCategory, MakeRow(GeneratedType<IkRigGoalPreview>::Schema(), "mode",
                              MakeFactory([](IkRigDetails& self, Allocator& memory) noexcept {
                                  return self.MakeModeCell(memory);
                              })));
    done = done ? AddTransformRows(layout) : Move(done);
    add(ViewportCategory, MakeNumberRow(GoalNumber::Size));
    add(ViewportCategory, MakeNumberRow(GoalNumber::Thickness));
    return done;
}

Result<void> IkRigDetails::AddChainRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace ik_rig_details_cells;
    auto done = layout.EditCategory(ChainCategory, InspectorCategoryPriority::TypeSpecific,
                                    Text(ChainCategoryText));
    const auto add = [&](StringView field, InspectorRowFactory make) noexcept {
        if (done) {
            auto row = MakeRow(GeneratedType<IkRigChain>::Schema(), field, Move(make));
            done = row ? layout.AddCustomRow(ChainCategory, Move(row.Value()))
                       : Result<void>::Failure(row.Error());
        }
    };
    add("name", MakeFactory([](IkRigDetails& self, Allocator& memory) noexcept {
            return self.MakeNameCell(memory);
        }));
    add("startBone", MakeFactory([](IkRigDetails& self, Allocator& memory) noexcept {
            return self.MakeChainCell(ChainField::StartBone, memory);
        }));
    add("endBone", MakeFactory([](IkRigDetails& self, Allocator& memory) noexcept {
            return self.MakeChainCell(ChainField::EndBone, memory);
        }));
    add("goal", MakeFactory([](IkRigDetails& self, Allocator& memory) noexcept {
            return self.MakeChainCell(ChainField::Goal, memory);
        }));
    return done;
}

Result<void> IkRigDetails::AddAssetRows(InspectorLayoutBuilder& layout) noexcept {
    using namespace ik_rig_details_cells;
    InspectorCustomRow mesh;
    mesh.tag = "previewMesh";
    mesh.name = Text(PreviewMeshText);
    mesh.filterText = Text(PreviewMeshText);
    mesh.toolTip = Text(PreviewMeshToolTip);
    mesh.makeValue =
        InspectorRowFactory::CreateLambda([weak = WeakFromThis()](Allocator& allocator) noexcept {
            const SharedPtr<IkRigDetails> self = weak.Lock();
            return self && self->args_.cells != nullptr ? self->MakeMeshCell(allocator)
                                                        : NotReady();
        });
    auto done = layout.EditCategory(PreviewCategory, InspectorCategoryPriority::TypeSpecific,
                                    Text(PreviewCategoryText));
    done = done ? layout.EditCategory(ViewportCategory, InspectorCategoryPriority::Default,
                                      Text(ViewportCategoryText))
                : Move(done);
    done = done ? layout.AddCustomRow(PreviewCategory, Move(mesh)) : Move(done);
    for (const StringView field :
         {StringView("previewSettings.drawsGoals"), StringView("previewSettings.goalSize"),
          StringView("previewSettings.goalThickness")}) {
        if (!done) {
            return done;
        }

        InspectorCustomRow row;
        row.tag = field;
        row.field = field;
        done = layout.AddCustomRow(ViewportCategory, Move(row));
    }

    return done;
}

// ---- 칸 ----

IkRigDetails::ElementResult IkRigDetails::MakeNameCell(Allocator& allocator) noexcept {
    const WeakPtr<IkRigDetails> weak = WeakFromThis();
    return args_.cells->MakeTextBox(
        allocator, rowUi_,
        {.read = Delegate<Result<void>(String&)>::CreateLambda([weak, items = shown_](
                                                                   String& out) noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             if (!self || self->args_.state == nullptr || items->names.Size() != 1) {
                 return Result<void>::Success();
             }

             const auto lease =
                 self->args_.state->Args().packages->Registry().Names()->Acquire(items->names[0]);
             return lease ? out.TryAssign(lease.Value().View())
                          : Result<void>::Failure(lease.Error());
         }),
         // 이름은 겹치지 않는다. 여럿이면 꺼져 있다.
         .mixed = Delegate<bool()>::CreateLambda(
             [items = shown_]() noexcept { return items->names.Size() > 1; }),
         .write = Delegate<void(StringView)>::CreateLambda(
             [weak, items = shown_](StringView text) noexcept {
                 if (const SharedPtr<IkRigDetails> self = weak.Lock()) {
                     self->WriteName(*items, text);
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak, items = shown_]() noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             // 본의 이름은 메시의 것이다.
             return self && self->CanEdit() && items->names.Size() == 1 &&
                    items->view != View::Bones;
         })});
}

IkRigDetails::ElementResult IkRigDetails::MakeGoalBoneCell(Allocator& allocator) noexcept {
    const WeakPtr<IkRigDetails> weak = WeakFromThis();
    return MakeNameListCell(
        *args_.cells, allocator, rowUi_,
        {.names = args_.state->Args().packages->Registry().Names(),
         .list =
             Delegate<Result<void>(Array<Name>&)>::CreateLambda([weak](Array<Name>& out) noexcept {
                 const SharedPtr<IkRigDetails> self = weak.Lock();
                 return self ? self->ListBones(out) : Result<void>::Success();
             }),
         .read = Delegate<Optional<Name>()>::CreateLambda([weak, items = shown_]() noexcept {
             Optional<Name> shared;
             bool isMixed = false;
             if (const SharedPtr<IkRigDetails> self = weak.Lock()) {
                 self->ReadGoals(*items, [&](const IkRigGoal& goal) noexcept {
                     ik_rig_details_cells::Share(goal.bone, shared, isMixed);
                 });
             }

             return isMixed ? Optional<Name>() : shared;
         }),
         .write = Delegate<void(Name)>::CreateLambda([weak, items = shown_](Name bone) noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             if (self && self->args_.edits != nullptr && items->names.Size() == 1) {
                 (void)self->args_.edits->SetGoalBone(items->names[0], bone);
                 self->RefreshCells();
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak, items = shown_]() noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             return self && self->CanEdit() && items->names.Size() == 1;
         })});
}

IkRigDetails::ElementResult IkRigDetails::MakeNumberCell(GoalNumber number,
                                                         Allocator& allocator) noexcept {
    const auto& look = ik_rig_details_cells::NumberLooks[static_cast<usize>(number)];
    const WeakPtr<IkRigDetails> weak = WeakFromThis();
    return args_.cells->MakeNumber(
        allocator, rowUi_,
        {.read =
             Delegate<Optional<double>()>::CreateLambda([weak, number, items = shown_]() noexcept {
                 const SharedPtr<IkRigDetails> self = weak.Lock();
                 bool isMixed = false;
                 return self ? self->ReadNumber(*items, number, isMixed) : Optional<double>();
             }),
         .mixed = Delegate<bool()>::CreateLambda([weak, number, items = shown_]() noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             bool isMixed = false;
             return self && !self->ReadNumber(*items, number, isMixed) && isMixed;
         }),
         .write = Delegate<void(double)>::CreateLambda(
             [weak, number, items = shown_](double value) noexcept {
                 if (const SharedPtr<IkRigDetails> self = weak.Lock()) {
                     self->WriteNumber(*items, number, value);
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             return self && self->CanEdit();
         }),
         .slider = Delegate<Optional<InspectorSliderRange>()>::CreateLambda(
             [range = look.slider]() noexcept { return Optional<InspectorSliderRange>(range); }),
         .minimum = look.minimum});
}

IkRigDetails::ElementResult IkRigDetails::MakeModeCell(Allocator& allocator) noexcept {
    const EnumSchema& schema = GeneratedType<IkRigGoalPreviewMode>::Schema();
    Array<Text> options(allocator_);
    for (const IkRigGoalPreviewMode mode :
         {IkRigGoalPreviewMode::Additive, IkRigGoalPreviewMode::Absolute}) {
        auto name = EnumeratorDisplayName(schema, static_cast<usize>(mode));
        if (!name) {
            return ElementResult::Failure(name.Error());
        }

        if (auto added = options.TryPushBack(Move(name.Value())); !added) {
            return ElementResult::Failure(added.Error());
        }
    }

    const WeakPtr<IkRigDetails> weak = WeakFromThis();
    return args_.cells->MakeChoice(
        allocator, rowUi_,
        {.options = options.View(),
         // 서로 다르면 아무것도 고르지 않은 모양이고, 고르면 모두에 쓴다.
         .read = Delegate<Optional<uint32>()>::CreateLambda([weak, items = shown_]() noexcept {
             Optional<uint32> shared;
             bool isMixed = false;
             if (const SharedPtr<IkRigDetails> self = weak.Lock()) {
                 self->ReadGoals(*items, [&](const IkRigGoal& goal) noexcept {
                     ik_rig_details_cells::Share(static_cast<uint32>(goal.preview.mode), shared,
                                                 isMixed);
                 });
             }

             return isMixed ? Optional<uint32>() : shared;
         }),
         .emptyText = Text(ui::PropertyGridMultipleValues),
         .write =
             Delegate<void(uint32)>::CreateLambda([weak, items = shown_](uint32 choice) noexcept {
                 const SharedPtr<IkRigDetails> self = weak.Lock();
                 if (!self || self->args_.edits == nullptr) {
                     return;
                 }

                 const auto mode = static_cast<IkRigGoalPreviewMode>(choice);
                 (void)self->args_.edits->EditGoals(
                     items->names.View(), "Set Goal Preview Mode", [&](IkRigGoal& goal) noexcept {
                         const bool isChanged = goal.preview.mode != mode;
                         goal.preview.mode = mode;
                         return Result<bool>::Success(isChanged);
                     });
                 self->RefreshCells();
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
}

IkRigDetails::ElementResult IkRigDetails::MakeChainCell(ChainField field,
                                                        Allocator& allocator) noexcept {
    return args_.cells->MakeText(
        allocator, rowUi_,
        Delegate<Text()>::CreateLambda([weak = WeakFromThis(), field, items = shown_]() noexcept {
            const SharedPtr<IkRigDetails> self = weak.Lock();
            if (!self || self->args_.state == nullptr) {
                return Text();
            }

            Optional<Name> shared;
            bool isMixed = false;
            self->ReadChains(*items, [&](const IkRigChain& chain) noexcept {
                ik_rig_details_cells::Share(field == ChainField::StartBone ? chain.startBone
                                            : field == ChainField::EndBone ? chain.endBone
                                                                           : chain.goal,
                                            shared, isMixed);
            });
            return isMixed  ? Text(ui::PropertyGridMultipleValues)
                   : shared ? ReadNameText(*self->args_.state->Args().packages, *shared)
                            : Text();
        }));
}

IkRigDetails::ElementResult IkRigDetails::MakeMeshCell(Allocator& allocator) noexcept {
    const WeakPtr<IkRigDetails> weak = WeakFromThis();
    auto box = InspectorAssetEntryBox::Make(
        allocator, rowUi_,
        {.allowedType = ObjectTypeIdOf<SkeletalMesh>(),
         .current = Delegate<AssetId()>::CreateLambda([weak]() noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             return self && self->args_.state != nullptr ? self->args_.state->PreviewMesh()
                                                         : AssetId{};
         }),
         .onChanged = Delegate<void(AssetId)>::CreateLambda([weak](AssetId mesh) noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             if (self && self->args_.edits != nullptr) {
                 (void)self->args_.edits->SetPreviewMesh(mesh);
             }
         }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<IkRigDetails> self = weak.Lock();
             return self && self->CanEdit();
         })});
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    auto followed = args_.cells->Follow(
        box.Value(), Delegate<void()>::CreateLambda(
                         [entry = WeakPtr<InspectorAssetEntryBox>(box.Value())]() noexcept {
                             if (const SharedPtr<InspectorAssetEntryBox> shown = entry.Lock()) {
                                 (void)shown->Refresh();
                             }
                         }));
    return followed ? ElementResult::Success(Move(box.Value()))
                    : ElementResult::Failure(followed.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
