#include "InstancedSceneCopy.h"
#include "MeshLodTestSupport.h"
#include "SceneMeshTestSupport.h"
#include "ShaderReadinessTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Rendering/RenderPrimitiveReadiness.h>

// 프리미티브를 지금 그릴 수 있는지 묻는 함수의 시험이다(Docs/Design/Terrain 6.8.8절 시험 12).
namespace rocks::test {

namespace render_scene_primitive_readiness_tests_file {

using namespace rocks::test::instanced_scene_copy;
using namespace rocks::test::mesh_lod_test_support;
using namespace rocks::test::shader_readiness_test_support;

using State = RenderPrimitiveReadinessState;

constexpr AssetId ReadySecondMaterial{Guid{0x5253505200000000ull, 1}};
constexpr AssetId ReadyOverride{Guid{0x5253505200000000ull, 2}};
constexpr uint32 NoLod = NumericLimits<uint32>::Max();

RenderPrimitiveReadiness ReadinessOf(SceneRig& rig, ObjectHandle component) noexcept {
    RenderPrimitiveId id;
    (void)rig.world->With<MeshComponent>(
        component, [&id](MeshComponent& mesh) noexcept { id.slot = mesh.RenderPrimitiveSlot(); });
    return rig.scene->PrimitiveReadiness(id);
}

// 기본 머티리얼로 그리거나 LOD나 대체 머티리얼을 더 기다리는 것이 아닌가다.
bool Is(const RenderPrimitiveReadiness& ready, State state,
        ErrorCode error = ErrorCode::None) noexcept {
    return ready.state == state && ready.error == error && !ready.usesDefaultMaterial &&
           !ready.lodsPending && !ready.overridesPending;
}

// 정적 메시 하나가 있는 장면이다.
struct ReadyRig : LodRig {
    bool Add() noexcept {
        Look(StaticDistances[0]);
        return Begin() && AddStatic();
    }

    bool Step(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        const bool built = ViewFrame(frame);
        connection->Commit(accepted);
        return built;
    }

    // 메시를 다시 읽은 것처럼 렌더 상태를 다시 만든다.
    bool Reload(AssetId material) noexcept {
        StaticMeshLoadInfo info = MeshInfo();
        info.renderSlotMaterials[0] = material;
        return ApplyMesh(info);
    }

    bool ForceLod(int32 lod) noexcept {
        return Static([lod](StaticMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(lod + 1).IsOk();
        });
    }

