#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <GraphicsTypes/VertexFormat.h>
#include <MeshSource/MeshSourceTypes.h>

#include "../Common/MeshLodReader.h"

// 정적 메시 라이트맵 설정 제약이다(Docs/Design/Ignis 14.7.3절, UE
// UStaticMesh::EnforceLightmapRestrictions).
namespace rocks {

namespace {

StaticMeshLightmapSettings Apply(int32 resolution, int32 coordinateIndex, uint32 numUvs) noexcept {
    StaticMeshLightmapSettings out;
    out.lightMapResolution = math::Max(resolution, StaticMeshMinLightMapResolution);
    out.lightMapCoordinateIndex = math::Clamp(coordinateIndex, 0, static_cast<int32>(numUvs) - 1);
    out.changed =
        out.lightMapResolution != resolution || out.lightMapCoordinateIndex != coordinateIndex;
    return out;
}

} // namespace

uint32 StaticMeshRenderLodTexCoordCount(const StaticMeshRenderLod& lod) noexcept {
    return mesh_render_lod::TexCoordChannelCount(lod);
}

StaticMeshLightmapSettings
EnforceStaticMeshLightmapRestrictions(const StaticMesh& mesh,
                                      Span<const StaticMeshLodUvInfo> builtLods) noexcept {
    return EnforceStaticMeshLightmapRestrictions(mesh.lightMapResolution,
                                                 mesh.lightMapCoordinateIndex, builtLods);
}

StaticMeshLightmapSettings
EnforceStaticMeshLightmapRestrictions(int32 lightMapResolution, int32 lightMapCoordinateIndex,
                                      Span<const StaticMeshLodUvInfo> builtLods) noexcept {
    uint32 numUvs = StaticMeshLightmapMaxTexCoords;
    if (builtLods.IsEmpty()) {
        numUvs = 1;
    }

    for (const StaticMeshLodUvInfo& lod : builtLods) {
        if (lod.vertexCount > 0) {
            numUvs = math::Min(math::Max(lod.texCoordChannels, 1u), numUvs);
        }
    }

    return Apply(lightMapResolution, lightMapCoordinateIndex, numUvs);
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 원본 코너 TexCoord 속성의 채널 수다(레코드가 없으면 1).
uint32 SourceTexCoordChannels(const MeshSourceData& data, const Result<Name>& texCoord) noexcept {
    if (texCoord) {
        for (const MeshAttributeRecord& record : data.attributes) {
            if (record.element == MeshElement::Corner && record.name == texCoord.Value()) {
                return record.channels;
            }
        }
    }

    return 1;
}

} // namespace

StaticMeshLightmapSettings
EnforceStaticMeshLightmapRestrictionsFromSource(const StaticMesh& mesh, NamePool& names) noexcept {
    const Result<Name> texCoord = names.TryFind(MeshAttributeName::TexCoord);
    const uint32 lods = static_cast<uint32>(mesh.sourceLods.Size());
    uint32 numUvs = lods == 0 ? 1 : StaticMeshLightmapMaxTexCoords;
    for (uint32 index = 0; index < lods; ++index) {
        // 생성 LOD의 원본 LOD는 baseLod다. 그것이 자기가 아니면 base LOD가 따로 세므로 건너뛰고,
        // 남는 LOD의 원본 LOD는 늘 자기다(범위 밖 base는 여기서 걸러진다).
        const StaticMeshSourceLod& source = mesh.sourceLods[index];
        if (IsStaticMeshLodGenerated(source) &&
            static_cast<int64>(source.reduction.baseLod) != static_cast<int64>(index)) {
            continue;
        }

        if (!source.hasSource) {
            numUvs = 1;
            break;
        }

        if (source.source.cornerCount == 0) {
            continue;
        }

        int64 channels = SourceTexCoordChannels(source.source, texCoord);
        if (source.build.generateLightmapUVs) {
            channels = math::Max(channels, static_cast<int64>(source.build.dstLightmapIndex) + 1);
        }

        numUvs = static_cast<uint32>(math::Min(channels, static_cast<int64>(numUvs)));
    }

    return Apply(mesh.lightMapResolution, mesh.lightMapCoordinateIndex, numUvs);
}
#endif

} // namespace rocks
