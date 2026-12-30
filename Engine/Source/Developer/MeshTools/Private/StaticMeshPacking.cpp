#include <MeshTools/StaticMeshPacking.h>

#include <Core/Math/MathUtility.h>
#include <Mesh/Common/MeshCluster.h>

#include "MeshLodPacking.h"

// 정적 메시 쿠킹 LOD 패킹이다(Docs/Design/MeshAnimationAssets 5.5.2절 1). 단계는 스킨 패킹과 함께
// 쓰는 MeshLodPacking.h다.
namespace rocks {

namespace {

// 섹션 순으로 이은 삼각형 묶음의 상자를 쓴다(Docs/Design/Renderer 36.7.2절 VC8b).
Result<void> PackClusters(const StaticMeshBuildResult& built, mesh_packing::PackWriter& writer,
                          MeshRenderStream& stream) noexcept {
    uint64 count = 0;
    for (const MeshBuildSection& section : built.sections) {
        count += MeshClusterCount(section.triangleCount);
    }

    stream = MeshRenderStream{};
    if (count == 0) {
        return Result<void>::Success();
    }

    const uint64 size = count * MeshClusterBytes;
    auto start = writer.Begin(size);
    if (!start) {
        return Result<void>::Failure(start.Error());
    }

    stream = MeshRenderStream{MeshRenderStreamNone, start.Value(), size};
    for (const MeshBuildSection& section : built.sections) {
        for (uint32 first = 0; first < section.triangleCount; first += MeshClusterTriangles) {
            const uint32 triangles = math::Min(MeshClusterTriangles, section.triangleCount - first);
            const usize begin = usize{section.firstIndex} + usize{first} * 3;
            Vec3 low = built.positions[built.indices[begin]];
            Vec3 high = low;
            for (usize index = begin; index < begin + usize{triangles} * 3; ++index) {
                const Vec3& position = built.positions[built.indices[index]];
                low = Vec3(math::Min(low.x, position.x), math::Min(low.y, position.y),
                           math::Min(low.z, position.z));
                high = Vec3(math::Max(high.x, position.x), math::Max(high.y, position.y),
                            math::Max(high.z, position.z));
            }

            writer.PutFloat(low.x);
            writer.PutFloat(low.y);
            writer.PutFloat(low.z);
            writer.PutFloat(high.x);
            writer.PutFloat(high.y);
            writer.PutFloat(high.z);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PackStaticMeshLod(const StaticMeshBuildResult& built,
                               const MeshBuildSettings& settings,
                               Span<const MeshSectionInfo> sections, MeshColorFormat colorFormat,
                               Array<uint8>& bytes, StaticMeshRenderLod& lod) noexcept {
    if (built.indices.Size() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    bytes.Clear();
    mesh_packing::PackWriter writer(bytes);
    lod.sections.Clear();
    if (auto streams = mesh_packing::PackVertexStreams(built, settings, colorFormat, writer, lod);
        !streams) {
        return streams;
    }

    if (auto packed = mesh_packing::PackIndicesAndSections(built, sections, writer, lod); !packed) {
        return packed;
    }

    return PackClusters(built, writer, lod.clusters);
}

} // namespace rocks
