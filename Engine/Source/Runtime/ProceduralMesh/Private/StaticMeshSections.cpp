// 정적 메시의 구간 하나를 절차 메시 구간으로 바꾸기다(Docs/Design/DynamicMesh 4.5절).
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <ProceduralMesh/StaticMeshSections.h>

namespace rocks {
namespace {

constexpr uint32 IndicesPerSourceTriangle = 3;
constexpr uint32 SectionTexCoords = 4;
constexpr uint32 UnusedVertex = NumericLimits<uint32>::Max();
constexpr float ShortestBasis = 1.0e-4f;

ProceduralMeshVertex ReadStaticMeshVertex(const StaticMeshLodVertices& lod,
                                          uint32 vertex) noexcept {
    ProceduralMeshVertex out;
    out.position = lod.Position(vertex);
    out.normal = lod.Normal(vertex).NormalizedOr(out.normal, ShortestBasis);
    out.tangent = ProceduralMeshTangent(
        lod.Tangent(vertex).NormalizedOr(out.tangent.direction, ShortestBasis),
        lod.BinormalSign(vertex) < 0.0f);
    out.color = lod.VertexColor(vertex);
    Vec2* const uvs[SectionTexCoords] = {&out.uv0, &out.uv1, &out.uv2, &out.uv3};
    for (uint32 channel = 0; channel < SectionTexCoords && channel < lod.TexCoordChannels();
         ++channel) {
        *uvs[channel] = lod.TexCoord(channel, vertex);
    }
    return out;
}

Result<void> FillFromStaticMesh(const StaticMeshLodVertices& lod, const MeshRenderSection& source,
                                ProceduralMeshSection& out) noexcept {
    const usize count = static_cast<usize>(source.triangleCount) * IndicesPerSourceTriangle;
    if (auto reserved = out.indices.TryReserve(count); !reserved) {
        return reserved;
    }

    // 구간의 정점 범위 안에서 LOD 정점 번호를 새 번호로 바꾼다.
    Array<uint32> renumbered(out.indices.GetAllocator());
    if (auto sized =
            renumbered.TryResize(static_cast<usize>(source.maxVertex) - source.minVertex + 1);
        !sized) {
        return sized;
    }
    for (uint32& number : renumbered) {
        number = UnusedVertex;
    }

    for (usize position = 0; position < count; ++position) {
        const uint32 vertex = lod.Index(source.firstIndex + position);
        if (vertex < source.minVertex || vertex > source.maxVertex) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        uint32& number = renumbered[vertex - source.minVertex];
        if (number == UnusedVertex) {
            const ProceduralMeshVertex value = ReadStaticMeshVertex(lod, vertex);
            if (!value.position.IsFinite()) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            number = static_cast<uint32>(out.vertices.Size());
            if (auto pushed = out.vertices.TryPushBack(value); !pushed) {
                return pushed;
            }
        }

        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)out.indices.TryPushBack(number);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> SectionFromStaticMesh(const StaticMeshLodVertices& lod, uint32 section,
                                   ProceduralMeshSection& out) noexcept {
    out.vertices.Clear();
    out.indices.Clear();
    out.collisionEnabled = false;
    out.visible = true;
    const Span<const MeshRenderSection> sections = lod.Sections();
    if (section >= sections.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto filled = FillFromStaticMesh(lod, sections[section], out);
    if (!filled) {
        out.vertices.Clear();
        out.indices.Clear();
        return filled;
    }

    out.visible = !sections[section].disabled;
    return filled;
}

} // namespace rocks
