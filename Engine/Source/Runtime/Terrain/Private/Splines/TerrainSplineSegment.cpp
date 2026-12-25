#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.h>

#include <Collision/BodyCollisionDefaults.generated.h>
#include <Core/Move.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/ValueSame.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.generated.h>
#include <Terrain/Splines/TerrainSplineSegmentMesh.generated.h>

// 지형 spline의 segment다(Docs/Design/Terrain 8.13.2절).
namespace rocks {

Result<TerrainSplineShared<TerrainSplineSegmentMeshes>>
TerrainSplineSegment::ShareMeshes() const noexcept {
    using Shared = TerrainSplineShared<TerrainSplineSegmentMeshes>;
    if (detail::SameValue(shared_->meshes, meshes) &&
        detail::SameValue(shared_->rendering, rendering)) {
        return Result<Shared>::Success(shared_);
    }

    auto copy = TerrainSplineSegmentMeshes::Copy(meshes, rendering);
    if (!copy) {
        return Result<Shared>::Failure(copy.Error());
    }

    auto made = Shared::Make(Move(copy.Value()));
    if (made) {
        shared_ = made.Value();
    }

    return made;
}

} // namespace rocks
