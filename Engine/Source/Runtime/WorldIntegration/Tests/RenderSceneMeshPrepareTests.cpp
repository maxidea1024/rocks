#include "MeshLodTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <RenderData/RenderMeshPrepare.h>
#include <TestSupport/Test.h>

// 메시를 바꾸기 전에 렌더러에 준비를 맡기는 시험이다(Docs/Design/EngineRuntime 30.9.7절 ML5b).
// 렌더러 대신 시험이 요청을 받아 두고 끝낸다.
namespace rocks::test {

namespace render_scene_mesh_prepare_tests_file {

using namespace rocks::test::mesh_lod_test_support;

constexpr AssetId PrepareSecondMaterial{Guid{0x5250524500000000ull, 1}};
// 끝난 준비를 다시 요청하는 간격과, 경로 추적에서 쥐는 상한이다(Prepare 수).
constexpr int32 RenewInterval = 30;
constexpr int32 HeldLimit = 120;

struct PrepareRig : LodRig {
    // 받은 요청 하나다.
    struct Request {
        render::RenderInstanceId id;
        render::RenderMeshId mesh;
        usize sections = 0;
        bool hasNullMaterial = false;
        SharedPtr<render::RenderMeshPrepareSource> source;
    };

    // 정적 메시 하나를 그린다. LOD는 고정 LOD로 바꾼다.
    bool Show() noexcept {
        Look(StaticDistances[0]);
        return Begin() && AddStatic() && Force(component, 0) && Step() && Waits(2) &&
               Remember(component, instance);
    }

    // 메시를 하나 더 놓는다.
    bool ShowSecond() noexcept {
        const ObjectHandle first = component;
        ObjectHandle actor;
        second = AddMesh(actor);
        component = second;
        const bool applied = !second.IsNull() && ApplyMesh(MeshInfo());
        component = first;
        return applied && Force(second, 0) && Step() && Step() && Remember(second, secondInstance);
    }

    bool Force(ObjectHandle mesh, int32 lod) noexcept {
        return IsTrue(
            world->With<StaticMeshComponent>(mesh, [lod](StaticMeshComponent& value) noexcept {
                return value.SetForcedLodModel(lod + 1).IsOk();
            }));
    }

    bool Remember(ObjectHandle mesh, render::RenderInstanceId& out) const noexcept {
        for (const render::RenderInstanceId id : added) {
            const Optional<ObjectHandle> found = scene->FindComponent(id);
            if (found.HasValue() && found.Value() == mesh) {
                out = id;
                return true;
            }
        }

        return false;
    }

    // packet을 만든다. 보내기 전이다. 요청은 받아 둔다.
    bool Build() noexcept {
        RenderSceneFrame frame;
        swaps = 0;
        sent = 0;
        pendingLoads = 0;
        if (!ViewFrame(frame)) {
            return false;
        }

        const render::SceneChangeList& changes = Changes(frame);
        for (const render::RenderInstanceAdd& add : changes.adds) {
            if (!added.TryPushBack(add.id)) {
                return false;
            }
        }

        swaps = changes.meshUpdates.Size();
        sent = changes.meshPrepares.Size();
        rebuilds = changes.removes.Size();
        pendingLoads = changes.pendingLoads;
        for (const render::RenderInstanceMeshPrepare& prepare : changes.meshPrepares) {
            Request request;
            request.id = prepare.id;
            request.mesh = prepare.mesh;
            request.sections = prepare.sectionMaterials.Size();
            for (const render::RenderMaterialId material : prepare.sectionMaterials) {
                request.hasNullMaterial = request.hasNullMaterial || material.IsNull();
            }

            request.source = prepare.source;
            if (!prepare.source || !requests.TryPushBack(Move(request))) {
                return false;
            }
        }

        return true;
    }

    bool Step() noexcept {
        const bool built = Build();
        connection->Commit(built);
        return built;
    }

    // 아무것도 바꾸지 않고 요청도 하지 않는 프레임이 count번 이어지는지다.
    bool Waits(int32 count) noexcept {
        for (int32 round = 0; round < count; ++round) {
            if (!Step() || swaps != 0 || sent != 0 || rebuilds != 0) {
                return false;
            }
        }

        return true;
    }

    bool Draws(render::RenderInstanceId id, uint32 lod) const noexcept {
        return scene->FindInstanceLod(id) == lod;
    }

