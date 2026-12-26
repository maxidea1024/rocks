// cachedLocalBox·mipToMipMaxDeltas(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 7·8 — UE
// UpdateCachedBounds·ComputeMipToMipMaxDeltas, LandscapeEdit.cpp:172–464).
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/TerrainHeightBlocks.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>

namespace rocks {

namespace {

constexpr uint32 BoundsByteBits = 8;
constexpr double BoundsQuadSamples = 4.0;
// 묶음 하나는 2 × 2 texel이다.
constexpr int32 BoundsQuadFootprint = 2;
// mip 수 상한이다(subsectionSizeQuads 255 → S 256 → M 9 — TerrainSizing 최대).
constexpr int32 BoundsMaxMipCount = 9;
// 높이 범위가 0이면 Z를 이만큼 넓힌다(UE NewLocalBox.ExpandBy(FVector(0, 0, 1))).
constexpr double FlatBoundsExpand = 1.0;

// 2×2 texel 묶음의 로컬 높이 최소·최대·평균이다(UE FQuadHeightInfo).
struct BoundsQuadInfo {
    double min = 0.0;
    double max = 0.0;
    double average = 0.0;
};

// texel 하나의 로컬 높이((h − 32768) / 128 — float로 정확하다)다.
double BoundsTexelHeight(const uint8* mip, int32 x, int32 y, int32 side) noexcept {
    const usize byte = (static_cast<usize>(y) * static_cast<usize>(side) + static_cast<usize>(x)) *
                       TerrainComponentTexels::BytesPerTexel;
    const uint16 height = static_cast<uint16>(
        (static_cast<uint32>(mip[byte + TerrainRenderData::HeightHighByte]) << BoundsByteBits) |
        mip[byte + TerrainRenderData::HeightLowByte]);
    return static_cast<double>(TerrainHeightCodec::ToLocalHeight(height));
}

// mip의 묶음 (quadX, quadY) = texel (2·quadX + {0, 1}, 2·quadY + {0, 1})다. UE는 정점 좌표로 읽지만
// subsection 경계 texel 둘이 같은 값이라 같다(LandscapeEdit.cpp:411–421).
BoundsQuadInfo ReadBoundsQuad(const uint8* mip, int32 side, int32 quadX, int32 quadY) noexcept {
    const int32 x = BoundsQuadFootprint * quadX;
    const int32 y = BoundsQuadFootprint * quadY;
    const double values[4] = {
        BoundsTexelHeight(mip, x, y, side), BoundsTexelHeight(mip, x + 1, y, side),
        BoundsTexelHeight(mip, x, y + 1, side), BoundsTexelHeight(mip, x + 1, y + 1, side)};
    BoundsQuadInfo info;
    info.min = math::Min(values[0], math::Min(values[1], math::Min(values[2], values[3])));
    info.max = math::Max(values[0], math::Max(values[1], math::Max(values[2], values[3])));
    info.average = (values[0] + values[1] + values[2] + values[3]) / BoundsQuadSamples;
    return info;
}

// UE ComputeMaxDelta: max(|소스 최소 − 대상 평균|, |소스 최대 − 대상 평균|).
double QuadMaxDelta(const BoundsQuadInfo& source, const BoundsQuadInfo& target) noexcept {
    return math::Max(math::Abs(source.min - target.average),
                     math::Abs(source.max - target.average));
}

} // namespace

Result<Box<double>>
TerrainRenderData::ComputeHeightBounds(const TerrainComponentTexels& texels,
                                       Span<const uint8> heightmapMipChain,
                                       Span<double> mipToMipMaxDeltas) noexcept {
    if (texels.MipCount() < 1 || heightmapMipChain.Size() != texels.MipChainByteSize() ||
        mipToMipMaxDeltas.Size() != texels.MipToMipMaxDeltaCount()) {
        return Result<Box<double>>::Failure(ErrorCode::InvalidArgument);
    }

    // 규칙 7: mip 0 모든 texel(= 모든 정점)의 최소·최대.
    const int32 side = texels.ComponentTexels();
    const uint8* mip0 = heightmapMipChain.Data();
    double minHeight = BoundsTexelHeight(mip0, 0, 0, side);
    double maxHeight = minHeight;
    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x) {
            const double height = BoundsTexelHeight(mip0, x, y, side);
            minHeight = math::Min(minHeight, height);
            maxHeight = math::Max(maxHeight, height);
        }
    }

    if (minHeight == maxHeight) {
        minHeight -= FlatBoundsExpand;
        maxHeight += FlatBoundsExpand;
    }

    // 규칙 8: 소스 mip s의 묶음 q마다, k = s + 1은 q 자신, k ≥ s + 2는 mip k의 묶음 q >> (k − s).
    for (double& delta : mipToMipMaxDeltas) {
        delta = 0.0;
    }

    // mip마다 시작 자리·한 변 texel 수를 한 번만 구한다.
    const int32 relevant = texels.RelevantMipCount();
    ROCKS_ASSERT(texels.MipCount() <= BoundsMaxMipCount);
    const uint8* mipData[BoundsMaxMipCount] = {};
    int32 mipSides[BoundsMaxMipCount] = {};
    for (int32 mip = 0; mip < relevant; ++mip) {
        mipData[mip] = heightmapMipChain.Data() + texels.MipByteOffset(mip);
        mipSides[mip] = texels.MipTexels(mip);
    }

    for (int32 sourceMip = 0; sourceMip + 1 < relevant; ++sourceMip) {
        const int32 sourceSide = mipSides[sourceMip];
        const int32 sourceQuads = sourceSide / BoundsQuadFootprint;
        // 대상 sourceMip + 1의 자리이고, 대상 k는 그 뒤 k − sourceMip − 1번째다.
        const usize firstIndex = texels.MipToMipMaxDeltaIndex(sourceMip, sourceMip + 1);
        for (int32 quadY = 0; quadY < sourceQuads; ++quadY) {
            for (int32 quadX = 0; quadX < sourceQuads; ++quadX) {
                const BoundsQuadInfo sourceQuad =
                    ReadBoundsQuad(mipData[sourceMip], sourceSide, quadX, quadY);
                double& next = mipToMipMaxDeltas[firstIndex];
                next = math::Max(next, QuadMaxDelta(sourceQuad, sourceQuad));
                for (int32 targetMip = sourceMip + 2; targetMip < relevant; ++targetMip) {
                    const int32 shift = targetMip - sourceMip;
                    const BoundsQuadInfo targetQuad = ReadBoundsQuad(
                        mipData[targetMip], mipSides[targetMip], quadX >> shift, quadY >> shift);
                    double& delta = mipToMipMaxDeltas[firstIndex + static_cast<usize>(shift - 1)];
                    delta = math::Max(delta, QuadMaxDelta(sourceQuad, targetQuad));
                }
            }
        }
    }

    const double quads = static_cast<double>(texels.VerticesPerSide() - 1);
    return Result<Box<double>>::Success(Box<double>(Vector3<double>(0.0, 0.0, minHeight),
                                                    Vector3<double>(quads, quads, maxHeight)));
}

