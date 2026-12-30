#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshRenderDesc.h>

// 스플라인 메시가 장면 packet으로 나가는 규칙의 시험이다(Docs/Design/Renderer 56.9절, 56.11절 시험
// 7): 렌더 상태, 제자리 갱신, 메시 바꿈, 거부된 packet, 앞 인스턴스.
namespace rocks::test {

namespace render_scene_spline_mesh_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr AssetId SplineReplacementMaterial{Guid{0x5253534d00000000ull, 1}};

// 스플라인 메시 하나를 그리는 장면이다. 받아들인 packet을 렌더러처럼 적용한다.
struct SplineRig : SceneRig {
    bool Show() noexcept {
        if (!Begin()) {
            return false;
        }

        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        auto spawned = world->SpawnActor<SceneActor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = world->AddComponent<SplineMeshComponent>(actor);
        if (!added) {
            return false;
        }

        // Static(기본값)은 게임이 시작된 뒤 메시를 바꾸지 못한다.
        component = added.Value();
        return Edit([](SplineMeshComponent& mesh) noexcept {
                   mesh.SetMobility(ComponentMobility::Movable);
                   return true;
               }) &&
               SetTestMesh(*world, allocator, component, MaterialAsset) && Reload(MaterialAsset) &&
               Bend(400.0) && Step() && !instance.slot.IsNull() && Matches();
    }

    template <class Function>
    bool Edit(Function&& function) noexcept {
        return IsTrue(world->With<SplineMeshComponent>(component, function));
    }

    // 100 cm 메시의 사본을 다시 넣는다(머티리얼이 바뀌면 새 프리미티브를 기다린다).
    bool Reload(AssetId material, bool hasPolyte = false) noexcept {
        return Edit([&](SplineMeshComponent& mesh) noexcept {
            StaticMeshLoadInfo info(allocator);
            info.materialSlotCount = 1;
            info.renderLodCount = MeshLodCount;
            if (!info.lodScreenSizes.TryAppend(lodScreenSizes)) {
                return false;
            }

            info.hasPolyte = hasPolyte;
            info.bounds.origin = Vec3d(50.0, 0.0, 0.0);
            info.bounds.boxExtent = Vec3d(50.0, 20.0, 5.0);
            info.bounds.sphereRadius = info.bounds.boxExtent.Length();
            info.sourceBounds = info.bounds;
            return info.renderSlotMaterials.TryPushBack(material).IsOk() &&
                   mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        });
    }

    // 끝을 x = length로 옮긴다.
    bool Bend(double length) noexcept {
        return Edit([length](SplineMeshComponent& mesh) noexcept {
            return mesh.SetEndPosition(Vec3d(length, 0.0, 60.0)).IsOk();
        });
    }

    bool Step(bool accepted = true) noexcept {
        if (!Frame(frame)) {
            return false;
        }

        const bool applied = !accepted || Receive();
        connection->Commit(accepted);
        return applied;
    }

    // 카메라 하나를 camera에 두고 packet 하나를 만들어 받아들인다. LOD는 앞 프레임의 view로 고른다.
    bool StepFrom(const Vec3d& camera) noexcept {
        (void)arena.Reset();
        if (!world->Tick(1.0 / 60.0)) {
            return false;
        }

        connection->Update();
        Vec3d location = camera;
        const auto fill = [](void* user, World&, Span<render::ViewDesc> out) noexcept -> uint32 {
            render::ViewDesc& view = out[0];
            view.id = render::ViewId{SlotHandle{0, 1}};
            view.cameraLocation = *static_cast<const Vec3d*>(user);
            view.horizontalFov = math::Pi<double> * 0.5;
            view.renderSize = IntVec2(1000, 1000);
            view.bufferSize = IntVec2(1000, 1000);
            view.outputSize = IntVec2(1000, 1000);
            return 1;
        };
        if (!connection->BuildFrame(arena, fill, &location, frame)) {
            return false;
        }

        const bool applied = Receive();
        connection->Commit(true);
        return applied;
    }

