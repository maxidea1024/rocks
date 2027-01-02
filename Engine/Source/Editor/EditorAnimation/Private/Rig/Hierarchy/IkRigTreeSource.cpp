#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigTreeSource.h"

#include "../../AssetName.h"
#include "../../EditorAnimationLog.h"
#include "../IkRigMesh.h"
#include "../IkRigSnapshot.h"
#include "../IkRigState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace ik_rig_tree_source {

constexpr TextLiteral BoneSettingsText =
    Loc("IkRigEditor.Hierarchy.BoneSettings", "{Solver} bone settings.");
constexpr TextLiteral GoalSettingsText =
    Loc("IkRigEditor.Hierarchy.GoalSettings", "{Solver} goal settings.");

bool IsSame(Span<const SkeletonItemRef> left, Span<const SkeletonItemRef> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

void WarnTree(const Result<void>& done, StringView action) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The IK rig hierarchy could not {Action} ({Error})",
                     action, ErrorCodeName(done.Error()));
    }
}

} // namespace ik_rig_tree_source

bool IkRigTreeSource::Row::operator==(const Row& other) const noexcept {
    return number == other.number && parent == other.parent && text.View() == other.text.View();
}

IkRigTreeSource::IkRigTreeSource(Allocator& allocator) noexcept
    : allocator_(allocator), context_(TextContextSnapshot::Source()), model_(allocator),
      picked_(allocator), numbers_(allocator), facts_(allocator), rows_(allocator),
      changed_(allocator) {
}

IkRigTreeSource::~IkRigTreeSource() noexcept {
    Release();
}

