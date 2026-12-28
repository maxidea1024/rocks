#pragma once

#include <Base/Endian.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Float16.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>
#include <Platform/Memory.h>

// 검증한 LOD byte(ValidateStaticMeshIndices 통과 — 구간·형식·index 범위)에서 위치, index, UV를
// 읽는다.
// 충돌 삼각형과 기하 읽기가 함께 쓴다.
namespace rocks::mesh_render_lod {

class LodReader {
public:
    LodReader(const StaticMeshRenderLod& lod, Span<const uint8> data) noexcept
        : positions_(data.Data() + lod.positions.offset),
          indices_(data.Data() + lod.indices.offset),
          wide_(graphics::IndexFormatFromNumber(lod.indexFormat).Value() ==
                graphics::IndexFormat::UInt32),
          indexCount_(static_cast<usize>(lod.indices.byteSize) /
                      (wide_ ? sizeof(uint32) : sizeof(uint16))) {
    }

    // vertex는 정점 수보다 작아야 한다.
    Vec3 Position(uint32 vertex) const noexcept {
        const uint8* at = positions_ + static_cast<usize>(vertex) * 3 * sizeof(float);
        const auto component = [at](usize index) noexcept {
            return platform::BitCast<float>(LoadLittleEndian<uint32>(at + index * sizeof(float)));
        };
        return Vec3(component(0), component(1), component(2));
    }

    // position은 IndexCount보다 작아야 한다.
    uint32 Index(usize position) const noexcept {
        return wide_ ? LoadLittleEndian<uint32>(indices_ + position * sizeof(uint32))
                     : uint32{LoadLittleEndian<uint16>(indices_ + position * sizeof(uint16))};
    }

    usize IndexCount() const noexcept {
        return indexCount_;
    }

private:
    const uint8* positions_;
    const uint8* indices_;
    bool wide_;
    usize indexCount_;
};

// 정점 하나의 UV다. channel은 StaticMeshRenderLodTexCoordCount보다, vertex는 정점 수보다 작아야
// 한다.
inline Vec2 ReadTexCoord(const StaticMeshRenderLod& lod, const uint8* data, uint32 channel,
                         uint32 vertex) noexcept {
    // stream 하나가 채널 둘을 담는다(홀수 채널의 마지막은 하나).
    constexpr uint32 ChannelsPerStream = 2;
    constexpr uint32 Components = 2;
    const MeshRenderStream& stream = lod.texCoords[channel / ChannelsPerStream];
    const graphics::VertexFormat format =
        graphics::VertexFormatFromNumber(stream.vertexFormat).Value();
    const bool half =
        format == graphics::VertexFormat::Half2 || format == graphics::VertexFormat::Half4;
    const usize width = half ? sizeof(uint16) : sizeof(float);
    const uint8* at = data + stream.offset +
                      static_cast<usize>(vertex) * graphics::VertexFormatSize(format) +
                      (channel % ChannelsPerStream) * Components * width;
    if (half) {
        return Vec2(Float16::FromBits(LoadLittleEndian<uint16>(at)).ToFloat(),
                    Float16::FromBits(LoadLittleEndian<uint16>(at + width)).ToFloat());
    }

    return Vec2(platform::BitCast<float>(LoadLittleEndian<uint32>(at)),
                platform::BitCast<float>(LoadLittleEndian<uint32>(at + width)));
}

} // namespace rocks::mesh_render_lod
