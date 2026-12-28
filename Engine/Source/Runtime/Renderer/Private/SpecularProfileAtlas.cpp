#include <Renderer/SpecularProfileAtlas.h>

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/SpecularProfileLayout.h>

namespace rocks::render {

static_assert(SpecularProfileAtlasHeight(MinProfileAtlasResolution) ==
                      SpecularProfileTables * MinProfileAtlasResolution +
                          SpecularProfileFormatRows &&
                  SpecularProfileCurveValues ==
                      usize{RenderSpecularProfileSamples} * SpecularProfileCurveRows * 4,
              "Shared/SpecularProfileLayout.h changed: update SpecularProfileAtlas.h");

namespace {

constexpr float SpecularHalfMax = 65504.0f;

uint16 SpecularHalf(float value) noexcept {
    // NaN은 비교가 거짓이라 0이 된다.
    const float positive = value > 0.0f ? value : 0.0f;
    return Float16::FromFloat(math::Min(positive, SpecularHalfMax)).bits;
}

} // namespace

Result<void> BuildWhiteSpecularProfile(uint32 resolution, Span<uint16> out) noexcept {
    if (resolution == 0 || resolution != ResolveProfileAtlasResolution(resolution) ||
        out.Size() != SpecularProfileSliceValues(resolution)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint16 one = Float16::FromFloat(1.0f).bits;
    const usize tableTexels = usize{resolution} * SpecularProfileTables * resolution;
    for (usize texel = 0; texel < out.Size() / 4; ++texel) {
        const uint16 value = texel < tableTexels ? one : uint16{0};
        out[texel * 4] = value;
        out[texel * 4 + 1] = value;
        out[texel * 4 + 2] = value;
        out[texel * 4 + 3] = 0;
    }

    return Result<void>::Success();
}

Result<void> BuildSpecularProfileCurves(const RenderSpecularProfileRow& profile,
                                        Span<uint16> out) noexcept {
    if (out.Size() != SpecularProfileCurveValues ||
        profile.curves.Size() != RenderSpecularProfileSamples) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr usize LightRow = usize{RenderSpecularProfileSamples} * 4;
    for (usize index = 0; index < profile.curves.Size(); ++index) {
        const RenderSpecularProfileSample& sample = profile.curves[index];
        for (usize channel = 0; channel < 3; ++channel) {
            out[index * 4 + channel] = SpecularHalf(sample.view[channel]);
            out[LightRow + index * 4 + channel] = SpecularHalf(sample.light[channel]);
        }

        out[index * 4 + 3] = 0;
        out[LightRow + index * 4 + 3] = 0;
    }

    return Result<void>::Success();
}

float SpecularProfileMip(const RenderProfileTexture& texture, uint32 resolution) noexcept {
    const uint32 largest = math::Max(texture.width, texture.height);
    if (texture.mips <= 1 || largest <= resolution || resolution == 0) {
        return 0.0f;
    }

    const float mip =
        platform::PlatformMath::Log2(static_cast<float>(largest) / static_cast<float>(resolution));
    return math::Clamp(mip, 0.0f, static_cast<float>(texture.mips - 1));
}

} // namespace rocks::render