Result<void> TerrainRenderData::ComputeHeightBlocks(const TerrainComponentTexels& texels,
                                                    Span<const uint8> heightmapMipChain,
                                                    Span<Vec2> heightBlocks) noexcept {
    if (texels.MipCount() < 1 || heightmapMipChain.Size() != texels.MipChainByteSize() ||
        heightBlocks.Size() != texels.HeightBlockCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr int32 blockQuads = static_cast<int32>(render::TerrainHeightBlockQuads);
    const int32 texelSide = texels.ComponentTexels();
    const int32 quads = texels.VerticesPerSide() - 1;
    const uint8* mip0 = heightmapMipChain.Data();
    usize block = 0;
    for (int32 firstY = 0; firstY < quads; firstY += blockQuads) {
        const int32 lastY = math::Min(firstY + blockQuads, quads);
        for (int32 firstX = 0; firstX < quads; firstX += blockQuads) {
            const int32 lastX = math::Min(firstX + blockQuads, quads);
            double low = BoundsTexelHeight(mip0, texels.VertexTexel(firstX),
                                           texels.VertexTexel(firstY), texelSide);
            double high = low;
            for (int32 y = firstY; y <= lastY; ++y) {
                const int32 texelY = texels.VertexTexel(y);
                for (int32 x = firstX; x <= lastX; ++x) {
                    const double height =
                        BoundsTexelHeight(mip0, texels.VertexTexel(x), texelY, texelSide);
                    low = math::Min(low, height);
                    high = math::Max(high, height);
                }
            }

            // local 높이는 float로 정확하다((h − 32768) / 128).
            heightBlocks[block++] = Vec2(static_cast<float>(low), static_cast<float>(high));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
