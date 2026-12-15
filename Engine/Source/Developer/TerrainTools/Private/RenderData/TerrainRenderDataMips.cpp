// heightmap texel 배치·mip 생성(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 1–3 — UE
// VertexXYToTexelXY, GenerateMipsPS: LandscapeEditLayersHeightmaps.usf:244–311,
// LandscapeEditLayersWeightmaps.usf:426–488).
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>

namespace rocks {

namespace {

constexpr usize MipBytesPerTexel = TerrainComponentTexels::BytesPerTexel;
constexpr int32 MipSampleCount = 4;
constexpr float MipByteMax = 255.0f;
constexpr float MipUnormHalf = 0.5f;
constexpr uint32 MipByteBits = 8;
constexpr uint32 MipLowByteMask = 0xFFu;
// UE ChannelOffsets: R·G·B·A의 FColor(B·G·R·A) 안 byte 자리다.
constexpr usize MipWeightChannelBytes[MipSampleCount] = {2, 1, 0, 3};

// 2×2 표본 순서는 UE와 같다: (+0, +0)·(+1, +0)·(+0, +1)·(+1, +1).
constexpr int32 MipSampleOffsets[MipSampleCount][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};

// mip texel 하나가 쓸 표본(UE SampleWeights — 0이면 쓰지 않는다).
struct MipSampleMask {
    bool use[MipSampleCount] = {};
    int32 count = 0;
};

// subsection 안 좌표의 경계 규칙(UE usf: bIsMinBorder·bIsMaxBorder·bIsLastMip).
MipSampleMask ComputeMipSampleMask(int32 x, int32 y, int32 subsectionTexels) noexcept {
    const bool lastMip = subsectionTexels == 1;
    const int32 relativeX = x % subsectionTexels;
    const int32 relativeY = y % subsectionTexels;
    const bool minX = relativeX == 0;
    const bool minY = relativeY == 0;
    const bool maxX = relativeX == subsectionTexels - 1;
    const bool maxY = relativeY == subsectionTexels - 1;
    MipSampleMask mask;
    mask.use[0] = !((maxX || maxY) && !lastMip);
    mask.use[1] = !((minX || maxY) && !lastMip);
    mask.use[2] = !((maxX || minY) && !lastMip);
    mask.use[3] = !((minX || minY) && !lastMip);
    for (const bool used : mask.use) {
        mask.count += used ? 1 : 0;
    }

    return mask;
}

// UE 식: Σ(b / 255)를 표본 순서로 더해 표본 수로 나누고 unorm 8 bit로 쓴다.
uint8 AverageUnormBytes(const uint8 (&bytes)[MipSampleCount], const MipSampleMask& mask) noexcept {
    float sum = 0.0f;
    for (int32 sample = 0; sample < MipSampleCount; ++sample) {
        if (mask.use[sample]) {
            sum += static_cast<float>(bytes[sample]) / MipByteMax;
        }
    }

    const float average = sum / static_cast<float>(mask.count);
    const float clamped = math::Clamp(average, 0.0f, 1.0f);
    return static_cast<uint8>(math::Floor(clamped * MipByteMax + MipUnormHalf));
}

// 16 bit 높이를 정수로 평균해 짝수 쪽으로 반올림한다(11.2절 정수 읽기).
uint16 AverageHeights(const uint16 (&heights)[MipSampleCount], const MipSampleMask& mask) noexcept {
    uint32 sum = 0;
    for (int32 sample = 0; sample < MipSampleCount; ++sample) {
        if (mask.use[sample]) {
            sum += heights[sample];
        }
    }

    const uint32 count = static_cast<uint32>(mask.count);
    uint32 quotient = sum / count;
    const uint32 twiceRemainder = (sum % count) * 2;
    if (twiceRemainder > count || (twiceRemainder == count && (quotient & 1u) != 0)) {
        ++quotient;
    }

    return static_cast<uint16>(quotient);
}

usize MipTexelByte(int32 x, int32 y, int32 side) noexcept {
    return (static_cast<usize>(y) * static_cast<usize>(side) + static_cast<usize>(x)) *
           MipBytesPerTexel;
}

// mip 하나를 바로 위 mip에서 만든다.
void GenerateMipLevel(const TerrainComponentTexels& texels, TerrainMipKind kind, int32 mip,
                      Span<uint8> mipChain) noexcept {
    const int32 sourceSide = texels.MipTexels(mip - 1);
    const int32 targetSide = texels.MipTexels(mip);
    const int32 subsectionTexels = texels.MipSubsectionTexels(mip);
    const uint8* source = mipChain.Data() + texels.MipByteOffset(mip - 1);
    uint8* target = mipChain.Data() + texels.MipByteOffset(mip);
    for (int32 y = 0; y < targetSide; ++y) {
        for (int32 x = 0; x < targetSide; ++x) {
            const MipSampleMask mask = ComputeMipSampleMask(x, y, subsectionTexels);
            const uint8* samples[MipSampleCount] = {};
            for (int32 sample = 0; sample < MipSampleCount; ++sample) {
                samples[sample] =
                    source + MipTexelByte(2 * x + MipSampleOffsets[sample][0],
                                          2 * y + MipSampleOffsets[sample][1], sourceSide);
            }

            uint8* out = target + MipTexelByte(x, y, targetSide);
            for (usize channel = 0; channel < MipBytesPerTexel; ++channel) {
                const bool heightByte = kind == TerrainMipKind::Heightmap &&
                                        (channel == TerrainRenderData::HeightLowByte ||
                                         channel == TerrainRenderData::HeightHighByte);
                if (heightByte) {
                    continue;
                }

                uint8 bytes[MipSampleCount] = {};
                for (int32 sample = 0; sample < MipSampleCount; ++sample) {
                    bytes[sample] = samples[sample][channel];
                }

                out[channel] = AverageUnormBytes(bytes, mask);
            }

            if (kind == TerrainMipKind::Heightmap) {
                uint16 heights[MipSampleCount] = {};
                for (int32 sample = 0; sample < MipSampleCount; ++sample) {
                    heights[sample] = static_cast<uint16>(
                        (static_cast<uint32>(samples[sample][TerrainRenderData::HeightHighByte])
                         << MipByteBits) |
                        samples[sample][TerrainRenderData::HeightLowByte]);
                }

                const uint16 height = AverageHeights(heights, mask);
                out[TerrainRenderData::HeightHighByte] = static_cast<uint8>(height >> MipByteBits);
                out[TerrainRenderData::HeightLowByte] = static_cast<uint8>(height & MipLowByteMask);
            }
        }
    }
}

bool IsValidMipKind(TerrainMipKind kind) noexcept {
    return static_cast<uint8>(kind) <= static_cast<uint8>(TerrainMipKind::Weightmap);
}

} // namespace

usize TerrainRenderData::WeightChannelByte(int32 channel) noexcept {
    ROCKS_ASSERT(channel >= 0 && channel < MipSampleCount);
    return MipWeightChannelBytes[channel];
}

Result<void> TerrainRenderData::BuildHeightmapMips(const TerrainComponentTexels& texels,
                                                   Span<const uint16> heights,
                                                   Span<const uint8> normalX,
                                                   Span<const uint8> normalY,
                                                   Span<uint8> mipChain) noexcept {
    if (texels.MipCount() < 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize vertexCount = texels.VertexCount();
    if (heights.Size() != vertexCount || normalX.Size() != vertexCount ||
        normalY.Size() != vertexCount || mipChain.Size() != texels.MipChainByteSize()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 규칙 1: texel k · S + i ← 정점 k · subsectionSizeQuads + i.
    const int32 side = texels.ComponentTexels();
    const int32 subsectionTexels = texels.SubsectionTexels();
    const int32 subsectionQuads = texels.SubsectionSizeQuads();
    const usize verticesPerSide = static_cast<usize>(texels.VerticesPerSide());
    for (int32 y = 0; y < side; ++y) {
        const usize vertexY =
            static_cast<usize>((y / subsectionTexels) * subsectionQuads + y % subsectionTexels);
        for (int32 x = 0; x < side; ++x) {
            const usize vertexX =
                static_cast<usize>((x / subsectionTexels) * subsectionQuads + x % subsectionTexels);
            const usize vertex = vertexY * verticesPerSide + vertexX;
            uint8* out = mipChain.Data() + MipTexelByte(x, y, side);
            out[NormalXByte] = normalX[vertex];
            out[HeightLowByte] = static_cast<uint8>(heights[vertex] & MipLowByteMask);
            out[HeightHighByte] = static_cast<uint8>(heights[vertex] >> MipByteBits);
            out[NormalYByte] = normalY[vertex];
        }
    }

    return GenerateMips(texels, TerrainMipKind::Heightmap, mipChain);
}

Result<void> TerrainRenderData::GenerateMips(const TerrainComponentTexels& texels,
                                             TerrainMipKind kind, Span<uint8> mipChain) noexcept {
    if (texels.MipCount() < 1 || !IsValidMipKind(kind) ||
        mipChain.Size() != texels.MipChainByteSize()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (int32 mip = 1; mip < texels.MipCount(); ++mip) {
        GenerateMipLevel(texels, kind, mip, mipChain);
    }

    return Result<void>::Success();
}

} // namespace rocks
