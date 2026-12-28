#include "RenderSceneTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 볼륨 라이트맵의 한 점 그림자 표지 시험이다(Docs/Design/Renderer 30.6.10절 RS7e4c): 움직이는
// 물체는 컴포넌트 설정, 볼륨 방식 설정, CVar 가운데 하나로 켜고, CVar를 바꾸면 이미 보낸 인스턴스의
// 플래그도 다시 간다.
using namespace rocks;

namespace render_scene_single_sample_shadow_tests_file {

using namespace rocks::test::render_scene_test_support;

namespace {

constexpr uint32 SingleSample = render::RenderInstanceSingleSampleStationaryShadow;

} // namespace

TEST(WorldIntegration_RenderSceneSingleSampleShadowFollowsComponent) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    uint32 flags = 0;
    const auto addedFlags = [&]() noexcept {
        RenderSceneFrame frame;
        if (!rig.Frame(frame) || frame.packets.Size() != 1 ||
            frame.packets[0].changes.adds.Size() != 1) {
            return false;
        }

        flags = frame.packets[0].changes.adds[0].desc.flags;
        rig.connection->Commit(true);
        return true;
    };
    const auto edit = [&](auto&& function) noexcept {
        return rig.world->With<StaticMeshComponent>(component, function).IsOk();
    };
    REQUIRE(addedFlags());
    CHECK((flags & render::RenderInstanceMovable) != 0 && (flags & SingleSample) == 0);

    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetSingleSampleShadowFromStationaryLights(true);
    }));
    REQUIRE(addedFlags());
    CHECK((flags & SingleSample) != 0);

    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetSingleSampleShadowFromStationaryLights(false);
    }));
    REQUIRE(addedFlags());
    CHECK((flags & SingleSample) == 0);

    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetLightmapType(LightmapType::ForceVolumetric);
    }));
    REQUIRE(addedFlags());
    CHECK((flags & SingleSample) != 0);
}

TEST(WorldIntegration_RenderSceneSingleSampleShadowFollowsCVar) {
    SceneRig rig;
    rocks::test::skinned_mesh_component_tests_file::SettingsFixture settings(rig.allocator,
                                                                             rig.types);
    REQUIRE((settings.ready && rig.Begin()));
    rig.resources.meshReady = true;
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE((frame.packets.Size() == 1 && frame.packets[0].changes.adds.Size() == 1));
    const render::RenderInstanceId instance = frame.packets[0].changes.adds[0].id;
    const uint32 before = frame.packets[0].changes.adds[0].desc.flags;
    CHECK((before & SingleSample) == 0);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.flagUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 받아들여지지 않은 갱신은 다시 싣는다.
    REQUIRE(settings.Assign("render.shadow.force_single_sample_stationary", "true"));
    for (const bool isAccepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.flagUpdates.Size() == 1);
        CHECK(frame.packets[0].changes.flagUpdates[0].id == instance);
        CHECK(frame.packets[0].changes.flagUpdates[0].flags == (before | SingleSample));
        CHECK((frame.packets[0].changes.adds.IsEmpty() &&
               frame.packets[0].changes.removes.IsEmpty()));
        rig.connection->Commit(isAccepted);
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.flagUpdates.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(settings.Assign("render.shadow.force_single_sample_stationary", "false"));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.flagUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.flagUpdates[0].flags == before);
    rig.connection->Commit(true);
}

} // namespace render_scene_single_sample_shadow_tests_file
