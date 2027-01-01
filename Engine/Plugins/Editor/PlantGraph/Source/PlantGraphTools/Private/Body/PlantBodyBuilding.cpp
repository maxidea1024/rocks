// 나무의 몸을 단계대로 만든다(Docs/Design/Foliage 17장 — UE GenerateGeometryCollection).
#include "PlantReducing.h"
#include "PlantShaping.h"
#include "PlantSubdividing.h"
#include "PlantThickness.h"
#include "PlantTrunkMaterials.h"
#include "PlantTrunkMeshing.h"

#include <Core/Move.h>
#include <PlantGraphTools/Body/PlantBodyBuilding.h>

namespace rocks::plant {

namespace {

// 가지의 굵기와 모양을 정하고 점을 더한다. tree는 body.skeleton의 관계가 된다.
Result<void> ShapeBody(const PlantMeshBuilderSettings& settings, PlantSkeletonTree& tree,
                       PlantBody& body) noexcept {
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    auto done = tree.Build(body.skeleton, fault);
    if (done) {
        done = ShapePlantThickness(settings.radius, tree, body.skeleton);
    }

    if (done) {
        done = MeasureBaseRadii(tree, body.skeleton, body.baseRadii);
    }

    if (done) {
        done = SubdividePlant(settings.details.skeletonResolution, body.baseRadii.View(),
                              body.skeleton, body.origins);
    }

    if (done) {
        done = tree.Build(body.skeleton, fault);
    }

    if (!done) {
        return done;
    }

    return ShapePlantBranches(settings.shaping, tree, body.skeleton);
}

Result<void> MeshBody(const PlantMeshBuilderSettings& settings, const PlantSkeletonTree& tree,
                      const PlantBodyWork& work, PlantBody& body) noexcept {
    PlantDetailValues values(work.allocator);
    Array<bool> removed(work.allocator);
    Array<PlantBranchMaterial> materials(work.allocator);
    auto done = values.Measure(settings.details, body.skeleton, tree, work);
    if (done) {
        done = ReducePlantPoints(settings.details, values, tree, body.baseRadii.View(),
                                 body.skeleton, removed);
    }

    if (done) {
        done = ChooseTrunkMaterials(settings.materials, body.skeleton, body.baseRadii.View(),
                                    materials, body.materials);
    }

    if (!done) {
        return done;
    }

    const PlantTrunkMeshInputs inputs{settings.details,      values,         body.skeleton,
                                      body.baseRadii.View(), removed.View(), materials.View()};
    return BuildTrunkMesh(inputs, work, body.mesh);
}

} // namespace

Result<void> BuildPlantBody(const PlantMeshBuilderSettings& settings, const PlantSkeleton& skeleton,
                            WorkerScheduler* scheduler, PlantBody& body,
                            const CancelToken& cancel) noexcept {
    Allocator& allocator = body.origins.GetAllocator();
    PlantBody built(allocator);
    PlantSkeletonTree tree(allocator);
    auto done = PlantMeshBuilderSettings::Validate(settings);
    if (done) {
        done = built.skeleton.CopyFrom(skeleton);
    }

    if (done) {
        done = ShapeBody(settings, tree, built);
    }

    if (done) {
        done = cancel.CheckCancelled();
    }

    if (done) {
        const PlantBodyWork work{allocator, scheduler, cancel};
        done = MeshBody(settings, tree, work, built);
    }

    if (done) {
        body = Move(built);
    }

    return done;
}

} // namespace rocks::plant
