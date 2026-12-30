#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/SceneConstantsSetup.h>
#include <Renderer/SkyAtmosphere.h>
#include <TestSupport/Test.h>

// 장면 상수의 광원 값 시험이다(Docs/Design/Renderer 53.6절 A): 대기 광원 0·1과 주 방향 광원.
using namespace rocks;

namespace {

using render::ComputeSceneConstants;
using render::RenderLightAdd;
using render::RenderLightDesc;
using render::RenderLightTable;
using render::SceneChangeList;
using render::SceneConstants;

RenderLightDesc SceneConstantsSun(uint32 atmosphereIndex, const Vec3d& direction,
                                  const Vec3d& tangent, const Vec3d& color) noexcept {
    RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Directional;
    desc.direction = direction;
    desc.tangent = tangent;
    desc.color = color;
    desc.atmosphereSunLightIndex = atmosphereIndex;
    return desc;
}

bool SceneConstantsNear(const shader::ShaderFloat4& value, const Vec3d& expected) noexcept {
    return value.x == static_cast<float>(expected.x) && value.y == static_cast<float>(expected.y) &&
           value.z == static_cast<float>(expected.z);
}

} // namespace

TEST(SceneConstantsSetup_LightsWithAndWithoutAtmosphere) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    const Vec3d up(0.0, 0.0, 1.0);
    const Vec3d zero(0.0, 0.0, 0.0);

    // 광원이 없으면 조도 0에 방향은 위다.
    const SceneConstants none = ComputeSceneConstants(table, 7);
    CHECK(none.instanceCount == 7);
    CHECK(SceneConstantsNear(none.sceneMainLightDirection, up));
    CHECK(SceneConstantsNear(none.sceneMainLightIlluminance, zero));
    CHECK(SceneConstantsNear(none.sceneAtmosphereLight0Direction, up));
    CHECK(SceneConstantsNear(none.sceneAtmosphereLight0Ground, zero));
    CHECK(SceneConstantsNear(none.sceneAtmosphereLight1Direction, up));
    CHECK(SceneConstantsNear(none.sceneAtmosphereLight1OuterSpace, zero));

    // 대기 광원이 아닌 주 광원만 있으면 0번 방향은 주 광원 방향이고 조도는 0이다.
    const Vec3d sunDirection(0.6, 0.0, 0.8);
    const RenderLightDesc plain =
        SceneConstantsSun(render::RenderNoAtmosphereSunLight, sunDirection, Vec3d(0.8, 0.0, -0.6),
                          Vec3d(2.0, 3.0, 4.0));
    const RenderLightAdd plainAdds[] = {{render::RenderLightId{SlotHandle{0, 1}}, plain}};
    SceneChangeList addPlain;
    addPlain.lightAdds = plainAdds;
    REQUIRE(table.Reserve(addPlain));
    table.Apply(addPlain);
    const SceneConstants mainOnly = ComputeSceneConstants(table, 0);
    CHECK(SceneConstantsNear(mainOnly.sceneMainLightDirection, sunDirection));
    CHECK(SceneConstantsNear(mainOnly.sceneMainLightIlluminance, Vec3d(2.0, 3.0, 4.0)));
    CHECK(SceneConstantsNear(mainOnly.sceneAtmosphereLight0Direction, sunDirection));
    CHECK(SceneConstantsNear(mainOnly.sceneAtmosphereLight0Ground, zero));

    // 대기 광원 0이 주 광원이면 지면 조도와 우주 조도가 갈리고, 1번은 자기 값을 쓴다.
    const RenderLightDesc moon =
        SceneConstantsSun(1, up, Vec3d(1.0, 0.0, 0.0), Vec3d(0.5, 0.5, 0.5));
    RenderLightDesc sun = plain;
    sun.atmosphereSunLightIndex = 0;
    const render::RenderLightUpdate updates[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};
    const RenderLightAdd moonAdds[] = {{render::RenderLightId{SlotHandle{1, 1}}, moon}};
    SceneChangeList addSky;
    addSky.lightUpdates = updates;
    addSky.lightAdds = moonAdds;
    addSky.skyAtmosphereChanged = true;
    addSky.skyAtmosphere.present = true;
    addSky.skyAtmosphere.rayleighScattering = Vec3d(0.005802, 0.013558, 0.0331);
    REQUIRE(table.Reserve(addSky));
    table.Apply(addSky);
    const SceneConstants sky = ComputeSceneConstants(table, 0);
    const Vec3d ground = table.AtmosphereLightIlluminanceOnGround(0);
    CHECK(ground.z < 4.0 && ground.z > 0.0);
    CHECK(SceneConstantsNear(sky.sceneAtmosphereLight0Ground, ground));
    CHECK(SceneConstantsNear(sky.sceneAtmosphereLight0OuterSpace, Vec3d(2.0, 3.0, 4.0)));
    CHECK(SceneConstantsNear(sky.sceneMainLightIlluminance, ground));
    CHECK(SceneConstantsNear(sky.sceneAtmosphereLight1Direction, up));
    CHECK(SceneConstantsNear(sky.sceneAtmosphereLight1Ground,
                             table.AtmosphereLightIlluminanceOnGround(1)));
    CHECK(SceneConstantsNear(sky.sceneAtmosphereLight1OuterSpace, Vec3d(0.5, 0.5, 0.5)));
}
