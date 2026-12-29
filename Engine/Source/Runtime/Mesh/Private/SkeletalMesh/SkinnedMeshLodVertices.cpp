// 스킨 메시 렌더 LOD의 정점 읽기다. 배치는 SkinnedRenderLod.h의 설명을 따른다(Docs/Design/Plume/
// 09-DataPorts/09.21.7-Pu8g4Foundation.ko.md).
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>

#include <AssetRuntime/Package.h>
#include <Base/Endian.h>
#include <Core/Math/VertexPacking.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>

#include "../Common/MeshLodReader.h"

namespace rocks {
namespace {

using graphics::VertexFormat;

constexpr uint32 SkinnedBasisElements = 2;
constexpr uint32 SkinnedBasisComponents = 4;
constexpr uint32 SkinnedColorBytes = 4;

// 검증한 stream의 형식이다.
VertexFormat SkinnedFormatOf(const MeshRenderStream& stream) noexcept {
    return graphics::VertexFormatFromNumber(stream.vertexFormat).Value();
}

// LOD 번호와 data 유무를 본다(검증 앞 — 없는 LOD·byte 없는 LOD).
Result<void> CheckSkinnedLod(const SkeletalMeshRenderData& renderData, uint32 lod) noexcept {
    if (lod >= renderData.lods.Size()) {
        return Result<void>::Failure(renderData.lods.IsEmpty() ? ErrorCode::Unsupported
                                                               : ErrorCode::NotFound);
    }

    if (renderData.lods[lod].data.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

// 검증 뒤: 정점·index가 0인 LOD는 CPU가 읽을 정점이 없다(UE bAllowCPUAccess 판정과 같은 자리).
Result<void> CheckSkinnedContent(const SkinnedRenderLod& lod) noexcept {
    if (lod.vertexCount == 0 || lod.indices.byteSize == 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

} // namespace

Result<SkinnedMeshLodVertices> SkinnedMeshLodVertices::Open(const SkeletalMesh& mesh,
                                                            const Package& package,
                                                            uint32 lod) noexcept {
    using OpenResult = Result<SkinnedMeshLodVertices>;
    const SkeletalMeshRenderData& renderData = mesh.renderData;
    if (auto checked = CheckSkinnedLod(renderData, lod); !checked) {
        return OpenResult::Failure(checked.Error());
    }

    auto bytes = package.BulkBytes(renderData.lods[lod].data);
    if (!bytes) {
        // LOD는 있는데 가리키는 byte가 패키지와 맞지 않는 것은 깨진 데이터다.
        const bool mismatched =
            bytes.Error() == ErrorCode::NotFound || bytes.Error() == ErrorCode::TypeMismatch;
        return OpenResult::Failure(mismatched ? ErrorCode::CorruptData : bytes.Error());
    }

    const usize boneCount = mesh.bones.bones.Size();
    if (auto checked = ValidateSkeletalMeshRenderData(renderData, boneCount, mesh.clothing);
        !checked) {
        return OpenResult::Failure(checked.Error());
    }

    const SkinnedRenderLod& opened = renderData.lods[lod];
    if (auto checked = ValidateSkinnedRenderLodBulk(opened, lod, mesh.clothing, bytes.Value());
        !checked) {
        return OpenResult::Failure(checked.Error());
    }

    if (auto content = CheckSkinnedContent(opened); !content) {
        return OpenResult::Failure(content.Error());
    }

    return OpenResult::Success(SkinnedMeshLodVertices(opened, bytes.Value()));
}

Result<SkinnedMeshLodVertices>
SkinnedMeshLodVertices::Open(const SkeletalMeshRenderData& renderData, usize boneCount,
                             Span<const ClothingData* const> clothing, uint32 lod,
                             Span<const uint8> data) noexcept {
    using OpenResult = Result<SkinnedMeshLodVertices>;
    if (auto checked = CheckSkinnedLod(renderData, lod); !checked) {
        return OpenResult::Failure(checked.Error());
    }

    if (auto checked = ValidateSkeletalMeshRenderData(renderData, boneCount, clothing); !checked) {
        return OpenResult::Failure(checked.Error());
    }

    const SkinnedRenderLod& opened = renderData.lods[lod];
    if (auto checked = ValidateSkinnedRenderLodBulk(opened, lod, clothing, data); !checked) {
        return OpenResult::Failure(checked.Error());
    }

    if (auto content = CheckSkinnedContent(opened); !content) {
        return OpenResult::Failure(content.Error());
    }

    return OpenResult::Success(SkinnedMeshLodVertices(opened, data));
}

SkinnedMeshLodVertices::SkinnedMeshLodVertices(const SkinnedRenderLod& lod,
                                               Span<const uint8> data) noexcept
    : lod_(&lod), data_(data.Data()),
      wideTangents_(SkinnedFormatOf(lod.tangentBasis) == VertexFormat::Short4Snorm),
      wideBoneIndices_(SkinnedFormatOf(lod.boneIndices) == VertexFormat::UShort4),
      wideWeights_(SkinnedFormatOf(lod.boneWeights) == VertexFormat::UShort4Unorm) {
    if (HasColors()) {
        blueFirst_ = SkinnedFormatOf(lod.colors) == VertexFormat::Bgra8Unorm;
    }

    texCoordChannels_ = mesh_render_lod::TexCoordChannelCount(lod);
}

usize SkinnedMeshLodVertices::IndexCount() const noexcept {
    return mesh_render_lod::LodReader(*lod_, Span<const uint8>(data_, lod_->data.rawBytes))
        .IndexCount();
}

Vec3 SkinnedMeshLodVertices::Position(uint32 vertex) const noexcept {
    return mesh_render_lod::LodReader(*lod_, Span<const uint8>(data_, lod_->data.rawBytes))
        .Position(vertex);
}

uint32 SkinnedMeshLodVertices::Index(usize position) const noexcept {
    return mesh_render_lod::LodReader(*lod_, Span<const uint8>(data_, lod_->data.rawBytes))
        .Index(position);
}

float SkinnedMeshLodVertices::BasisComponent(uint32 vertex, uint32 element,
                                             uint32 component) const noexcept {
    const uint8* stream = data_ + lod_->tangentBasis.offset;
    const usize at =
        (static_cast<usize>(vertex) * SkinnedBasisElements + element) * SkinnedBasisComponents +
        component;
    return wideTangents_ ? math::UnpackSnorm16(static_cast<int16>(
                               LoadLittleEndian<uint16>(stream + at * sizeof(uint16))))
                         : math::UnpackSnorm8(static_cast<int8>(stream[at]));
}

Vec3 SkinnedMeshLodVertices::Tangent(uint32 vertex) const noexcept {
    return Vec3(BasisComponent(vertex, 0, 0), BasisComponent(vertex, 0, 1),
                BasisComponent(vertex, 0, 2));
}

Vec3 SkinnedMeshLodVertices::Normal(uint32 vertex) const noexcept {
    return Vec3(BasisComponent(vertex, 1, 0), BasisComponent(vertex, 1, 1),
                BasisComponent(vertex, 1, 2));
}

float SkinnedMeshLodVertices::BinormalSign(uint32 vertex) const noexcept {
    return BasisComponent(vertex, 1, 3) < 0.0f ? -1.0f : 1.0f;
}

Vec2 SkinnedMeshLodVertices::TexCoord(uint32 channel, uint32 vertex) const noexcept {
    return mesh_render_lod::ReadTexCoord(*lod_, data_, channel, vertex);
}

Color SkinnedMeshLodVertices::VertexColor(uint32 vertex) const noexcept {
    if (!HasColors()) {
        return Color(255, 255, 255, 255);
    }

    const uint8* at = data_ + lod_->colors.offset + static_cast<usize>(vertex) * SkinnedColorBytes;
    return blueFirst_ ? Color(at[2], at[1], at[0], at[3]) : Color(at[0], at[1], at[2], at[3]);
}

SkinInfluence SkinnedMeshLodVertices::Influence(uint32 vertex, uint32 slot) const noexcept {
    // 영향 원소(4칸)가 정점마다 이어지므로 칸 번호는 정점 × 칸 수 + slot이다.
    const usize at = static_cast<usize>(vertex) * lod_->influencesPerVertex + slot;
    const uint8* indices = data_ + lod_->boneIndices.offset;
    const uint8* weights = data_ + lod_->boneWeights.offset;
    SkinInfluence out;
    out.boneMapIndex = wideBoneIndices_ ? LoadLittleEndian<uint16>(indices + at * sizeof(uint16))
                                        : uint16{indices[at]};
    out.weight = wideWeights_
                     ? math::UnpackUnorm16(LoadLittleEndian<uint16>(weights + at * sizeof(uint16)))
                     : math::UnpackUnorm8(weights[at]);
    return out;
}

} // namespace rocks