    Array<render::RenderInstanceId> added{allocator};
    Array<Request> requests{allocator};
    ObjectHandle second{};
    render::RenderInstanceId instance;
    render::RenderInstanceId secondInstance;
    // 마지막 packet의 교체, 요청, 제거, 적재 중인 것의 수다.
    usize swaps = 0;
    usize sent = 0;
    usize rebuilds = 0;
    uint32 pendingLoads = 0;
};

} // namespace render_scene_mesh_prepare_tests_file

using namespace render_scene_mesh_prepare_tests_file;

// 새 메시와 머티리얼을 한 번 요청하고, 끝날 때까지 앞 LOD를 그린다. 실패로 끝나도 바꾼다. 준비만
// 기다리는 물체는 적재 중이 아니다.
TEST(WorldIntegration_MeshPrepareComesBeforeSwap) {
    for (const bool fails : {false, true}) {
        PrepareRig rig;
        REQUIRE(rig.Show() && rig.Force(rig.component, 1) && rig.Step());
        REQUIRE(rig.sent == 1 && rig.swaps == 0 && rig.rebuilds == 0);
        CHECK(rig.requests[0].id == rig.instance && !rig.requests[0].mesh.IsNull());
        CHECK(rig.requests[0].sections == 1 && !rig.requests[0].hasNullMaterial);
        CHECK(rig.pendingLoads == 0 && rig.scene->PendingPrimitives() == 0);
        CHECK(rig.Waits(5) && rig.Draws(rig.instance, 0));

        if (fails) {
            rig.requests[0].source->Fail(ErrorCode::InvalidArgument);
        } else {
            rig.requests[0].source->Finish();
        }

        REQUIRE(rig.Step());
        CHECK(rig.swaps == 1 && rig.sent == 0 && rig.Draws(rig.instance, 1));
        CHECK(rig.Waits(3) && rig.Users(MeshAsset) == 1);
    }
}

// 거부된 packet의 요청은 렌더러가 받지 못했다. 다음 packet에 새로 싣고, 그것을 기다린다.
TEST(WorldIntegration_MeshPrepareResendsAfterReject) {
    PrepareRig rig;
    REQUIRE(rig.Show() && rig.Force(rig.component, 1));
    REQUIRE(rig.Build() && rig.sent == 1);
    rig.connection->Commit(false);
    rig.requests.Clear();
    REQUIRE(rig.Step() && rig.requests.Size() == 1);
    CHECK(rig.swaps == 0 && rig.Waits(3));
    rig.requests[0].source->Finish();
    REQUIRE(rig.Step());
    CHECK(rig.swaps == 1);

    // 교체가 거부되면 준비는 끝난 채다. 다시 요청하지 않는다.
    REQUIRE(rig.Force(rig.component, 2) && rig.Step() && rig.requests.Size() == 2);
    rig.requests[1].source->Finish();
    REQUIRE(rig.Build() && rig.swaps == 1);
    rig.connection->Commit(false);
    REQUIRE(rig.Step());
    CHECK(rig.swaps == 1 && rig.sent == 0 && rig.Draws(rig.instance, 2));
}

// 더 기다리지 않게 되면 메시와 머티리얼을 놓기 전에 거둔다. 렌더러는 기다리는 요청의 메시를 쥐고
// 있어, 거두지 않으면 그 메시의 제거를 거부한다.
TEST(WorldIntegration_MeshPrepareCancels) {
    enum class Reason : uint8 {
        Destroyed,
        Returned,
        OtherLod,
        Rebuilt,
        NoViews,
        Detached
    };
    for (const Reason reason : {Reason::Destroyed, Reason::Returned, Reason::OtherLod,
                                Reason::Rebuilt, Reason::NoViews, Reason::Detached}) {
        PrepareRig rig;
        REQUIRE(rig.Show() && rig.Force(rig.component, 1) && rig.Step());
        REQUIRE(rig.requests.Size() == 1 && rig.requests[0].source->IsWaiting());
        switch (reason) {
        case Reason::Destroyed:
            REQUIRE(rig.world->DestroyComponent(rig.component));
            break;
        case Reason::Returned:
            REQUIRE(rig.Force(rig.component, 0));
            break;
        case Reason::OtherLod:
            REQUIRE(rig.Force(rig.component, 2));
            break;
        case Reason::Rebuilt:
            REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
                return mesh.MarkSystemStateDirty(SystemStateKind::Render).IsOk();
            }));
            break;
        case Reason::NoViews:
            rig.viewCount = 0;
            // 이 프레임까지는 앞 프레임의 view가 있다.
            REQUIRE(rig.Waits(1) && rig.requests[0].source->IsWaiting());
            break;
        case Reason::Detached:
            REQUIRE(rig.scene->AttachConnection(nullptr));
            CHECK(!rig.requests[0].source->IsWaiting());
            continue;
        }

        REQUIRE(rig.Build());
        // 교체를 실은 packet은 새 메시를 쓰므로 받아들여진 뒤에 거둔다.
        CHECK(rig.requests[0].source->IsWaiting() == (reason == Reason::NoViews));
        CHECK(rig.swaps == (reason == Reason::NoViews ? 1u : 0u));
        CHECK(rig.sent == (reason == Reason::OtherLod ? 1u : 0u));
        CHECK(rig.rebuilds == (reason == Reason::Rebuilt || reason == Reason::Destroyed ? 1u : 0u));
        rig.connection->Commit(true);
        CHECK(!rig.requests[0].source->IsWaiting());
        if (reason == Reason::OtherLod) {
            CHECK(rig.requests[1].source->IsWaiting() &&
                  rig.requests[1].mesh != rig.requests[0].mesh);
            rig.requests[1].source->Finish();
        }

        REQUIRE(rig.Run(3));
        CHECK(rig.Users(MeshAsset) == (reason == Reason::Destroyed ? 0 : 1));
        CHECK(rig.scene->PendingPrimitives() == 0);
    }
}

