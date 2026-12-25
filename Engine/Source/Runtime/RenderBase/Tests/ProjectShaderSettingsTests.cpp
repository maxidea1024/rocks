#include <AssetRuntime/CookedManifest.h>
#include <RenderBase/ProjectShaderSettings.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace project_shader_settings_tests_file {

// 매니페스트 비트마다 칸 하나다(Docs/Design/Renderer 53.1절 FU1).
TEST(ProjectShaderSettings_ReadsManifestBits) {
    CHECK(render::ProjectShaderSettingsFrom(0) == render::ProjectShaderSettings{});
    CHECK(render::ProjectShaderSettingsFrom(CookedManifestShaderSettingClearCoatBottomNormal) ==
          (render::ProjectShaderSettings{true, false, false}));
    CHECK(render::ProjectShaderSettingsFrom(CookedManifestShaderSettingIrisNormal) ==
          (render::ProjectShaderSettings{false, true, false}));
    CHECK(render::ProjectShaderSettingsFrom(
              CookedManifestShaderSettingForwardScreenSpaceReflections) ==
          (render::ProjectShaderSettings{false, false, true}));
    CHECK(render::ProjectShaderSettingsFrom(CookedManifestShaderSettingNoStaticLighting) ==
          (render::ProjectShaderSettings{false, false, false, false}));
    CHECK(render::ProjectShaderSettingsFrom(CookedManifestShaderSettingsMask) ==
          (render::ProjectShaderSettings{true, true, true, false}));
}

// 메시 거리장 비트는 셰이더 설정 칸과 따로 읽는다(37.5a절).
TEST(ProjectShaderSettings_MeshDistanceFieldBit) {
    CHECK(!render::MeshDistanceFieldsCooked(0));
    CHECK(render::MeshDistanceFieldsCooked(CookedManifestShaderSettingMeshDistanceFields));
    CHECK(!render::MeshDistanceFieldsCooked(CookedManifestShaderSettingsMask &
                                            ~CookedManifestShaderSettingMeshDistanceFields));
    CHECK(render::ProjectShaderSettingsFrom(CookedManifestShaderSettingMeshDistanceFields) ==
          render::ProjectShaderSettings{});
}

} // namespace project_shader_settings_tests_file
