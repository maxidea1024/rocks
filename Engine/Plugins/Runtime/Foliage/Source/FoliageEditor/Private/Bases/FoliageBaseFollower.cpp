#include "FoliageBaseFollower.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Selection/FoliageSelectionStep.h"
#include "../Transactions/FoliageEditorSink.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <FoliageTools/Edit/FoliageBaseEdit.h>
#include <FoliageTools/Edit/FoliageKeyChange.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 부모를 바꾸면 월드 변환을 다시 계산해 끝자리가 달라진다. 이만큼은 움직이지 않은 것이다.
constexpr double FoliageBaseMoveTolerance = 1.0e-3;
constexpr double FoliageBaseTurnTolerance = 1.0e-7;

bool HasFoliageBaseMoved(const Transform& before, const Transform& after) noexcept {
    const Quatd& from = before.rotation;
    const Quatd& to = after.rotation;
    const auto isTurned = [&](double sign) noexcept {
        return math::Abs(from.x - to.x * sign) > FoliageBaseTurnTolerance ||
               math::Abs(from.y - to.y * sign) > FoliageBaseTurnTolerance ||
               math::Abs(from.z - to.z * sign) > FoliageBaseTurnTolerance ||
               math::Abs(from.w - to.w * sign) > FoliageBaseTurnTolerance;
    };
    // q와 -q는 같은 회전이다.
    return (after.translation - before.translation).Length() > FoliageBaseMoveTolerance ||
           (after.scale - before.scale).Length() > FoliageBaseTurnTolerance ||
           (isTurned(1.0) && isTurned(-1.0));
}

} // namespace

FoliageBaseFollower::FoliageBaseFollower(World& world, editor::TransactionHistory& history,
                                         SharedPtr<FoliageSelectionState> selection,
                                         FoliageFollowHooks&& hooks) noexcept
    : world_(world), history_(history), selection_(Move(selection)), hooks_(Move(hooks)) {
}

FoliageBaseFollower::~FoliageBaseFollower() {
    history_.RemoveClosingListener(*this);
    history_.RemoveListener(*this);
    if (TerrainWorldSubsystem* const terrains = Terrains()) {
        (void)terrains->OnHeightsChanged().Remove(heightsHandle_);
        (void)terrains->OnTerrainReplaced().Remove(replacedHandle_);
    }
}

Result<void> FoliageBaseFollower::Attach() noexcept {
    // 앞서 단 것은 없앨 때 뗀다. 지형 모듈이 없는 World에는 따라갈 땅도 없다.
    if (TerrainWorldSubsystem* const terrains = Terrains()) {
        auto heights =
            terrains->OnHeightsChanged().TryAddRaw(this, &FoliageBaseFollower::OnHeightsChanged);
        if (!heights) {
            return Result<void>::Failure(heights.Error());
        }

        heightsHandle_ = heights.Value();
        auto replaced =
            terrains->OnTerrainReplaced().TryAddRaw(this, &FoliageBaseFollower::OnTerrainReplaced);
        if (!replaced) {
            return Result<void>::Failure(replaced.Error());
        }

        replacedHandle_ = replaced.Value();
    }

    if (auto listened = history_.AddListener(*this); !listened) {
        return listened;
    }

    auto closing = history_.AddClosingListener(*this, editor::TransactionClosingOrder::Follow);
    if (!closing) {
        history_.RemoveListener(*this);
    }

    return closing;
}

void FoliageBaseFollower::OnTransactionEvent(const editor::TransactionEvent& event) noexcept {
    const bool isReplayed = event.kind == editor::TransactionEventKind::UndoApplied ||
                            event.kind == editor::TransactionEventKind::RedoApplied ||
                            event.kind == editor::TransactionEventKind::Canceled;
    wasReplayed_ = wasReplayed_ || (isReplayed && event.contentChanged);
    if (event.kind != editor::TransactionEventKind::Started) {
        return;
    }

    DropEdited();
    // 앞서 미룬 이동은 이 Transaction의 것이 아니다.
    world_.FlushDeferredEditEffects();
    auto refreshed = index_.Refresh(world_);
    if (refreshed) {
        refreshed = volumes_.Read(world_);
    }

    isReady_ = refreshed.IsOk();
    if (!refreshed) {
        Log::Warning(LogFoliageEditor,
                     "Foliage will not follow the objects moved by this edit: {Error}",
                     ErrorCodeName(refreshed.Error()));
    }
}

