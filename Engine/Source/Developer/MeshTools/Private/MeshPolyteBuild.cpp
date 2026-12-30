#include "MeshPolyteBuild.h"

#include <PolyteBuild/PolyteDisplace.h>
#include <PolyteBuild/PolyteFallback.h>

#include "MeshPolyteEncode.h"
#include "MeshPolyteMesh.h"
#include "MeshPolyteSettings.h"
#include "MeshPolyteSource.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_polyte_build {

// 섹션마다의 높이 그림을 모으고 하나라도 있는지 알린다.
Result<bool> ChooseSectionMaps(const StaticMeshBuildResult& mesh,
                               Span<const PolyteHeightMap* const> slots,
                               Array<const PolyteHeightMap*>& out) noexcept {
    if (auto reserved = out.TryReserve(mesh.sections.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    bool any = false;
    for (const MeshBuildSection& section : mesh.sections) {
        const usize slot = static_cast<usize>(section.materialIndex);
        const PolyteHeightMap* const map = slot < slots.Size() ? slots[slot] : nullptr;
        any = any || (map != nullptr && section.triangleCount != 0);
        (void)out.TryPushBack(map);
    }

    return Result<bool>::Success(any);
}

Result<void> BuildFallback(const PolyteDag& dag, const StaticMeshBuildResult& mesh,
                           const PolyteFallbackSettings& settings, Allocator& scratch,
                           MeshPolyteBuild& out) noexcept {
    PolyteFallbackMesh fallback(scratch);
    if (auto built = BuildPolyteFallback(dag, settings, fallback); !built) {
        return built;
    }

    // 모두 없어지면 줄이지 않은 것을 쓴다.
    if (fallback.indices.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto taken = TakePolyteMesh(fallback, mesh.sections.View(), scratch, out.fallback);
        !taken) {
        return taken;
    }

    out.fallback.maxDeviation = fallback.error;
    out.fallbackError = fallback.error;
    out.hasFallback = true;
    return Result<void>::Success();
}

// 본의 영향을 본 번호와 가중치로 나눈 것이다. 정적 메시는 비어 있다.
struct SkinArrays {
    explicit SkinArrays(Allocator& allocator) noexcept : bones(allocator), weights(allocator) {
    }

    uint32 influencesPerVertex = 0;
    uint32 boneCount = 0;
    Array<uint16> bones;
    Array<uint16> weights;
};

Result<void> FillSkinArrays(const SkinnedMeshBuildResult& mesh, SkinArrays& out) noexcept {
    out.influencesPerVertex = mesh.influencesPerVertex;
    out.boneCount = static_cast<uint32>(mesh.boneMap.Size());
    if (!out.bones.TryReserve(mesh.influences.Size()) ||
        !out.weights.TryReserve(mesh.influences.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const BoneInfluence& influence : mesh.influences) {
        (void)out.bones.TryPushBack(influence.boneIndex);
        (void)out.weights.TryPushBack(influence.weight);
    }

    return Result<void>::Success();
}

// 계층을 만들고 적는다. 만들 수 없는 메시면 out.issue를 채우고 성공이다.
Result<void> BuildHierarchy(const StaticMeshBuildResult& mesh, const SkinArrays& skin,
                            const VirtualGeometrySettings& settings, WorkerScheduler* scheduler,
                            Allocator& temporary, PolyteDag& dag, MeshPolyteBuild& out) noexcept {
    if (!HasPolyteSections(mesh) || !AreMeshVoxelSettingsValid(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PolyteSourceArrays source(temporary);
    if (auto filled = FillPolyteSource(mesh, {}, source); !filled) {
        return filled;
    }

    PolyteDagInput input = MeshPolyteDagInput(settings, scheduler, &temporary);
    input.vertices = PolyteVerticesOf(mesh, source);
    input.vertices.influencesPerVertex = skin.influencesPerVertex;
    input.vertices.boneCount = skin.boneCount;
    input.vertices.bones = skin.bones.View();
    input.vertices.boneWeights = skin.weights.View();
    input.indices = mesh.indices.View();
    input.triangleSections = source.sections.View();
    PolyteDagIssue dagIssue = PolyteDagIssue::None;
    if (auto built = BuildPolyteDag(input, dag, &dagIssue); !built) {
        if (dagIssue != PolyteDagIssue::TooManyMaterials) {
            return built;
        }

        out.issue = PolyteCookIssue::TooManyMaterials;
        return Result<void>::Success();
    }

    if (dag.leafTriangles == 0) {
        out.issue = PolyteCookIssue::Empty;
        return Result<void>::Success();
    }

    if (auto trimmed = TrimMeshPolyte(settings, dag); !trimmed) {
        return trimmed;
    }

    if (auto encoded = EncodeMeshPolyte(dag, settings, scheduler, temporary, out);
        !encoded || out.issue != PolyteCookIssue::None) {
        return encoded;
    }

    return MeasurePolyteUvDensities(mesh, out.uvDensities);
}

} // namespace mesh_polyte_build

} // namespace

Result<MeshDisplacementResult> DisplaceStaticMesh(const StaticMeshBuildResult& mesh,
                                                  const VirtualGeometrySettings& settings,
                                                  Span<const PolyteHeightMap* const> slots,
                                                  WorkerScheduler* scheduler, Allocator& temporary,
                                                  StaticMeshBuildResult& displaced) noexcept {
    using namespace mesh_polyte_build;
    using DisplaceResult = Result<MeshDisplacementResult>;
    MeshDisplacementResult result;
    if (slots.IsEmpty()) {
        return DisplaceResult::Success(result);
    }

    if (!HasPolyteSections(mesh) || settings.displacementUvChannel < 0) {
        return DisplaceResult::Failure(ErrorCode::InvalidArgument);
    }

    Array<const PolyteHeightMap*> maps(temporary);
    auto chosen = ChooseSectionMaps(mesh, slots, maps);
    if (!chosen) {
        return DisplaceResult::Failure(chosen.Error());
    }

    if (!chosen.Value()) {
        return DisplaceResult::Success(result);
    }

    PolyteSourceArrays source(temporary);
    if (auto filled = FillPolyteSource(mesh, {}, source); !filled) {
        return DisplaceResult::Failure(filled.Error());
    }

    PolyteDisplaceInput input;
    input.vertices = PolyteVerticesOf(mesh, source);
    input.indices = mesh.indices.View();
    input.triangleSections = source.sections.View();
    input.maps = maps.View();
    input.texCoordChannel = static_cast<uint32>(settings.displacementUvChannel);
    input.relativeError = settings.trimRelativeError;
    input.scheduler = scheduler;
    input.scratch = &temporary;
    PolyteFallbackMesh moved(temporary);
    PolyteDisplaceStats stats;
    if (auto done = DisplacePolyteMesh(input, moved, &stats); !done) {
        return DisplaceResult::Failure(done.Error());
    }

    if (auto taken = TakePolyteMesh(moved, mesh.sections.View(), temporary, displaced); !taken) {
        return DisplaceResult::Failure(taken.Error());
    }

    displaced.maxDeviation = mesh.maxDeviation;
    result.displaced = true;
    result.truncated = stats.truncated;
    return DisplaceResult::Success(result);
}

Result<void> BuildStaticMeshPolyte(const StaticMeshBuildResult& mesh,
                                   const VirtualGeometrySettings& settings,
                                   WorkerScheduler* scheduler, Allocator* scratch,
                                   MeshPolyteBuild& out,
                                   Span<const PolyteHeightMap* const> heightMaps) noexcept {
    using namespace mesh_polyte_build;
    Allocator& allocator = out.fallback.positions.GetAllocator();
    Allocator& temporary = scratch != nullptr ? *scratch : allocator;
    out = MeshPolyteBuild(allocator);
    StaticMeshBuildResult displaced(allocator);
    auto moved = DisplaceStaticMesh(mesh, settings, heightMaps, scheduler, temporary, displaced);
    if (!moved) {
        return Result<void>::Failure(moved.Error());
    }

    out.displaced = moved.Value().displaced;
    out.displacementTruncated = moved.Value().truncated;
    if (out.displaced) {
        out.displacedBounds = displaced.bounds;
    }

    const StaticMeshBuildResult& shape = out.displaced ? displaced : mesh;
    PolyteDag dag(temporary);
    if (auto built =
            BuildHierarchy(shape, SkinArrays(temporary), settings, scheduler, temporary, dag, out);
        !built || out.issue != PolyteCookIssue::None) {
        return built;
    }

    PolyteFallbackSettings fallback;
    fallback.scratch = &temporary;
    if (ChooseMeshFallback(settings, dag, fallback)) {
        if (auto built = BuildFallback(dag, shape, fallback, temporary, out); !built) {
            return built;
        }
    }

    // 대체 메시가 비더라도 민 모양이 LOD 0이 되어야 Polyte를 쓰지 않는 장치에서도 보인다(PYD66).
    if (out.displaced && !out.hasFallback) {
        out.fallback = Move(displaced);
        out.hasFallback = true;
    }

    return Result<void>::Success();
}

Result<void> BuildSkinnedMeshPolyte(const SkinnedMeshBuildResult& mesh,
                                    const VirtualGeometrySettings& settings,
                                    WorkerScheduler* scheduler, Allocator* scratch,
                                    MeshPolyteBuild& out) noexcept {
    using namespace mesh_polyte_build;
    Allocator& allocator = out.fallback.positions.GetAllocator();
    Allocator& temporary = scratch != nullptr ? *scratch : allocator;
    out = MeshPolyteBuild(allocator);
    SkinArrays skin(temporary);
    if (auto filled = FillSkinArrays(mesh, skin); !filled) {
        return filled;
    }

    PolyteDag dag(temporary);
    return BuildHierarchy(mesh.mesh, skin, settings, scheduler, temporary, dag, out);
}

} // namespace rocks::mesh_cook
