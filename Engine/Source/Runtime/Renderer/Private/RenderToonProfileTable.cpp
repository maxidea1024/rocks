#include <MaterialSchema/ToonProfileDefaults.h>
#include <Renderer/RenderToonProfileTable.h>

namespace rocks::render {

namespace {

// 에셋이 없는 기본 profile의 표본이다. ramp는 색이 없는 밝기다.
RenderToonRampSample DefaultToonRampSample(uint32 index) noexcept {
    const float position =
        static_cast<float>(index) / static_cast<float>(RenderToonRampSamples - 1);
    const float diffuse =
        material::EvaluateToonRampKeys(material::ToonDefaultDiffuseRamp(), position);
    const float specular =
        material::EvaluateToonRampKeys(material::ToonDefaultSpecularRamp(), position);
    const float linear =
        material::EvaluateToonRampKeys(material::ToonDefaultLinearRamp(), position);
    return RenderToonRampSample{
        {diffuse, diffuse, diffuse}, linear, {specular, specular, specular}, linear};
}

} // namespace

Result<void> RenderToonProfileTraits::MakeDefault(RenderToonProfileRow& out) noexcept {
    if (auto sized = out.ramp.TryResize(RenderToonRampSamples); !sized) {
        return sized;
    }

    for (uint32 index = 0; index < RenderToonRampSamples; ++index) {
        out.ramp[index] = DefaultToonRampSample(index);
    }

    return Result<void>::Success();
}

Result<void> RenderToonProfileTraits::Fill(const RenderToonProfileDesc& desc,
                                           RenderToonProfileRow& out) noexcept {
    out.ramp.Clear();
    if (auto copied = out.ramp.TryAppend(desc.ramp); !copied) {
        return copied;
    }

    out.settings = desc.settings;
    out.diffuseOffset = desc.diffuseOffset;
    out.specularOffset = desc.specularOffset;
    out.hatching = desc.hatching;
    return Result<void>::Success();
}

} // namespace rocks::render
