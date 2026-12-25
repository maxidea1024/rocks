#include <RenderBase/ProjectShaderSettings.h>

#include <AssetRuntime/CookedManifest.h>

namespace rocks::render {

ProjectShaderSettings ProjectShaderSettingsFrom(uint32 manifestShaderSettings) noexcept {
    ProjectShaderSettings settings;
    settings.clearCoatBottomNormal =
        (manifestShaderSettings & CookedManifestShaderSettingClearCoatBottomNormal) != 0;
    settings.irisNormal = (manifestShaderSettings & CookedManifestShaderSettingIrisNormal) != 0;
    settings.forwardScreenSpaceReflections =
        (manifestShaderSettings & CookedManifestShaderSettingForwardScreenSpaceReflections) != 0;
    settings.allowStaticLighting =
        (manifestShaderSettings & CookedManifestShaderSettingNoStaticLighting) == 0;
    return settings;
}

bool MeshDistanceFieldsCooked(uint32 manifestShaderSettings) noexcept {
    return (manifestShaderSettings & CookedManifestShaderSettingMeshDistanceFields) != 0;
}

} // namespace rocks::render
