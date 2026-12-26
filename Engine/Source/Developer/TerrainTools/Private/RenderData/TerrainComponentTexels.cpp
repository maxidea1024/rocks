// component 렌더 텍스처 영역 크기(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 1·2·8).
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/TerrainHeightBlocks.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>

namespace rocks {

namespace {

// 2의 거듭제곱 값의 log2다.
int32 ComponentTexelsLog2(int32 powerOfTwo) noexcept {
    int32 result = 0;
    while ((1 << result) < powerOfTwo) {
        ++result;
    }

    return result;
}

usize ComponentTexelsSquareBytes(int32 side) noexcept {
    const usize count = static_cast<usize>(side);
    return count * count * TerrainComponentTexels::BytesPerTexel;
}

} // namespace

Result<TerrainComponentTexels> TerrainComponentTexels::Create(int32 subsectionSizeQuads,
                                                              int32 numSubsections) noexcept {
    if (!TerrainSizing::IsValidSubsectionSizeQuads(subsectionSizeQuads) ||
        !TerrainSizing::IsValidNumSubsections(numSubsections)) {
        return Result<TerrainComponentTexels>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainComponentTexels texels;
    texels.subsectionSizeQuads_ = subsectionSizeQuads;
    texels.numSubsections_ = numSubsections;
    texels.mipCount_ = ComponentTexelsLog2(subsectionSizeQuads + 1) + 1;
    return Result<TerrainComponentTexels>::Success(texels);
}

usize TerrainComponentTexels::VertexCount() const noexcept {
    const usize side = static_cast<usize>(VerticesPerSide());
    return side * side;
}

int32 TerrainComponentTexels::TexelVertex(int32 texel) const noexcept {
    ROCKS_ASSERT(texel >= 0 && texel < ComponentTexels());
    const int32 subsectionTexels = SubsectionTexels();
    return (texel / subsectionTexels) * subsectionSizeQuads_ + texel % subsectionTexels;
}

int32 TerrainComponentTexels::VertexTexel(int32 vertex) const noexcept {
    ROCKS_ASSERT(vertex >= 0 && vertex < VerticesPerSide());
    const int32 subsection = math::Min(vertex / subsectionSizeQuads_, numSubsections_ - 1);
    return subsection * SubsectionTexels() + (vertex - subsection * subsectionSizeQuads_);
}

usize TerrainComponentTexels::HeightBlockCount() const noexcept {
    return render::TerrainHeightBlockCount(
        static_cast<uint32>(numSubsections_ * subsectionSizeQuads_));
}

int32 TerrainComponentTexels::MipTexels(int32 mip) const noexcept {
    ROCKS_ASSERT(mip >= 0 && mip < mipCount_);
    return ComponentTexels() >> mip;
}

int32 TerrainComponentTexels::MipSubsectionTexels(int32 mip) const noexcept {
    ROCKS_ASSERT(mip >= 0 && mip < mipCount_);
    return SubsectionTexels() >> mip;
}

usize TerrainComponentTexels::MipByteSize(int32 mip) const noexcept {
    return ComponentTexelsSquareBytes(MipTexels(mip));
}

usize TerrainComponentTexels::MipByteOffset(int32 mip) const noexcept {
    ROCKS_ASSERT(mip >= 0 && mip < mipCount_);
    usize offset = 0;
    for (int32 level = 0; level < mip; ++level) {
        offset += MipByteSize(level);
    }

    return offset;
}

usize TerrainComponentTexels::MipChainByteSize() const noexcept {
    usize size = 0;
    for (int32 level = 0; level < mipCount_; ++level) {
        size += MipByteSize(level);
    }

    return size;
}

usize TerrainComponentTexels::MipToMipMaxDeltaCount() const noexcept {
    const int32 relevant = RelevantMipCount();
    if (relevant < 1) {
        return 0;
    }

    return static_cast<usize>(relevant) * static_cast<usize>(relevant - 1) / 2;
}

usize TerrainComponentTexels::MipToMipMaxDeltaIndex(int32 sourceMip,
                                                    int32 targetMip) const noexcept {
    const int32 relevant = RelevantMipCount();
    ROCKS_ASSERT(sourceMip >= 0 && sourceMip < targetMip && targetMip < relevant);
    // UE ComputeMaxDeltasOffsetForMip: Σ_{x<s}(R − 1 − x), 그 안에서 k − s − 1.
    usize offset = 0;
    for (int32 mip = 0; mip < sourceMip; ++mip) {
        offset += static_cast<usize>(relevant - 1 - mip);
    }

    return offset + static_cast<usize>(targetMip - sourceMip - 1);
}

} // namespace rocks
