#include <Renderer/ToonProfileAtlas.h>

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/ToonProfileLayout.h>

namespace rocks::render {

static_assert(ToonProfileRowCount == ToonAtlasPatternRow,
              "Shared/ToonProfileLayout.h rows changed: update ToonProfileRowCount");

namespace {

constexpr uint32 MinToonProfileResolution = 64;
constexpr float ToonHalfMax = 65504.0f;
// 에셋의 소멸 계수는 1/m이고 셰이더의 두께는 cm다.
constexpr float ToonPerMeterToPerCentimeter = 0.01f;

uint16 ToonHalf(float value) noexcept {
    // NaN은 비교가 거짓이라 0이 된다.
    const float positive = value > 0.0f ? value : 0.0f;
    return Float16::FromFloat(math::Min(positive, ToonHalfMax)).bits;
}

} // namespace

uint32 ResolveToonProfileResolution(uint32 requested) noexcept {
    uint32 resolution = MinToonProfileResolution;
    while (resolution < requested && resolution < MaxToonProfileResolution) {
        resolution *= 2;
    }

    return resolution;
}

Result<void> BuildToonProfileRows(const RenderToonProfileRow& profile,
                                  const ToonPatternAvailability& patterns, uint32 resolution,
                                  Span<uint16> out) noexcept {
    if (resolution == 0 || resolution != ResolveToonProfileResolution(resolution) ||
        out.Size() != ToonProfileRowValues(resolution) ||
        profile.ramp.Size() != RenderToonRampSamples) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto write = [&out, resolution](uint32 row, uint32 column, float x, float y, float z,
                                          float w) noexcept {
        const usize first = (usize{row} * resolution + column) * 4;
        out[first] = ToonHalf(x);
        out[first + 1] = ToonHalf(y);
        out[first + 2] = ToonHalf(z);
        out[first + 3] = ToonHalf(w);
    };
    // texel 가운데 (i + 0.5) / N은 표본 (2i + 1) × 512 / (2N)번과 정확히 같은 자리다.
    const uint32 half = (RenderToonRampSamples - 1) / (2 * resolution);
    for (uint32 column = 0; column < resolution; ++column) {
        const RenderToonRampSample& sample = profile.ramp[(2 * column + 1) * half];
        write(ToonAtlasDiffuseRampRow, column, sample.diffuse[0], sample.diffuse[1],
              sample.diffuse[2], 0.0f);
        write(ToonAtlasSpecularRampRow, column, sample.specular[0], sample.specular[1],
              sample.specular[2], 0.0f);
        write(ToonAtlasHatchingRampRow, column, sample.hatching, 0.0f, 0.0f, 0.0f);
        write(ToonAtlasSpecularIndirectRampRow, column, sample.specularIndirect, 0.0f, 0.0f, 0.0f);
        write(ToonAtlasParameterRow, column, 0.0f, 0.0f, 0.0f, 0.0f);
    }

    const RenderToonProfileSettings& settings = profile.settings;
    write(ToonAtlasParameterRow, ToonParameterOffsetColumn,
          patterns.diffuseOffset ? settings.diffuseOffsetStrength : 0.0f,
          settings.diffuseOffsetSize,
          patterns.specularOffset ? settings.specularOffsetStrength : 0.0f,
          settings.specularOffsetSize);
    write(ToonAtlasParameterRow, ToonParameterShadowColumn,
          settings.diffuseRampIncludesShadow ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
    write(ToonAtlasParameterRow, ToonParameterHatchingColumn,
          settings.shadowExtinction * ToonPerMeterToPerCentimeter, settings.hatchingSize,
          patterns.hatching ? settings.hatchingStrength : 0.0f, 0.0f);
    write(ToonAtlasParameterRow, ToonParameterIndirectColumn, settings.diffuseIndirectScale,
          settings.specularIndirectScale, settings.specularIndirectRepetition, 0.0f);
    return Result<void>::Success();
}

float ToonPatternMip(const RenderToonProfileTexture& pattern, uint32 resolution) noexcept {
    const uint32 largest = math::Max(pattern.width, pattern.height);
    if (pattern.mips <= 1 || largest <= resolution) {
        return 0.0f;
    }

    const float tile = static_cast<float>(resolution - 2 * ToonPatternBorder);
    const float mip = platform::PlatformMath::Log2(static_cast<float>(largest) / tile);
    return math::Clamp(mip, 0.0f, static_cast<float>(pattern.mips - 1));
}

} // namespace rocks::render
