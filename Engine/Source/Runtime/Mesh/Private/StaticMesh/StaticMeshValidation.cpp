#include <Mesh/StaticMesh/StaticMeshCardsValidation.h>
#include <Mesh/StaticMesh/StaticMeshDistanceFieldValidation.h>
#include <Mesh/Common/MeshPolyteValidation.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>

#include <Mesh/Common/MeshAliasTableData.h>
#include <Mesh/Common/MeshCluster.h>

#include "../Common/MeshRenderLodChecks.h"

// 정적 메시 로드 검증과 확장 bounds다(Docs/Design/MeshAnimationAssets 5.5.1절 9). LOD 검사는 스킨
// 메시와 함께 쓰는 MeshRenderLodChecks.h다.
namespace rocks {

namespace {

// 삼각형 묶음 구간이다(Docs/Design/Renderer 36.7.2절 VC8b): 없거나, 섹션 묶음 수만큼의 상자가 index
// 뒤에 있다. 장치 없는 LOD(streams 거짓)는 비어 있어야 한다.
Result<void> ValidateClusters(const StaticMeshRenderLod& lod, uint32 index, bool streams,
                              MeshDiagnostic* failure) noexcept {
    if (mesh_render_checks::IsEmptyStream(lod.clusters)) {
        return Result<void>::Success();
    }

    if (!streams) {
        return mesh_render_checks::Corrupt(failure, MeshIssue::RenderStreamRange, index);
    }

    if (lod.clusters.vertexFormat != MeshRenderStreamNone) {
        return mesh_render_checks::Corrupt(failure, MeshIssue::RenderStreamFormat, index);
    }

    uint64 count = 0;
    for (const MeshRenderSection& section : lod.sections) {
        count += MeshClusterCount(section.triangleCount);
    }

    if (!mesh_render_checks::SizeMatches(lod.clusters, count, MeshClusterBytes, 1)) {
        return mesh_render_checks::Corrupt(failure, MeshIssue::RenderStreamSize, index);
    }

    mesh_render_checks::StreamWalk walk(lod.data.rawBytes);
    return walk.Next(lod.indices) && walk.Next(lod.clusters)
               ? Result<void>::Success()
               : mesh_render_checks::Corrupt(failure, MeshIssue::RenderStreamRange, index);
}

// 면적 가중 표다(Docs/Design/Plume 9.20.8절): 없거나, 섹션 표 하나와 섹션마다 삼각형 표가 있다.
// 장치 없는 LOD(streams 거짓)는 비어 있어야 한다.
Result<void> ValidateAreaSampling(const StaticMeshRenderLod& lod, uint32 index, bool streams,
                                  MeshDiagnostic* failure) noexcept {
    const StaticMeshAreaSampling& sampling = lod.areaWeightedSampling;
    const usize sectionCount = lod.sections.Size();
    if (!sampling.HasTables()) {
        return IsValidMeshAliasTable(sampling.sections, 0)
                   ? Result<void>::Success()
                   : mesh_render_checks::Corrupt(failure, MeshIssue::RenderAreaSampling, index,
                                                 sectionCount);
    }

    if (!streams || sampling.sectionTriangles.Size() != sectionCount ||
        !IsValidMeshAliasTable(sampling.sections, sectionCount)) {
        return mesh_render_checks::Corrupt(failure, MeshIssue::RenderAreaSampling, index,
                                           sectionCount);
    }

    for (usize section = 0; section < sectionCount; ++section) {
        if (!IsValidMeshAliasTable(sampling.sectionTriangles[section],
                                   lod.sections[section].triangleCount)) {
            return mesh_render_checks::Corrupt(failure, MeshIssue::RenderAreaSampling, index,
                                               section);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ValidateStaticMeshRenderData(const StaticMeshRenderData& renderData,
                                          MeshDiagnostic* failure) noexcept {
    if (renderData.lods.Size() > StaticMeshMaxLods) {
        return mesh_render_checks::Corrupt(failure, MeshIssue::RenderLodCount, MeshNoIndex);
    }

    if (auto bounds =
            mesh_render_checks::ValidateBounds(renderData.box, renderData.sphereRadius, failure);
        !bounds) {
        return bounds;
    }

    for (usize lodIndex = 0; lodIndex < renderData.lods.Size(); ++lodIndex) {
        const StaticMeshRenderLod& lod = renderData.lods[lodIndex];
        const auto index = static_cast<uint32>(lodIndex);
        const bool streams = !lod.data.IsEmpty();
        Result<void> streamed =
            streams ? mesh_render_checks::ValidateStreams(lod, index, failure,
                                                          mesh_render_checks::NoExtraStreams{})
                    : mesh_render_checks::ValidateStreamlessLod(lod, index, failure);
        if (!streamed) {
            return streamed;
        }

        if (auto sections = mesh_render_checks::ValidateSections(lod, index, streams, failure);
            !sections) {
            return sections;
        }

        if (auto clusters = ValidateClusters(lod, index, streams, failure); !clusters) {
            return clusters;
        }

        if (auto sampling = ValidateAreaSampling(lod, index, streams, failure); !sampling) {
            return sampling;
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateStaticMeshIndices(const StaticMeshRenderLod& lod, uint32 lodIndex,
                                       Span<const uint8> data, MeshDiagnostic* failure) noexcept {
    return mesh_render_checks::ValidateIndexValues(lod, lodIndex, data, failure);
}

Result<void> ValidateStaticMesh(const StaticMesh& mesh, const Package& package, Allocator& scratch,
                                MeshDiagnostic* meshFailure,
                                CollisionDiagnostic* collisionFailure) noexcept {
    if (auto collision = ValidateSimpleCollision(mesh.simpleCollision, collisionFailure);
        !collision) {
        return collision;
    }

    if (auto bulk =
            ValidateSimpleCollisionBulk(mesh.simpleCollision, package, scratch, collisionFailure);
        !bulk) {
        return bulk;
    }

    if (auto render = ValidateStaticMeshRenderData(mesh.renderData, meshFailure); !render) {
        return render;
    }

    if (auto field = ValidateStaticMeshDistanceField(mesh.distanceField, meshFailure); !field) {
        return field;
    }

    if (auto cards = ValidateStaticMeshCards(mesh.cards, meshFailure); !cards) {
        return cards;
    }

    const usize sections =
        mesh.renderData.lods.IsEmpty() ? 0 : mesh.renderData.lods[0].sections.Size();
    return ValidateMeshPolyte(mesh.polyte, sections, 0, meshFailure);
}

MeshBounds StaticMeshExtendedBounds(const StaticMesh& mesh) noexcept {
    return ExtendStaticMeshBounds(MeshBounds{mesh.renderData.box, mesh.renderData.sphereRadius},
                                  mesh.positiveBoundsExtension, mesh.negativeBoundsExtension);
}

MeshBounds ExtendStaticMeshBounds(const MeshBounds& bounds, const Vec3d& positiveExtension,
                                  const Vec3d& negativeExtension) noexcept {
    return mesh_render_checks::ExtendBounds(bounds.box, bounds.sphereRadius, positiveExtension,
                                            negativeExtension);
}

} // namespace rocks