    RenderPrimitiveReadiness Ask() noexcept {
        return ReadinessOf(*this, component);
    }
};

// 인스턴스 하나인 묶음이 있는 장면이다.
struct ReadyGroupRig : ReadyRig {
    bool AddGroup() noexcept {
        Look(StaticDistances[0]);
        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        if (!Begin()) {
            return false;
        }

        ObjectHandle actor;
        component = AddMeshTo<InstancedStaticMeshComponent>(*world, actor, MaterialAsset);
        return !component.IsNull() && ApplyMesh(MeshInfo()) &&
               IsTrue(world->With<InstancedStaticMeshComponent>(
                   component, [](InstancedStaticMeshComponent& group) noexcept {
                       return group.AddInstance(RenderAt(0.0)).IsOk();
                   }));
    }
};

} // namespace render_scene_primitive_readiness_tests_file

using namespace render_scene_primitive_readiness_tests_file;

// Polyte 메시는 대체 머티리얼을 기다리는 동안 원래 머티리얼로 그린다. 렌더러가 대체를 받아들여야
// 끝난다. 읽지 못한 대체는 기다리지 않고 알리고, 고쳐 저장하면 다시 기다린다.
TEST(WorldIntegration_PrimitiveReadinessWaitsForPolyteOverrides) {
    for (const bool fails : {false, true}) {
        render::RenderMeshPolyteDesc polyte;
        ReadyRig rig;
        rig.resources.meshDesc.polyte = &polyte;
        rig.resources.Ensure(MaterialAsset).polyteOverride = ReadyOverride;
        rig.resources.Ensure(ReadyOverride).state = MaterialRenderState::Loading;
        REQUIRE(rig.Add() && rig.Step() && rig.Step());
        RenderPrimitiveReadiness ready = rig.Ask();
        CHECK(ready.state == State::Drawn && ready.error == ErrorCode::None);
        CHECK(ready.overridesPending && !ready.IsSettled());

        if (fails) {
            rig.resources.Ensure(ReadyOverride).state = MaterialRenderState::Failed;
            REQUIRE(rig.Step());
            CHECK(Is(rig.Ask(), State::Drawn, ErrorCode::DependencyFailed));
            CHECK(rig.Ask().IsSettled());
            rig.resources.listedMaterials[0] = ReadyOverride;
        }

        rig.resources.Ensure(ReadyOverride).state = MaterialRenderState::Ready;
        REQUIRE(rig.Step(false));
        CHECK(rig.Ask().overridesPending && !rig.Ask().IsSettled());
        REQUIRE(rig.Step());
        CHECK(Is(rig.Ask(), State::Drawn) && rig.Ask().IsSettled());
    }
}

// 대기하던 것을 그리기 시작할 때는 대체 머티리얼이나 다른 메시의 버퍼를 기다리며 미루지 않는다.
// 화면에 있던 것은 앞 모습을 두고 기다린다.
TEST(WorldIntegration_PrimitiveReadinessDoesNotHoldForStandby) {
    for (const bool standby : {false, true}) {
        for (const bool changesMesh : {false, true}) {
            render::RenderMeshPolyteDesc polyte;
            ReadyRig rig;
            rig.resources.meshDesc.polyte = &polyte;
            REQUIRE(rig.Add());
            REQUIRE(rig.Static([standby](StaticMeshComponent& mesh) noexcept {
                mesh.SetRenderStandby(standby);
                return true;
            }));
            REQUIRE(rig.Step() && rig.Step());
            REQUIRE(rig.Ask().state == State::Drawn);

            if (changesMesh) {
                rig.resources.meshUploading = true;
                REQUIRE(rig.ForceLod(1));
            } else {
                rig.resources.Ensure(ReadySecondMaterial).state = MaterialRenderState::Ready;
                rig.resources.Ensure(ReadySecondMaterial).polyteOverride = ReadyOverride;
                rig.resources.Ensure(ReadyOverride).state = MaterialRenderState::Loading;
            }

            REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
                mesh.SetRenderStandby(false);
                return true;
            }));
            // 행을 물려받지 않고 빼고 넣게 다시 만든다.
            REQUIRE(rig.Reload(changesMesh ? MaterialAsset : ReadySecondMaterial));
            RenderSceneFrame frame;
            REQUIRE(rig.ViewFrame(frame));
            CHECK(Changes(frame).adds.Size() == (standby ? 1u : 0u));
            rig.connection->Commit(true);
        }
    }
}

// 렌더러에 보냈어도 메시 버퍼가 올라갈 때까지는 그리지 못한다. 렌더러가 받아들이지 않은 것도
// 기다린다.
TEST(WorldIntegration_PrimitiveReadinessWaitsForMeshBuffer) {
    ReadyRig rig;
    rig.resources.meshReady = false;
    REQUIRE(rig.Add() && rig.Step());
    CHECK(Is(rig.Ask(), State::Waiting));

    rig.resources.meshReady = true;
    rig.resources.meshUploading = true;
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Changes(frame).adds.Size() == 1);
    rig.connection->Commit(false);
    CHECK(Is(rig.Ask(), State::Waiting));
    rig.resources.meshUploading = false;
    CHECK(Is(rig.Ask(), State::Waiting) && !rig.Ask().IsSettled());

    rig.resources.meshUploading = true;
    REQUIRE(rig.Step());
    CHECK(Is(rig.Ask(), State::Waiting));
    rig.resources.meshUploading = false;
    CHECK(Is(rig.Ask(), State::Drawn) && rig.Ask().IsSettled());
}

// 보낸 뒤에 버퍼가 실패하면 더 올 것이 없다. 까닭을 준다.
TEST(WorldIntegration_PrimitiveReadinessBufferFailsAfterAdd) {
    ReadyRig rig;
    rig.resources.meshUploading = true;
    REQUIRE(rig.Add() && rig.Step());
    CHECK(Is(rig.Ask(), State::Waiting));
    rig.resources.meshFailed = true;
    CHECK(Is(rig.Ask(), State::Unavailable, ErrorCode::DependencyFailed));
    CHECK(rig.Ask().IsSettled());
    REQUIRE(rig.Step());
    CHECK(Is(rig.Ask(), State::Unavailable, ErrorCode::DependencyFailed));
}

