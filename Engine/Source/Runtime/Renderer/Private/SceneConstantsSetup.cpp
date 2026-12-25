#include <Renderer/SceneConstantsSetup.h>

namespace rocks::render {

namespace {

shader::ShaderFloat4 SceneFloat4(const Vec3d& value) noexcept {
    return shader::ShaderFloat4{static_cast<float>(value.x), static_cast<float>(value.y),
                                static_cast<float>(value.z), 0.0f};
}

} // namespace

SceneConstants ComputeSceneConstants(const RenderLightTable& lights,
                                     uint32 instanceCount) noexcept {
    SceneConstants out;
    out.instanceCount = instanceCount;
    const RenderLightDesc* main = lights.FirstDirectionalLight();
    if (main != nullptr) {
        out.sceneMainLightDirection = SceneFloat4(main->direction);
        out.sceneMainLightIlluminance = SceneFloat4(main->color);
        out.sceneAtmosphereLight0Direction = SceneFloat4(main->direction);
    }

    shader::ShaderFloat4* const fields[RenderAtmosphereLightCount][3] = {
        {&out.sceneAtmosphereLight0Direction, &out.sceneAtmosphereLight0Ground,
         &out.sceneAtmosphereLight0OuterSpace},
        {&out.sceneAtmosphereLight1Direction, &out.sceneAtmosphereLight1Ground,
         &out.sceneAtmosphereLight1OuterSpace}};
    for (uint32 index = 0; index < RenderAtmosphereLightCount; ++index) {
        const RenderLightDesc* light = lights.AtmosphereLight(index);
        if (light == nullptr) {
            continue;
        }

        *fields[index][0] = SceneFloat4(light->direction);
        *fields[index][1] = SceneFloat4(lights.AtmosphereLightIlluminanceOnGround(index));
        *fields[index][2] = SceneFloat4(lights.AtmosphereLightIlluminanceOuterSpace(index));
        if (light == main) {
            out.sceneMainLightIlluminance = *fields[index][1];
        }
    }

    return out;
}

} // namespace rocks::render
