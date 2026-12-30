#include "RenderSceneTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <WorldIntegration/Components/PoseUpdateStep.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// 렌더 장면의 skinned 프리미티브 시험이다(Docs/Design/Renderer 38.5d절 RS12d2): 메시
// 키(LOD·Skinned)와 인스턴스 kind, 새 skinning frame만 pose로 싣기, 받아들여지지 않은 packet 뒤
// 다시 싣기, 예측 LOD가 바뀌면 인스턴스를 둔 채 새 LOD의 메시와 자세로 교체.
namespace rocks::test::render_scene_skinned_tests_file {

using namespace rocks::test::render_scene_test_support;
using rocks::test::skinned_mesh_component_tests_file::HeroAsset;
using rocks::test::skinned_mesh_component_tests_file::SettingsFixture;
using rocks::test::skinned_mesh_component_tests_file::SkinnedAssets;

// 마지막 BuildFrame의 첫 packet 변경이다.
const render::SceneChangeList& Changes(const RenderSceneFrame& frame) noexcept {
    return frame.packets[0].changes;
}

TEST(WorldIntegration_RenderSceneSendsSkinnedPoses) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    // morph 가중치의 상한은 CVar다.
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready);
    SkinnedAssets assets(rig);
    REQUIRE(assets.ready);
    // LOD 셋(본 2, LOD l의 morph target l + 1개)이다.
    auto lods = assets.ReadWithLods(rig.allocator, 3);
    REQUIRE(lods);
    auto spawned = rig.world->SpawnActor<SceneActor>();
    REQUIRE(spawned);
    auto added = rig.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
    REQUIRE(added);
    const ObjectHandle mesh = added.Value();
    REQUIRE(IsTrue(rig.world->With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& component) noexcept {
            SoftObjectRef<SkinnedAsset> hero(rig.allocator);
            return hero.TryAssign(HeroAsset, {}).IsOk() && component.SetSkinnedAsset(hero).IsOk() &&
                   component.ApplyLoadedSkinnedMesh(HeroAsset, lods).IsOk();
        })));

    // 첫 프레임: skinned 메시(컴포넌트 렌더 LOD) 추가, 인스턴스 SkinnedMesh, 그 Tick의 skinning
    // frame pose(morph 가중치는 그 LOD target 수).
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(!frame.packets.IsEmpty());
    int32 firstLod = -1;
    REQUIRE(rig.world->With<SkeletalMeshComponent>(
        mesh,
        [&](SkeletalMeshComponent& component) noexcept { firstLod = component.RenderLod(); }));
    REQUIRE(firstLod >= 0 && firstLod < 2);
    CHECK(rig.resources.lastMeshKey.asset == HeroAsset &&
          rig.resources.lastMeshKey.kind == RenderMeshKind::Skinned &&
          rig.resources.lastMeshKey.lod == static_cast<uint32>(firstLod));
    REQUIRE(Changes(frame).meshAdds.Size() == 1);
    CHECK(Changes(frame).meshAdds[0].desc.boneCount == 2);
    REQUIRE(Changes(frame).adds.Size() == 1);
    const render::RenderInstanceId instance = Changes(frame).adds[0].id;
    CHECK(Changes(frame).adds[0].desc.kind == render::RenderInstanceKind::SkinnedMesh);
    REQUIRE(Changes(frame).skinPoses.Size() == 1);
    CHECK(Changes(frame).skinPoses[0].id == instance &&
          Changes(frame).skinPoses[0].bones.Size() == 2 &&
          Changes(frame).skinPoses[0].morphWeights.Size() == static_cast<usize>(firstLod) + 1);
    rig.connection->Commit(true);

    // skinning 갱신이 끝나면(바뀐 뒤 두 번) 새 frame이 없어 pose를 싣지 않는다.
    bool quiet = false;
    for (int attempt = 0; attempt < 4 && !quiet; ++attempt) {
        REQUIRE(rig.Frame(frame));
        quiet = Changes(frame).skinPoses.IsEmpty();
        rig.connection->Commit(true);
    }

    CHECK(quiet);
    REQUIRE(rig.Frame(frame));
    CHECK(Changes(frame).skinPoses.IsEmpty());
    rig.connection->Commit(true);

    // 새 skinning frame은 싣고, 받아들여지지 않으면 다음 packet에 다시 싣는다.
    constexpr uint64 ForcedFrame = 1000;
    REQUIRE(IsTrue(rig.world->With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& component) noexcept {
            return component.RefreshSkinning(ForcedFrame).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    CHECK(Changes(frame).skinPoses.Size() == 1);
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(Changes(frame).skinPoses.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(Changes(frame).skinPoses.IsEmpty());
    rig.connection->Commit(true);

    // 자세가 그대로여도 morph 가중치가 달라지면 싣는다. 두 번째 pose가 이전 가중치를 맞추고, 그
    // 뒤에는 싣지 않는다(엔진 런타임 38.9절).
    const auto setWeight = [&](float weight) noexcept {
        return IsTrue(rig.world->With<SkeletalMeshComponent>(
            mesh, [&](SkeletalMeshComponent& component) noexcept {
                return component.SetMorphTarget(assets.Intern("m0"), weight, false).IsOk();
            }));
    };
    for (const float weight : {0.75f, 0.0f}) {
        REQUIRE(setWeight(weight));
        for (int sent = 0; sent < 2; ++sent) {
            REQUIRE(rig.Frame(frame));
            REQUIRE(Changes(frame).skinPoses.Size() == 1);
            CHECK(Changes(frame).skinPoses[0].morphWeights[0] == weight);
            rig.connection->Commit(true);
        }

        // 같은 값을 다시 쓰는 것은 바뀐 것이 아니다.
        REQUIRE(setWeight(weight));
        REQUIRE(rig.Frame(frame));
        CHECK(Changes(frame).skinPoses.IsEmpty());
        rig.connection->Commit(true);
    }

    // 예측 LOD 2: 인스턴스를 둔 채 LOD 2 메시로 바꾸고, morph 셋의 pose를 함께 싣는다.
    REQUIRE(IsTrue(rig.world->With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& component) noexcept {
            return component.SetForcedLodModel(3).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.lastMeshKey.lod == 2);
    CHECK(Changes(frame).removes.IsEmpty() && Changes(frame).adds.IsEmpty());
    REQUIRE(Changes(frame).meshAdds.Size() == 1 && Changes(frame).meshUpdates.Size() == 1);
    CHECK(Changes(frame).meshUpdates[0].id == instance &&
          Changes(frame).meshUpdates[0].mesh == Changes(frame).meshAdds[0].id);
    REQUIRE(Changes(frame).skinPoses.Size() == 1);
    CHECK(Changes(frame).skinPoses[0].id == instance &&
          Changes(frame).skinPoses[0].morphWeights.Size() == 3);
    CHECK((Changes(frame).meshUpdates[0].flags & render::RenderInstanceNoPolyte) == 0);
    rig.connection->Commit(true);

    // Polyte를 끄는 두 설정은 같은 플래그다(Docs/Design/Polyte 8.1절).
    for (const bool disallow : {true, false}) {
        REQUIRE(IsTrue(rig.world->With<SkeletalMeshComponent>(
            mesh, [&](SkeletalMeshComponent& component) noexcept {
                component.SetDisallowNanite(disallow);
                component.SetForceDisableNanite(!disallow);
                return true;
            })));
        REQUIRE(rig.Frame(frame));
        REQUIRE(Changes(frame).adds.Size() == 1);
        CHECK((Changes(frame).adds[0].desc.flags & render::RenderInstanceNoPolyte) != 0);
        rig.connection->Commit(true);
    }
}

// Hold로 몇 프레임 만에 계산한 pose는 움직임이 아니라고 알린다. 받아들여지지 않으면 다음 packet에도
// 알린다(Docs/Design/AnimationBudget 2.4절).
TEST(WorldIntegration_RenderSceneHeldPoseIsNotMotion) {
    using skinned_mesh_component_tests_file::ClipAsset;
    using skinned_mesh_component_tests_file::SkeletonAsset;

    // SetPoseUpdateStep은 파생 컴포넌트가 쓴다.
    struct StepAccess : SkeletalMeshComponent {
        using SkeletalMeshComponent::SetPoseUpdateStep;
    };

    SceneRig rig;
    REQUIRE(rig.Begin());
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready);
    SkinnedAssets assets(rig);
    REQUIRE(assets.ready);
    auto shared = assets.ReadWithLods(rig.allocator, 1, 0, SkeletonAsset);
    auto clip = skinned_mesh_component_tests_file::MakeAnimatedClip(rig.allocator, assets.skeleton,
                                                                    assets.Intern("m0"));
    REQUIRE(shared && clip);
    auto spawned = rig.world->SpawnActor<SceneActor>();
    REQUIRE(spawned);
    auto added = rig.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
    REQUIRE(added);
    const ObjectHandle mesh = added.Value();
    REQUIRE(IsTrue(rig.world->With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& component) noexcept {
            SoftObjectRef<SkinnedAsset> hero(rig.allocator);
            SoftObjectRef<AnimationAsset> played(rig.allocator);
            return hero.TryAssign(HeroAsset, {}).IsOk() && played.TryAssign(ClipAsset, {}).IsOk() &&
                   component.SetSkinnedAsset(hero).IsOk() &&
                   component.ApplyLoadedSkinnedMesh(HeroAsset, shared).IsOk() &&
                   component.PlayAnimation(played, true).IsOk() &&
                   component.ApplyLoadedClip(ClipAsset, clip).IsOk();
        })));

    RenderSceneFrame frame;
    const auto next = [&](PoseUpdateMode mode, bool evaluates, float blend = 1.0f) noexcept {
        PoseUpdateStep step;
        step.mode = mode;
        step.evaluatesPose = evaluates;
        step.blend = blend;
        return rig.world
                   ->With<SkeletalMeshComponent>(mesh,
                                                 [&](SkeletalMeshComponent& component) noexcept {
                                                     (component.*
                                                      (&StepAccess::SetPoseUpdateStep))(step);
                                                 })
                   .IsOk() &&
               rig.Frame(frame) && !frame.packets.IsEmpty();
    };
    const auto sends = [&](bool teleport) noexcept {
        return Changes(frame).skinPoses.Size() == 1 &&
               Changes(frame).skinPoses[0].teleport == teleport;
    };
    using Mode = PoseUpdateMode;
    for (uint32 count = 0; count < 3; ++count) {
        REQUIRE(next(Mode::EveryFrame, true));
        CHECK(sends(false));
        rig.connection->Commit(true);
    }

    for (uint32 pair = 0; pair < 2; ++pair) {
        REQUIRE(next(Mode::Hold, true));
        CHECK(sends(true));
        rig.connection->Commit(true);
        REQUIRE(next(Mode::Hold, false));
        CHECK(Changes(frame).skinPoses.IsEmpty());
        rig.connection->Commit(true);
    }

    REQUIRE(next(Mode::Hold, true));
    CHECK(sends(true));
    rig.connection->Commit(false);
    REQUIRE(next(Mode::Hold, false));
    CHECK(sends(true));
    rig.connection->Commit(true);

    // 보간하거나 매 프레임 계산하면 움직임이다.
    REQUIRE(next(Mode::Interpolate, true, 0.5f));
    CHECK(sends(false));
    rig.connection->Commit(true);
    REQUIRE(next(Mode::Interpolate, false));
    CHECK(sends(false));
    rig.connection->Commit(true);
    REQUIRE(next(Mode::EveryFrame, true));
    CHECK(sends(false));
    rig.connection->Commit(true);
}

} // namespace rocks::test::render_scene_skinned_tests_file
