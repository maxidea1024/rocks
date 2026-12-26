#include "MeshDrawGeometry.h"

#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Core/Math/Float16.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Platform/Memory.h>

namespace rocks::editor {

namespace mesh_draw_geometry_file {

namespace {

constexpr usize TriangleCorners = 3;
constexpr usize PositionBytes = 3 * sizeof(float);
// 부호 있는 정규화 정수의 가장 큰 값이다.
constexpr float Snorm8Max = 127.0f;
constexpr float Snorm16Max = 32767.0f;
constexpr uint32 EdgeHalfBits = 32;

float ReadFloat(const uint8* at) noexcept {
    return platform::BitCast<float>(LoadLittleEndian<uint32>(at));
}

float ReadHalf(const uint8* at) noexcept {
    return Float16::FromBits(LoadLittleEndian<uint16>(at)).ToFloat();
}

// 정규화 정수를 −1–1로 푼다. 가장 작은 정수도 −1이다.
float FromSnorm(int32 value, float largest) noexcept {
    const float unpacked = static_cast<float>(value) / largest;
    return unpacked < -1.0f ? -1.0f : unpacked;
}

// 접선이나 법선 원소 하나다(xyz와 부호).
struct BasisElement {
    Vec3 axis{};
    float sign = 1.0f;
};

BasisElement ReadBasis(const uint8* at, bool wide) noexcept {
    float values[4];
    for (usize component = 0; component < 4; ++component) {
        values[component] = wide ? FromSnorm(static_cast<int16>(LoadLittleEndian<uint16>(
                                                 at + component * sizeof(uint16))),
                                             Snorm16Max)
                                 : FromSnorm(static_cast<int8>(at[component]), Snorm8Max);
    }

    return {.axis = Vec3(values[0], values[1], values[2]), .sign = values[3] < 0.0f ? -1.0f : 1.0f};
}

Result<void> ReadVertices(const StaticMeshRenderLod& lod, Span<const uint8> data,
                          MeshDrawGeometry& out) noexcept {
    const usize count = lod.vertexCount;
    for (Array<Vec3>* const list : {&out.positions, &out.normals, &out.tangents, &out.binormals}) {
        if (auto sized = list->TryResize(count); !sized) {
            return sized;
        }
    }

    const uint8* const positions = data.Data() + lod.positions.offset;
    const uint8* const basis = data.Data() + lod.tangentBasis.offset;
    const auto basisFormat = graphics::VertexFormatFromNumber(lod.tangentBasis.vertexFormat);
    const bool wide = basisFormat && basisFormat.Value() == graphics::VertexFormat::Short4Snorm;
    const usize elementBytes = 4 * (wide ? sizeof(uint16) : sizeof(uint8));
    for (usize vertex = 0; vertex < count; ++vertex) {
        const uint8* const at = positions + vertex * PositionBytes;
        out.positions[vertex] =
            Vec3(ReadFloat(at), ReadFloat(at + sizeof(float)), ReadFloat(at + 2 * sizeof(float)));

        const uint8* const axes = basis + vertex * 2 * elementBytes;
        const BasisElement tangent = ReadBasis(axes, wide);
        const BasisElement normal = ReadBasis(axes + elementBytes, wide);
        out.tangents[vertex] = tangent.axis;
        out.normals[vertex] = normal.axis;
        out.binormals[vertex] = Cross(normal.axis, tangent.axis) * normal.sign;
    }

    return Result<void>::Success();
}

Result<void> ReadUvs(const StaticMeshRenderLod& lod, Span<const uint8> data,
                     MeshDrawGeometry& out) noexcept {
    // 채널 수를 먼저 센다. 한 stream이 채널을 둘이나 하나 갖는다.
    uint32 channels = 0;
    for (const MeshRenderStream& stream : lod.texCoords) {
        const auto format = graphics::VertexFormatFromNumber(stream.vertexFormat);
        const bool pair = format && (format.Value() == graphics::VertexFormat::Half4 ||
                                     format.Value() == graphics::VertexFormat::Float4);
        channels += pair ? 2 : 1;
    }

    const usize count = lod.vertexCount;
    if (auto sized = out.uvs.TryResize(channels * count); !sized) {
        return sized;
    }

    out.uvChannels = channels;
    uint32 first = 0;
    for (const MeshRenderStream& stream : lod.texCoords) {
        const auto format = graphics::VertexFormatFromNumber(stream.vertexFormat);
        const bool half = format && (format.Value() == graphics::VertexFormat::Half4 ||
                                     format.Value() == graphics::VertexFormat::Half2);
        const bool pair = format && (format.Value() == graphics::VertexFormat::Half4 ||
                                     format.Value() == graphics::VertexFormat::Float4);
        const usize inStream = pair ? 2 : 1;
        const usize scalar = half ? sizeof(uint16) : sizeof(float);
        const uint8* const source = data.Data() + stream.offset;
        const auto read = [half](const uint8* at) noexcept {
            return half ? ReadHalf(at) : ReadFloat(at);
        };
        for (usize vertex = 0; vertex < count; ++vertex) {
            for (usize channel = 0; channel < inStream; ++channel) {
                const uint8* const at = source + (vertex * inStream + channel) * 2 * scalar;
                out.uvs[(first + channel) * count + vertex] = Vec2(read(at), read(at + scalar));
            }
        }

        first += static_cast<uint32>(inStream);
    }

    return Result<void>::Success();
}

Result<void> ReadTriangles(const StaticMeshRenderLod& lod, Span<const uint8> data,
                           MeshDrawGeometry& out) noexcept {
    const auto format = graphics::IndexFormatFromNumber(lod.indexFormat);
    if (!format) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const bool wide = format.Value() == graphics::IndexFormat::UInt32;
    const usize width = wide ? sizeof(uint32) : sizeof(uint16);
    const usize available = static_cast<usize>(lod.indices.byteSize) / width;
    const uint8* const source = data.Data() + lod.indices.offset;
    if (auto reserved = out.triangles.TryReserve(available); !reserved) {
        return reserved;
    }

    for (const MeshRenderSection& section : lod.sections) {
        const uint64 count = uint64{section.triangleCount} * TriangleCorners;
        if (section.firstIndex + count > available) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (section.triangleCount == 0) {
            continue;
        }

        const auto first = static_cast<uint32>(out.triangles.Size() / TriangleCorners);
        for (uint64 index = 0; index < count; ++index) {
            const uint8* const at = source + (section.firstIndex + index) * width;
            const uint32 vertex =
                wide ? LoadLittleEndian<uint32>(at) : uint32{LoadLittleEndian<uint16>(at)};
            if (auto added = out.triangles.TryPushBack(vertex); !added) {
                return added;
            }
        }

        if (auto added = out.sections.TryPushBack({.material = section.materialIndex,
                                                   .firstTriangle = first,
                                                   .triangleCount = section.triangleCount});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace mesh_draw_geometry_file

using namespace mesh_draw_geometry_file;

Span<const Vec2> MeshDrawGeometry::Uvs(uint32 channel) const noexcept {
    const usize count = positions.Size();
    return channel < uvChannels ? uvs.View().Slice(channel * count, count) : Span<const Vec2>();
}

void MeshDrawGeometry::Clear() noexcept {
    positions.Clear();
    normals.Clear();
    tangents.Clear();
    binormals.Clear();
    uvs.Clear();
    uvChannels = 0;
    triangles.Clear();
    sections.Clear();
}

Result<void> DecodeMeshDrawGeometry(const StaticMeshRenderLod& lod, uint32 lodIndex,
                                    Span<const uint8> data, MeshDrawGeometry& out) noexcept {
    out.Clear();
    Result<void> read = ValidateStaticMeshIndices(lod, lodIndex, data);
    if (read) {
        read = ReadVertices(lod, data, out);
    }

    if (read) {
        read = ReadUvs(lod, data, out);
    }

    if (read) {
        read = ReadTriangles(lod, data, out);
    }

    if (!read) {
        out.Clear();
    }

    return read;
}

Result<void> CollectMeshEdges(Span<const uint32> triangles, Array<MeshEdge>& out) noexcept {
    out.Clear();
    Array<uint64> keys(out.GetAllocator());
    if (auto reserved = keys.TryReserve(triangles.Size()); !reserved) {
        return reserved;
    }

    for (usize first = 0; first + TriangleCorners <= triangles.Size(); first += TriangleCorners) {
        for (usize corner = 0; corner < TriangleCorners; ++corner) {
            const uint32 a = triangles[first + corner];
            const uint32 b = triangles[first + (corner + 1) % TriangleCorners];
            if (a != b) {
                // 자리를 앞에서 잡았으므로 실패하지 않는다.
                (void)keys.TryPushBack((uint64{a < b ? a : b} << EdgeHalfBits) | (a < b ? b : a));
            }
        }
    }

    keys.Sort();
    usize distinct = 0;
    for (usize index = 0; index < keys.Size(); ++index) {
        distinct += index == 0 || keys[index] != keys[index - 1] ? 1 : 0;
    }

    if (auto reserved = out.TryReserve(distinct); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < keys.Size(); ++index) {
        if (index == 0 || keys[index] != keys[index - 1]) {
            (void)out.TryPushBack({.a = static_cast<uint32>(keys[index] >> EdgeHalfBits),
                                   .b = static_cast<uint32>(keys[index])});
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