// 기다리는 동안 실패했던 머티리얼이 살아나면 그 머티리얼로 새로 요청한다.
TEST(WorldIntegration_MeshPrepareFollowsRecoveredMaterial) {
    PrepareRig rig;
    rig.resources.twoSectionLod = 1;
    rig.resources.Ensure(PrepareSecondMaterial).state = MaterialRenderState::Failed;
    REQUIRE(rig.Show());
    StaticMeshLoadInfo info = rig.MeshInfo();
    info.materialSlotCount = 2;
    REQUIRE(info.renderSlotMaterials.TryPushBack(PrepareSecondMaterial));
    rig.added.Clear();
    REQUIRE(rig.ApplyMesh(info) && rig.Step() && rig.Remember(rig.component, rig.instance));
    REQUIRE(rig.Force(rig.component, 1) && rig.Step() && rig.requests.Size() == 1);
    CHECK(rig.requests[0].sections == 2 && rig.requests[0].hasNullMaterial);

    rig.resources.Ensure(PrepareSecondMaterial).state = MaterialRenderState::Ready;
    rig.resources.listedMaterials[0] = PrepareSecondMaterial;
    REQUIRE(rig.Step() && rig.requests.Size() == 2);
    CHECK(!rig.requests[0].source->IsWaiting() && rig.swaps == 0);
    CHECK(rig.requests[1].id == rig.instance && !rig.requests[1].hasNullMaterial);
    rig.requests[1].source->Finish();
    REQUIRE(rig.Step());
    CHECK(rig.swaps == 1 && rig.Draws(rig.instance, 1));
}

// 경로 추적 view는 메시가 바뀔 때마다 쌓은 그림을 버린다. 기다리는 것이 모두 끝날 때 한 packet에
// 보낸다. 먼저 끝난 것은 렌더러가 놓지 않게 다시 요청하고, 그 답은 기다리지 않는다.
TEST(WorldIntegration_MeshPrepareGathersForPathTracing) {
    PrepareRig rig;
    rig.renderMode = render::RenderMode::PathTracing;
    REQUIRE(rig.Show() && rig.ShowSecond());
    REQUIRE(rig.Force(rig.component, 1) && rig.Force(rig.second, 2) && rig.Step());
    REQUIRE(rig.requests.Size() == 2);
    const usize first = rig.requests[0].id == rig.instance ? 0u : 1u;
    const render::RenderMeshId mesh = rig.requests[first].mesh;
    CHECK(rig.requests[1 - first].id == rig.secondInstance);
    rig.requests[first].source->Finish();
    // 끝난 것을 본 프레임부터 센다.
    REQUIRE(rig.Waits(RenewInterval - 1));
    REQUIRE(rig.Step() && rig.requests.Size() == 3);
    CHECK(rig.swaps == 0 && rig.requests[2].id == rig.instance && rig.requests[2].mesh == mesh);
    REQUIRE(rig.Waits(RenewInterval - 1));
    REQUIRE(rig.Step() && rig.requests.Size() == 4 && rig.swaps == 0);

    rig.requests[1 - first].source->Finish();
    REQUIRE(rig.Step());
    CHECK(rig.swaps == 2 && rig.sent == 0);
    CHECK(rig.Draws(rig.instance, 1) && rig.Draws(rig.secondInstance, 2));
    for (const PrepareRig::Request& request : rig.requests) {
        CHECK(!request.source->IsWaiting());
    }
}

