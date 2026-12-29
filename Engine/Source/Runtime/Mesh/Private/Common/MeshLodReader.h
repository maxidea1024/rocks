#pragma once

#include <Base/Endian.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Float16.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/Common/MeshRenderStream.h>
#include <Platform/Memory.h>

// 검증한 LOD byte(정적은 ValidateStaticMeshIndices, 스킨은 ValidateSkinnedRenderLodBulk 통과 —
// 구간·형식·index 범위)에서 위치, index, UV를 읽는다. 정적·스킨 LOD(StaticMeshRenderLod·
// SkinnedRenderLod — 같은 이름의 positions·indices·indexFormat·texCoords)가 함께 쓴다.
// 충돌 삼각형·기하 읽기·정점 창이 쓴다.
namespace rocks::mesh_render_lod {

// UV stream 하나가 담는 채널 수다(Half4·Float4는 둘, Half2·Float2는 하나).
inline constexpr uint32 TexCoordChannelsPerStream = 2;

// LOD의 UV 채널 수다(마지막 stream이 Half2·Float2면 하나 적다).
template <typename Lod>
uint32 TexCoordChannelCount(const Lod& lod) noexcept {
    const uint32 streams = static_cast<uint32>(lod.texCoords.Size());
    if (streams == 0) {
        return 0;
    }

    const uint32 last = lod.texCoords[streams - 1].vertexFormat;
    const bool lastSingle = last == graphics::VertexFormatNumber(graphics::VertexFormat::Half2) ||
                            last == graphics::VertexFormatNumber(graphics::VertexFormat::Float2);
    return streams * TexCoordChannelsPerStream - (lastSingle ? 1 : 0);
}

class LodReader {
public:
    template <typename Lod>
    LodReader(const Lod& lod, Span<const uint8> data) noexcept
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

// 정점 하나의 UV다. channel은 TexCoordChannelCount보다, vertex는 정점 수보다 작아야 한다.
template <typename Lod>
Vec2 ReadTexCoord(const Lod& lod, const uint8* data, uint32 channel, uint32 vertex) noexcept {
    // stream 하나가 채널 둘을 담는다(홀수 채널의 마지막은 하나).
    constexpr uint32 ChannelsPerStream = TexCoordChannelsPerStream;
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
