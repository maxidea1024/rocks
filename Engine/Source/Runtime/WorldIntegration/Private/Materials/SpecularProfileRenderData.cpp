#include <WorldIntegration/Materials/SpecularProfileRenderData.h>

#include "ProfileCurveKeys.h"
#include "ResolvedAssetId.h"

#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks {

namespace {

// 색 곡선의 position 값이다(값이 없는 곡선은 흰색).
Result<void> SampleSpecularCurve(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 const ColorCurveSource& source, float position,
                                 float (&out)[3]) noexcept {
    if (!detail::HasColorCurve(source)) {
        out[0] = out[1] = out[2] = 1.0f;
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

} // namespace

Result<void> BuildSpecularProfileRenderData(ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            const SpecularProfile& profile,
                                            SpecularProfileRenderData& out) noexcept {
    constexpr float Last = static_cast<float>(render::RenderSpecularProfileSamples - 1);
    for (uint32 index = 0; index < render::RenderSpecularProfileSamples; ++index) {
        const float position = static_cast<float>(index) / Last;
        render::RenderSpecularProfileSample& sample = out.curves[index];
        auto sampled =
            SampleSpecularCurve(registry, access, profile.viewColor, position, sample.view);
        if (sampled) {
            sampled =
                SampleSpecularCurve(registry, access, profile.lightColor, position, sample.light);
        }

        if (!sampled) {
            return sampled;
        }
    }

    auto asset = detail::ResolvedAssetId<Texture>(registry, access, profile.texture.Handle());
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    out.textureAsset = asset.Value();
    out.texture = render::RenderProfileTexture{};
    out.halfVector = profile.format == SpecularProfileFormat::HalfVector;
    return Result<void>::Success();
}

} // namespace rocks