    bool Receive() noexcept {
        for (const render::RenderInstanceId removed : Changes().removes) {
            if (!(removed == instance)) {
                return false;
            }

            instance = render::RenderInstanceId{};
        }

        for (const render::RenderInstanceAdd& added : Changes().adds) {
            if (!instance.slot.IsNull() ||
                added.desc.kind != render::RenderInstanceKind::SplineMesh) {
                return false;
            }

            instance = added.id;
            shown = added.desc.splineMesh;
            bounds = added.desc.localBounds;
        }

        // 메시를 바꿔도 행의 곡선은 그대로다.
        for (const render::RenderInstanceMeshUpdate& update : Changes().meshUpdates) {
            if (instance.slot.IsNull() || !(update.id == instance)) {
                return false;
            }
        }

        for (const render::RenderSplineMeshUpdate& update : Changes().splineMeshUpdates) {
            if (instance.slot.IsNull() || !(update.id == instance)) {
                return false;
            }

            shown = update.splineMesh;
            bounds = update.localBounds;
        }

        return true;
    }

    // 장면의 곡선과 상자가 컴포넌트의 지금 값인가다.
    bool Matches() noexcept {
        return Edit([this](SplineMeshComponent& mesh) noexcept {
            const SplineMeshCurve curve = mesh.Curve();
            const render::RenderLocalBounds bent = SplineMeshRenderBounds(curve);
            return shown == SplineMeshRenderDesc(curve) && bounds.center == bent.center &&
                   bounds.extent == bent.extent && bounds.sphereRadius == bent.sphereRadius;
        });
    }

    const render::SceneChangeList& Changes() const noexcept {
        return frame.packets[0].changes;
    }

    bool KeepsInstance() const noexcept {
        return Changes().adds.IsEmpty() && Changes().removes.IsEmpty() &&
               Changes().meshUpdates.IsEmpty();
    }

    ObjectHandle actor{};
    ObjectHandle component{};
    RenderSceneFrame frame;
    render::RenderInstanceId instance;
    render::RenderSplineMeshDesc shown;
    render::RenderLocalBounds bounds;
    // Reload가 넣는 LOD마다의 화면 크기다. 비면 자동으로 고르지 않는다.
    Span<const float> lodScreenSizes;
};

} // namespace render_scene_spline_mesh_tests_file

using namespace render_scene_spline_mesh_tests_file;

