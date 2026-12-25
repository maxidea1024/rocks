// Splines 도구의 고르기와 고치기(Docs/Design/Terrain 8.12.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "../TerrainToolTarget.h"
#include "../TerrainToolTransaction.h"
#include "TerrainSplineEditing.h"
#include "TerrainSplineHit.h"
#include "TerrainSplineLinks.h"
#include "TerrainSplinePath.h"
#include "TerrainSplineSelectionStep.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView SplineSelectTitle = "Select Terrain Splines";
constexpr StringView SplineAddPointTitle = "Add Terrain Spline Control Point";
constexpr StringView SplineJoinTitle = "Add Terrain Spline Segment";
constexpr StringView SplineSplitTitle = "Split Terrain Spline Segment";
constexpr StringView SplineFlipTitle = "Flip Terrain Spline Segment";
constexpr StringView SplineRotateTitle = "Auto-rotate Terrain Spline Control Points";
constexpr StringView SplineTangentTitle = "Auto-flip Terrain Spline Tangents";
constexpr StringView SplineSnapTitle = "Snap Terrain Spline to Ground";

void LogSplineFailure(StringView title, ErrorCode error) noexcept {
    Log::Error(LogTerrainEditor, "\"{Title}\" failed and nothing was changed: {Error}", title,
               ErrorCodeName(error));
}

// index가 없으면 뒤에 붙인다.
Result<void> AddSplineIndex(Array<uint32>& indices, uint32 index) noexcept {
    return indices.Contains(index) ? Result<void>::Success() : indices.TryPushBack(index);
}

// 끝난 점과 이어진 segment의 방향을 이어 가도록, point가 새 segment의 시작인지다: 이어진 것이
// 없거나 첫 연결이 segment의 끝일 때다(UE).
bool StartsSplineSegment(const TerrainSplineEdit& edit, uint32 point) noexcept {
    const uint32 first = edit.FirstSegment(point);
    return first == TerrainSplineEdit::NoIndex || edit.Network().segments[first].endPoint == point;
}

// next에 Apply가 만들 객체가 있는지다.
bool ChoosesNewSplines(const TerrainSplineEdit& edit, const TerrainSplineIndices& next) noexcept {
    for (const uint32 point : next.points) {
        if (edit.PointAt(point).IsNull()) {
            return true;
        }
    }

    for (const uint32 segment : next.segments) {
        if (edit.SegmentAt(segment).IsNull()) {
            return true;
        }
    }

    return false;
}

// 고른 것이 이보다 많으면 목록을 정렬해 찾는다. 화면을 그릴 때마다 찾으므로 적을 때는 할당하지
// 않는다.
constexpr usize SplineLinearFinds = 8;

// 목록의 객체 하나와 그 번호다.
struct SplineSlot {
    ObjectHandle object;
    uint32 index = 0;
};