// 빈 메시는 오류가 아니다. 읽지 못한 메시는 까닭을 준다.
TEST(WorldIntegration_PrimitiveReadinessEmptyAndFailedMesh) {
    for (const bool fails : {false, true}) {
        ReadyRig rig;
        rig.resources.waitingLod = 0;
        rig.resources.waitingLodEmpty = !fails;
        rig.resources.waitingLodFailed = fails;
        REQUIRE(rig.Add() && rig.Step());
        CHECK(Is(rig.Ask(), State::Unavailable, fails ? ErrorCode::CorruptData : ErrorCode::None));
        CHECK(rig.Ask().IsSettled());

        // 고치면 다음 프레임부터 그린다.
        rig.resources.waitingLod = NoLod;
        REQUIRE(rig.Step());
        CHECK(Is(rig.Ask(), State::Drawn));
    }
}

// 메시를 잡지 못한 것은 매 프레임 다시 한다. 그동안 까닭을 주고, 되면 오류가 없어진다.
TEST(WorldIntegration_PrimitiveReadinessRefusedMeshRecovers) {
    ReadyRig rig;
    rig.resources.refusedLod = 0;
    REQUIRE(rig.Add() && rig.Step() && rig.Step());
    CHECK(Is(rig.Ask(), State::Unavailable, ErrorCode::OutOfMemory));
    rig.resources.refusedLod = NoLod;
    REQUIRE(rig.Step());
    CHECK(Is(rig.Ask(), State::Drawn));
}

// 새 컴포넌트는 머티리얼의 셰이더를 기다리지 않고 보낸다. 묶음이 올 때까지는 기본 머티리얼로
// 그리므로 기다림이다. 만들지 못한 셰이더는 기다리지 않는다.
TEST(WorldIntegration_PrimitiveReadinessWaitsForShaders) {
    for (const bool fails : {false, true}) {
        ReadyRig rig;
        ReadinessRig shaders;
        REQUIRE(shaders.ok);
        rig.resources.materialDesc.artifacts = shaders.desc.artifacts;
        rig.resources.materialDesc.formatArtifacts = shaders.desc.formatArtifacts;
        REQUIRE(shaders.host.AttachProvider(shaders.provider));
        REQUIRE(shaders.Publish(render::ProjectBundleSource::Provider, true));
        // 셰이더 묶음만 없는 머티리얼이다.
        material::MaterialArtifact artifact(rig.allocator);
        for (uint8& value : artifact.shaderSetId.bytes) {
            value = ShaderWaitSetByte;
        }

        render::RenderMaterialDesc desc = rig.resources.materialDesc;
        desc.artifacts = Span<const material::MaterialArtifact>(&artifact, 1);
        rig.resources.Ensure(ShaderWaitMaterial).state = MaterialRenderState::Ready;
        rig.resources.Ensure(ShaderWaitMaterial).desc = &desc;
        REQUIRE(rig.Add());
        rig.connection->AttachShaderHost(&shaders.host);
        REQUIRE(rig.Reload(ShaderWaitMaterial));
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        CHECK(Changes(frame).adds.Size() == 1);
        rig.connection->Commit(true);
        CHECK(Is(rig.Ask(), State::Waiting));

        if (fails) {
            shaders.provider.provision = render::MaterialBundleProvision::Failed;
        } else {
            const uint64 ids[] = {shaders.bundle,
                                  shader::MaterialShaderBundleId(artifact.shaderSetId)};
            REQUIRE(shaders.host.ProjectBundles().Publish(render::ProjectBundleSource::Provider,
                                                          StringView(ReadinessFormat),
                                                          Span<const uint64>(ids)));
        }

        const RenderPrimitiveReadiness ready = rig.Ask();
        CHECK(ready.state == State::Drawn && ready.error == ErrorCode::None);
        CHECK(ready.usesDefaultMaterial == fails && ready.IsSettled());
        // 시험의 desc가 사라지기 전에 월드와 연결을 놓는다.
        rig.world.Reset();
        rig.connection->AttachShaderHost(nullptr);
        rig.connection.Reset();
    }
}

// 실패하거나 없는 머티리얼의 자리는 기본 머티리얼로 그린다. 원래 비운 자리는 그렇지 않다.
TEST(WorldIntegration_PrimitiveReadinessDefaultMaterial) {
    enum class SlotCase : uint8 {
        Failed,
        Missing,
        Unset
    };

    for (const SlotCase slot : {SlotCase::Failed, SlotCase::Missing, SlotCase::Unset}) {
        ReadyRig rig;
        rig.resources.missingMaterial = slot == SlotCase::Missing ? ReadySecondMaterial : AssetId{};
        rig.resources.Ensure(ReadySecondMaterial).state = MaterialRenderState::Failed;
        REQUIRE(rig.Add());
        REQUIRE(rig.Reload(slot == SlotCase::Unset ? AssetId{} : ReadySecondMaterial));
        REQUIRE(rig.Step());
        const RenderPrimitiveReadiness ready = rig.Ask();
        CHECK(ready.state == State::Drawn && ready.error == ErrorCode::None);
        CHECK(ready.usesDefaultMaterial == (slot != SlotCase::Unset));
    }
}

