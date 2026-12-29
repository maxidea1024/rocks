#include <MeshTools/StaticMeshAreaSamplingBuild.h>

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMeshLodGeometry.h>

// 정적 메시 면적 가중 표본 표 만들기다(Docs/Design/Plume/09-DataPorts/
// 09.20.8-Pu8g3SampleTables.ko.md).
namespace rocks {

namespace {

// 만든 표의 값을 쿠킹 데이터로 옮긴다(out은 빈 표여야 한다).
Result<void> CopyTable(const math::WeightedAliasTable& table, MeshAliasTableData& out) noexcept {
    if (auto copied = out.probabilities.TryAppend(table.Probabilities()); !copied) {
        return copied;
    }

    if (auto copied = out.aliases.TryAppend(table.Aliases()); !copied) {
        return copied;
    }

    out.totalWeight = table.TotalWeight();
    return Result<void>::Success();
}

// 빈 표로 되돌린다.
void ClearSampling(StaticMeshAreaSampling& sampling) noexcept {
    sampling.sections.probabilities.Clear();
    sampling.sections.aliases.Clear();
    sampling.sections.totalWeight = 0.0f;
    sampling.sectionTriangles.Clear();
}

Result<void> BuildTables(const StaticMeshRenderLod& lod, Span<const uint8> data, Allocator& scratch,
                         StaticMeshAreaSampling& out) noexcept {
    if (lod.sections.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<Vec3> positions(scratch);
    Array<uint32> indices(scratch);
    if (auto read = ReadStaticMeshLodGeometry(lod, data, positions, indices); !read) {
        return read;
    }

    Allocator& allocator = out.sectionTriangles.GetAllocator();
    if (auto reserved = out.sectionTriangles.TryReserve(lod.sections.Size()); !reserved) {
        return reserved;
    }

    Array<float> weights(scratch);
    Array<float> sectionWeights(scratch);
    if (auto reserved = sectionWeights.TryReserve(lod.sections.Size()); !reserved) {
        return reserved;
    }

    math::WeightedAliasTable table(scratch);
    for (const MeshRenderSection& section : lod.sections) {
        // 1. 섹션 삼각형 넓이(UE GetWeights — firstIndex부터 삼각형 수만큼).
        weights.Clear();
        if (auto reserved = weights.TryReserve(section.triangleCount); !reserved) {
            return reserved;
        }

        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            const usize first = section.firstIndex + static_cast<usize>(triangle) * 3;
            const Vec3& p0 = positions[indices[first]];
            const Vec3& p1 = positions[indices[first + 1]];
            const Vec3& p2 = positions[indices[first + 2]];
            (void)weights.TryPushBack(Cross(p1 - p0, p2 - p0).Length() * 0.5f);
        }

        // 2. 삼각형 표(넓이가 넘치면 Build가 InvalidArgument).
        if (auto built = table.Build(weights.View()); !built) {
            return built;
        }

        (void)sectionWeights.TryPushBack(table.TotalWeight());
        MeshAliasTableData triangles(allocator);
        if (auto copied = CopyTable(table, triangles); !copied) {
            return copied;
        }

        (void)out.sectionTriangles.TryPushBack(Move(triangles));
    }

    // 3. 섹션 표(UE FStaticMeshAreaWeightedSectionSampler — 가중치는 섹션 삼각형 표의 합).
    if (auto built = table.Build(sectionWeights.View()); !built) {
        return built;
    }

    return CopyTable(table, out.sections);
}

} // namespace

Result<void> BuildStaticMeshAreaSampling(const StaticMeshRenderLod& lod, Span<const uint8> data,
                                         Allocator& scratch, StaticMeshAreaSampling& out) noexcept {
    ClearSampling(out);
    Result<void> built = BuildTables(lod, data, scratch, out);
    if (!built) {
        ClearSampling(out);
    }

    return built;
}

} // namespace rocks
