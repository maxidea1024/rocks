#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PreviewMeshReader.h"

#include "../Preview/MeshPreview.h"

#include <AssetRuntime/Package.h>
#include <Core/Math/Shapes.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Mesh/Common/MeshMaterialSlot.generated.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <MeshTools/LightmapUvTexels.h>
#include <MeshTools/StaticMeshLightmapRules.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace preview_mesh_reader_file {

namespace {

uint32 CountUvChannels(const StaticMeshRenderLod& lod) noexcept {
    uint32 channels = 0;
    for (const MeshRenderStream& stream : lod.texCoords) {
        const auto format = graphics::VertexFormatFromNumber(stream.vertexFormat);
        const bool pair = format && (format.Value() == graphics::VertexFormat::Half4 ||
                                     format.Value() == graphics::VertexFormat::Float4);
        channels += pair ? 2 : 1;
    }

    return channels;
}

uint32 CountTriangles(const StaticMeshRenderLod& lod) noexcept {
    uint32 triangles = 0;
    for (const MeshRenderSection& section : lod.sections) {
        triangles += section.triangleCount;
    }

    return triangles;
}

Optional<MeshDrawPolyte> ReadPolyte(const MeshPolyte& polyte) noexcept {
    if (!polyte.IsPresent()) {
        return {};
    }

    MeshDrawPolyte read{.triangleCount = polyte.triangleCount,
                        .clusterCount = polyte.clusterCount,
                        .voxelClusterCount = polyte.voxelClusterCount,
                        .brickCount = polyte.brickCount,
                        .voxelCount = polyte.voxelCount,
                        .positionPrecision = polyte.positionPrecision,
                        .normalBits = polyte.normalBits,
                        .residentBytes = polyte.tables.rawBytes};
    for (usize page = 0; page < polyte.pages.Size(); ++page) {
        (page < polyte.rootPageCount ? read.residentBytes : read.streamedBytes) +=
            polyte.pages[page].rawBytes;
    }

    return read;
}

// 굽기가 lod에 쓸 라이트맵이다(Docs/Design/Ignis 14.19.7절). 쿠킹이 제약을 적용한 값을 읽는다.
Optional<MeshDrawLightmap> ReadLightmap(const StaticMesh& mesh,
                                        const StaticMeshRenderLod& lod) noexcept {
    if (mesh.lightMapResolution <= 0 || mesh.lightMapCoordinateIndex < 0 ||
        lod.lightmapLod >= StaticMeshMaxLods) {
        return {};
    }

    const auto resolution = static_cast<uint32>(
        StaticMeshLodLightmapResolution(mesh.lightMapResolution, lod.lightmapLod));
    if (resolution > LightmapUvTexelsMaxResolution) {
        return {};
    }

    return MeshDrawLightmap{.channel = static_cast<uint32>(mesh.lightMapCoordinateIndex),
                            .resolution = resolution};
}

// 인스턴스 사슬에서 처음 정한 값이고, 없으면 바탕 머티리얼의 값이다.
bool ResolveTwoSided(ObjectRegistry& registry, ObjectHandle material) noexcept {
    ObjectHandle current = material;
    for (usize step = 0; step < MaxMaterialInstanceChain && !current.IsNull(); ++step) {
        if (auto root = registry.Resolve<Material>(registry.OwnerAccess(), current)) {
            const auto value = root.Value().Get();
            return value && value.Value()->traits.twoSided;
        }

        auto instance = registry.Resolve<MaterialInstance>(registry.OwnerAccess(), current);
        if (!instance) {
            return false;
        }

        const auto value = instance.Value().Get();
        if (!value) {
            return false;
        }

        if (value.Value()->traitOverrides.twoSided.HasValue()) {
            return value.Value()->traitOverrides.twoSided.Value();
        }

        current = value.Value()->parent.Handle();
    }

    return false;
}

} // namespace

} // namespace preview_mesh_reader_file

using namespace preview_mesh_reader_file;

