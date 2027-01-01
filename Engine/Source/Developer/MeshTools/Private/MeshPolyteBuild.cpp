#include "MeshPolyteBuild.h"

#include <PolyteBuild/PolyteDisplace.h>
#include <PolyteBuild/PolyteFallback.h>

#include "MeshAssemblyHierarchy.h"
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
        out.lostFallback = true;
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

// 계층을 만들고 설정대로 자른다. 만들 수 없는 메시면 issue를 채우고 성공이다.
Result<void> BuildTrimmedDag(const StaticMeshBuildResult& mesh, const PolyteSkinArrays& skin,
                             const VirtualGeometrySettings& settings, WorkerScheduler* scheduler,
                             Allocator& temporary, PolyteDag& dag,
                             PolyteCookIssue& issue) noexcept {
    if (!HasPolyteSections(mesh) || !AreMeshVoxelSettingsValid(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PolyteSourceArrays source(temporary);
    if (auto filled = FillPolyteSource(mesh, {}, source); !filled) {
        return filled;
    }

    PolyteDagInput input = MeshPolyteDagInput(settings, scheduler, &temporary);
    input.vertices = PolyteVerticesOf(mesh, source);
    SetPolyteSkin(skin, input.vertices);
    input.indices = mesh.indices.View();
    input.triangleSections = source.sections.View();
    PolyteDagIssue dagIssue = PolyteDagIssue::None;
    if (auto built = BuildPolyteDag(input, dag, &dagIssue); !built) {
        if (dagIssue != PolyteDagIssue::TooManyMaterials) {
            return built;
        }

        issue = PolyteCookIssue::TooManyMaterials;
        return Result<void>::Success();
    }

    if (dag.leafTriangles == 0) {
        issue = PolyteCookIssue::Empty;
        return Result<void>::Success();
    }

    return TrimMeshPolyte(settings, dag);
}

// 계층을 만들고 적는다. 만들 수 없는 메시면 out.issue를 채우고 성공이다.
Result<void> BuildHierarchy(const StaticMeshBuildResult& mesh, const PolyteSkinArrays& skin,
                            const VirtualGeometrySettings& settings, WorkerScheduler* scheduler,
                            Allocator& temporary, PolyteDag& dag, MeshPolyteBuild& out) noexcept {
    if (auto built = BuildTrimmedDag(mesh, skin, settings, scheduler, temporary, dag, out.issue);
        !built || out.issue != PolyteCookIssue::None) {
        return built;
    }

    if (auto encoded = EncodeMeshPolyte(dag, settings, scheduler, temporary, out);
        !encoded || out.issue != PolyteCookIssue::None) {
        return encoded;
    }

    return MeasurePolyteUvDensities(mesh, out.uvDensities);
}

// 자른 계층 dag의 잎을 maxTriangles에서 멈추며 메시로 펼친다.
Result<void> ExpandFinest(const PolyteDag& dag, const StaticMeshBuildResult& mesh,
                          const VirtualGeometrySettings& settings, WorkerScheduler* scheduler,
                          uint32 maxTriangles, Allocator& scratch,
                          StaticMeshBuildResult& out) noexcept {
    // 절단면은 voxel cluster를 목표와 상관없이 모두 펼친다.
    PolyteDag triangles(scratch);
    const bool isRebuilt = MeshVoxelSettings(settings).enabled && dag.leafTriangles > maxTriangles;
    if (isRebuilt) {
        PolyteCookIssue issue = PolyteCookIssue::None;
        if (auto built = BuildTrimmedDag(mesh, PolyteSkinArrays(scratch), WithoutVoxels(settings),
                                         scheduler, scratch, triangles, issue);
            !built) {
            return built;
        }

        // voxel을 켠 계층은 만들었으므로 삼각형과 머티리얼의 수는 이미 맞다.
        if (issue != PolyteCookIssue::None) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    PolyteCutTarget target;
    target.triangles = maxTriangles;
    PolyteFallbackMesh expanded(scratch);
    if (auto built = ExpandPolyteMesh(isRebuilt ? triangles : dag, target, &scratch, expanded);
        !built) {
        return built;
    }

    StaticMeshBuildResult taken(out.positions.GetAllocator());
    if (auto done = TakePolyteMesh(expanded, mesh.sections.View(), scratch, taken); !done) {
        return done;
    }

    taken.maxDeviation = expanded.error;
    out = Move(taken);
    return Result<void>::Success();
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
                                   Span<const PolyteHeightMap* const> heightMaps,
                                   StaticMeshBuildResult* finest, uint32 finestTriangles) noexcept {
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
    if (auto built = BuildHierarchy(shape, PolyteSkinArrays(temporary), settings, scheduler,
                                    temporary, dag, out);
        !built || out.issue != PolyteCookIssue::None) {
        return built;
    }

    if (finest != nullptr && out.displaced) {
        if (auto expanded =
                ExpandFinest(dag, shape, settings, scheduler, finestTriangles, temporary, *finest);
            !expanded) {
            return expanded;
        }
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
    PolyteSkinArrays skin(temporary);
    if (auto filled = FillPolyteSkin(mesh, skin); !filled) {
        return filled;
    }

    PolyteDag dag(temporary);
    return BuildHierarchy(mesh.mesh, skin, settings, scheduler, temporary, dag, out);
}

} // namespace rocks::mesh_cook
