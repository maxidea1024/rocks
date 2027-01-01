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

// 단계를 차례로 부른다. 앞이 실패했거나 취소했으면 부르지 않는다.
class StageRunner {
public:
    explicit StageRunner(const CancelToken& cancel) noexcept : cancel_(cancel) {
    }

    template <class Stage>
    void Run(Stage&& stage) noexcept {
        if (done) {
            done = cancel_.CheckCancelled();
        }

        if (done) {
            done = stage();
        }
    }

    Result<void> done = Result<void>::Success();

private:
    const CancelToken& cancel_;
};

// 가지의 굵기와 모양을 정하고 점을 더한다. tree는 body.skeleton의 관계가 된다.
Result<void> ShapeBody(const PlantMeshBuilderSettings& settings, const CancelToken& cancel,
                       PlantSkeletonTree& tree, PlantBody& body) noexcept {
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    StageRunner stages(cancel);
    stages.Run([&]() noexcept { return tree.Build(body.skeleton, fault); });
    stages.Run(
        [&]() noexcept { return ShapePlantThickness(settings.radius, tree, body.skeleton); });
    stages.Run([&]() noexcept { return MeasureBaseRadii(tree, body.skeleton, body.baseRadii); });
    stages.Run([&]() noexcept {
        return SubdividePlant(settings.details.skeletonResolution, body.baseRadii.View(),
                              body.skeleton, body.origins);
    });
    stages.Run([&]() noexcept { return tree.Build(body.skeleton, fault); });
    stages.Run(
        [&]() noexcept { return ShapePlantBranches(settings.shaping, tree, body.skeleton); });
    return Move(stages.done);
}

Result<void> MeshBody(const PlantMeshBuilderSettings& settings, const PlantSkeletonTree& tree,
                      const PlantBodyWork& work, const PlantBodySurface& surface,
                      PlantBody& body) noexcept {
    PlantDetailValues values(work.allocator);
    Array<bool> removed(work.allocator);
    Array<PlantBranchMaterial> materials(work.allocator);
    StageRunner stages(work.cancel);
    // 줄이면 빠진 점의 굵기가 바뀐다. 머티리얼은 그 전의 굵기로 고른다.
    stages.Run([&]() noexcept {
        return ChooseTrunkMaterials(settings.materials, surface.sheet, body.skeleton,
                                    body.baseRadii.View(), materials, body.materials);
    });
    stages.Run(
        [&]() noexcept { return values.Measure(settings.details, body.skeleton, tree, work); });
    stages.Run([&]() noexcept {
        return ReducePlantPoints(settings.details, values, tree, body.baseRadii.View(),
                                 body.skeleton, removed);
    });
    stages.Run([&]() noexcept {
        const PlantTrunkMeshInputs inputs{.settings = settings.details,
                                          .values = values,
                                          .skeleton = body.skeleton,
                                          .baseRadii = body.baseRadii.View(),
                                          .removed = removed.View(),
                                          .materials = materials.View(),
                                          .surface = {.profile = settings.profile,
                                                      .shape = surface.shape,
                                                      .displacement = settings.displacement,
                                                      .heights = surface.heights,
                                                      .thickestRadius = values.ThickestRadius()}};
        return BuildTrunkMesh(inputs, work, body.mesh);
    });
    return Move(stages.done);
}

} // namespace

Result<void> BuildPlantBody(const PlantMeshBuilderSettings& settings, const PlantSkeleton& skeleton,
                            WorkerScheduler* scheduler, PlantBody& body, const CancelToken& cancel,
                            const PlantBodySurface& surface) noexcept {
    Allocator& allocator = body.origins.GetAllocator();
    PlantBody built(allocator);
    PlantSkeletonTree tree(allocator);
    auto done = PlantMeshBuilderSettings::Validate(settings);
    if (done) {
        done = built.skeleton.CopyFrom(skeleton);
    }

    if (done) {
        done = ShapeBody(settings, cancel, tree, built);
    }

    if (done) {
        const PlantBodyWork work{allocator, scheduler, cancel};
        done = MeshBody(settings, tree, work, surface, built);
    }

    if (done) {
        body = Move(built);
    }

    return done;
}

} // namespace rocks::plant
