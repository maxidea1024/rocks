// 정적 메시 렌더 LOD의 정점 읽기다. 배치는 StaticMeshRenderLod.h의 설명을 따른다.
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>

#include "StaticMeshLodReader.h"

#include <AssetRuntime/Package.h>
#include <Base/Endian.h>
#include <Core/Math/Float16.h>
#include <Core/Math/VertexPacking.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Platform/Memory.h>

namespace rocks {
namespace {

using graphics::VertexFormat;

constexpr uint32 BasisElements = 2;
constexpr uint32 BasisComponents = 4;
constexpr uint32 ChannelsPerTexCoordStream = 2;
constexpr uint32 TexCoordComponents = 2;
constexpr uint32 ColorBytes = 4;

// 검증한 stream의 형식이다.
VertexFormat FormatOf(const MeshRenderStream& stream) noexcept {
    return graphics::VertexFormatFromNumber(stream.vertexFormat).Value();
}

} // namespace

uint32 StaticMeshInlinedLodCount(const StaticMeshRenderData& renderData) noexcept {
    return static_cast<uint32>(renderData.lods.Size());
}

Result<StaticMeshLodVertices>
StaticMeshLodVertices::Open(const StaticMesh& mesh, const Package& package, uint32 lod) noexcept {
    using OpenResult = Result<StaticMeshLodVertices>;
    const StaticMeshRenderData& renderData = mesh.renderData;
    if (lod >= renderData.lods.Size()) {
        return OpenResult::Failure(renderData.lods.IsEmpty() ? ErrorCode::Unsupported
                                                             : ErrorCode::NotFound);
    }
    if (renderData.lods[lod].data.IsEmpty()) {
        return OpenResult::Failure(ErrorCode::Unsupported);
    }

    auto bytes = package.BulkBytes(renderData.lods[lod].data);
    if (!bytes) {
        // LOD는 있는데 가리키는 byte가 패키지와 맞지 않는 것은 깨진 데이터다.
        const bool mismatched =
            bytes.Error() == ErrorCode::NotFound || bytes.Error() == ErrorCode::TypeMismatch;
        return OpenResult::Failure(mismatched ? ErrorCode::CorruptData : bytes.Error());
    }
    return Open(renderData, lod, bytes.Value());
}

Result<StaticMeshLodVertices> StaticMeshLodVertices::Open(const StaticMeshRenderData& renderData,
                                                          uint32 lod,
                                                          Span<const uint8> data) noexcept {
    using OpenResult = Result<StaticMeshLodVertices>;
    if (lod >= renderData.lods.Size()) {
        return OpenResult::Failure(renderData.lods.IsEmpty() ? ErrorCode::Unsupported
                                                             : ErrorCode::NotFound);
    }

    const StaticMeshRenderLod& opened = renderData.lods[lod];
    if (opened.data.IsEmpty()) {
        return OpenResult::Failure(ErrorCode::Unsupported);
    }
    if (auto checked = ValidateStaticMeshRenderData(renderData); !checked) {
        return OpenResult::Failure(checked.Error());
    }
    if (auto checked = ValidateStaticMeshIndices(opened, lod, data); !checked) {
        return OpenResult::Failure(checked.Error());
    }
    return OpenResult::Success(StaticMeshLodVertices(opened, data));
}

StaticMeshLodVertices::StaticMeshLodVertices(const StaticMeshRenderLod& lod,
                                             Span<const uint8> data) noexcept
    : lod_(&lod), data_(data.Data()),
      wideTangents_(FormatOf(lod.tangentBasis) == VertexFormat::Short4Snorm) {
    if (HasColors()) {
        blueFirst_ = FormatOf(lod.colors) == VertexFormat::Bgra8Unorm;
    }
    if (lod.texCoords.IsEmpty()) {
        return;
    }

    // 정밀도는 모든 stream이 같고, 채널 하나짜리는 마지막 stream뿐이다(검증한 규칙).
    const VertexFormat last = FormatOf(lod.texCoords[lod.texCoords.Size() - 1]);
    const bool single = last == VertexFormat::Half2 || last == VertexFormat::Float2;
    halfTexCoords_ = last == VertexFormat::Half2 || last == VertexFormat::Half4;
    texCoordChannels_ =
        static_cast<uint32>(lod.texCoords.Size()) * ChannelsPerTexCoordStream - (single ? 1u : 0u);
}

usize StaticMeshLodVertices::IndexCount() const noexcept {
    return mesh_render_lod::LodReader(*lod_, Span<const uint8>(data_, lod_->data.rawBytes))
        .IndexCount();
}

Vec3 StaticMeshLodVertices::Position(uint32 vertex) const noexcept {
    return mesh_render_lod::LodReader(*lod_, Span<const uint8>(data_, lod_->data.rawBytes))
        .Position(vertex);
}

uint32 StaticMeshLodVertices::Index(usize position) const noexcept {
    return mesh_render_lod::LodReader(*lod_, Span<const uint8>(data_, lod_->data.rawBytes))
        .Index(position);
}

float StaticMeshLodVertices::BasisComponent(uint32 vertex, uint32 element,
                                            uint32 component) const noexcept {
    const uint8* stream = data_ + lod_->tangentBasis.offset;
    const usize at =
        (static_cast<usize>(vertex) * BasisElements + element) * BasisComponents + component;
    return wideTangents_ ? math::UnpackSnorm16(static_cast<int16>(
                               LoadLittleEndian<uint16>(stream + at * sizeof(uint16))))
                         : math::UnpackSnorm8(static_cast<int8>(stream[at]));
}

Vec3 StaticMeshLodVertices::Tangent(uint32 vertex) const noexcept {
    return Vec3(BasisComponent(vertex, 0, 0), BasisComponent(vertex, 0, 1),
                BasisComponent(vertex, 0, 2));
}

Vec3 StaticMeshLodVertices::Normal(uint32 vertex) const noexcept {
    return Vec3(BasisComponent(vertex, 1, 0), BasisComponent(vertex, 1, 1),
                BasisComponent(vertex, 1, 2));
}

float StaticMeshLodVertices::BinormalSign(uint32 vertex) const noexcept {
    return BasisComponent(vertex, 1, 3) < 0.0f ? -1.0f : 1.0f;
}

Vec2 StaticMeshLodVertices::TexCoord(uint32 channel, uint32 vertex) const noexcept {
    const MeshRenderStream& stream = lod_->texCoords[channel / ChannelsPerTexCoordStream];
    const usize stride = graphics::VertexFormatSize(FormatOf(stream));
    const usize width = halfTexCoords_ ? sizeof(uint16) : sizeof(float);
    const uint8* at = data_ + stream.offset + vertex * stride +
                      (channel % ChannelsPerTexCoordStream) * TexCoordComponents * width;
    if (halfTexCoords_) {
        return Vec2(Float16::FromBits(LoadLittleEndian<uint16>(at)).ToFloat(),
                    Float16::FromBits(LoadLittleEndian<uint16>(at + width)).ToFloat());
    }
    return Vec2(platform::BitCast<float>(LoadLittleEndian<uint32>(at)),
                platform::BitCast<float>(LoadLittleEndian<uint32>(at + width)));
}

Color StaticMeshLodVertices::VertexColor(uint32 vertex) const noexcept {
    if (!HasColors()) {
        return Color(255, 255, 255, 255);
    }

    const uint8* at = data_ + lod_->colors.offset + static_cast<usize>(vertex) * ColorBytes;
    return blueFirst_ ? Color(at[2], at[1], at[0], at[3]) : Color(at[0], at[1], at[2], at[3]);
}

} // namespace rocks