void FoliageBaseFollower::OnTransactionClosing(editor::TransactionHistory& history,
                                               uint64 id) noexcept {
    (void)history;
    (void)id;
    if (!isReady_ || index_.Cells().IsEmpty()) {
        DropEdited();
        return;
    }

    if (!hooks_.canWrite.Execute()) {
        WarnAboutKeptPlants();
        DropEdited();
        return;
    }

    isReady_ = false;
    HashSet<ObjectHandle> touched(FoliageAllocator());
    FoliageBasePlan plan;
    auto followed = CollectTouched(touched);
    if (followed && (!touched.IsEmpty() || !edited_.IsEmpty())) {
        const bool isDragging = history_.OpenEditCount() > 0;
        if (!isDragging) {
            world_.FlushDeferredEditEffects();
        }

        followed = Plan(touched, plan);
        if (followed && (!plan.IsEmpty() || !edited_.IsEmpty())) {
            // 끌기가 끝나지 않았으면 값이 아직 정해지지 않았고 구조 단계도 기록할 수 없다.
            followed = isDragging ? Result<void>::Failure(ErrorCode::Busy) : Run(plan);
        }
    }

    if (!followed) {
        Log::Warning(LogFoliageEditor,
                     "Foliage could not follow the objects moved by an edit: {Error}",
                     ErrorCodeName(followed.Error()));
    }

    DropEdited();
}

void FoliageBaseFollower::WarnAboutKeptPlants() const noexcept {
    HashSet<ObjectHandle> touched(FoliageAllocator());
    Array<FoliageRowKey> gone(FoliageAllocator());
    if (CollectTouched(touched) && volumes_.AppendGoneRows(world_, touched, gone) &&
        !gone.IsEmpty()) {
        Log::Warning(LogFoliageEditor,
                     "The plants of a deleted foliage volume were kept because the foliage cannot "
                     "be edited now.");
    }
}

Result<void> FoliageBaseFollower::CollectTouched(HashSet<ObjectHandle>& out) const noexcept {
    Array<ObjectHandle> objects(FoliageAllocator());
    if (auto listed = history_.CollectOpenObjects(objects); !listed) {
        return listed;
    }

    for (ObjectHandle object : objects) {
        // 컴포넌트의 바깥은 Actor이고, 그 바깥은 Level이다.
        while (!object.IsNull() && !out.Contains(object)) {
            if (auto added = out.Add(object); !added) {
                return Result<void>::Failure(added.Error());
            }

            auto outer = world_.Objects().GetOuter(world_.Access(), object);
            object = outer ? outer.Value() : ObjectHandle{};
        }
    }

    return Result<void>::Success();
}

bool FoliageBaseFollower::IsTouched(ObjectHandle component,
                                    const HashSet<ObjectHandle>& touched) const noexcept {
    while (!component.IsNull()) {
        ObjectHandle owner;
        ObjectHandle parent;
        (void)world_.With<SceneComponent>(component, [&](const SceneComponent& value) noexcept {
            owner = value.GetOwner();
            parent = value.Parent();
        });
        if (touched.Contains(component) || touched.Contains(owner)) {
            return true;
        }

        component = parent;
    }

    return false;
}

