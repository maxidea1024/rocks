#include "TextureBuildSteps.h"
#include "TextureUeMath.h"

#include <math.h>

// 텍스처 빌드의 합성(CompositeTexture — 법선 → roughness)이다(Docs/Design/AssetSystem 12.18 TP4 —
// UE 5.8 TextureCompressorModule.cpp BuildTexture 3930–3962·GenerateTopMip 1245–1303·Toksvig
// 3240–3400· ApplyCompositeTextureToMips 4725–4787을 같은 식·연산 순서로 옮겼다).
namespace rocks::texture_build_detail {

namespace build_composite {

namespace {

// 합성 법선 사슬 설정이다(UE BuildTexture DefaultSettings — MipSharpening −3.5,
// SharpenMipKernelSize 6, 나머지는 FTextureBuildSettings 기본값).
constexpr float NormalChainSharpen = -3.5f;
constexpr uint32 NormalChainKernelSize = 6;
// Toksvig 분산 문턱과 roughness 지수다(UE CompositeNormalLengthToRoughness).
constexpr float VarianceBias = 0.00004f;
constexpr float RoughnessExponent = 0.25f;

// 법선 색의 길이다(UE CompositeNormalToRoughness — FVector3f::Size = √((x² + y²) + z²), [0, 1]로
// 위만 자름).
float NormalLength(const float* color) noexcept {
    const float x = color[Red] * 2.0f - 1.0f;
    const float y = color[Green] * 2.0f - 1.0f;
    const float z = color[Blue] * 2.0f - 1.0f;
    return UeMinFloat(sqrtf(x * x + y * y + z * z), 1.0f);
}

// UE CompositeNormalLengthToRoughness(TCM 3255–3283 — Toksvig).
float LengthToRoughness(float length, float roughness, float power) noexcept {
    float variance = (1.0f - length) / length;
    variance = variance - VarianceBias;
    if (variance <= 0.0f) {
        return roughness;
    }

    variance *= power;
    const float a = roughness * roughness;
    float a2 = a * a;
    const float b = 2.0f * variance * (a2 - 1.0f);
    a2 = (b - a2) / (b - 1.0f);
    return UePow(a2, RoughnessExponent);
}

// UE LookupFloatBilinear·LookupFloatBilinearUV(TCM 1366–1396).
float LookupLengthUv(const float* plane, int64 width, int64 height, float u, float v) noexcept {
    float x = u * static_cast<float>(width) - 0.5f;
    float y = v * static_cast<float>(height) - 0.5f;
    x = UeClampFloat(x, 0.0f, static_cast<float>(width) - 1.0f);
    y = UeClampFloat(y, 0.0f, static_cast<float>(height) - 1.0f);
    const int64 x0 = static_cast<int64>(x);
    const int64 y0 = static_cast<int64>(y);
    const float fractionX = x - static_cast<float>(x0);
    const float fractionY = y - static_cast<float>(y0);
    const int64 x1 = x0 + 1 < width - 1 ? x0 + 1 : width - 1;
    const int64 y1 = y0 + 1 < height - 1 ? y0 + 1 : height - 1;
    const float top = UeLerpFloat(plane[x0 + y0 * width], plane[x1 + y0 * width], fractionX);
    const float bottom = UeLerpFloat(plane[x0 + y1 * width], plane[x1 + y1 * width], fractionX);
    return UeLerpFloat(top, bottom, fractionY);
}

usize PlaneCount(const Level& level) noexcept {
    return usize{level.layers} * level.depth;
}

// UE ApplyCompositeTexture(TCM 3298–3400): 같은 크기·slice면 texel마다, 아니면 slice 1끼리 법선
// 길이를 UV 중심 bilinear로 늘린다.
Result<void> ApplyOne(Allocator& allocator, Level& dest, const Level& normals, usize channel,
                      float power) noexcept {
    if (dest.width == normals.width && dest.height == normals.height &&
        PlaneCount(dest) == PlaneCount(normals)) {
        const usize count = dest.texels.Size() / Channels;
        for (usize index = 0; index < count; ++index) {
            float& target = dest.texels[index * Channels + channel];
            target = LengthToRoughness(NormalLength(normals.texels.Data() + index * Channels),
                                       target, power);
        }

        return Result<void>::Success();
    }

    if (PlaneCount(dest) != 1 || PlaneCount(normals) != 1) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Array<float> lengths(allocator);
    const usize normalCount = usize{normals.width} * normals.height;
    if (auto sized = lengths.TryResize(normalCount); !sized) {
        return sized;
    }

    for (usize index = 0; index < normalCount; ++index) {
        lengths[index] = NormalLength(normals.texels.Data() + index * Channels);
    }

    const float inverseWidth = 1.0f / static_cast<float>(dest.width);
    const float inverseHeight = 1.0f / static_cast<float>(dest.height);
    float* target = dest.texels.Data() + channel;
    for (uint32 y = 0; y < dest.height; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) * inverseHeight;
        for (uint32 x = 0; x < dest.width; ++x, target += Channels) {
            const float u = (static_cast<float>(x) + 0.5f) * inverseWidth;
            const float length =
                LookupLengthUv(lengths.Data(), normals.width, normals.height, u, v);
            *target = LengthToRoughness(length, *target, power);
        }
    }

