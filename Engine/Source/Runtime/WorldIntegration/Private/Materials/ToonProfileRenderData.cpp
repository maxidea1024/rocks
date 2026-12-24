#include <WorldIntegration/Materials/ToonProfileRenderData.h>

#include "ResolvedAssetId.h"

#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <MaterialSchema/ToonProfileDefaults.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks {

namespace {

bool HasToonRamp(const ColorCurveSource& source) noexcept {
    return source.HasAsset() || !source.r.Keys().IsEmpty() || !source.g.Keys().IsEmpty() ||
           !source.b.Keys().IsEmpty();
}

bool HasToonRamp(const FloatCurveSource& source) noexcept {
    return source.HasAsset() || !source.curve.Keys().IsEmpty();
}

// 색 ramp의 position 값이다.
Result<void> SampleToonRamp(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const ColorCurveSource& source,
                            Span<const material::ToonRampKey> defaults, float position,
                            float (&out)[3]) noexcept {
    if (!HasToonRamp(source)) {
        out[0] = out[1] = out[2] = material::EvaluateToonRampKeys(defaults, position);
        return Result<void>::Success();
    }

    auto value = source.TryEvaluate(registry, access, position);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    out[0] = value.Value().r;
    out[1] = value.Value().g;
    out[2] = value.Value().b;
    return Result<void>::Success();
}

Result<void> SampleToonRamp(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const FloatCurveSource& source, float position, float& out) noexcept {
    if (!HasToonRamp(source)) {
        out = material::EvaluateToonRampKeys(material::ToonDefaultLinearRamp(), position);
        return Result<void>::Success();
    }

    auto value = source.TryEvaluate(registry, access, position);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    out = value.Value();
    return Result<void>::Success();
}

} // namespace

Result<void> BuildToonProfileRenderData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        const ToonProfile& profile,
                                        ToonProfileRenderData& out) noexcept {
    constexpr float Last = static_cast<float>(render::RenderToonRampSamples - 1);
    for (uint32 index = 0; index < render::RenderToonRampSamples; ++index) {
        const float position = static_cast<float>(index) / Last;
        render::RenderToonRampSample& sample = out.ramp[index];
        auto sampled = SampleToonRamp(registry, access, profile.diffuseRamp,
                                      material::ToonDefaultDiffuseRamp(), position, sample.diffuse);
        if (sampled) {
            sampled =
                SampleToonRamp(registry, access, profile.specularRamp,
                               material::ToonDefaultSpecularRamp(), position, sample.specular);
        }

        if (sampled) {
            sampled = SampleToonRamp(registry, access, profile.hatchingDistributionRamp, position,
                                     sample.hatching);
        }

        if (sampled) {
            sampled = SampleToonRamp(registry, access, profile.specularIndirectRamp, position,
                                     sample.specularIndirect);
        }

        if (!sampled) {
            return sampled;
        }
    }

    const ObjectHandle textures[ToonProfileRenderData::PatternCount] = {
        profile.diffuseRampOffsetTexture.Handle(), profile.specularRampOffsetTexture.Handle(),
        profile.hatchingTexture.Handle()};
    for (uint32 pattern = 0; pattern < ToonProfileRenderData::PatternCount; ++pattern) {
        auto asset = detail::ResolvedAssetId<Texture>(registry, access, textures[pattern]);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        out.patternAssets[pattern] = asset.Value();
        out.patterns[pattern] = render::RenderToonProfileTexture{};
    }

    render::RenderToonProfileSettings& settings = out.settings;
    settings.diffuseOffsetStrength = profile.diffuseRampOffsetStrength;
    settings.diffuseOffsetSize = profile.diffuseRampOffsetSize;
    settings.specularOffsetStrength = profile.specularRampOffsetStrength;
    settings.specularOffsetSize = profile.specularRampOffsetSize;
    settings.shadowExtinction = profile.shadowExtinction;
    settings.hatchingSize = profile.hatchingSize;
    settings.hatchingStrength = profile.hatchingStrength;
    settings.diffuseIndirectScale = profile.diffuseIndirectScale;
    settings.specularIndirectScale = profile.specularIndirectScale;
    settings.specularIndirectRepetition = profile.specularIndirectRampRepetition;
    settings.diffuseRampIncludesShadow = profile.diffuseRampIncludesShadow;
    return Result<void>::Success();
}

} // namespace rocks