// 렌더 상태를 다시 만드는 동안에는 앞 모습이 화면에 있다. 앞 모습도 아직 올라가는 중이면 화면에는
// 아무것도 없다.
TEST(WorldIntegration_PrimitiveReadinessReplacing) {
    ReadyRig rig;
    rig.resources.meshUploading = true;
    REQUIRE(rig.Add() && rig.Step());
    REQUIRE(rig.Reload(ReadySecondMaterial) && rig.Step());
    CHECK(rig.scene->PendingPrimitives() == 1);
    CHECK(Is(rig.Ask(), State::Waiting));

    rig.resources.meshUploading = false;
    CHECK(Is(rig.Ask(), State::Drawn) && rig.Ask().IsSettled());
    REQUIRE(rig.Step());
    CHECK(rig.scene->PendingPrimitives() == 1 && Is(rig.Ask(), State::Drawn));

    rig.resources.Ensure(ReadySecondMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Step());
    CHECK(rig.scene->PendingPrimitives() == 0 && Is(rig.Ask(), State::Drawn));
}

// LOD를 바꾸는 동안 내내 그려져 있다. 새 LOD를 잡지 못하면 앞 LOD로 그리면서 까닭을 준다.
TEST(WorldIntegration_PrimitiveReadinessLodSwitch) {
    ReadyRig rig;
    REQUIRE(rig.Add() && rig.Step());
    rig.resources.refusedLod = 1;
    REQUIRE(rig.ForceLod(1) && rig.Step());
    CHECK(Is(rig.Ask(), State::Drawn, ErrorCode::OutOfMemory) && rig.Ask().IsSettled());

    rig.resources.refusedLod = NoLod;
    for (int32 round = 0; round < RecoveryFrames; ++round) {
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        CHECK(Is(rig.Ask(), State::Drawn));
        rig.connection->Commit(true);
        CHECK(Is(rig.Ask(), State::Drawn));
    }

    CHECK(rig.resources.lastMeshKey.lod == 1 && rig.scene->PendingPrimitives() == 0);
}

// 조명이 바뀌어 새 id를 받은 물체는 그 추가가 받아들여지지 않았어도 옛 id로 화면에 있다.
TEST(WorldIntegration_PrimitiveReadinessRelit) {
    ReadyRig rig;
    rig.resources.meshDesc.texCoordCount = 1;
    REQUIRE(rig.Add() && rig.Step());
    RenderUnbuiltLightmapQuery query;
    query.find = [](void*, World&, ObjectHandle) noexcept {
        RenderUnbuiltLightmap found;
        found.innerResolution = 64;
        return found;
    };
    rig.scene->SetUnbuiltLightmapQuery(query);
    for (const bool accepted : {false, true}) {
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        CHECK(Changes(frame).adds.Size() == 1 && Changes(frame).removes.Size() == 1);
        CHECK(Is(rig.Ask(), State::Drawn));
        rig.connection->Commit(accepted);
        CHECK(Is(rig.Ask(), State::Drawn));
    }
}

// 묶음은 첫 LOD만 준비되면 그린다. 나머지가 렌더러에 갈 때까지 lodsPending이다. 실패한 LOD는
// 기다리지 않는다.
TEST(WorldIntegration_PrimitiveReadinessGroupLods) {
    for (const bool fails : {false, true}) {
        ReadyGroupRig rig;
        rig.resources.waitingLod = 1;
        REQUIRE(rig.AddGroup() && rig.Step() && rig.Step());
        RenderPrimitiveReadiness ready = rig.Ask();
        CHECK(ready.state == State::Drawn && ready.error == ErrorCode::None);
        CHECK(ready.lodsPending && !ready.IsSettled());

        rig.resources.waitingLodFailed = fails;
        rig.resources.waitingLod = fails ? 1 : NoLod;
        REQUIRE(rig.Step(false));
        // 실패한 LOD가 빠진 목록은 이미 보낸 것과 같다.
        CHECK(rig.Ask().lodsPending == !fails);
        REQUIRE(rig.Step());
        CHECK(Is(rig.Ask(), State::Drawn) && rig.Ask().IsSettled());
    }
}