Result<void> FoliageBaseFollower::Plan(const HashSet<ObjectHandle>& touched,
                                       FoliageBasePlan& out) noexcept {
    FoliageBaseCopies copies(world_);
    if (auto read = copies.Read(history_); !read) {
        return read;
    }

    if (auto found = volumes_.AppendGoneRows(world_, touched, out.goneVolumes); !found) {
        return found;
    }

    for (const FoliageBaseCell& cell : index_.Cells()) {
        Transform place;
        uint64 revision = 0;
        auto read = world_.With<FoliageCellComponent>(
            cell.component, [&](const FoliageCellComponent& value) noexcept {
                place = value.WorldTransformOrComponents();
                revision = value.BasesRevision();
            });
        // 지워진 칸과, 이 Transaction이 바닥 표를 고친 칸이다. 뒤의 것은 번호가 바뀌었을 수 있고,
        // 고친 쪽이 이미 지금 자리에 맞춰 놓았다.
        if (!read || revision != cell.revision) {
            continue;
        }

        const bool hasCellMoved = HasFoliageBaseMoved(cell.place, place);
        for (const FoliageBaseStart& base : cell.bases) {
            if (base.component.IsNull()) {
                continue;
            }

            // 칸도 옮겨졌으면 식생이 저장된 바닥의 자리와 맞지 않아 어디에 놓을지 알 수 없다.
            if (!copies.IsEmpty() && !hasCellMoved) {
                if (auto planned = PlanCopies(cell, base, copies, out); !planned) {
                    return planned;
                }
            }

            if (auto planned = PlanBase(cell, base, hasCellMoved, touched, out); !planned) {
                return planned;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageBaseFollower::PlanCopies(const FoliageBaseCell& cell,
                                             const FoliageBaseStart& base,
                                             const FoliageBaseCopies& copies,
                                             FoliageBasePlan& out) const noexcept {
    Array<ObjectHandle> found(FoliageAllocator());
    if (auto searched = copies.Find(cell, base, found); !searched) {
        return searched;
    }

    for (const ObjectHandle component : found) {
        const FoliageRowKey row{cell.component, base.row};
        if (auto pushed = out.copies.TryPushBack(FoliageBaseCopy{row, component}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageBaseFollower::PlanBase(const FoliageBaseCell& cell,
                                           const FoliageBaseStart& base, bool hasCellMoved,
                                           const HashSet<ObjectHandle>& touched,
                                           FoliageBasePlan& out) noexcept {
    const FoliageRowKey row{cell.component, base.row};
    ObjectHandle component = base.component;
    Transform now;
    // 지우기로 한 바닥은 World가 정리하기 전에도 없는 것이다. 정리는 Transaction을 닫은 뒤로 밀릴
    // 수 있다.
    const auto read = [&]() noexcept {
        return !world_.IsPendingDestroy(component) &&
               world_
                   .With<SceneComponent>(component,
                                         [&now](const SceneComponent& value) noexcept {
                                             now = value.WorldTransformOrComponents();
                                         })
                   .IsOk();
    };
    if (!read()) {
        const bool isDeleted = touched.Contains(base.component) || touched.Contains(base.owner);
        if (base.terrain != Guid{}) {
            // 지형은 컴포넌트의 이름을 다시 쓴다. 같은 이름이 같은 자리라는 뜻이 아니므로 이름으로
            // 찾지 않는다.
            return isDeleted ? PlanTerrain(row, base.terrain, out) : Result<void>::Success();
        }

        auto found = FoliageBaseIndex::FindComponent(world_, cell, base.row);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        component = found.Value();
        if (component.IsNull() || !read()) {
            return isDeleted ? out.gone.TryPushBack(row) : Result<void>::Success();
        }
    }

    if (!HasFoliageBaseMoved(base.place, now) || !IsTouched(component, touched)) {
        return Result<void>::Success();
    }

    return out.moves.TryPushBack(FoliageBaseMove{row, now, hasCellMoved});
}

Result<void> FoliageBaseFollower::Run(const FoliageBasePlan& plan) noexcept {
    FoliageEditorSink sink(history_, world_);
    sink.SetLevelEditable(true);
    if (auto joined = sink.Join(); !joined) {
        return joined;
    }

    Array<FoliageKeyChange> changes(FoliageAllocator());
    {
        auto edit = FoliageBaseEdit::Begin(world_, sink);
        if (!edit) {
            return Result<void>::Failure(edit.Error());
        }

        if (auto removed = edit.Value().RemoveVolumes(plan.goneVolumes.View()); !removed) {
            return removed;
        }

        // 원본의 식생이 아직 처음 자리에 있을 때 한다.
        if (auto copied = edit.Value().Copy(plan.copies.View()); !copied) {
            return copied;
        }

        if (auto rebound = edit.Value().Rebind(plan.rebinds.View()); !rebound) {
            return rebound;
        }

        if (auto moved = edit.Value().Move(plan.moves.View()); !moved) {
            return moved;
        }

        if (auto removed = edit.Value().Remove(plan.gone.View()); !removed) {
            return removed;
        }

        if (!edited_.IsEmpty()) {
            if (auto snapped = SnapGrounds(edit.Value(), edited_, true); !snapped) {
                return snapped;
            }
        }

        if (auto finished = edit.Value().Finish(changes); !finished) {
            return Result<void>::Failure(finished.Error());
        }
    }

    sink.End(true);
    if (changes.IsEmpty() || selection_->current.IsEmpty()) {
        return Result<void>::Success();
    }

    // 칸을 넘은 식생은 번호가 바뀌었다.
    auto renamed = selection_->current.Renamed(changes.View());
    return renamed ? FoliageSelectionStep::Change(history_, selection_, Move(renamed.Value()))
                   : Result<void>::Failure(renamed.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
