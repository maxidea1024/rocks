#include "MeshPolyteMesh.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>

#include "MeshBuildInternal.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_polyte_mesh {

constexpr uint32 NoVertex = MeshNoIndex;
constexpr float ColorByteMax = 255.0f;

// 정점과 삼각형을 빌드 결과로 옮긴다. 섹션 정보는 원본에서 가져온다. 형식에 tangent가 없으면
// tangent는 비어 있다.
Result<void> CopyVertices(const PolyteFallbackMesh& fallback, Span<const MeshBuildSection> sections,
                          StaticMeshBuildResult& out) noexcept {
    const PolyteVertexFormat& format = fallback.format;
    const usize stride = format.Stride();
    const usize vertices = fallback.positions.Size();
    out.texCoordChannels = format.texCoordChannels;
    if (!out.positions.TryAppend(fallback.positions.View()) || !out.normals.TryReserve(vertices) ||
        !out.tangents.TryReserve(vertices) || !out.binormalSigns.TryReserve(vertices) ||
        !out.texCoords.TryReserve(vertices * format.texCoordChannels) ||
        !out.colors.TryReserve(format.colors ? vertices : 0) ||
        !out.indices.TryAppend(fallback.indices.View()) ||
        !out.sections.TryReserve(sections.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize vertex = 0; vertex < vertices; ++vertex) {
        const float* const values = &fallback.attributes[vertex * stride];
        (void)out.normals.TryPushBack(Vec3(values[0], values[1], values[2]));
        if (format.tangents) {
            const float* const tangent = values + PolyteVertexFormat::TangentAt;
            (void)out.tangents.TryPushBack(Vec3(tangent[0], tangent[1], tangent[2]));
            (void)out.binormalSigns.TryPushBack(tangent[3]);
        }

        if (format.colors) {
            const float* const color = values + format.ColorAt();
            const auto byte = [&](uint32 at) noexcept {
                return static_cast<uint8>(math::Round(color[at] * ColorByteMax));
            };
            const LinearColor linear =
                LinearColor::FromSRGB(Color(byte(0), byte(1), byte(2), byte(3)));
            (void)out.colors.TryPushBack(Vec4(linear.r, linear.g, linear.b, linear.a));
        }
    }

    for (uint32 channel = 0; channel < format.texCoordChannels; ++channel) {
        for (usize vertex = 0; vertex < vertices; ++vertex) {
            const float* const uv = &fallback.attributes[vertex * stride + format.UvAt(channel)];
            (void)out.texCoords.TryPushBack(Vec2(uv[0], uv[1]));
        }
    }

    usize next = 0;
    for (uint32 number = 0; number < sections.Size(); ++number) {
        MeshBuildSection section;
        section.materialIndex = sections[number].materialIndex;
        section.castShadow = sections[number].castShadow;
        if (next < fallback.sections.Size() && fallback.sections[next].section == number) {
            section.firstIndex = fallback.sections[next].firstIndex;
            section.triangleCount = fallback.sections[next].triangleCount;
            ++next;
        }

        (void)out.sections.TryPushBack(section);
    }

    return Result<void>::Success();
}

// vertex의 사본을 끝에 더한다. UV는 채널마다 이어져 있으므로 uvs에 정점마다 모아 둔다.
Result<void> AppendCopy(uint32 vertex, StaticMeshBuildResult& mesh,
                        Array<uint32>& sources) noexcept {
    const Vec3 position = mesh.positions[vertex];
    const Vec3 normal = mesh.normals[vertex];
    if (!mesh.positions.TryPushBack(position) || !mesh.normals.TryPushBack(normal) ||
        !sources.TryPushBack(sources[vertex])) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!mesh.colors.IsEmpty()) {
        const Vec4 color = mesh.colors[vertex];
        if (auto added = mesh.colors.TryPushBack(color); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 줄인 메시의 tangent를 다시 구한다. 꼭짓점마다 다르면 정점을 나눈다(UE는 나누지 않아 UV가 거울처럼
// 뒤집히는 경계의 tangent가 한쪽 것이 된다). sources는 정점마다 나누기 전의 정점 번호다.
Result<void> RebuildTangents(StaticMeshBuildResult& mesh, Allocator& scratch,
                             Array<uint32>& sources) noexcept {
    Array<Vec3> cornerTangents(scratch);
    Array<float> cornerSigns(scratch);
    if (!cornerTangents.TryResize(mesh.indices.Size()) ||
        !cornerSigns.TryResize(mesh.indices.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto made = mesh_build::ComputeIndexedTangents(mesh, scratch, cornerTangents.View(),
                                                       cornerSigns.View());
        !made) {
        return made;
    }

    const uint32 vertices = mesh.VertexCount();
    mesh.tangents.Clear();
    mesh.binormalSigns.Clear();
    // 정점마다 갈라져 나온 다음 정점이다.
    Array<uint32> nextCopy(scratch);
    Array<uint8> assigned(scratch);
    if (!mesh.tangents.TryResize(vertices) || !mesh.binormalSigns.TryResize(vertices) ||
        !nextCopy.TryResize(vertices) || !assigned.TryResize(vertices)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        nextCopy[vertex] = NoVertex;
    }

    for (usize corner = 0; corner < mesh.indices.Size(); ++corner) {
        const Vec3& tangent = cornerTangents[corner];
        const float sign = cornerSigns[corner];
        uint32 vertex = mesh.indices[corner];
        if (assigned[vertex] == 0) {
            assigned[vertex] = 1;
            mesh.tangents[vertex] = tangent;
            mesh.binormalSigns[vertex] = sign;
            continue;
        }

        const auto same = [&](uint32 other) noexcept {
            return mesh.binormalSigns[other] == sign &&
                   mesh_build::PointsEqual(mesh.tangents[other], tangent, MeshNormalsSameThreshold);
        };
        while (!same(vertex) && nextCopy[vertex] != NoVertex) {
            vertex = nextCopy[vertex];
        }

        if (!same(vertex)) {
            const uint32 copy = mesh.VertexCount();
            if (auto added = AppendCopy(vertex, mesh, sources); !added) {
                return added;
            }

            nextCopy[vertex] = copy;
            if (!mesh.tangents.TryPushBack(tangent) || !mesh.binormalSigns.TryPushBack(sign) ||
                !nextCopy.TryPushBack(NoVertex)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            vertex = copy;
        }

        mesh.indices[corner] = vertex;
    }

    if (mesh.VertexCount() == vertices) {
        return Result<void>::Success();
    }

    // UV는 채널마다 정점 수만큼 이어져 있으므로 새 정점 수에 맞춰 다시 놓는다.
    Array<Vec2> texCoords(mesh.texCoords.GetAllocator());
    if (auto reserved = texCoords.TryReserve(sources.Size() * mesh.texCoordChannels); !reserved) {
        return reserved;
    }

    for (uint32 channel = 0; channel < mesh.texCoordChannels; ++channel) {
        for (const uint32 source : sources) {
            (void)texCoords.TryPushBack(
                mesh.texCoords[static_cast<usize>(channel) * vertices + source]);
        }
    }

    mesh.texCoords = Move(texCoords);
    return Result<void>::Success();
}

void FinishSections(StaticMeshBuildResult& mesh) noexcept {
    for (MeshBuildSection& section : mesh.sections) {
        if (section.triangleCount == 0) {
            continue;
        }

        section.minVertex = NoVertex;
        section.maxVertex = 0;
        for (uint32 at = 0; at < section.triangleCount * 3; ++at) {
            const uint32 vertex = mesh.indices[section.firstIndex + at];
            section.minVertex = math::Min(section.minVertex, vertex);
            section.maxVertex = math::Max(section.maxVertex, vertex);
        }
    }

    mesh.bounds = mesh_build::ComputeBounds(mesh.positions.View(), Vec3d(0.0, 0.0, 0.0),
                                            Vec3d(0.0, 0.0, 0.0));
}

} // namespace mesh_polyte_mesh

} // namespace

Result<void> TakePolyteMesh(const PolyteFallbackMesh& built, Span<const MeshBuildSection> sections,
                            Allocator& scratch, StaticMeshBuildResult& out,
                            Array<uint32>* sources) noexcept {
    using namespace mesh_polyte_mesh;
    if (auto copied = CopyVertices(built, sections, out); !copied) {
        return copied;
    }

    Array<uint32> local(scratch);
    Array<uint32>& numbers = sources != nullptr ? *sources : local;
    if (auto sized = numbers.TryResize(out.positions.Size()); !sized) {
        return sized;
    }

    for (uint32 vertex = 0; vertex < numbers.Size(); ++vertex) {
        numbers[vertex] = vertex;
    }

    if (!built.format.tangents) {
        if (auto made = RebuildTangents(out, scratch, numbers); !made) {
            return made;
        }
    }

    FinishSections(out);
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
