#include "ControlRigMeshScene.h"

#include <World/Actor.generated.h>
#include <World/Actor.h>

// 자세를 주는 메시를 언제까지 잡고, 놓는 동안 게임의 코드가 무엇을 해도 되는지다
// (Docs/Design/ControlRig 12.3, 12.4절).
namespace rocks::test {
namespace control_rig_mesh_claim_tests_file {

using namespace control_rig_mesh_fixture;

// 본 arm이 늘 같은 자리에 있는 rig와 메시 둘이다.
struct ClaimScene : MeshScene {
    ClaimScene() noexcept {
        Bone("arm", NoElement, At(1.0, 2.0, 3.0));
    }

    bool Start() noexcept {
        if (!MeshScene::Start()) {
            return false;
        }

        first = AddMesh(actor, "First");
        second = AddMesh(actor, "Second");
        (void)LinkMesh(MeshOutput("First"));
        (void)LinkMesh(MeshOutput("Second"));
        Step();
        return Holds(first) && Holds(second);
    }

    bool Holds(ObjectHandle mesh) noexcept {
        return SourceOf(mesh) == component && IsNear(MeshBone(mesh, "arm"), At(1.0, 2.0, 3.0));
    }

    bool IsFree(ObjectHandle mesh) noexcept {
        return SourceOf(mesh).IsNull() && IsAtReference(mesh);
    }

    // 메시만 바꾸고 자료는 아직 주지 않는다. 비동기로 읽는 동안과 같다.
    void StartLoading(ObjectHandle mesh, AssetId asset) noexcept {
        SoftObjectRef<SkinnedAsset> reference(allocator);
        WithMesh(mesh, [&](SkeletalMeshComponent& value) noexcept {
            CHECK((reference.TryAssign(asset, {}) && value.SetSkinnedAsset(reference)));
        });
    }

    ObjectHandle first;
    ObjectHandle second;
};

// 새 메시를 읽는 동안 놓으면 읽은 뒤에 메시가 자기 재생을 시작한다.
TEST(ControlRigMeshClaim_StaysWhileANewMeshLoads) {
    ClaimScene scene;
    REQUIRE(scene.Start());
    scene.StartLoading(scene.first, OtherMesh);
    scene.Step(3);
    CHECK(scene.MeshState(0) == ControlRigLinkState::WaitingForMesh);
    CHECK(scene.SourceOf(scene.first) == scene.component);
    const auto loaded = scene.kit.Make(MeshScene::Bones());
    scene.WithMesh(scene.first, [&](SkeletalMeshComponent& mesh) noexcept {
        CHECK(mesh.ApplyLoadedSkinnedMesh(OtherMesh, loaded));
    });
    scene.Step(2);
    CHECK((scene.MeshState(0) == ControlRigLinkState::Linked && scene.Holds(scene.first)));
    // 읽는 동안 끊으면 놓는다.
    scene.StartLoading(scene.first, HeroMesh);
    scene.Step();
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.RemoveMeshLink(0)); });
    scene.Step();
    CHECK(scene.SourceOf(scene.first).IsNull());
    CHECK(scene.Holds(scene.second));
}

// 메시를 바꿨다가 되돌리면 자료는 같아도 준 자세는 버려졌다. 쉬는 rig도 다시 준다.
TEST(ControlRigMeshClaim_ARestingRigPosesAReturnedMeshAgain) {
    ClaimScene scene;
    REQUIRE(scene.Start());
    const auto shared = scene.kit.Make(MeshScene::Bones());
    REQUIRE(scene.UseMesh(scene.first, HeroMesh, shared));
    scene.With([](ControlRigComponent& rig) noexcept { rig.evaluatesOnlyWhenMoved = true; });
    scene.Step(3);
    REQUIRE(scene.Holds(scene.first));
    REQUIRE(scene.UseMesh(scene.first, OtherMesh, scene.kit.Make(MeshScene::Bones())));
    REQUIRE(scene.UseMesh(scene.first, HeroMesh, shared));
    scene.Step();
    CHECK(scene.Holds(scene.first));
}

// 메시를 놓으며 난 알림에서 rig를 놓거나 끄거나 잇기를 바꾸려 해도 된다.
TEST(ControlRigMeshClaim_ReenteringWhileReleasing) {
    using Body = void (*)(ClaimScene& scene) noexcept;
    const Body reactions[] = {
        [](ClaimScene& scene) noexcept {
            scene.With([](ControlRigComponent& rig) noexcept {
                detail::ControlRigComponentTestAccess::Stop(rig);
            });
        },
        [](ClaimScene& scene) noexcept {
            scene.With([](ControlRigComponent& rig) noexcept {
                CHECK(rig.RemoveMeshLink(0).Error() == ErrorCode::Busy);
            });
        },
        [](ClaimScene& scene) noexcept { CHECK(scene.world->DestroyActor(scene.actor)); }};
    const Body releases[] = {
        [](ClaimScene& scene) noexcept {
            scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(false)); });
        },
        [](ClaimScene& scene) noexcept {
            CHECK(scene.world->With<Actor>(
                scene.actor, [](Actor& value) noexcept { CHECK(value.SetEnabled(false)); }));
        }};
    for (const Body release : releases) {
        for (usize index = 0; index < 3; ++index) {
            ClaimScene scene;
            REQUIRE(scene.Start());
            const ObjectHandle weapon = scene.AddPart(scene.actor, "Weapon");
            scene.WithScene(weapon, [&](SceneComponent& value) noexcept {
                CHECK(value.AttachTo(scene.first, AttachmentRules::KeepRelativeTransform(),
                                     StringView("grip")));
            });
            scene.Step();
            int moved = 0;
            scene.WithScene(weapon, [&](SceneComponent& value) noexcept {
                CHECK(value.transformUpdated.TryAddLambda([&](auto&&...) noexcept {
                    if (++moved == 1) {
                        reactions[index](scene);
                    }
                }));
            });
            release(scene);
            CHECK(moved >= 1);
            if (index < 2) {
                CHECK((scene.IsFree(scene.first) && scene.IsFree(scene.second)));
            }

            scene.Step(2);
        }
    }
}

// 풀이가 끝난 알림에서 Actor를 끄면 메시를 다시 잡지 않는다. 꺼진 동안에는 불러도 돌지 않는다.
TEST(ControlRigMeshClaim_ADisabledActorDoesNotTakeTheMeshAgain) {
    ClaimScene scene;
    REQUIRE(scene.Start());
    const auto enable = [&](bool isEnabled) noexcept {
        CHECK(scene.world->With<Actor>(scene.actor, [isEnabled](Actor& value) noexcept {
            CHECK(value.SetEnabled(isEnabled));
        }));
    };
    bool disables = true;
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.solveFinished.TryAddLambda([&](auto&&...) noexcept {
            if (disables) {
                enable(false);
            }
        }));
    });
    scene.Step();
    CHECK((scene.IsFree(scene.first) && scene.IsFree(scene.second)));
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.IsEnabled());
        CHECK(rig.Update(0.1).Error() == ErrorCode::NotReady);
        CHECK(rig.Execute(scene.Text("Any"), 0.1).Error() == ErrorCode::NotReady);
    });
    CHECK((scene.IsFree(scene.first) && scene.IsFree(scene.second)));
    disables = false;
    enable(true);
    scene.Step(2);
    CHECK((scene.Holds(scene.first) && scene.Holds(scene.second)));
}

} // namespace control_rig_mesh_claim_tests_file
} // namespace rocks::test