Optional<MeshDrawInfo> PreviewMeshReader::Info() const noexcept {
    Optional<MeshDrawInfo> info;
    const Optional<int32> shown = preview_.ShownLod();
    const Result<void> read = preview_.VisitStaticMesh(
        MeshPreview::StaticMeshVisitor::CreateLambda([&](const PreviewStaticMesh& mesh) noexcept {
            const Array<StaticMeshRenderLod>& lods = mesh.value.renderData.lods;
            if (!shown.HasValue() || shown.Value() < 0 ||
                static_cast<usize>(shown.Value()) >= lods.Size()) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            const auto index = static_cast<uint32>(shown.Value());
            const StaticMeshRenderLod& lod = lods[index];
            const MeshBounds bounds = StaticMeshExtendedBounds(mesh.value);
            info = MeshDrawInfo{.key = {.mesh = mesh.handle, .lod = index},
                                .lodCount = static_cast<uint32>(lods.Size()),
                                .vertexCount = lod.vertexCount,
                                .triangleCount = CountTriangles(lod),
                                .uvChannels = CountUvChannels(lod),
                                .bounds = bounds.box,
                                .boundsRadius = bounds.sphereRadius,
                                .polyte = ReadPolyte(mesh.value.polyte),
                                .lightmap = ReadLightmap(mesh.value, lod)};
            return Result<void>::Success();
        }));
    return read ? info : Optional<MeshDrawInfo>();
}

Result<void> PreviewMeshReader::ReadGeometry(MeshDrawGeometry& out) const noexcept {
    out.Clear();
    const Optional<int32> shown = preview_.ShownLod();
    return preview_.VisitStaticMesh(
        MeshPreview::StaticMeshVisitor::CreateLambda([&](const PreviewStaticMesh& mesh) noexcept {
            const Array<StaticMeshRenderLod>& lods = mesh.value.renderData.lods;
            if (!shown.HasValue() || shown.Value() < 0 ||
                static_cast<usize>(shown.Value()) >= lods.Size()) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            const auto index = static_cast<uint32>(shown.Value());
            Result<void> checked = ValidateStaticMeshRenderData(mesh.value.renderData);
            if (!checked) {
                return checked;
            }

            const auto bytes = mesh.package.BulkBytes(lods[index].data);
            return bytes ? DecodeMeshDrawGeometry(lods[index], index, bytes.Value(), out)
                         : Result<void>::Failure(bytes.Error());
        }));
}

Result<void> PreviewMeshReader::ReadCollision(MeshCollisionTriangles& out) const noexcept {
    out.vertices.Clear();
    out.indices.Clear();
    return preview_.VisitStaticMesh(
        MeshPreview::StaticMeshVisitor::CreateLambda([&](const PreviewStaticMesh& mesh) noexcept {
            const Array<StaticMeshRenderLod>& lods = mesh.value.renderData.lods;
            if (lods.IsEmpty()) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            const uint32 index = StaticMeshCollisionLod(mesh.value.lodForCollision, lods.Size());
            const StaticMeshRenderLod& lod = lods[index];
            Result<void> checked = ValidateStaticMeshRenderData(mesh.value.renderData);
            if (!checked || StaticMeshCollisionTriangleCount(lod) == 0) {
                return checked;
            }

            const auto bytes = mesh.package.BulkBytes(lod.data);
            if (!bytes) {
                return Result<void>::Failure(bytes.Error());
            }

            checked = ValidateStaticMeshIndices(lod, index, bytes.Value());
            return checked ? ExtractStaticMeshCollisionTriangles(lod, bytes.Value(), out.vertices,
                                                                 out.indices)
                           : Move(checked);
        }));
}

bool PreviewMeshReader::IsTwoSided(uint32 material) const noexcept {
    bool twoSided = false;
    const Result<void> read = preview_.VisitStaticMesh(
        MeshPreview::StaticMeshVisitor::CreateLambda([&](const PreviewStaticMesh& mesh) noexcept {
            if (material < mesh.value.materialSlots.Size()) {
                twoSided = ResolveTwoSided(mesh.registry,
                                           mesh.value.materialSlots[material].material.Handle());
            }

            return Result<void>::Success();
        }));
    return read && twoSided;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
