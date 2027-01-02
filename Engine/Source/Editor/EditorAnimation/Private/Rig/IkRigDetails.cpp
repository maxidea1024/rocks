#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigDetails.h"

#include "../Details/AnimationCells.h"
#include "../EditorAnimationLog.h"
#include "IkRigEdits.h"
#include "IkRigState.h"
#include "IkRigTransformRows.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/AssetStructEditing.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/IkSolverDefinition.h>
#include <IkRig/IkSolverLinks.h>
#include <Localization/Loc.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace ik_rig_details {

constexpr StringView GoalsPath = "settings.goals";
constexpr StringView BonesPath = "settings.bones";
constexpr StringView GoalKey = "goal";
constexpr StringView BoneKey = "bone";

} // namespace ik_rig_details

bool IkRigDetails::Items::operator==(const Items& other) const noexcept {
    if (view != other.view || !(names == other.names) || !(solvers == other.solvers) ||
        settings.Size() != other.settings.Size()) {
        return false;
    }

    for (usize index = 0; index < settings.Size(); ++index) {
        if (settings[index].solver != other.settings[index].solver ||
            settings[index].name != other.settings[index].name) {
            return false;
        }
    }

    return true;
}

IkRigDetails::IkRigDetails(Allocator& allocator) noexcept : allocator_(allocator) {
}

IkRigDetails::~IkRigDetails() noexcept = default;

