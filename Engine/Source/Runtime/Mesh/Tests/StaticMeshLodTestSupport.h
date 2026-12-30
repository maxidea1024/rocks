#pragma once

// 정적 메시 렌더 LOD의 byte를 만드는 시험 도구다(StaticMeshRenderLod.h의 배치). 정점 값을 읽는
// 코드의 시험이 원래 값과 견준다.
#include <Base/Endian.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Float16.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/VertexPacking.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>
#include <Platform/Memory.h>

namespace static_mesh_lod_test_support {

using namespace rocks;

inline constexpr uint32 MaxTestTexCoords = 8;

struct LodVertex {
    Vec3 position;
    Vec3 tangent = Vec3(1.0f, 0.0f, 0.0f);
    Vec3 normal = Vec3(0.0f, 0.0f, 1.0f);
    float binormalSign = 1.0f;
    Vec2 uvs[MaxTestTexCoords];
    Color color = Color(255, 255, 255, 255);
};

struct LodLayout {
    uint32 texCoordChannels = 1;
    bool colors = false;
    bool blueFirst = true;
    bool wideTangents = false;
    bool fullTexCoords = false;
    bool wideIndices = false;
};

// stream 하나의 자리를 16 byte로 맞춰 잡고 그 시작을 돌려준다. 실패하면 null이다.
inline uint8* PlaceStream(Array<uint8>& bytes, MeshRenderStream& stream, uint32 format,
                          usize size) noexcept {
    constexpr usize Align = MeshRenderStreamAlignment;
    const usize offset = (bytes.Size() + Align - 1) / Align * Align;
    if (!bytes.TryResize(offset + size)) {
        return nullptr;
    }

    stream.vertexFormat = format;
    stream.offset = offset;
    stream.byteSize = size;
    return bytes.Data() + offset;
}

inline void StoreFloat(uint8* bytes, float value) noexcept {
    StoreLittleEndian<uint32>(bytes, platform::BitCast<uint32>(value));
}

// 접선이나 법선 하나를 쓴다. w는 부호다(접선의 w는 쓰이지 않는다).
inline void StoreBasis(uint8* bytes, bool wide, const Vec3& direction, float w) noexcept {
    const float values[] = {direction.x, direction.y, direction.z, w};
    for (usize index = 0; index < 4; ++index) {
        if (wide) {
            StoreLittleEndian<uint16>(bytes + index * sizeof(uint16),
                                      static_cast<uint16>(math::PackSnorm16(values[index])));
        } else {
            bytes[index] = static_cast<uint8>(math::PackSnorm8(values[index]));
        }
    }
}

// UV stream들을 쓴다(정적·스킨 LOD — 같은 이름의 texCoords).
template <typename Lod>
bool WriteTexCoords(Lod& lod, Array<uint8>& bytes, Span<const LodVertex> vertices,
                    const LodLayout& layout) noexcept {
    using graphics::VertexFormat;
    for (uint32 first = 0; first < layout.texCoordChannels; first += 2) {
        const bool pair = first + 1 < layout.texCoordChannels;
        const VertexFormat format = layout.fullTexCoords
                                        ? (pair ? VertexFormat::Float4 : VertexFormat::Float2)
                                        : (pair ? VertexFormat::Half4 : VertexFormat::Half2);
        const usize stride = graphics::VertexFormatSize(format);
        const usize width = layout.fullTexCoords ? sizeof(float) : sizeof(uint16);
        MeshRenderStream stream;
        uint8* const start = PlaceStream(bytes, stream, graphics::VertexFormatNumber(format),
                                         vertices.Size() * stride);
        if (start == nullptr || !lod.texCoords.TryPushBack(stream)) {
            return false;
        }

        for (usize vertex = 0; vertex < vertices.Size(); ++vertex) {
            for (uint32 channel = first; channel < first + (pair ? 2u : 1u); ++channel) {
                const float values[] = {vertices[vertex].uvs[channel].x,
                                        vertices[vertex].uvs[channel].y};
                for (usize axis = 0; axis < 2; ++axis) {
                    uint8* const at =
                        start + vertex * stride + ((channel - first) * 2 + axis) * width;
                    if (layout.fullTexCoords) {
                        StoreFloat(at, values[axis]);
                    } else {
                        StoreLittleEndian<uint16>(
                            at, platform::BitCast<uint16>(Float16::FromFloat(values[axis])));
                    }
                }
            }
        }
    }

    return true;
}

// vertices와 indices를 layout의 배치로 bytes에 쓰고 lod의 stream 자리를 채운다. 구간은 부르는
// 쪽이 더한다. lod.data는 bulk 번호 1이고 크기는 bytes 전체다.
inline bool WriteLod(StaticMeshRenderLod& lod, Array<uint8>& bytes, Span<const LodVertex> vertices,
                     Span<const uint32> indices, const LodLayout& layout) noexcept {
    using graphics::VertexFormat;
    constexpr usize PositionBytes = 3 * sizeof(float);
    bytes.Clear();
    lod.texCoords.Clear();
    lod.vertexCount = static_cast<uint32>(vertices.Size());
    uint8* start =
        PlaceStream(bytes, lod.positions, graphics::VertexFormatNumber(VertexFormat::Float3),
                    vertices.Size() * PositionBytes);
    if (start == nullptr) {
        return false;
    }

    for (const LodVertex& vertex : vertices) {
        StoreFloat(start, vertex.position.x);
        StoreFloat(start + sizeof(float), vertex.position.y);
        StoreFloat(start + 2 * sizeof(float), vertex.position.z);
        start += PositionBytes;
    }

    const VertexFormat basis =
        layout.wideTangents ? VertexFormat::Short4Snorm : VertexFormat::Byte4Snorm;
    const usize basisBytes = graphics::VertexFormatSize(basis);
    start = PlaceStream(bytes, lod.tangentBasis, graphics::VertexFormatNumber(basis),
                        vertices.Size() * basisBytes * 2);
    if (start == nullptr) {
        return false;
    }

    for (const LodVertex& vertex : vertices) {
        StoreBasis(start, layout.wideTangents, vertex.tangent, 1.0f);
        StoreBasis(start + basisBytes, layout.wideTangents, vertex.normal, vertex.binormalSign);
        start += basisBytes * 2;
    }

    if (!WriteTexCoords(lod, bytes, vertices, layout)) {
        return false;
    }

    lod.colors = MeshRenderStream{};
    if (layout.colors) {
        const VertexFormat format =
            layout.blueFirst ? VertexFormat::Bgra8Unorm : VertexFormat::UByte4Unorm;
        start = PlaceStream(bytes, lod.colors, graphics::VertexFormatNumber(format),
                            vertices.Size() * 4);
        if (start == nullptr) {
            return false;
        }

        for (const LodVertex& vertex : vertices) {
            start[0] = layout.blueFirst ? vertex.color.b : vertex.color.r;
            start[1] = vertex.color.g;
            start[2] = layout.blueFirst ? vertex.color.r : vertex.color.b;
            start[3] = vertex.color.a;
            start += 4;
        }
    }

    lod.indexFormat = graphics::IndexFormatNumber(
        layout.wideIndices ? graphics::IndexFormat::UInt32 : graphics::IndexFormat::UInt16);
    const usize width = layout.wideIndices ? sizeof(uint32) : sizeof(uint16);
    start = PlaceStream(bytes, lod.indices, MeshRenderStreamNone, indices.Size() * width);
    if (start == nullptr) {
        return false;
    }

    for (const uint32 index : indices) {
        if (layout.wideIndices) {
            StoreLittleEndian<uint32>(start, index);
        } else {
            StoreLittleEndian<uint16>(start, static_cast<uint16>(index));
        }
        start += width;
    }

    lod.data.bulkId = 1;
    lod.data.rawBytes = bytes.Size();
    return true;
}

} // namespace static_mesh_lod_test_support