// 다시 요청하는 packet을 만들지 못해도 렌더러가 쥔 앞 요청을 거둔다. 거두지 않으면 앞 LOD로
// 돌아간 뒤 렌더러가 그 메시의 제거를 거부한다.
TEST(WorldIntegration_MeshPrepareCancelsRenewalOfFailedPacket) {
    uint64 attempt = 1;
    bool lostPacket = false;
    for (bool failed = true; failed && attempt < MaxFailedAttempts; ++attempt) {
        PrepareRig rig;
        rig.renderMode = render::RenderMode::PathTracing;
        REQUIRE(rig.Show() && rig.ShowSecond());
        REQUIRE(rig.Force(rig.component, 1) && rig.Force(rig.second, 2) && rig.Step());
        REQUIRE(rig.requests.Size() == 2);
        const usize first = rig.requests[0].id == rig.instance ? 0u : 1u;
        rig.requests[first].source->Finish();
        REQUIRE(rig.Waits(RenewInterval - 1));
        REQUIRE(rig.Step() && rig.requests.Size() == 3 && rig.requests[2].source->IsWaiting());
        REQUIRE(rig.Waits(RenewInterval - 1));

        RenderSceneFrame frame;
        failed = rig.FailingFrame(attempt, frame);
        lostPacket = lostPacket || frame.packets.IsEmpty();
        REQUIRE(rig.Force(rig.component, 0) && rig.Force(rig.second, 0) && rig.Step());
        for (const PrepareRig::Request& request : rig.requests) {
            CHECK(!request.source->IsWaiting());
        }

        REQUIRE(rig.Run(RecoveryFrames));
        CHECK(rig.Draws(rig.instance, 0) && rig.Draws(rig.secondInstance, 0));
        // 두 메시가 LOD 0 하나를 함께 쓴다. 바꾸려던 LOD들은 놓았다.
        CHECK(rig.Users(MeshAsset) == 1);
    }

    CHECK(lostPacket && attempt < MaxFailedAttempts);
}

// 하나가 끝나지 않아도 상한 뒤에는 끝난 것만 바꾼다. 남은 것은 끝나면 바로 바뀐다.
TEST(WorldIntegration_MeshPrepareHoldsForALimitedTime) {
    PrepareRig rig;
    rig.renderMode = render::RenderMode::PathTracing;
    REQUIRE(rig.Show() && rig.ShowSecond());
    REQUIRE(rig.Force(rig.component, 1) && rig.Force(rig.second, 1) && rig.Step());
    REQUIRE(rig.requests.Size() == 2);
    const usize first = rig.requests[0].id == rig.instance ? 0u : 1u;
    rig.requests[first].source->Finish();
    for (int32 round = 0; round < HeldLimit; ++round) {
        REQUIRE(rig.Step() && rig.swaps == 0);
    }

    REQUIRE(rig.Step());
    CHECK(rig.swaps == 1 && rig.Draws(rig.instance, 1) && rig.Draws(rig.secondInstance, 0));
    CHECK(rig.Waits(3));
    rig.requests[1 - first].source->Finish();
    REQUIRE(rig.Step());
    CHECK(rig.swaps == 1 && rig.Draws(rig.secondInstance, 1));
}

// 경로 추적 view가 없으면 서로 기다리지 않는다.
TEST(WorldIntegration_MeshPrepareSwapsAloneWithoutPathTracing) {
    PrepareRig rig;
    REQUIRE(rig.Show() && rig.ShowSecond());
    REQUIRE(rig.Force(rig.component, 1) && rig.Force(rig.second, 1) && rig.Step());
    REQUIRE(rig.requests.Size() == 2);
    const usize first = rig.requests[0].id == rig.instance ? 0u : 1u;
    rig.requests[first].source->Finish();
    REQUIRE(rig.Step());
    CHECK(rig.swaps == 1 && rig.Draws(rig.instance, 1) && rig.Draws(rig.secondInstance, 0));
}

// 요청을 만드는 프레임의 어느 할당이 실패해도 다음 프레임들이 바꾸고, 잡은 것을 남기지 않는다.
TEST(WorldIntegration_MeshPrepareRecoversFromAllocationFailure) {
    uint64 attempt = 1;
    for (bool failed = true; failed && attempt < MaxFailedAttempts; ++attempt) {
        LodRig rig;
        REQUIRE(rig.ShowStatic() && rig.MoveCamera(StaticDistances[1]));
        failed = rig.FailingFrame(attempt);
        REQUIRE(rig.Run(RecoveryFrames));
        CHECK(rig.scene->LivePrimitives() == 1 && rig.scene->PendingPrimitives() == 0);
        CHECK(rig.Users(MeshAsset) == 1 && rig.resources.lastMeshKey.lod == 1);
        CHECK(rig.StaysFor(2));
    }

    CHECK(attempt > 2 && attempt < MaxFailedAttempts);
}

} // namespace rocks::test
