// Splines 도구의 고르기와 고치기(Docs/Design/Terrain 8.12.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "../TerrainToolTarget.h"
#include "../TerrainToolTransaction.h"
#include "TerrainSplineEditing.h"
#include "TerrainSplineHit.h"
#include "TerrainSplineSelectionStep.h"

#include <Base/InitializerList.h>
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

} // namespace

TerrainSplineEditing::TerrainSplineEditing(TerrainToolTarget& target,
                                           SharedPtr<TerrainSplineSelection> selection) noexcept
    : target_(target), selection_(Move(selection)) {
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

bool TerrainSplineEditing::SelectConnected() noexcept {
    const Optional<TerrainSplineEdit> edit =
        selection_->IsEmpty() ? Optional<TerrainSplineEdit>() : Open();
    TerrainSplineIndices chosen;
    if (!edit || !ReadIndices(*edit, chosen)) {
        return false;
    }

    const TerrainSplineNetwork& network = edit->Network();
    Array<bool> isPointChosen(TerrainAllocator());
    Array<bool> isSegmentChosen(TerrainAllocator());
    // 점마다 이어진 segment의 끝이다: heads는 점의 첫 자리, nexts는 다음 자리(없으면 NoIndex)다.
    // 자리는 segment · 2 + 끝이다.
    Array<uint32> heads(TerrainAllocator());
    Array<uint32> nexts(TerrainAllocator());
    Result<void> made = isPointChosen.TryResize(network.points.Size());
    for (Array<uint32>* const links : {&heads, &nexts}) {
        if (made) {
            made = links->TryResize(links == &heads ? network.points.Size()
                                                    : network.segments.Size() * 2);
        }
    }

    if (made) {
        made = isSegmentChosen.TryResize(network.segments.Size());
    }

    if (!made) {
        LogSplineFailure(SplineSelectTitle, made.Error());
        return false;
    }

    for (usize point = 0; point < network.points.Size(); ++point) {
        isPointChosen[point] = false;
        heads[point] = TerrainSplineEdit::NoIndex;
    }

    for (usize segment = network.segments.Size(); segment > 0; --segment) {
        const TerrainSplineSegmentValues& values = network.segments[segment - 1];
        isSegmentChosen[segment - 1] = false;
        const uint32 ends[] = {values.startPoint, values.endPoint};
        for (uint32 end = 2; end > 0; --end) {
            const uint32 slot = static_cast<uint32>((segment - 1) * 2) + end - 1;
            nexts[slot] = TerrainSplineEdit::NoIndex;
            if (ends[end - 1] < network.points.Size()) {
                nexts[slot] = heads[ends[end - 1]];
                heads[ends[end - 1]] = slot;
            }
        }
    }

    for (const uint32 point : chosen.points) {
        isPointChosen[point] = true;
    }

    for (const uint32 segment : chosen.segments) {
        isSegmentChosen[segment] = true;
    }

    const auto farEnd = [&network](uint32 slot) noexcept {
        const TerrainSplineSegmentValues& values = network.segments[slot / 2];
        return slot % 2 == 0 ? values.endPoint : values.startPoint;
    };
    // 목록이 자라는 동안 뒤까지 본다.
    for (usize index = 0; made && index < chosen.points.Size(); ++index) {
        for (uint32 slot = heads[chosen.points[index]]; made && slot != TerrainSplineEdit::NoIndex;
             slot = nexts[slot]) {
            const uint32 other = farEnd(slot);
            if (other < network.points.Size() && !isPointChosen[other]) {
                isPointChosen[other] = true;
                made = chosen.points.TryPushBack(other);
            }
        }
    }

    for (usize index = 0; made && index < chosen.segments.Size(); ++index) {
        const TerrainSplineSegmentValues values = network.segments[chosen.segments[index]];
        for (const uint32 point : {values.startPoint, values.endPoint}) {
            for (uint32 slot = point < network.points.Size() ? heads[point]
                                                             : TerrainSplineEdit::NoIndex;
                 made && slot != TerrainSplineEdit::NoIndex; slot = nexts[slot]) {
                if (!isSegmentChosen[slot / 2]) {
                    isSegmentChosen[slot / 2] = true;
                    made = chosen.segments.TryPushBack(slot / 2);
                }
            }
        }
    }

    TerrainSplineSelection next;
    if (made) {
        made = ReadSplineChoice(*edit, chosen, target_.TerrainGuid(), next);
    }

    if (!made) {
        LogSplineFailure(SplineSelectTitle, made.Error());
        return false;
    }

    return ChangeSelection(Move(next));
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

    auto opened = TerrainSplineEdit::Open(target_.GetWorld(), info->Owner());
    if (!opened) {
        Log::Error(LogTerrainEditor, "The terrain splines could not be read: {Error}",
                   ErrorCodeName(opened.Error()));
        return {};
    }

    return Optional<TerrainSplineEdit>(Move(opened.Value()));
}

bool TerrainSplineEditing::ReadIndices(const TerrainSplineEdit& edit,
                                       TerrainSplineIndices& out) const noexcept {
    out.points.Clear();
    out.segments.Clear();
    Result<void> read = Result<void>::Success();
    for (usize index = 0; read && index < selection_->points.Size(); ++index) {
        const uint32 point = edit.FindPoint(selection_->points[index]);
        read = point != TerrainSplineEdit::NoIndex ? out.points.TryPushBack(point) : Move(read);
    }

    for (usize index = 0; read && index < selection_->segments.Size(); ++index) {
        const uint32 segment = edit.FindSegment(selection_->segments[index]);
        read =
            segment != TerrainSplineEdit::NoIndex ? out.segments.TryPushBack(segment) : Move(read);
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

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
