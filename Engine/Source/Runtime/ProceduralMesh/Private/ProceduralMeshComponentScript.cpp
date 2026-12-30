// 절차 메시 컴포넌트의 Sparks 함수와 접선 다시 계산이다(Docs/Design/DynamicMesh 4.5절).
#include "ProceduralMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <ProceduralMesh/MeshTangents.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>

namespace rocks {
namespace {

constexpr int32 UvChannels = static_cast<int32>(ProceduralMeshStreams::UvChannelCount);

const Vec2& UvOf(const ProceduralMeshVertex& vertex, int32 channel) noexcept {
    switch (channel) {
    case 1:
        return vertex.uv1;
    case 2:
        return vertex.uv2;
    case 3:
        return vertex.uv3;
    default:
        return vertex.uv0;
    }
}

// Sparks의 정점 번호를 uint32로 본다. 음수는 정점 수보다 큰 번호가 되어 범위 검사에 걸린다.
Span<const uint32> AsVertexIndices(const Array<int32>& indices) noexcept {
    return Span<const uint32>(reinterpret_cast<const uint32*>(indices.Data()), indices.Size());
}

// source의 원소마다 read(원소)를 모은다. 할당이 실패하면 비우고 알린다.
template <class T, class Source, class Read>
Array<T> Collect(const Array<Source>& source, Read&& read) noexcept {
    Array<T> out(source.GetAllocator());
    if (auto reserved = out.TryReserve(source.Size()); !reserved) {
        Log::Warning(LogProceduralMesh,
                     "A procedural mesh section could not be copied for a script ({Error})",
                     ErrorCodeName(reserved.Error()));
        return out;
    }

    for (const Source& item : source) {
        (void)out.TryPushBack(read(item));
    }

    return out;
}

} // namespace

Result<void> ProceduralMeshComponent::RecalculateMeshSectionTangents(int32 index) noexcept {
    if (auto checked = CheckSectionEdit(index); !checked) {
        return checked;
    }

    const ProceduralMeshSection* section = MeshSection(index);
    if (section == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Allocator& allocator = sections_.GetAllocator();
    const usize count = section->vertices.Size();
    Array<Vec3> positions(allocator);
    Array<Vec2> uvs(allocator);
    if (auto reserved = positions.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = uvs.TryReserve(count); !reserved) {
        return reserved;
    }

    for (const ProceduralMeshVertex& vertex : section->vertices) {
        (void)positions.TryPushBack(vertex.position);
        (void)uvs.TryPushBack(vertex.uv0);
    }

    Array<Vec3> normals(allocator);
    Array<ProceduralMeshTangent> tangents(allocator);
    if (auto made = CalculateMeshTangents(positions.View(), section->indices.View(), uvs.View(),
                                          normals, tangents);
        !made) {
        return made;
    }

    ProceduralMeshStreams streams;
    streams.normals = normals.View();
    streams.tangents = tangents.View();
    return UpdateMeshSection(index, streams);
}

Result<void> ProceduralMeshComponent::ScriptCreateMeshSection(
    int32 index, const Array<Vec3>& positions, const Array<int32>& indices,
    const Array<Vec3>& normals, const Array<Vec2>& uvs, bool collision) noexcept {
    ProceduralMeshStreams streams;
    streams.positions = positions.View();
    streams.normals = normals.View();
    streams.uvs[0] = uvs.View();
    return CreateMeshSection(index, streams, AsVertexIndices(indices), collision);
}

Result<void> ProceduralMeshComponent::ScriptUpdateMeshSection(int32 index,
                                                              const Array<Vec3>& positions,
                                                              const Array<Vec3>& normals,
                                                              const Array<Vec2>& uvs) noexcept {
    ProceduralMeshStreams streams;
    streams.positions = positions.View();
    streams.normals = normals.View();
    streams.uvs[0] = uvs.View();
    return UpdateMeshSection(index, streams);
}

Result<void> ProceduralMeshComponent::ScriptSetMeshSectionUvs(int32 index, int32 channel,
                                                              const Array<Vec2>& uvs) noexcept {
    if (channel < 0 || channel >= UvChannels) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ProceduralMeshStreams streams;
    streams.uvs[channel] = uvs.View();
    return UpdateMeshSection(index, streams);
}

Result<void> ProceduralMeshComponent::ScriptSetMeshSectionColors(int32 index,
                                                                 const Array<LinearColor>& colors,
                                                                 bool srgb) noexcept {
    Array<Color> converted(sections_.GetAllocator());
    if (auto reserved = converted.TryReserve(colors.Size()); !reserved) {
        return reserved;
    }

    for (const LinearColor& color : colors) {
        (void)converted.TryPushBack(srgb ? color.ToSRGB() : color.QuantizeRound());
    }

    ProceduralMeshStreams streams;
    streams.colors = converted.View();
    return UpdateMeshSection(index, streams);
}

Result<void> ProceduralMeshComponent::ScriptSetMeshSectionTangents(
    int32 index, const Array<ProceduralMeshTangent>& tangents) noexcept {
    ProceduralMeshStreams streams;
    streams.tangents = tangents.View();
    return UpdateMeshSection(index, streams);
}

Result<void>
ProceduralMeshComponent::ScriptAddCollisionConvexMesh(const Array<Vec3>& points) noexcept {
    return AddCollisionConvexMesh(points.View());
}

int32 ProceduralMeshComponent::ScriptNumSections() const noexcept {
    return static_cast<int32>(NumSections());
}

Array<Vec3> ProceduralMeshComponent::ScriptMeshSectionPositions(int32 index) const noexcept {
    const ProceduralMeshSection* section = MeshSection(index);
    return section == nullptr
               ? Array<Vec3>(sections_.GetAllocator())
               : Collect<Vec3>(section->vertices, [](const ProceduralMeshVertex& vertex) noexcept {
                     return vertex.position;
                 });
}

Array<int32> ProceduralMeshComponent::ScriptMeshSectionIndices(int32 index) const noexcept {
    const ProceduralMeshSection* section = MeshSection(index);
    return section == nullptr ? Array<int32>(sections_.GetAllocator())
                              : Collect<int32>(section->indices, [](uint32 value) noexcept {
                                    return static_cast<int32>(value);
                                });
}

Array<Vec3> ProceduralMeshComponent::ScriptMeshSectionNormals(int32 index) const noexcept {
    const ProceduralMeshSection* section = MeshSection(index);
    return section == nullptr
               ? Array<Vec3>(sections_.GetAllocator())
               : Collect<Vec3>(section->vertices, [](const ProceduralMeshVertex& vertex) noexcept {
                     return vertex.normal;
                 });
}

Array<Vec2> ProceduralMeshComponent::ScriptMeshSectionUvs(int32 index,
                                                          int32 channel) const noexcept {
    const ProceduralMeshSection* section = MeshSection(index);
    if (section == nullptr || channel < 0 || channel >= UvChannels) {
        return Array<Vec2>(sections_.GetAllocator());
    }

    return Collect<Vec2>(section->vertices, [channel](const ProceduralMeshVertex& vertex) noexcept {
        return UvOf(vertex, channel);
    });
}

Array<LinearColor> ProceduralMeshComponent::ScriptMeshSectionColors(int32 index) const noexcept {
    const ProceduralMeshSection* section = MeshSection(index);
    return section == nullptr
               ? Array<LinearColor>(sections_.GetAllocator())
               : Collect<LinearColor>(section->vertices,
                                      [](const ProceduralMeshVertex& vertex) noexcept {
                                          return vertex.color.ReinterpretAsLinear();
                                      });
}

Array<ProceduralMeshTangent>
ProceduralMeshComponent::ScriptMeshSectionTangents(int32 index) const noexcept {
    const ProceduralMeshSection* section = MeshSection(index);
    return section == nullptr
               ? Array<ProceduralMeshTangent>(sections_.GetAllocator())
               : Collect<ProceduralMeshTangent>(
                     section->vertices,
                     [](const ProceduralMeshVertex& vertex) noexcept { return vertex.tangent; });
}

} // namespace rocks
