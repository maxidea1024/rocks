// 점의 메시가 바뀐 뒤 spline 연결 맞추기(Docs/Design/Terrain 8.13.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorSplineSockets.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// point의 spline component가 붙은 Actor다. 없어졌으면 null이다.
ObjectHandle SplineSocketsTerrain(World& world, ObjectHandle point) noexcept {
    const auto component = world.Objects().GetOuter(world.Access(), point);
    if (!component || world.IsPendingDestroy(component.Value())) {
        return {};
    }

    const auto owner = world.With<TerrainSplinesComponent>(
        component.Value(),
        [](TerrainSplinesComponent& splines) noexcept { return splines.GetOwner(); });
    return owner && !world.IsPendingDestroy(owner.Value()) ? owner.Value() : ObjectHandle{};
}

// packages에 mesh가 있는지다. packages가 비면 mesh가 있기만 하면 된다.
bool IsSplineMeshChanged(const AssetId& mesh, Span<const AssetId> packages) noexcept {
    bool isChanged = packages.IsEmpty() && !mesh.IsNull();
    for (const AssetId& package : packages) {
        isChanged = isChanged || package == mesh;
    }

    return isChanged;
}

} // namespace

void TerrainEditorSplineSockets::Mark(ObjectHandle point, uint64 transaction) noexcept {
    if (isFlushing_ || point.IsNull()) {
        return;
    }

    for (const PendingPoint& pending : pending_) {
        if (pending.point == point && pending.transaction == transaction) {
            return;
        }
    }

    if (auto added = pending_.TryPushBack(PendingPoint{point, transaction}); !added) {
        Log::Error(LogTerrainEditor,
                   "The connections of terrain spline point {Slot}:{Generation} will not be "
                   "updated: {Error}",
                   point.slot, point.generation, ErrorCodeName(added.Error()));
    }
}

void TerrainEditorSplineSockets::MarkMeshesChanged(Span<const AssetId> packages) noexcept {
    const auto* subsystem = world_.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const ObjectHandle owner = subsystem->InfoAt(index).Owner();
        if (!owner.IsNull()) {
            MarkMeshes(TerrainSplinesComponent::Find(world_, owner), packages);
        }
    }
}

void TerrainEditorSplineSockets::MarkComponent(ObjectHandle component) noexcept {
    MarkMeshes(component, {});
}

void TerrainEditorSplineSockets::MarkMeshes(ObjectHandle component,
                                            Span<const AssetId> packages) noexcept {
    if (component.IsNull()) {
        return;
    }

    (void)world_.With<TerrainSplinesComponent>(
        component, [&](TerrainSplinesComponent& splines) noexcept {
            for (const ObjectHandle point : splines.points.View()) {
                const auto mesh = world_.With<TerrainSplinePoint>(
                    point, [](TerrainSplinePoint& value) noexcept { return value.mesh.asset; });
                if (mesh && IsSplineMeshChanged(mesh.Value(), packages)) {
                    Mark(point, 0);
                }
            }
        });
}

bool TerrainEditorSplineSockets::AnyOf(uint64 transaction) const noexcept {
    for (const PendingPoint& pending : pending_) {
        if (pending.transaction == transaction) {
            return true;
        }
    }

    return false;
}

bool TerrainEditorSplineSockets::AnyIn(const Guid& terrainGuid) const noexcept {
    for (const PendingPoint& pending : pending_) {
        const ObjectHandle terrain = SplineSocketsTerrain(world_, pending.point);
        if (terrain.IsNull()) {
            continue;
        }

        const auto guid = world_.With<TerrainProxy>(
            terrain, [](TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
        if (guid && guid.Value() == terrainGuid) {
            return true;
        }
    }

    return false;
}

void TerrainEditorSplineSockets::ClearTransaction(uint64 transaction) noexcept {
    for (usize index = pending_.Size(); index > 0; --index) {
        if (pending_[index - 1].transaction == transaction) {
            (void)pending_.TryRemoveAt(index - 1, 1);
        }
    }
}

void TerrainEditorSplineSockets::FlushTransaction(uint64 transaction) noexcept {
    Array<ObjectHandle> points(TerrainAllocator());
    for (const PendingPoint& pending : pending_) {
        if (pending.transaction != transaction) {
            continue;
        }

        if (auto added = points.TryPushBack(pending.point); !added) {
            Log::Error(LogTerrainEditor,
                       "The connections of the changed terrain splines could not be updated: "
                       "{Error}",
                       ErrorCodeName(added.Error()));
            break;
        }
    }

    ClearTransaction(transaction);
    Flush(points);
}

void TerrainEditorSplineSockets::FlushAll() noexcept {
    while (!pending_.IsEmpty()) {
        FlushTransaction(pending_[0].transaction);
    }
}

void TerrainEditorSplineSockets::Flush(Array<ObjectHandle>& points) noexcept {
    isFlushing_ = true;
    while (!points.IsEmpty()) {
        const ObjectHandle terrain = SplineSocketsTerrain(world_, points[0]);
        // 같은 지형의 점을 앞에 모은다.
        usize count = 1;
        for (usize index = 1; index < points.Size(); ++index) {
            if (SplineSocketsTerrain(world_, points[index]) == terrain) {
                const ObjectHandle moved = points[index];
                points[index] = points[count];
                points[count] = moved;
                ++count;
            }
        }

        if (!terrain.IsNull()) {
            FlushTerrain(terrain, points.View().Left(count));
        }

        (void)points.TryRemoveAt(0, count);
    }

    isFlushing_ = false;
}

void TerrainEditorSplineSockets::FlushTerrain(ObjectHandle terrain,
                                              Span<const ObjectHandle> points) noexcept {
    auto opened = TerrainSplineEdit::Open(world_, terrain, &meshes_);
    Result<void> done = opened ? Result<void>::Success() : Result<void>::Failure(opened.Error());
    for (const ObjectHandle point : points) {
        const uint32 index = done ? opened.Value().FindPoint(point) : TerrainSplineEdit::NoIndex;
        if (index != TerrainSplineEdit::NoIndex) {
            done = opened.Value().SetConnections(index, false);
        }
    }

    if (done) {
        // 객체를 만들거나 지우지 않으므로 기록할 구조가 없다. 값은 편집 관찰자가 기록한다.
        TerrainDiscardChangeSink sink;
        const auto applied = opened.Value().Apply(sink);
        done = applied ? Result<void>::Success() : Result<void>::Failure(applied.Error());
    }

    if (!done) {
        Log::Error(LogTerrainEditor,
                   "The connections of the terrain splines could not be matched to the sockets of "
                   "their meshes: {Error}",
                   ErrorCodeName(done.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