// chosen의 객체마다 목록(count개, at(번호)가 객체)의 번호를 out 뒤에 붙인다. 목록에 없는 것은
// 건너뛴다. 오류: 할당 실패.
template <typename At>
Result<void> FindSplineObjects(Span<const ObjectHandle> chosen, usize count, const At& at,
                               Array<uint32>& out) noexcept {
    if (chosen.Size() <= SplineLinearFinds) {
        for (const ObjectHandle object : chosen) {
            for (uint32 index = 0; !object.IsNull() && index < count; ++index) {
                if (at(index) != object) {
                    continue;
                }

                if (auto added = out.TryPushBack(index); !added) {
                    return added;
                }

                break;
            }
        }

        return Result<void>::Success();
    }

    Array<SplineSlot> slots(TerrainAllocator());
    if (auto reserved = slots.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (const ObjectHandle object = at(index); !object.IsNull()) {
            (void)slots.TryPushBack({object, index}); // 자리를 확보했다
        }
    }

    const auto isLess = [](const SplineSlot& left, const SplineSlot& right) noexcept {
        return ObjectHandleLess(left.object, right.object);
    };
    algo::Sort(Span<SplineSlot>(slots.Data(), slots.Size()), isLess);
    for (const ObjectHandle object : chosen) {
        const usize found = algo::BinarySearch(slots.View(), SplineSlot{object, 0}, isLess);
        if (found == algo::NotFound) {
            continue;
        }

        if (auto added = out.TryPushBack(slots[found].index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadSplineChoice(const TerrainSplineEdit& edit, const TerrainSplineIndices& next,
                              const Guid& terrain, TerrainSplineSelection& out) noexcept {
    out.terrain = terrain;
    for (const uint32 point : next.points) {
        if (auto added = out.points.TryPushBack(edit.PointAt(point)); !added) {
            return added;
        }
    }

    for (const uint32 segment : next.segments) {
        if (auto added = out.segments.TryPushBack(edit.SegmentAt(segment)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 고른 점들을 놓고 거기 이어진 segment를 더 고른다.
Result<void> SwitchToSplineSegments(const TerrainSplineLinks& links,
                                    TerrainSplineIndices& chosen) noexcept {
    HashSet<uint32> picked(TerrainAllocator());
    for (const uint32 segment : chosen.segments) {
        if (auto added = picked.Add(segment); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const uint32 point : chosen.points) {
        for (uint32 slot = links.First(point); slot != TerrainSplineLinks::None;
             slot = links.Next(slot)) {
            const uint32 segment = TerrainSplineLinks::SegmentOf(slot);
            if (picked.Contains(segment)) {
                continue;
            }

            if (auto added = picked.Add(segment); !added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto added = chosen.segments.TryPushBack(segment); !added) {
                return added;
            }
        }
    }

    chosen.points.Clear();
    return Result<void>::Success();
}

// 고른 segment들을 놓고 그 두 끝 점을 더 고른다.
Result<void> SwitchToSplinePoints(const TerrainSplineEdit& edit,
                                  TerrainSplineIndices& chosen) noexcept {
    HashSet<uint32> picked(TerrainAllocator());
    for (const uint32 point : chosen.points) {
        if (auto added = picked.Add(point); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const uint32 segment : chosen.segments) {
        const TerrainSplineSegmentValues& values = edit.Network().segments[segment];
        for (const uint32 point : {values.startPoint, values.endPoint}) {
            if (!edit.HasPoint(point) || picked.Contains(point)) {
                continue;
            }

            if (auto added = picked.Add(point); !added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto added = chosen.points.TryPushBack(point); !added) {
                return added;
            }
        }
    }

    chosen.segments.Clear();
    return Result<void>::Success();
}

// 새 점이 고른 점에서 받지 않는 값을 처음 값으로 돌린다: 메시와 그 배율, 메시가 있는 점만 쓰는
// 칠과 높이 옵션이다(UE도 폭과 감쇠만 복사한다).
void ClearSplinePointMesh(TerrainSplinePointValues& values) noexcept {
    const TerrainSplinePointValues fresh;
    values.layerName = fresh.layerName;
    values.raisesTerrain = fresh.raisesTerrain;
    values.lowersTerrain = fresh.lowersTerrain;
    values.meshOffset = fresh.meshOffset;
    values.meshScale = fresh.meshScale;
    values.mesh = fresh.mesh;
}

} // namespace

TerrainSplineEditing::TerrainSplineEditing(TerrainToolTarget& target,
                                           TerrainSplineMeshSource& meshes,
                                           SharedPtr<TerrainSplineSelection> selection) noexcept
    : target_(target), meshes_(meshes), selection_(Move(selection)) {
}

// --- 고르기

bool TerrainSplineEditing::ChangeSelection(TerrainSplineSelection&& next) noexcept {
    if (selection_->IsSame(next)) {
        return false;
    }

    TerrainToolTransaction transaction(target_, SplineSelectTitle);
    if (!transaction.Open()) {
        return false; // 까닭은 로그에 있다
    }

    if (!TerrainSplineSelectionStep::Change(target_.History(), selection_, Move(next))) {
        transaction.Cancel();
        return false;
    }

    transaction.Close();
    return true;
}

bool TerrainSplineEditing::Select(const TerrainSplineHit& hit, bool isAdding) noexcept {
    TerrainSplineSelection next;
    Result<void> made = Result<void>::Success();
    if (isAdding && hit.terrain == selection_->terrain) {
        made = next.TryCopyFrom(*selection_);
    }

    next.terrain = hit.terrain;
    Array<ObjectHandle>& list = hit.isSegment ? next.segments : next.points;
    bool isRemoved = false;
    for (usize index = 0; made && index < list.Size(); ++index) {
        if (list[index] == hit.object) {
            made = list.TryRemoveAt(index);
            isRemoved = true;
            break;
        }
    }

    if (made && !isRemoved) {
        made = list.TryPushBack(hit.object);
    }

    if (!made) {
        LogSplineFailure(SplineSelectTitle, made.Error());
        return false;
    }

    return ChangeSelection(Move(next));
}

bool TerrainSplineEditing::ClearSelection() noexcept {
    return ChangeSelection(TerrainSplineSelection());
}

template <class Change>
bool TerrainSplineEditing::ChangeChosen(const Change& change) noexcept {
    const Optional<TerrainSplineEdit> edit = Open();
    TerrainSplineIndices chosen;
    if (!edit || !ReadIndices(*edit, chosen)) {
        return false;
    }

    TerrainSplineSelection next;
    Result<void> made = change(*edit, chosen);
    if (made) {
        made = ReadSplineChoice(*edit, chosen, target_.TerrainGuid(), next);
    }

    if (!made) {
        LogSplineFailure(SplineSelectTitle, made.Error());
        return false;
    }

    return ChangeSelection(Move(next));
}

bool TerrainSplineEditing::SelectConnected() noexcept {
    return !selection_->IsEmpty() &&
           ChangeChosen([](const TerrainSplineEdit& edit, TerrainSplineIndices& chosen) noexcept {
               TerrainSplineLinks links;
               auto built = links.Build(edit.Network());
               return built ? links.AddConnected(chosen) : Move(built);
           });
}

bool TerrainSplineEditing::SelectAllPoints() noexcept {
    return ChangeChosen([](const TerrainSplineEdit& edit, TerrainSplineIndices& chosen) noexcept {
        chosen.points.Clear();
        chosen.segments.Clear();
        auto added = Result<void>::Success();
        for (uint32 point = 0; added && point < edit.Network().points.Size(); ++point) {
            added = edit.HasPoint(point) ? chosen.points.TryPushBack(point) : Move(added);
        }

        return added;
    });
}

bool TerrainSplineEditing::SelectAllSegments() noexcept {
    return ChangeChosen([](const TerrainSplineEdit& edit, TerrainSplineIndices& chosen) noexcept {
        chosen.points.Clear();
        chosen.segments.Clear();
        auto added = Result<void>::Success();
        for (uint32 segment = 0; added && segment < edit.Network().segments.Size(); ++segment) {
            added = edit.HasSegment(segment) ? chosen.segments.TryPushBack(segment) : Move(added);
        }

        return added;
    });
}

bool TerrainSplineEditing::Step(TerrainSplineStep step) noexcept {
    if (selection_->IsEmpty()) {
        return false;
    }

    return ChangeChosen(
        [step](const TerrainSplineEdit& edit, TerrainSplineIndices& chosen) noexcept {
            TerrainSplineLinks links;
            TerrainSplinePath path;
            auto built = links.Build(edit.Network());
            if (built) {
                built = path.Build(links, chosen);
            }

            const uint32 found = built ? path.Find(chosen, step) : TerrainSplinePath::None;
            if (found == TerrainSplinePath::None) {
                return built; // 고를 것이 없다. 그대로 둔다
            }

            const bool isAdding =
                step == TerrainSplineStep::AddPrevious || step == TerrainSplineStep::AddNext;
            const bool isSegment = !chosen.segments.IsEmpty();
            Array<uint32>& picked = isSegment ? chosen.segments : chosen.points;
            (isSegment ? chosen.points : chosen.segments).Clear();
            if (!isAdding) {
                picked.Clear();
            }

            return picked.TryPushBack(found);
        });
}

bool TerrainSplineEditing::SelectConnectedKind() noexcept {
    return !selection_->IsEmpty() &&
           ChangeChosen([](const TerrainSplineEdit& edit, TerrainSplineIndices& chosen) noexcept {
               TerrainSplineLinks links;
               auto made = links.Build(edit.Network());
               if (made && !chosen.segments.IsEmpty()) {
                   made = SwitchToSplineSegments(links, chosen);
               }

               return made ? links.AddConnected(chosen) : Move(made);
           });
}

bool TerrainSplineEditing::SwitchKind() noexcept {
    return !selection_->IsEmpty() &&
           ChangeChosen([](const TerrainSplineEdit& edit, TerrainSplineIndices& chosen) noexcept {
               TerrainSplineLinks links;
               auto made = links.Build(edit.Network());
               if (made) {
                   made = chosen.segments.IsEmpty() ? SwitchToSplineSegments(links, chosen)
                                                    : SwitchToSplinePoints(edit, chosen);
               }

               return made;
           });
}

void TerrainSplineEditing::RefreshSteps() noexcept {
    World& world = target_.GetWorld();
    const TerrainInfo* info = selection_->IsEmpty() ? nullptr : target_.Info();
    const ObjectHandle component =
        info != nullptr ? TerrainSplinesComponent::Find(world, info->Owner()) : ObjectHandle{};
    uint64 revision = 0;
    // 모양이 값의 바뀜을 센다. 읽지 못하면 길도 없다.
    const bool isRead =
        !component.IsNull() &&
        world
            .With<TerrainSplinesComponent>(
                component,
                [&](TerrainSplinesComponent& splines) noexcept -> Result<void> {
                    const auto shape = splines.Shape();
                    revision = splines.ShapeRevision();
                    return shape ? Result<void>::Success() : Result<void>::Failure(shape.Error());
                })
            .IsOk();
    if (!isRead) {
        steps_ = 0;
        stepComponent_ = ObjectHandle{};
        return;
    }

    if (component == stepComponent_ && revision == stepRevision_ &&
        selection_->IsSame(stepSelection_)) {
        return;
    }

    steps_ = 0;
    stepComponent_ = ObjectHandle{};
    const Optional<TerrainSplineEdit> edit = Open();
    TerrainSplineIndices chosen;
    if (!edit || !ReadIndices(*edit, chosen)) {
        return; // 까닭은 로그에 있다
    }

    TerrainSplineLinks links;
    TerrainSplinePath path;
    auto built = links.Build(edit->Network());
    if (built) {
        built = path.Build(links, chosen);
    }

    if (built) {
        built = stepSelection_.TryCopyFrom(*selection_);
    }

    if (!built) {
        Log::Warning(LogTerrainEditor,
                     "The path of the selected terrain splines could not be "
                     "found: {Error}",
                     ErrorCodeName(built.Error()));
        return;
    }

    for (uint32 step = 0; step < TerrainSplineStepCount; ++step) {
        const auto kind = static_cast<TerrainSplineStep>(step);
        steps_ |= path.Find(chosen, kind) != TerrainSplinePath::None ? StepBit(kind) : 0;
    }

    stepComponent_ = component;
    stepRevision_ = revision;
}

bool TerrainSplineEditing::DropGone() noexcept {
    if (selection_->IsEmpty()) {
        return false;
    }

    World& world = target_.GetWorld();
    const TerrainWorldSubsystem* subsystem = target_.Subsystem();
    const TerrainInfo* info =
        subsystem != nullptr ? subsystem->FindInfo(selection_->terrain) : nullptr;
    const ObjectHandle component =
        info != nullptr ? TerrainSplinesComponent::Find(world, info->Owner()) : ObjectHandle{};
    if (component.IsNull()) {
        selection_->Clear();
        return true;
    }

    const Result<bool> dropped = world.With<TerrainSplinesComponent>(
        component, [&](TerrainSplinesComponent& splines) noexcept {
            return selection_->DropGone(splines.points.View(), splines.segments.View());
        });
    if (!dropped) {
        Log::Warning(LogTerrainEditor, "The terrain spline selection could not be checked: {Error}",
                     ErrorCodeName(dropped.Error()));
        return false;
    }

    return dropped.Value();
}

void TerrainSplineEditing::ForgetSelection() noexcept {
    selection_->Clear();
}

// --- 재료

Optional<TerrainSplineEdit> TerrainSplineEditing::Open() const noexcept {
    const TerrainInfo* info = target_.Info();
    if (info == nullptr || info->Owner().IsNull()) {
        return {};
    }

    auto opened = TerrainSplineEdit::Open(target_.GetWorld(), info->Owner(), &meshes_);
    if (!opened) {
        Log::Error(LogTerrainEditor, "The terrain splines could not be read: {Error}",
                   ErrorCodeName(opened.Error()));
        return {};
    }

    return Optional<TerrainSplineEdit>(Move(opened.Value()));
}

bool TerrainSplineEditing::ReadIndices(const TerrainSplineEdit& edit,
                                       TerrainSplineIndices& out) const noexcept {
    auto read = FindSplineObjects(
        selection_->points.View(), edit.Network().points.Size(),
        [&edit](uint32 point) noexcept { return edit.PointAt(point); }, out.points);
    if (read) {
        read = FindSplineObjects(
            selection_->segments.View(), edit.Network().segments.Size(),
            [&edit](uint32 segment) noexcept { return edit.SegmentAt(segment); }, out.segments);
    }

    if (!read) {
        Log::Error(LogTerrainEditor, "The selected terrain splines could not be read: {Error}",
                   ErrorCodeName(read.Error()));
    }

    return read.IsOk();
}

bool TerrainSplineEditing::Commit(TerrainSplineEdit& edit, StringView title,
                                  const TerrainSplineIndices* next) noexcept {
    const auto choose = [&]() noexcept -> Result<void> {
        TerrainSplineSelection chosen;
        if (auto read = ReadSplineChoice(edit, *next, target_.TerrainGuid(), chosen); !read) {
            return read;
        }

        return selection_->IsSame(chosen) ? Result<void>::Success()
                                          : TerrainSplineSelectionStep::Change(
                                                target_.History(), selection_, Move(chosen));
    };
    const bool choosesNew = next != nullptr && ChoosesNewSplines(edit, *next);
    bool isChanged = false;
    TerrainToolTransaction transaction(target_, title);
    const auto run = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        // 지우기 전에 고른 것을 기록한다. undo가 객체를 먼저 되살리고 고른 것을 돌려놓는다.
        if (next != nullptr && !choosesNew) {
            if (auto chosen = choose(); !chosen) {
                return chosen;
            }
        }

        auto applied = edit.Apply(sink);
        if (!applied) {
            return Result<void>::Failure(applied.Error());
        }

        isChanged = applied.Value();
        return choosesNew ? choose() : Result<void>::Success();
    };
    const auto done = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(
        [&run](TerrainChangeSink& sink) noexcept { return run(sink); }));
    if (!done) {
        // 다른 편집에 막혀 열지 못한 것은 Transaction이 이미 알렸다.
        if (transaction.IsOpen() || done.Error() != ErrorCode::Busy) {
            LogSplineFailure(title, done.Error());
        }

        transaction.Cancel();
        return false;
    }

    transaction.Close();
    return isChanged;
}

// --- 고치기

bool TerrainSplineEditing::AddPoint(const Vec3d& location) noexcept {
    Optional<TerrainSplineEdit> edit = Open();
    TerrainSplineIndices chosen;
    if (!edit || !ReadIndices(*edit, chosen)) {
        return false;
    }

    const auto run = [&](TerrainSplineIndices& next) noexcept -> Result<void> {
        const auto toLocal = edit->ComponentToWorld().TryInverse();
        if (!toLocal) {
            return Result<void>::Failure(toLocal.Error());
        }

        TerrainSplinePointValues values;
        const Vec3d at = toLocal.Value().TransformPoint(location);
        if (!chosen.points.IsEmpty()) {
            const uint32 first = chosen.points[0];
            values = edit->Network().points[first];
            ClearSplinePointMesh(values);
            const Vec3d toNew = at - values.location;
            values.rotation = Rotator<double>::FromDirection(
                StartsSplineSegment(*edit, first) ? toNew : toNew * -1.0);
        }

        values.location = at;
        const auto added = edit->AddPoint(values);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        const uint32 made = added.Value();
        for (const uint32 point : chosen.points) {
            const bool isStart = StartsSplineSegment(*edit, point);
            const uint32 start = isStart ? point : made;
            const uint32 end = isStart ? made : point;
            if (edit->CheckJoin(start, end) != TerrainSplineJoinRefusal::None) {
                continue;
            }

            if (auto joined = edit->Join(start, end); !joined) {
                return Result<void>::Failure(joined.Error());
            }

            // 새 점은 늘 돌린다. 시작을 먼저 돌린다(UE).
            for (const uint32 turned : {start, end}) {
                if (turned == made || options_.autoRotates) {
                    edit->AutoRotate(turned, options_.rotatesForward);
                }
            }
        }

        return next.points.TryPushBack(made);
    };
    TerrainSplineIndices next;
    if (auto made = run(next); !made) {
        LogSplineFailure(SplineAddPointTitle, made.Error());
        return false;
    }

    return Commit(*edit, SplineAddPointTitle, &next);
}

bool TerrainSplineEditing::JoinTo(ObjectHandle point) noexcept {
    Optional<TerrainSplineEdit> edit = Open();
    TerrainSplineIndices chosen;
    if (!edit || !ReadIndices(*edit, chosen)) {
        return false;
    }

    const uint32 end = edit->FindPoint(point);
    for (const uint32 start : chosen.points) {
        if (edit->CheckJoin(start, end) != TerrainSplineJoinRefusal::None) {
            continue; // 자기 자신이거나 이미 이어졌다
        }

        if (auto joined = edit->Join(start, end); !joined) {
            LogSplineFailure(SplineJoinTitle, joined.Error());
            return false;
        }

        if (options_.autoRotates) {
            edit->AutoRotate(start, options_.rotatesForward);
            edit->AutoRotate(end, options_.rotatesForward);
        }
    }

    return Commit(*edit, SplineJoinTitle);
}

bool TerrainSplineEditing::Split(ObjectHandle segment, const Vec3d& location) noexcept {
    Optional<TerrainSplineEdit> edit = Open();
    if (!edit) {
        return false;
    }

    const auto toLocal = edit->ComponentToWorld().TryInverse();
    const auto split =
        toLocal ? edit->Split(edit->FindSegment(segment), toLocal.Value().TransformPoint(location))
                : Result<uint32>::Failure(toLocal.Error());
    if (!split) {
        LogSplineFailure(SplineSplitTitle, split.Error());
        return false;
    }

    const TerrainSplineIndices none;
    return Commit(*edit, SplineSplitTitle, &none);
}

bool TerrainSplineEditing::ReadTouchedPoints(const TerrainSplineEdit& edit,
                                             Array<uint32>& out) const noexcept {
    TerrainSplineIndices chosen;
    if (!ReadIndices(edit, chosen)) {
        return false;
    }

    out = Move(chosen.points);
    for (const uint32 segment : chosen.segments) {
        const TerrainSplineSegmentValues values = edit.Network().segments[segment];
        for (const uint32 point : {values.startPoint, values.endPoint}) {
            if (!edit.HasPoint(point)) {
                continue; // 손상된 segment다
            }

            if (auto added = AddSplineIndex(out, point); !added) {
                Log::Error(LogTerrainEditor,
                           "The selected terrain splines could not be read: {Error}",
                           ErrorCodeName(added.Error()));
                return false;
            }
        }
    }

    return true;
}

template <class Change>
bool TerrainSplineEditing::ChangePoints(StringView title, Change&& change) noexcept {
    Optional<TerrainSplineEdit> edit =
        selection_->IsEmpty() ? Optional<TerrainSplineEdit>() : Open();
    Array<uint32> points(TerrainAllocator());
    if (!edit || !ReadTouchedPoints(*edit, points)) {
        return false;
    }

    for (const uint32 point : points) {
        if (const Result<void> changed = change(*edit, point); !changed) {
            LogSplineFailure(title, changed.Error());
            return false;
        }
    }

    return Commit(*edit, title);
}

bool TerrainSplineEditing::RotatePoints() noexcept {
    return ChangePoints(SplineRotateTitle, [this](TerrainSplineEdit& edit, uint32 point) noexcept {
        edit.AutoRotate(point, options_.rotatesForward);
        return Result<void>::Success();
    });
}

bool TerrainSplineEditing::FlipTangents() noexcept {
    return ChangePoints(SplineTangentTitle, [](TerrainSplineEdit& edit, uint32 point) noexcept {
        for (uint32 segment = 0; segment < edit.Network().segments.Size(); ++segment) {
            const TerrainSplineSegmentValues& values = edit.Network().segments[segment];
            if (values.startPoint == point || values.endPoint == point) {
                edit.AutoFlipTangents(segment);
            }
        }

        return Result<void>::Success();
    });
}

bool TerrainSplineEditing::SnapToGround() noexcept {
    TerrainWorldSubsystem* subsystem = target_.Subsystem();
    return subsystem != nullptr &&
           ChangePoints(SplineSnapTitle, [&](TerrainSplineEdit& edit, uint32 point) noexcept {
               const auto toLocal = edit.ComponentToWorld().TryInverse();
               if (!toLocal) {
                   return Result<void>::Failure(toLocal.Error());
               }

               TerrainSplinePointValues values = edit.Network().points[point];
               Vec3d world = edit.ComponentToWorld().TransformPoint(values.location);
               const Optional<double> height =
                   subsystem->HeightAtLocation(target_.TerrainGuid(), world);
               if (!height) {
                   return Result<void>::Success(); // 지형 밖의 점은 그대로 둔다
               }

               world.z = *height;
               values.location = toLocal.Value().TransformPoint(world);
               return edit.SetPoint(point, values);
           });
}

bool TerrainSplineEditing::FlipSegments() noexcept {
    Optional<TerrainSplineEdit> edit =
        selection_->segments.IsEmpty() ? Optional<TerrainSplineEdit>() : Open();
    TerrainSplineIndices chosen;
    if (!edit || !ReadIndices(*edit, chosen)) {
        return false;
    }

    for (const uint32 segment : chosen.segments) {
        edit->Flip(segment);
    }

    return Commit(*edit, SplineFlipTitle);
}

// --- 복사와 붙이기

bool TerrainSplineEditing::CopyChosen(TerrainSplineNetwork& out, usize& skipped) const noexcept {
    skipped = 0;
    const Optional<TerrainSplineEdit> edit =
        selection_->IsEmpty() ? Optional<TerrainSplineEdit>() : Open();
    TerrainSplineIndices chosen;
    if (!edit || !ReadIndices(*edit, chosen)) {
        return false;
    }

    const auto copied = edit->CopyPart(chosen.points.View(), chosen.segments.View(), out);
    if (!copied) {
        Log::Error(LogTerrainEditor, "The selected terrain splines could not be copied: {Error}",
                   ErrorCodeName(copied.Error()));
        return false;
    }

    skipped = copied.Value();
    if (skipped != 0) {
        Log::Warning(LogTerrainEditor,
                     "Skipped {Count} damaged spline points and segments while copying the "
                     "selected terrain splines",
                     skipped);
    }

    return !out.points.IsEmpty();
}

bool TerrainSplineEditing::Paste(const TerrainSplineNetwork& network, const Vec3d& offset,
                                 StringView title) noexcept {
    Optional<TerrainSplineEdit> edit =
        network.points.IsEmpty() ? Optional<TerrainSplineEdit>() : Open();
    if (!edit) {
        return false;
    }

    const auto run = [&](TerrainSplineIndices& next) noexcept -> Result<void> {
        TerrainSplineNetwork moved;
        if (auto copied = moved.TryCopyFrom(network); !copied) {
            return copied;
        }

        for (TerrainSplinePointValues& point : moved.points) {
            point.location = point.location + offset;
        }

        uint32 point = static_cast<uint32>(edit->Network().points.Size());
        uint32 segment = static_cast<uint32>(edit->Network().segments.Size());
        auto added = edit->AddNetwork(moved);
        for (; added && point < edit->Network().points.Size(); ++point) {
            added = next.points.TryPushBack(point);
        }

        for (; added && segment < edit->Network().segments.Size(); ++segment) {
            added = next.segments.TryPushBack(segment);
        }

        return added;
    };
    TerrainSplineIndices next;
    if (auto made = run(next); !made) {
        LogSplineFailure(title, made.Error());
        return false;
    }

    return Commit(*edit, title, &next);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