Result<void> IkRigTreeSource::Start(IkRigState& state,
                                    const TextContextSnapshot& context) noexcept {
    if (state_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const auto heard = picked_.OnPicked().TryAddRaw(this, &IkRigTreeSource::PushSelection);
    if (!heard) {
        return Result<void>::Failure(heard.Error());
    }

    pickedHandle_ = heard.Value();
    state_ = &state;
    context_ = context;
    return Result<void>::Success();
}

void IkRigTreeSource::Release() noexcept {
    if (state_ != nullptr) {
        (void)picked_.OnPicked().Remove(pickedHandle_);
        state_ = nullptr;
    }
}

void IkRigTreeSource::SetContext(const TextContextSnapshot& context) noexcept {
    context_ = context;
    seenRig_ = 0;
}

// ---- 맞추기 ----

bool IkRigTreeSource::Update() noexcept {
    if (state_ == nullptr) {
        return false;
    }

    const bool isRigNew = seenRig_ != state_->Revision();
    if (isRigNew) {
        seenRig_ = state_->Revision();
        ik_rig_tree_source::WarnTree(ReadRig(), "follow its asset");
    }

    const bool isSelectionNew = seenSelection_ != state_->Selection().Revision();
    if (isSelectionNew) {
        PullSelection();
    }

    return isRigNew || isSelectionNew;
}

Result<void> IkRigTreeSource::ReadRig() noexcept {
    numbers_.Follow(state_->Snapshot());
    // 세지 못하면 행은 모두 이어지지 않은 모양이다.
    ik_rig_tree_source::WarnTree(facts_.Read(*state_), "read the solvers");

    Array<Row> rows(allocator_);
    if (auto made = MakeRows(rows); !made) {
        return made;
    }

    const bool isMeshNew = mesh_.Get() != state_->Mesh().Get();
    if (!isMeshNew && rows == rows_) {
        return Result<void>::Success();
    }

    rows_ = Move(rows);
    Result<void> shown = Result<void>::Success();
    if (isMeshNew) {
        mesh_ = state_->Mesh();
        NamePool& names = *state_->Args().packages->Registry().Names();
        if (mesh_) {
            shown = mesh_->BuildModel(model_, names);
        } else {
            const BoneHierarchy empty(allocator_);
            shown = model_.Build({.meshBones = &empty, .names = &names});
        }
    }

    shown = shown ? ShowRows() : Move(shown);
    ++itemsRevision_;
    picked_.KeepIn(model_);
    // 새 번호와 새 행으로 다시 고른다.
    seenSelection_ = 0;
    changed_.Broadcast();
    return shown;
}

Result<void> IkRigTreeSource::MakeRows(Array<Row>& out) noexcept {
    using namespace ik_rig_tree_source;
    const IkRigSnapshot& rig = state_->Snapshot();
    EditorPackageSet& packages = *state_->Args().packages;
    Result<void> added = Result<void>::Success();
    for (const IkRigSolverSnapshot& solver : rig.solvers) {
        for (const Name bone : solver.boneSettings) {
            added =
                added ? AddRow(out,
                               {.kind = IkRigItemKind::BoneSettings,
                                .name = bone,
                                .solver = solver.object},
                               {.name = bone}, BoneSettingsText.Format({{"Solver", solver.title}}))
                      : Move(added);
        }
    }

    for (usize index = 0; index < rig.goals.Size(); ++index) {
        // 이름이 없는 목표는 가리킬 수 없다. 검사가 알린다.
        if (rig.goals[index].IsNone()) {
            continue;
        }

        const IkRigItem goal{.kind = IkRigItemKind::Goal, .name = rig.goals[index]};
        added = added ? AddRow(out, goal, {.name = rig.goalBones[index]},
                               ReadNameText(packages, goal.name))
                      : Move(added);
    }

    for (const IkRigSolverSnapshot& solver : rig.solvers) {
        for (const Name goal : solver.goalSettings) {
            // 목표가 없으면 맨 위에 놓인다.
            const SkeletonItemRef parent{
                .kind = SkeletonItemKind::Extra,
                .number = numbers_.Find({.kind = IkRigItemKind::Goal, .name = goal})};
            added = added ? AddRow(out,
                                   {.kind = IkRigItemKind::GoalSettings,
                                    .name = goal,
                                    .solver = solver.object},
                                   parent, GoalSettingsText.Format({{"Solver", solver.title}}))
                          : Move(added);
        }
    }

    return added;
}

Result<void> IkRigTreeSource::AddRow(Array<Row>& out, const IkRigItem& item,
                                     const SkeletonItemRef& parent, const Text& text) noexcept {
    const auto number = numbers_.Take(item);
    if (!number) {
        return Result<void>::Failure(number.Error());
    }

    for (const Row& row : out) {
        // 같은 이름이 둘이면 이름으로 가리킬 수 있는 앞의 것만 보인다. 검사가 알린다.
        if (row.number == number.Value()) {
            return Result<void>::Success();
        }
    }

    const auto shown = ResolveText(text, context_);
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    Row row(allocator_);
    row.number = number.Value();
    row.parent = parent;
    auto added = row.text.TryAssign(shown.Value().value.View());
    return added ? out.TryPushBack(Move(row)) : Move(added);
}

Result<void> IkRigTreeSource::ShowRows() noexcept {
    Array<SkeletonExtraRow> extras(allocator_);
    for (const Row& row : rows_) {
        if (auto added = extras.TryPushBack(
                {.number = row.number, .parent = row.parent, .text = row.text.View()});
            !added) {
            return added;
        }
    }

    return model_.SetExtras(extras.View());
}

// ---- 고른 것 ----

Optional<IkRigItem> IkRigTreeSource::ItemOf(const SkeletonItemRef& ref) const noexcept {
    if (ref.kind == SkeletonItemKind::Bone) {
        return IkRigItem{.name = ref.name};
    }

    const IkRigItem* const item =
        ref.kind == SkeletonItemKind::Extra ? numbers_.ItemOf(ref.number) : nullptr;
    return item != nullptr ? Optional<IkRigItem>(*item) : Optional<IkRigItem>();
}

Optional<IkRigItem> IkRigTreeSource::ItemAt(uint32 item) const noexcept {
    return item < model_.Items().Size() ? ItemOf(model_.Items()[item].ref) : Optional<IkRigItem>();
}

Optional<SkeletonItemRef> IkRigTreeSource::RefOf(const IkRigItem& item) const noexcept {
    const SkeletonItemRef ref =
        item.kind == IkRigItemKind::Bone
            ? SkeletonItemRef{.name = item.name}
            : SkeletonItemRef{.kind = SkeletonItemKind::Extra, .number = numbers_.Find(item)};
    return model_.Find(ref) != NoSkeletonItem ? Optional<SkeletonItemRef>(ref)
                                              : Optional<SkeletonItemRef>();
}

bool IkRigTreeSource::IsLost(uint32 item) const noexcept {
    return item < model_.Items().Size() &&
           model_.Items()[item].ref.kind == SkeletonItemKind::Extra &&
           model_.Items()[item].parent == NoSkeletonItem;
}

void IkRigTreeSource::PullSelection() noexcept {
    seenSelection_ = state_->Selection().Revision();
    Array<SkeletonItemRef> refs(allocator_);
    for (const IkRigItem& item : state_->Selection().Items()) {
        const Optional<SkeletonItemRef> ref = RefOf(item);
        if (ref && !refs.TryPushBack(*ref)) {
            ik_rig_tree_source::WarnTree(Result<void>::Failure(ErrorCode::OutOfMemory),
                                         "show the selection");
            return;
        }
    }

    if (ik_rig_tree_source::IsSame(refs.View(), picked_.Items())) {
        return;
    }

    isPulling_ = true;
    picked_.Select(Move(refs));
    isPulling_ = false;
}

void IkRigTreeSource::PushSelection() noexcept {
    if (isPulling_ || state_ == nullptr) {
        return;
    }

    Array<IkRigItem> items(allocator_);
    for (const SkeletonItemRef& ref : picked_.Items()) {
        const Optional<IkRigItem> item = ItemOf(ref);
        if (item && !items.TryPushBack(*item)) {
            ik_rig_tree_source::WarnTree(Result<void>::Failure(ErrorCode::OutOfMemory),
                                         "select its items");
            return;
        }
    }

    ik_rig_tree_source::WarnTree(state_->Selection().SetItems(items.View()), "select its items");
    seenSelection_ = state_->Selection().Revision();
}

// ---- SkeletonTreeSource ----

const SkeletonModel& IkRigTreeSource::Model() const noexcept {
    return model_;
}

SkeletonSelection& IkRigTreeSource::Selection() noexcept {
    return picked_;
}

SkeletonSocketFilter IkRigTreeSource::SocketFilter() const noexcept {
    return SkeletonSocketFilter::None;
}

void IkRigTreeSource::SetSocketFilter(SkeletonSocketFilter) noexcept {
}

SkeletonViewSettings IkRigTreeSource::Options() const noexcept {
    SkeletonViewSettings options;
    options.hideParentsWhenFiltering = true;
    return options;
}

bool IkRigTreeSource::CanEditOptions() const noexcept {
    return false;
}

void IkRigTreeSource::ToggleOption(SkeletonViewFlag) noexcept {
}

uint64 IkRigTreeSource::ItemsRevision() const noexcept {
    return itemsRevision_;
}

MulticastDelegate<void()>& IkRigTreeSource::OnModelChanged() noexcept {
    return changed_;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