// 묶음의 LOD를 잡지 못한 것은 기다림이 아니라 오류다. 되면 이어서 준비한다.
TEST(WorldIntegration_PrimitiveReadinessGroupLodRefused) {
    ReadyGroupRig rig;
    rig.resources.refusedLod = 1;
    REQUIRE(rig.AddGroup() && rig.Step() && rig.Step());
    CHECK(Is(rig.Ask(), State::Drawn, ErrorCode::OutOfMemory) && rig.Ask().IsSettled());
    rig.resources.refusedLod = NoLod;
    REQUIRE(rig.Step());
    CHECK(Is(rig.Ask(), State::Drawn));
}

// 앞 모습의 LOD가 모자란 채로 새 모습을 준비하지 못하면 기다리지 않는다: 앞 모습의 LOD는 더
// 준비하지 않으므로 lodsPending이 끝나지 않는다. 할당을 차례로 실패시켜 그 자리를 모두 지난다.
TEST(WorldIntegration_PrimitiveReadinessGroupReplacementFails) {
    uint32 failures = 0;
    bool ended = false;
    for (uint64 attempt = 1; attempt <= MaxFailedAttempts && !ended; ++attempt) {
        ReadyGroupRig rig;
        rig.resources.waitingLod = 2;
        rig.resources.Ensure(ReadySecondMaterial).state = MaterialRenderState::Ready;
        REQUIRE(rig.AddGroup() && rig.Step() && rig.Step());
        CHECK(rig.Ask().state == State::Drawn && rig.Ask().lodsPending);

        REQUIRE(rig.Reload(ReadySecondMaterial));
        ended = !rig.FailingFrame(attempt);
        const RenderPrimitiveReadiness ready = rig.Ask();
        CHECK(ready.state == State::Drawn);
        CHECK(ready.IsSettled() == (ready.error != ErrorCode::None));
        failures += ready.error == ErrorCode::OutOfMemory ? 1u : 0u;

        rig.resources.waitingLod = NoLod;
        REQUIRE(rig.Run(RecoveryFrames));
        CHECK(Is(rig.Ask(), State::Drawn));
    }

    CHECK(ended && failures != 0);
}

// null과 지운 id는 장면에 없다. 장면에 없는 것은 끝난 것으로 보지 않는다.
TEST(WorldIntegration_PrimitiveReadinessUnknownId) {
    ReadyRig rig;
    REQUIRE(rig.Add() && rig.Step());
    RenderPrimitiveId id;
    REQUIRE(rig.world->With<MeshComponent>(rig.component, [&id](MeshComponent& mesh) noexcept {
        id.slot = mesh.RenderPrimitiveSlot();
    }));
    CHECK(Is(rig.scene->PrimitiveReadiness(id), State::Drawn));
    CHECK(Is(rig.scene->PrimitiveReadiness(RenderPrimitiveId{}), State::NotInScene));
    CHECK(Is(rig.scene->PrimitiveReadiness(RenderPrimitiveId{SlotHandle{100000, 1}}),
             State::NotInScene));
    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Step());
    CHECK(Is(rig.scene->PrimitiveReadiness(id), State::NotInScene));
    CHECK(!rig.scene->PrimitiveReadiness(id).IsSettled());
}

// 실행 중 만든 메시와 입자 행은 렌더러가 받아들이면 그려진다.
TEST(WorldIntegration_PrimitiveReadinessRuntimeMeshAndParticles) {
    scene_mesh_test_support::RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    REQUIRE(scene.SetMesh(scene_mesh_test_support::MakeQuad(10.0f, 10.0f)));
    render::RenderLocalBounds bounds;
    bounds.extent = Vec3d(1.0, 1.0, 1.0);
    bounds.sphereRadius = 2.0;
    const ObjectHandle host = scene.Spawn(*scene.rig.world);
    REQUIRE(!host.IsNull());
    const auto particles = scene.rig.scene->AddParticlePrimitive(host, bounds);
    REQUIRE(particles);
    CHECK(Is(scene.rig.scene->PrimitiveReadiness(particles.Value()), State::Waiting));
    for (const bool accepted : {false, true}) {
        REQUIRE(scene.Build() != nullptr);
        scene.rig.connection->Commit(accepted);
        const State expected = accepted ? State::Drawn : State::Waiting;
        CHECK(Is(ReadinessOf(scene.rig, scene.component), expected));
        CHECK(Is(scene.rig.scene->PrimitiveReadiness(particles.Value()), expected));
    }

    scene.rig.scene->RemovePrimitive(particles.Value());
}

} // namespace rocks::test