Result<void> IkRigDetails::Start(const StartArgs& args) noexcept {
    if (args.state == nullptr || args.edits == nullptr || args.cells == nullptr ||
        args.drag == nullptr || args.documents == nullptr ||
        args.state->Args().document == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto items = SharedPtr<Items>::TryMake(allocator_, allocator_);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    const IkRigRecordArgs& record = args.state->Args();
    auto settings = UniquePtr<AssetStructEditing>::TryMake(allocator_, allocator_, *args.documents,
                                                           *record.commands);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    if (auto started = settings.Value()->Start(record.document->Id()); !started) {
        return started;
    }

    auto transforms = SharedPtr<IkRigTransformRows>::TryMake(allocator_, allocator_);
    if (!transforms) {
        return Result<void>::Failure(transforms.Error());
    }

    if (auto started = transforms.Value()->Start({.state = args.state, .drag = args.drag});
        !started) {
        return started;
    }

    args_ = args;
    transforms_ = Move(transforms.Value());
    shown_ = Move(items.Value());
    settings_ = Move(settings.Value());
    using Customize = Delegate<Result<void>(InspectorLayoutBuilder&)>;
    layouts_[0] = {.type = ObjectTypeIdOf<IkRig>(),
                   .customize = Customize::CreateRaw(this, &IkRigDetails::CustomizeRig)};
    layouts_[1] = {.type = ObjectTypeIdOf<IkSolverDefinition>(),
                   .customize = Customize::CreateRaw(this, &IkRigDetails::CustomizeSolver)};
    layouts_[2] = {.type = ObjectTypeIdOf<GraphNodeObject>(),
                   .customize = Customize::CreateRaw(this, &IkRigDetails::CustomizeSetting)};
    return Result<void>::Success();
}

void IkRigDetails::Release() noexcept {
    // 대리 객체를 보이고 있으면 그 문서를 부수기 전에 rig로 돌려 둔다.
    if (content_ != nullptr && content_->retarget.IsBound() && shown_ &&
        shown_->view != View::Asset) {
        (void)content_->retarget.Execute({});
    }

    if (transforms_) {
        transforms_->Release();
    }

    content_ = nullptr;
    args_ = {};
    refresh_ = {};
    settings_.Reset();
}

bool IkRigDetails::CanEdit() const noexcept {
    return args_.state != nullptr && args_.state->CanEdit();
}

// ---- 대상 ----

Result<void> IkRigDetails::Collect(Items& out) const noexcept {
    const IkRigSelection& selection = args_.state->Selection();
    switch (selection.Focus()) {
    case IkRigFocus::Asset:
        return Result<void>::Success();
    case IkRigFocus::Solvers:
        out.view = selection.Solvers().IsEmpty() ? View::Asset : View::Solvers;
        return out.solvers.TryAppend(selection.Solvers());
    case IkRigFocus::Chains:
        out.view = selection.Chains().IsEmpty() ? View::Asset : View::Chains;
        return out.names.TryAppend(selection.Chains());
    case IkRigFocus::Items:
        break;
    }

    const Array<IkRigItem> items = selection.ShownItems();
    if (items.IsEmpty()) {
        return Result<void>::Success();
    }

    const IkRigItemKind kind = items[0].kind;
    out.view = kind == IkRigItemKind::Bone           ? View::Bones
               : kind == IkRigItemKind::Goal         ? View::Goals
               : kind == IkRigItemKind::GoalSettings ? View::GoalSettings
                                                     : View::BoneSettings;
    const bool isSetting = out.view == View::GoalSettings || out.view == View::BoneSettings;
    for (const IkRigItem& item : items) {
        auto added = isSetting
                         ? out.settings.TryPushBack({.solver = item.solver, .name = item.name})
                         : out.names.TryPushBack(item.name);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> IkRigDetails::ShowSettings(const Items& items) noexcept {
    using namespace ik_rig_details;
    const bool isGoal = items.view == View::GoalSettings;
    Array<AssetStructPlace> places(allocator_);
    for (const IkRigSettingKey& key : items.settings) {
        // 목록의 이름은 솔버가 알린 칸을 따른다. 게임의 솔버는 다른 이름을 쓸 수 있다.
        StringView list = isGoal ? GoalsPath : BonesPath;
        auto found = ReadObject<IkSolverDefinition>(
            args_.state->Args().packages->Registry(), args_.state->Args().packages->Access(),
            key.solver, [&](const IkSolverDefinition& solver) noexcept {
                for (const IkSolverLink& link : solver.Links().fields) {
                    if (link.kind == (isGoal ? IkSolverLinkKind::Goals : IkSolverLinkKind::Bones)) {
                        list = link.path;
                    }
                }

                return Result<void>::Success();
            });
        if (!found) {
            continue;
        }

        if (auto added = places.TryPushBack({.object = key.solver,
                                             .list = list,
                                             .keyField = isGoal ? GoalKey : BoneKey,
                                             .key = key.name});
            !added) {
            return added;
        }
    }

    if (auto shown = settings_->Show(places.View()); !shown) {
        return shown;
    }

    return content_->retarget.Execute({.document = &settings_->Document(),
                                       .commands = &settings_->Commands(),
                                       .objects = settings_->Targets(),
                                       .defaults = settings_.Get()});
}

Result<void> IkRigDetails::Show(ItemsPtr items) noexcept {
    const auto isRig = [](View view) noexcept {
        return view == View::Asset || view == View::Bones || view == View::Goals ||
               view == View::Chains;
    };
    const ItemsPtr before = shown_;
    shown_ = Move(items);
    if (isRig(before->view) && isRig(shown_->view)) {
        // 대상은 그대로 rig이고 행만 바뀐다.
        refresh_.Request();
        return Result<void>::Success();
    }

    if (content_ == nullptr || !content_->retarget.IsBound()) {
        shown_ = before;
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<void> shown = Result<void>::Success();
    if (isRig(shown_->view)) {
        shown = content_->retarget.Execute({});
    } else if (shown_->view == View::Solvers) {
        const IkRigRecordArgs& record = args_.state->Args();
        shown = content_->retarget.Execute({.document = record.document,
                                            .commands = record.commands,
                                            .objects = shown_->solvers.View()});
    } else {
        shown = ShowSettings(*shown_);
    }

    if (!shown) {
        shown_ = before;
    }

    return shown;
}

void IkRigDetails::Update() noexcept {
    if (args_.state == nullptr || settings_.Get() == nullptr) {
        return;
    }

    if (settings_->HasPending()) {
        settings_->Flush();
    }

    FollowSelection();
    transforms_->Update();
}

void IkRigDetails::FollowSelection() noexcept {
    const uint64 selection = args_.state->Selection().Revision();
    const uint64 rig = args_.state->Revision();
    if (selection == seenSelection_ && rig == seenRig_) {
        return;
    }

    auto items = SharedPtr<Items>::TryMake(allocator_, allocator_);
    Result<void> done = items ? Collect(*items.Value()) : Result<void>::Failure(items.Error());
    if (done && !(*items.Value() == *shown_)) {
        done = Show(Move(items.Value()));
    } else if (done) {
        RefreshCells();
    }

    // 값을 끄는 중이면 다음 프레임에 다시 본다.
    const ErrorCode problem = done ? ErrorCode::None : done.Error();
    if (problem == ErrorCode::Busy) {
        return;
    }

    if (!done && problem != problem_) {
        Log::Warning(LogEditorAnimation, "The details of the IK rig could not be shown: {Error}",
                     ErrorCodeName(problem));
    }

    problem_ = problem;
    seenSelection_ = selection;
    seenRig_ = rig;
}

void IkRigDetails::RefreshCells() noexcept {
    if (args_.cells != nullptr) {
        args_.cells->Refresh();
    }
}

Result<void> IkRigDetails::ListBones(Array<Name>& out) const noexcept {
    if (args_.state == nullptr || !args_.state->Mesh()) {
        return Result<void>::Success();
    }

    const IkHierarchy& bones = args_.state->Mesh()->Hierarchy();
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        // 솔버는 가상 본을 움직이지 못한다.
        if (bones.IsVirtual(bone)) {
            continue;
        }

        if (auto added = out.TryPushBack(bones.BoneName(bone)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// ---- 솔버와 설정의 배치 ----

Result<void> IkRigDetails::CustomizeSolver(InspectorLayoutBuilder& layout) noexcept {
    if (args_.state == nullptr || layout.Targets().IsEmpty()) {
        return Result<void>::Success();
    }

    Array<StringView> bones(allocator_);
    Array<StringView> goals(allocator_);
    // 대상의 공통 타입이 기준이다. 솔버의 종류가 여럿이면 맞는 행이 없는 칸은 무시된다.
    auto read = ReadObject<IkSolverDefinition>(
        layout.Registry(), layout.Access(), layout.Targets()[0],
        [&](const IkSolverDefinition& solver) noexcept {
            for (const IkSolverLink& link : solver.Links().fields) {
                Result<void> added = Result<void>::Success();
                if (link.kind == IkSolverLinkKind::StartBone ||
                    link.kind == IkSolverLinkKind::EndBone) {
                    added = bones.TryPushBack(link.path);
                } else if (link.kind == IkSolverLinkKind::Goal) {
                    added = goals.TryPushBack(link.path);
                    if (added && !link.followingBonePath.IsEmpty()) {
                        added = bones.TryPushBack(link.followingBonePath);
                    }
                }

                if (!added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
    const auto offer = [&](StringView path, bool isBone) noexcept {
        InspectorFieldOptions options;
        options.list = Delegate<Result<void>(Array<String>&)>::CreateLambda(
            [weak = WeakFromThis(), isBone](Array<String>& out) noexcept {
                const SharedPtr<IkRigDetails> self = weak.Lock();
                return self ? self->ListNames(isBone, out) : Result<void>::Success();
            });
        options.empty = InspectorEmptyOption::Offered;
        return layout.SetFieldOptions(path, Move(options));
    };
    for (const StringView path : bones) {
        read = read ? offer(path, true) : Move(read);
    }

    for (const StringView path : goals) {
        read = read ? offer(path, false) : Move(read);
    }

    return read;
}

Result<void> IkRigDetails::ListNames(bool isBone, Array<String>& out) const noexcept {
    if (args_.state == nullptr) {
        return Result<void>::Success();
    }

    Array<Name> names(allocator_);
    auto listed = isBone ? ListBones(names) : names.TryAppend(args_.state->Snapshot().goals.View());
    NamePool& pool = *args_.state->Args().packages->Registry().Names();
    for (const Name name : names) {
        if (!listed || name.IsNone()) {
            continue;
        }

        const auto lease = pool.Acquire(name);
        String text(allocator_);
        listed =
            lease ? text.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
        listed = listed ? out.TryPushBack(Move(text)) : Move(listed);
    }

    return listed;
}

Result<void> IkRigDetails::CustomizeSetting(InspectorLayoutBuilder& layout) noexcept {
    // 이름을 바꾸면 다른 목표나 본의 설정이 된다. 보이기만 한다.
    InspectorFieldEdit key;
    key.enabled = Delegate<bool()>::CreateLambda([]() noexcept { return false; });
    return layout.EditField(shown_ && shown_->view == View::BoneSettings ? "properties.bone"
                                                                         : "properties.goal",
                            Move(key));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
