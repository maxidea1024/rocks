#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <World/Environment/ReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>

// 광원과 반사 capture가 읽는 render target의 내용 번호를 렌더러에 전하는 시험이다(Docs/Design/
// RenderTargetTexture.ko.md 5.3절).
using namespace rocks;
using namespace rocks::test::render_scene_test_support;

namespace render_scene_light_content_tests_file {

// 쓰기를 끝내면 그 render target을 읽는 rect light, sky light, 반사 capture만 다시 실린다. 거부된
// packet은 다음 packet이 다시 싣는다.
TEST(WorldIntegration_RenderSceneLightTextureContent) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    FakeResources::Entry& flat = rig.resources.Ensure(FlatAsset);
    flat.dimension = graphics::TextureDimension::Texture2D;
    flat.textureState = TextureRenderState::Ready;
    rig.resources.Ensure(CubeAsset).textureState = TextureRenderState::Ready;
    const ObjectHandle rect = rig.AddLight<RectLightComponent>();
    const ObjectHandle plain = rig.AddLight<RectLightComponent>();
    const ObjectHandle sky = rig.AddLight<SkyLightComponent>();
    const ObjectHandle capture = rig.AddLight<SphereReflectionCaptureComponent>();
    REQUIRE(!rect.IsNull() && !plain.IsNull() && !sky.IsNull() && !capture.IsNull());
    const auto reference = [](AssetId asset, SoftObjectRef<Object>& out) noexcept {
        return out.TryAssign(asset, {}).IsOk();
    };
    REQUIRE(IsTrue(rig.world->With<RectLightComponent>(rect, [&](RectLightComponent& value) {
        SoftObjectRef<Object> texture(rig.allocator);
        return reference(FlatAsset, texture) && value.SetSourceTexture(texture).IsOk();
    })));
    REQUIRE(IsTrue(rig.world->With<SkyLightComponent>(sky, [&](SkyLightComponent& value) {
        SoftObjectRef<Object> cube(rig.allocator);
        return value.SetSourceType(SkyLightSourceType::SpecifiedCubemap).IsOk() &&
               reference(CubeAsset, cube) && value.SetCubemap(cube).IsOk();
    })));
    REQUIRE(IsTrue(rig.world->With<SphereReflectionCaptureComponent>(
        capture, [&](SphereReflectionCaptureComponent& value) {
            SoftObjectRef<Object> cube(rig.allocator);
            return value.SetSourceType(ReflectionSourceType::SpecifiedCubemap).IsOk() &&
                   reference(CubeAsset, cube) && value.SetCubemap(cube).IsOk();
        })));

    // 추가가 이미 쓴 내용의 번호를 싣는다.
    rig.resources.FinishWrite(FlatAsset);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList* changes = &frame.packets[0].changes;
    REQUIRE(changes->lightAdds.Size() == 2 && changes->reflectionCaptureAdds.Size() == 1);
    uint64 added = 0;
    for (const render::RenderLightAdd& light : changes->lightAdds) {
        added += light.desc.rectSourceTextureRevision;
    }

    CHECK(added == 1);
    CHECK(changes->skyLightChanged && changes->skyLight.cubemapContentRevision == 0);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    changes = &frame.packets[0].changes;
    CHECK(changes->lightUpdates.IsEmpty() && !changes->skyLightChanged);
    rig.connection->Commit(true);

    rig.resources.FinishWrite(FlatAsset);
    rig.resources.FinishWrite(CubeAsset);
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        changes = &frame.packets[0].changes;
        REQUIRE(changes->lightUpdates.Size() == 1);
        CHECK(changes->lightUpdates[0].desc.rectSourceTextureRevision == 2);
        CHECK(changes->skyLightChanged && changes->skyLight.cubemapContentRevision == 3);
        REQUIRE(changes->reflectionCaptureUpdates.Size() == 1);
        CHECK(changes->reflectionCaptureUpdates[0].desc.cubemapContentRevision == 3);
        rig.connection->Commit(accepted);
    }

    // 아무도 읽지 않는 render target의 쓰기는 싣지 않는다.
    rig.resources.FinishWrite(NoMipCubeAsset);
    REQUIRE(rig.Frame(frame));
    changes = &frame.packets[0].changes;
    CHECK(changes->lightUpdates.IsEmpty() && !changes->skyLightChanged);
    CHECK(changes->reflectionCaptureUpdates.IsEmpty());
    rig.connection->Commit(true);
}

} // namespace render_scene_light_content_tests_file