// 추가에 곡선과 휜 상자를 싣고, 곡선을 바꾸면 인스턴스를 그대로 두고 값만 보낸다.
TEST(WorldIntegration_RenderSceneSplineMeshBendsInPlace) {
    SplineRig rig;
    REQUIRE(rig.Show());
    CHECK(rig.Changes().splineMeshUpdates.IsEmpty());
    CHECK(rig.shown.endPosition.x == 400.0f && rig.shown.meshRange == 100.0f);
    CHECK(rig.bounds.extent.x > 150.0);

    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().splineMeshUpdates.IsEmpty());

    REQUIRE(rig.Bend(500.0));
    REQUIRE(rig.Bend(600.0));
    CHECK(rig.Edit([](SplineMeshComponent& mesh) noexcept {
        return mesh.HasSystemState(SystemStateKind::Render);
    }));
    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().transforms.IsEmpty());
    REQUIRE(rig.Changes().splineMeshUpdates.Size() == 1);
    CHECK(rig.shown.endPosition.x == 600.0f && rig.Matches());
    REQUIRE(rig.Step());
    CHECK(rig.Changes().splineMeshUpdates.IsEmpty());

    // 같은 값이면 아무것도 보내지 않는다. 나중에 반영할 값은 UpdateMesh 뒤에 한 번 보낸다.
    REQUIRE(rig.Bend(600.0) && rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().splineMeshUpdates.IsEmpty());
    REQUIRE(rig.Edit([](SplineMeshComponent& mesh) noexcept {
        return mesh.SetStartRoll(0.5, SplineMeshUpdate::Later).IsOk() &&
               mesh.SetEndScale(Vec2d(2.0, -1.0), SplineMeshUpdate::Later).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.Changes().splineMeshUpdates.IsEmpty());
    REQUIRE(rig.Edit([](SplineMeshComponent& mesh) noexcept {
        mesh.UpdateMesh();
        return true;
    }));
    REQUIRE(rig.Step());
    REQUIRE(rig.KeepsInstance() && rig.Changes().splineMeshUpdates.Size() == 1);
    CHECK(rig.shown.startRoll == 0.5f && rig.shown.endScale.y == -1.0f && rig.Matches());

    // 움직임과 함께 바꾸면 둘 다 나간다.
    REQUIRE(rig.Bend(700.0) && rig.Edit([](SplineMeshComponent& mesh) noexcept {
        return mesh.SetRelativeLocation(Vec3d(0.0, 40.0, 0.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().transforms.Size() == 1);
    CHECK(rig.Changes().splineMeshUpdates.Size() == 1 && rig.Matches());
}

// 정적 메시 곁에서는 종류가 섞이지 않는다.
TEST(WorldIntegration_RenderSceneSplineMeshBesideStaticMesh) {
    SplineRig rig;
    REQUIRE(rig.Show());
    ObjectHandle other;
    REQUIRE(!rig.AddMesh(other).IsNull());
    REQUIRE(rig.Bend(450.0));
    REQUIRE(rig.Frame(rig.frame));
    REQUIRE(rig.Changes().adds.Size() == 1 && rig.Changes().splineMeshUpdates.Size() == 1);
    CHECK(rig.Changes().adds[0].desc.kind == render::RenderInstanceKind::StaticMesh);
    CHECK(rig.Changes().splineMeshUpdates[0].id == rig.instance);
    rig.connection->Commit(true);
}

// 거부된 추가는 지금 곡선을 싣고 다시 나가고, 거부된 갱신은 마지막 곡선으로 다시 나간다.
TEST(WorldIntegration_RenderSceneSplineMeshResendsRejected) {
    SplineRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.Bend(500.0) && rig.Step(false));
    CHECK(rig.Changes().splineMeshUpdates.Size() == 1);
    REQUIRE(rig.Step());
    REQUIRE(rig.KeepsInstance() && rig.Changes().splineMeshUpdates.Size() == 1);
    CHECK(rig.Matches());

    REQUIRE(rig.Bend(550.0) && rig.Step(false) && rig.Bend(560.0) && rig.Step());
    CHECK(rig.Changes().splineMeshUpdates.Size() == 1);
    CHECK(rig.shown.endPosition.x == 560.0f && rig.Matches());
    REQUIRE(rig.Step());
    CHECK(rig.Changes().splineMeshUpdates.IsEmpty());

    // 숨겼다 보이는 추가가 거부된 사이에 바꾼 곡선은 다음 추가에 실린다.
    const auto show = [&rig](bool visible) noexcept {
        return rig.Edit([visible](SplineMeshComponent& mesh) noexcept {
            mesh.SetVisibility(visible);
            return true;
        });
    };
    REQUIRE(show(false) && rig.Step() && rig.instance.slot.IsNull());
    REQUIRE(rig.Bend(610.0) && rig.Step());
    CHECK(rig.Changes().splineMeshUpdates.IsEmpty());
    REQUIRE(show(true) && rig.Step(false));
    CHECK(rig.Changes().adds.Size() == 1);
    REQUIRE(rig.Bend(620.0) && rig.Step());
    REQUIRE(rig.Changes().adds.Size() == 1);
    CHECK(rig.shown.endPosition.x == 620.0f && rig.Matches());
    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().splineMeshUpdates.IsEmpty());
}

// 새 머티리얼을 기다리는 동안 아직 그려지는 앞 인스턴스가 지금 곡선을 받는다.
TEST(WorldIntegration_RenderSceneSplineMeshBendsWhileWaiting) {
    SplineRig rig;
    REQUIRE(rig.Show());
    const render::RenderInstanceId first = rig.instance;
    REQUIRE(rig.Reload(SplineReplacementMaterial) && rig.Step());
    CHECK(rig.KeepsInstance() && rig.scene->PendingPrimitives() == 1);
    REQUIRE(rig.Bend(800.0) && rig.Step());
    REQUIRE(rig.KeepsInstance() && rig.Changes().splineMeshUpdates.Size() == 1);
    CHECK(rig.instance == first && rig.Matches());

    rig.resources.Ensure(SplineReplacementMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Step());
    REQUIRE(rig.Changes().adds.Size() == 1 && rig.Changes().removes.Size() == 1);
    CHECK(rig.Changes().splineMeshUpdates.IsEmpty());
    CHECK(!(rig.instance == first) && rig.Matches());
}

// 메시 사본이 없으면 곡선을 맞출 길이가 없다. 틀린 곡선을 보내지 않고, 사본이 오면 지금 곡선이다.
TEST(WorldIntegration_RenderSceneSplineMeshWaitsForTheMeshInfo) {
    SplineRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.Edit([](SplineMeshComponent& mesh) noexcept {
        mesh.ClearLoadedMeshInfo();
        return true;
    }));
    REQUIRE(rig.Bend(720.0) && rig.Step());
    CHECK(rig.Changes().splineMeshUpdates.IsEmpty());
    REQUIRE(rig.Reload(MaterialAsset) && rig.Step() && rig.Step());
    CHECK(rig.shown.endPosition.x == 720.0f && rig.Matches());
}

// Polyte 데이터가 있는 메시만 culling 값을 재고, 곡선을 바꾸면 다시 잰다.
TEST(WorldIntegration_RenderSceneSplineMeshPolyteValues) {
    SplineRig rig;
    REQUIRE(rig.Show());
    CHECK(rig.shown.polyteMaxStretch == 1.0f && rig.shown.polyteBulge == 0.0f);
    REQUIRE(rig.Reload(MaterialAsset, true) && rig.Step() && rig.Step());
    const float stretch = rig.shown.polyteMaxStretch;
    // 100 cm 메시를 400 cm로 늘인 곡선이다.
    CHECK(stretch >= 4.0f && rig.shown.polyteBulge > 0.0f);
    REQUIRE(rig.Bend(800.0) && rig.Step());
    REQUIRE(rig.Changes().splineMeshUpdates.Size() == 1);
    CHECK(rig.shown.polyteMaxStretch > stretch * 1.5f);
}

// 주 pass의 최대 거리는 따로 보낸다. 장면에 가상 텍스처가 있을 때만 렌더러가 지킨다
// (Docs/Design/VirtualTexture 8.1절).
TEST(WorldIntegration_RenderSceneSplineMeshVirtualTextureDrawDistance) {
    SplineRig rig;
    REQUIRE(rig.Show());
    SystemAllocator allocator;
    SoftObjectRef<Object> texture(allocator);
    REQUIRE(texture.TryAssign(AssetId{Guid{0x5654, 1}}, StringView()));
    REQUIRE(rig.Edit([](SplineMeshComponent& mesh) noexcept {
        CHECK(!mesh.SetVirtualTextureMainPassMaxDrawDistance(-1.0f));
        CHECK(mesh.VirtualTextureMainPassMaxDrawDistance() == 0.0f);
        return mesh.SetVirtualTextureMainPassMaxDrawDistance(3000.0f).IsOk();
    }));
    REQUIRE(rig.Edit([&texture](SplineMeshComponent& mesh) noexcept {
        return mesh.SetVirtualTextures(Span<const SoftObjectRef<Object>>(&texture, 1)).IsOk() &&
               mesh.SetDesiredMaxDrawDistance(8000.0f).IsOk();
    }));
    REQUIRE(rig.Step() && rig.Changes().adds.Size() == 1);
    const render::RenderInstanceDesc& sent = rig.Changes().adds[0].desc;
    CHECK(sent.maxDrawDistance == 8000.0);
    CHECK(sent.virtualTexture.textures.Size() == 1);
    CHECK(sent.virtualTexture.mainPassMaxDrawDistance == 3000.0);
}

// 화면 크기로 LOD를 고른다. 카메라와 컴포넌트가 그대로여도 곡선이 길어지면 다시 고른다.
TEST(WorldIntegration_RenderSceneSplineMeshSelectsLod) {
    constexpr float ScreenSizes[MeshLodCount] = {1.0f, 0.5f, 0.25f};
    const Vec3d camera(0.0, -1000.0, 0.0);
    SplineRig rig;
    REQUIRE(rig.Show());
    rig.lodScreenSizes = ScreenSizes;
    // 고르고, 준비를 요청하고, 바꾸는 프레임이다.
    REQUIRE(rig.Reload(MaterialAsset) && rig.StepFrom(camera) && rig.StepFrom(camera));
    REQUIRE(rig.StepFrom(camera) && rig.StepFrom(camera));
    CHECK(rig.KeepsInstance() && rig.scene->FindInstanceLod(rig.instance) == 2u);

    REQUIRE(rig.Bend(4000.0) && rig.StepFrom(camera) && rig.StepFrom(camera));
    CHECK(rig.scene->FindInstanceLod(rig.instance) == 0u && rig.Matches());
    REQUIRE(rig.StepFrom(camera));
    CHECK(rig.KeepsInstance());
}

// LOD만 바뀌면 행에 있는 곡선을 다시 보내지 않는다. 바꾸는 packet에서 휜 곡선은 한 번 나가고,
// 거부되면 다시 나간다.
TEST(WorldIntegration_RenderSceneSplineMeshSwapKeepsCurve) {
    const auto force = [](int32 lod) noexcept {
        return [lod](SplineMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(lod + 1).IsOk();
        };
    };
    SplineRig rig;
    REQUIRE(rig.Show());
    const render::RenderInstanceId first = rig.instance;
    REQUIRE(rig.Edit(force(1)) && rig.Step());
    REQUIRE(rig.Changes().meshUpdates.Size() == 1);
    CHECK(rig.Changes().adds.IsEmpty() && rig.Changes().splineMeshUpdates.IsEmpty());
    CHECK(rig.Matches() && rig.scene->FindInstanceLod(first) == 1u);

    REQUIRE(rig.Edit(force(2)) && rig.Bend(900.0));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Step(accepted));
        CHECK(rig.Changes().meshUpdates.Size() == 1 && rig.Changes().adds.IsEmpty());
        CHECK(rig.Changes().splineMeshUpdates.Size() == 1);
    }

    CHECK(rig.Matches() && rig.instance == first);
    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().splineMeshUpdates.IsEmpty());

    // 새 LOD를 기다리는 동안 휜 곡선은 화면의 행에 가고, 바꿀 때 다시 보내지 않는다.
    rig.resources.waitingLod = 1;
    REQUIRE(rig.Edit(force(1)) && rig.Step() && rig.KeepsInstance());
    REQUIRE(rig.Bend(950.0) && rig.Step());
    REQUIRE(rig.KeepsInstance() && rig.Changes().splineMeshUpdates.Size() == 1);
    CHECK(rig.Matches());
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(rig.Step() && rig.Changes().meshUpdates.Size() == 1);
    CHECK(rig.Changes().splineMeshUpdates.IsEmpty() && rig.Matches());

    // packet을 만든 뒤 휜 곡선은 메시를 바꾼 행에 다음 packet으로 간다.
    REQUIRE(rig.Edit(force(0)) && rig.Frame(rig.frame));
    REQUIRE(rig.Changes().meshUpdates.Size() == 1 && rig.Receive());
    REQUIRE(rig.Bend(1000.0));
    rig.connection->Commit(true);
    REQUIRE(rig.Step());
    REQUIRE(rig.KeepsInstance() && rig.Changes().splineMeshUpdates.Size() == 1);
    CHECK(rig.Changes().splineMeshUpdates[0].id == first && rig.Matches());
}

// 그리던 컴포넌트를 없애면 보내던 곡선도 나가지 않는다.
TEST(WorldIntegration_RenderSceneSplineMeshDestroyed) {
    SplineRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.Bend(900.0) && rig.world->DestroyActor(rig.actor));
    REQUIRE(rig.Step());
    CHECK(rig.Changes().removes.Size() == 1 && rig.Changes().splineMeshUpdates.IsEmpty());
    CHECK(rig.instance.slot.IsNull() && rig.scene->LivePrimitives() == 0);
}

} // namespace rocks::test