    return Result<void>::Success();
}

} // namespace

build_mips::MipChainParams NormalChainParams(bool useNewMipFilter) noexcept {
    build_mips::MipChainParams params;
    params.filter.sharpen = NormalChainSharpen;
    params.filter.kernelSize = NormalChainKernelSize;
    params.filter.downsampleWithAverage = false;
    params.filter.sharpenWithoutColorShift = false;
    params.filter.borderColorBlack = false;
    params.useNewMipFilter = useNewMipFilter;
    params.addressX = TextureAddress::Wrap;
    params.addressY = TextureAddress::Wrap;
    return params;
}

Result<void> BuildNormalChain(Allocator& allocator, Level& source, bool useNewMipFilter,
                              Array<Level>& out, const TextureBuildExecution& execution) noexcept {
    const build_mips::MipChainParams params = NormalChainParams(useNewMipFilter);
    // top mip: 정규화를 먼저 하고(bRenormalizeTopMip) 홀수 Gauss 커널로 같은 크기
    // 필터(GenerateTopMip).
    if (auto normalized = build_mips::NormalizeNormals(source, execution); !normalized) {
        return normalized;
    }

    const build_kernel::MipKernel kernel =
        build_kernel::BuildMipKernel(NormalChainKernelSize | 1u, NormalChainSharpen);
    // MipChainLength는 mip 0 뒤 mip 수다(1×1까지).
    const uint32 below =
        build_mips::MipChainLength(params, source.width, source.height, source.layers);
    const uint32 length = below + 1;
    out = Array<Level>(allocator);
    if (auto reserved = out.TryReserve(length); !reserved) {
        return reserved;
    }

    Level top(allocator);
    if (auto filtered = build_mips::FilterTopMip(allocator, params, kernel, source, top, execution);
        !filtered) {
        return filtered;
    }

    (void)out.TryPushBack(rocks::Move(top));
    return build_mips::GenerateMipChain(allocator, params, out[0], below, out, execution);
}

Result<void> ApplyComposite(Allocator& allocator, Array<Level>& dest, const Array<Level>& normals,
                            TextureCompositeMode mode, float power) noexcept {
    usize channel = 0;
    switch (mode) {
    case TextureCompositeMode::NormalRoughnessToRed:
        channel = Red;
        break;
    case TextureCompositeMode::NormalRoughnessToGreen:
        channel = Green;
        break;
    case TextureCompositeMode::NormalRoughnessToBlue:
        channel = Blue;
        break;
    case TextureCompositeMode::NormalRoughnessToAlpha:
        channel = Alpha;
        break;
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (dest.IsEmpty() || normals.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize last = normals.Size() - 1;
    for (usize level = 0; level < dest.Size(); ++level) {
        Level& target = dest[level];
        // 법선이 두 축 모두 작으면 roughness가 필요 없다(같은 크기는 Gauss가 걸려 계산한다).
        if (target.width > normals[0].width && target.height > normals[0].height) {
            continue;
        }

        usize source = level < last ? level : last;
        while (source > 0 &&
               (normals[source].width < target.width || normals[source].height < target.height)) {
            --source;
        }

        while (source < last &&
               (normals[source].width > target.width || normals[source].height > target.height)) {
            ++source;
        }

        if (auto applied = ApplyOne(allocator, target, normals[source], channel, power); !applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

} // namespace build_composite

} // namespace rocks::texture_build_detail
