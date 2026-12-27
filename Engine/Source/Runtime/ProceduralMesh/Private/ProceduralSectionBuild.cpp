// 구간 만들기와 갱신이다(Docs/Design/DynamicMesh 3.1절).
#include "MeshInputChecks.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <ProceduralMesh/ProceduralSectionBuild.h>

namespace rocks {
namespace {

// 배열의 길이는 비었거나 vertexCount여야 하고 값은 유한해야 한다.
template <typename T>
bool IsAbsentOrMatching(Span<const T> values, usize vertexCount) noexcept {
    return values.IsEmpty() || values.Size() == vertexCount;
}

bool AreStreamsValid(const ProceduralMeshStreams& streams, usize vertexCount) noexcept {
    if (!IsAbsentOrMatching(streams.positions, vertexCount) ||
        !IsAbsentOrMatching(streams.normals, vertexCount) ||
        !IsAbsentOrMatching(streams.colors, vertexCount) ||
        !IsAbsentOrMatching(streams.tangents, vertexCount) ||
        !detail::AreFinite(streams.positions) || !detail::AreFinite(streams.normals)) {
        return false;
    }

    for (const Span<const Vec2>& uvs : streams.uvs) {
        if (!IsAbsentOrMatching(uvs, vertexCount) || !detail::AreFinite(uvs)) {
            return false;
        }
    }

    for (const ProceduralMeshTangent& tangent : streams.tangents) {
        if (!tangent.direction.IsFinite()) {
            return false;
        }
    }

    return true;
}

template <typename T>
void WriteStream(Span<const T> values, T ProceduralMeshVertex::* field,
                 Span<ProceduralMeshVertex> vertices) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        vertices[index].*field = values[index];
    }
}

void WriteStreams(const ProceduralMeshStreams& streams,
                  Span<ProceduralMeshVertex> vertices) noexcept {
    WriteStream(streams.positions, &ProceduralMeshVertex::position, vertices);
    WriteStream(streams.normals, &ProceduralMeshVertex::normal, vertices);
    WriteStream(streams.uvs[0], &ProceduralMeshVertex::uv0, vertices);
    WriteStream(streams.uvs[1], &ProceduralMeshVertex::uv1, vertices);
    WriteStream(streams.uvs[2], &ProceduralMeshVertex::uv2, vertices);
    WriteStream(streams.uvs[3], &ProceduralMeshVertex::uv3, vertices);
    WriteStream(streams.colors, &ProceduralMeshVertex::color, vertices);
    WriteStream(streams.tangents, &ProceduralMeshVertex::tangent, vertices);
}

} // namespace

Result<void> BuildProceduralSection(const ProceduralMeshStreams& streams,
                                    Span<const uint32> indices, ProceduralMeshSection& out,
                                    usize& droppedTriangles) noexcept {
    const usize vertexCount = streams.positions.Size();
    if (!AreStreamsValid(streams, vertexCount) ||
        !detail::AreTriangleIndices(indices, vertexCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 입력이 out 안을 가리킬 수 있으므로 새 배열에 만들고 마지막에 옮긴다.
    Array<ProceduralMeshVertex> vertices(out.vertices.GetAllocator());
    if (auto resized = vertices.TryResize(vertexCount); !resized) {
        return resized;
    }

    Array<uint32> kept(out.indices.GetAllocator());
    if (auto reserved = kept.TryReserve(indices.Size()); !reserved) {
        return reserved;
    }

    WriteStreams(streams, vertices.View());

    usize dropped = 0;
    for (usize first = 0; first < indices.Size(); first += 3) {
        const Span<const uint32> triangle = indices.Slice(first, 3);
        if (triangle[0] == triangle[1] || triangle[1] == triangle[2] ||
            triangle[2] == triangle[0]) {
            ++dropped;
            continue;
        }

        if (auto appended = kept.TryAppend(triangle); !appended) {
            return appended;
        }
    }

    out.vertices = Move(vertices);
    out.indices = Move(kept);
    droppedTriangles = dropped;
    return Result<void>::Success();
}

Result<void> UpdateProceduralSection(const ProceduralMeshStreams& streams,
                                     ProceduralMeshSection& section) noexcept {
    if (!AreStreamsValid(streams, section.vertices.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    WriteStreams(streams, section.vertices.View());
    return Result<void>::Success();
}

} // namespace rocks
