#include "RenderSceneTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <TestSupport/Test.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>

// decal 전달 시험이다(Docs/Design/Renderer 30.5절 RS7d): 광원 목록이 아니라 decal 목록으로
// 추가(크기를 곱한 상자 행렬·정렬·fade·색), 이동은 값 교체(거부되면 다음 packet에 다시), 속성이
// 바뀌면 다시 만들기(제거 + 추가), 머티리얼이 올라오는 동안 미루기, 숨기거나 빼면 제거다.
namespace rocks::test {

namespace render_scene_decal_tests_file {

using namespace rocks::test::render_scene_test_support;

bool NearDecal(double value, double expected, double tolerance = 1.0e-9) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

template <class Function>
bool EditDecal(SceneRig& rig, ObjectHandle decal, Function&& function) noexcept {
    return rig.world->With<DecalComponent>(decal, function).IsOk();
}

} // namespace render_scene_decal_tests_file

using namespace render_scene_decal_tests_file;

TEST(WorldIntegration_RenderSceneDecals) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle decal = rig.AddLight<DecalComponent>();
    REQUIRE(!decal.IsNull());
    REQUIRE(EditDecal(rig, decal, [](DecalComponent& value) noexcept {
        value.SetSortOrder(3);
        return value.SetRelativeLocation(Vec3d(100.0, 20.0, 5.0)).IsOk() &&
               value.SetRelativeScale(Vec3d(2.0, 1.0, 1.0)).IsOk() &&
               value.SetRelativeRotation(Rotator<double>(-90.0, 0.0, 0.0).ToQuaternion()).IsOk() &&
               value.SetDecalSize(Vec3d(10.0, 40.0, 60.0)).IsOk() &&
               value.SetDecalColor(LinearColor(0.5f, 0.25f, 0.125f, 1.0f)).IsOk();
    }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    CHECK(added.lightAdds.IsEmpty() && added.heterogeneousVolumeAdds.IsEmpty());
    REQUIRE(added.decalAdds.Size() == 1);
    const render::RenderDecalDesc& desc = added.decalAdds[0].desc;
    // 상자 X축(투영 방향)은 pitch −90°라 아래를 보고, 길이는 scale × 반 크기다.
    const Vec3d axisX = desc.decalToWorld.GetScaledAxis(0);
    const Vec3d axisY = desc.decalToWorld.GetScaledAxis(1);
    const Vec3d axisZ = desc.decalToWorld.GetScaledAxis(2);
    CHECK(NearDecal(axisX.x, 0.0, 1.0e-6) && NearDecal(axisX.z, -20.0, 1.0e-6));
    CHECK(NearDecal(axisY.y, 40.0, 1.0e-6));
    CHECK(NearDecal(axisZ.x, 60.0, 1.0e-6) && NearDecal(axisZ.z, 0.0, 1.0e-6));
    const Vec3d origin = desc.decalToWorld.GetTranslation();
    CHECK(NearDecal(origin.x, 100.0) && NearDecal(origin.y, 20.0) && NearDecal(origin.z, 5.0));
    CHECK(desc.sortOrder == 3 && desc.visible && !desc.fading);
    CHECK(NearDecal(desc.fadeScreenSize, 0.01, 1.0e-6));
    CHECK(desc.decalColor.x == 0.5f && desc.decalColor.y == 0.25f && desc.decalColor.w == 1.0f);
    CHECK(desc.material.IsNull() && added.pendingLoads == 0);
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.decalAdds.IsEmpty() &&
          frame.packets[0].changes.decalUpdates.IsEmpty() &&
          frame.packets[0].changes.decalRemoves.IsEmpty());
    rig.connection->Commit(true);

    // 옮기면 값 교체다(거부되면 다음 packet에 다시).
    REQUIRE(EditDecal(rig, decal, [](DecalComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(200.0, 0.0, 0.0)).IsOk();
    }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.decalUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.decalAdds.IsEmpty());
    CHECK(NearDecal(frame.packets[0].changes.decalUpdates[0].desc.decalToWorld.GetTranslation().x,
                    200.0));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.decalUpdates.Size() == 1);
    rig.connection->Commit(true);

    // 머티리얼이 올라오는 동안 미루고(적재 중으로 센다), Ready면 렌더러 id를 싣는다.
    FakeResources::Entry& material = rig.resources.Ensure(LightFunctionAsset);
    REQUIRE(EditDecal(rig, decal, [&rig](DecalComponent& value) noexcept {
        SoftObjectRef<Object> reference(rig.allocator);
        return reference.TryAssign(LightFunctionAsset, {}).IsOk() &&
               value.SetMaterial(reference).IsOk();
    }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.decalRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.decalAdds.IsEmpty());
    CHECK(frame.packets[0].changes.pendingLoads == 1);
    rig.connection->Commit(true);
    material.state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.decalAdds.Size() == 1);
    CHECK(!frame.packets[0].changes.decalAdds[0].desc.material.IsNull());
    CHECK(frame.packets[0].changes.decalRemoves.IsEmpty());
    CHECK(frame.packets[0].changes.pendingLoads == 0);
    rig.connection->Commit(true);

    // fade를 걸면 값 교체이고, 건 방향만 그때의 게임 시각부터 센다. 음수 지연은 그대로 간다.
    double inStart = 0.0;
    REQUIRE(EditDecal(rig, decal, [&](DecalComponent& value) noexcept {
        const bool set = value.SetFadeIn(0.5f, 1.0f).IsOk();
        inStart = value.FadeInSpawnTime();
        return set;
    }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.decalUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.decalAdds.IsEmpty() &&
          frame.packets[0].changes.decalRemoves.IsEmpty());
    const render::RenderDecalDesc appearing = frame.packets[0].changes.decalUpdates[0].desc;
    CHECK(appearing.fading && inStart > 0.0 && appearing.fadeInSpawnTime == inStart);
    CHECK(appearing.fadeInStartDelay == 0.5 && appearing.fadeInDuration == 1.0);
    rig.connection->Commit(true);
    double outStart = 0.0;
    REQUIRE(EditDecal(rig, decal, [&](DecalComponent& value) noexcept {
        const bool set = value.SetFadeOut(-1.0f, 400.0f).IsOk();
        outStart = value.FadeOutSpawnTime();
        return set;
    }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.decalUpdates.Size() == 1);
    const render::RenderDecalDesc leaving = frame.packets[0].changes.decalUpdates[0].desc;
    CHECK(outStart > inStart && leaving.fadeOutSpawnTime == outStart);
    CHECK(leaving.fadeInSpawnTime == inStart);
    CHECK(leaving.fadeStartDelay == -1.0 && leaving.fadeDuration == 400.0);
    rig.connection->Commit(true);

    // 숨기면 장면에서 빠지고, 다시 보이면 추가다.
    REQUIRE(
        EditDecal(rig, decal, [](DecalComponent& value) noexcept { value.SetVisibility(false); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.decalRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.decalAdds.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(
        EditDecal(rig, decal, [](DecalComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.decalAdds.Size() == 1);
    rig.connection->Commit(true);

    // 빼면 decal 제거다(광원 제거 목록이 아니다). 거부된 packet의 제거는 다음 packet에 다시 간다.
    REQUIRE(rig.world->DestroyComponent(decal));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.decalRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.lightRemoves.IsEmpty());
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.decalRemoves.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.decalRemoves.IsEmpty());
    rig.connection->Commit(true);
}

} // namespace rocks::test
