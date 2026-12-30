#include "MeshLodTestSupport.h"

#include <Base/InitializerList.h>
#include <World/Primitives/PrimitiveComponent.h>

// 런타임 가상 텍스처에 그리는 메시의 LOD 목록을 보내는
// 시험이다(Docs/Design/VirtualTexture 6.2.1절).
namespace rocks::test {

namespace render_scene_virtual_texture_lod_tests_file {

using namespace rocks::test::mesh_lod_test_support;
using namespace rocks::test::render_scene_test_support;

constexpr AssetId PaintedAsset{Guid{0x5256544c4f440000ull, 1}};
constexpr AssetId SecondMaterialAsset{Guid{0x5256544c4f440000ull, 2}};
constexpr uint64 MaxTextureLodAttempts = 96;

// 가상 텍스처에 그리는 정적 메시 하나가 있는 장면이다.
struct PaintRig : LodRig {
    bool Paint(bool enabled = true) noexcept {
        return Static([&](StaticMeshComponent& mesh) noexcept {
            SoftObjectRef<Object> texture(allocator);
            texture.asset = PaintedAsset;
            return mesh
                .SetVirtualTextures(Span<const SoftObjectRef<Object>>(&texture, enabled ? 1 : 0))
                .IsOk();
        });
    }

    bool SetMinimum(int32 lod) noexcept {
        return Static([&](StaticMeshComponent& mesh) noexcept {
            mesh.SetOverrideMinLod(true);
            return mesh.SetMinLod(lod).IsOk();
        });
    }

    // 메시를 놓고 LOD 0과 목록을 보낸다.
    bool ShowPainted() noexcept {
        Look(StaticDistances[0]);
        RenderSceneFrame frame;
        if (!Begin() || !AddStatic() || !Paint() || !ViewFrame(frame) ||
            Changes(frame).adds.Size() != 1) {
            return false;
        }

        const bool listed = Remember(frame, 0, MeshLodCount);
        connection->Commit(true);
        return listed && Settles();
    }

    // frame이 메시 하나의 목록만 싣고 LOD가 first부터 count개인가다. 목록의 메시를 적어 둔다.
    bool Remember(const RenderSceneFrame& frame, uint32 first, usize count) noexcept {
        const Span<const render::RenderInstanceLods> updates = Changes(frame).instanceLods;
        if (updates.Size() != 1 || updates[0].lods.Size() != count || count > StaticMeshMaxLods) {
            return false;
        }

        instance = updates[0].id;
        bool matches = true;
        for (usize index = 0; index < count; ++index) {
            const render::RenderInstanceLod& lod = updates[0].lods[index];
            matches = matches && lod.lod == first + index && !lod.mesh.IsNull();
            meshes[index] = lod.mesh;
            for (usize other = 0; other < index; ++other) {
                matches = matches && meshes[other] != lod.mesh;
            }
        }

        return matches;
    }

    // 목록도 인스턴스도 다시 보내지 않는가다.
    bool Settles() noexcept {
        for (int32 round = 0; round < 2; ++round) {
            RenderSceneFrame frame;
            const bool kept =
                ViewFrame(frame) && KeepsInstances(frame) && Changes(frame).instanceLods.IsEmpty();
            connection->Commit(true);
            if (!kept) {
                return false;
            }
        }

        return true;
    }

    // 다음 프레임이 인스턴스는 그대로 두고 LOD가 first부터 count개인 목록만 보내는가다.
    bool SendsList(uint32 first, usize count) noexcept {
        RenderSceneFrame frame;
        const bool sent =
            ViewFrame(frame) && KeepsInstances(frame) && Remember(frame, first, count);
        connection->Commit(true);
        return sent && Settles();
    }

    render::RenderInstanceId instance;
    render::RenderMeshId meshes[StaticMeshMaxLods];
};

} // namespace render_scene_virtual_texture_lod_tests_file

using namespace render_scene_virtual_texture_lod_tests_file;

// 추가와 같은 packet에 모든 LOD를 싣는다. 카메라가 LOD를 바꾸면 새 인스턴스에 같은 목록을 준다.
TEST(WorldIntegration_VirtualTextureLodsFollowTheInstance) {
    PaintRig rig;
    REQUIRE(rig.ShowPainted());
    // 인스턴스의 LOD도 목록에 있으므로 자원은 LOD마다 하나다.
    CHECK(rig.Users(MeshAsset) == static_cast<int32>(MeshLodCount));
    const render::RenderMeshId sent[] = {rig.meshes[0], rig.meshes[1], rig.meshes[2]};
    for (const uint32 lod : {2u, 1u, 0u}) {
        REQUIRE(rig.MoveCamera(StaticDistances[lod]));
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        REQUIRE(Switches(frame) && rig.Remember(frame, 0, MeshLodCount));
        CHECK(rig.instance == Changes(frame).adds[0].id);
        CHECK(Changes(frame).adds[0].desc.mesh == sent[lod]);
        CHECK(rig.meshes[0] == sent[0] && rig.meshes[1] == sent[1] && rig.meshes[2] == sent[2]);
        CHECK(Changes(frame).meshAdds.IsEmpty() && Changes(frame).meshRemoves.IsEmpty());
        rig.connection->Commit(true);
        CHECK(rig.Settles());
    }

    CHECK(rig.Users(MeshAsset) == static_cast<int32>(MeshLodCount));
}

// 다른 LOD를 기다리느라 물체가 늦게 나오지 않는다. 목록은 모두 준비된 뒤에 온다.
TEST(WorldIntegration_VirtualTextureLodsComeAfterTheInstance) {
    PaintRig rig;
    rig.resources.waitingLod = 2;
    rig.Look(StaticDistances[0]);
    REQUIRE(rig.Begin() && rig.AddStatic() && rig.Paint());
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Changes(frame).adds.Size() == 1 && Changes(frame).instanceLods.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.Settles());

    // 기다리는 동안 LOD가 바뀌어도 올리던 것을 이어 간다.
    REQUIRE(rig.MoveCamera(StaticDistances[1]));
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Switches(frame) && Changes(frame).instanceLods.IsEmpty());
    rig.connection->Commit(true);
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    CHECK(rig.SendsList(0, MeshLodCount));
}

// 올리지 못한 LOD는 빼고 나머지로 그린다. 모두 실패하면 목록이 없다.
TEST(WorldIntegration_VirtualTextureLodsSkipFailedLods) {
    PaintRig rig;
    rig.resources.waitingLod = 1;
    rig.resources.waitingLodFailed = true;
    rig.Look(StaticDistances[0]);
    REQUIRE(rig.Begin() && rig.AddStatic() && rig.Paint());
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(Changes(frame).instanceLods.Size() == 1);
    const Span<const render::RenderInstanceLod> lods = Changes(frame).instanceLods[0].lods;
    REQUIRE(lods.Size() == 2);
    CHECK(lods[0].lod == 0 && lods[1].lod == 2);
    rig.connection->Commit(true);
    CHECK(rig.Settles());
}

// 가상 텍스처에 그리지 않거나, LOD를 고정했거나, Polyte가 있거나, LOD가 하나면 목록이 없다. 이미
// 보냈으면 빈 목록으로 지우고 잡은 LOD를 놓는다.
TEST(WorldIntegration_VirtualTextureLodsOnlyWhereNeeded) {
    enum class Reason : uint8 {
        NotPainted,
        ForcedLod,
        Polyte,
        LastLodOnly
    };
    for (const Reason reason :
         {Reason::NotPainted, Reason::ForcedLod, Reason::Polyte, Reason::LastLodOnly}) {
        PaintRig rig;
        rig.Look(StaticDistances[0]);
        REQUIRE(rig.Begin() && rig.AddStatic() && rig.Paint(reason != Reason::NotPainted));
        StaticMeshLoadInfo info = rig.MeshInfo();
        info.hasPolyte = reason == Reason::Polyte;
        REQUIRE(rig.ApplyMesh(info));
        REQUIRE(rig.Static([&](StaticMeshComponent& mesh) noexcept {
            mesh.SetOverrideMinLod(reason == Reason::LastLodOnly);
            return mesh.SetMinLod(2).IsOk() &&
                   mesh.SetForcedLodModel(reason == Reason::ForcedLod ? 1 : 0).IsOk();
        }));
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        CHECK(Changes(frame).adds.Size() == 1 && Changes(frame).instanceLods.IsEmpty());
        rig.connection->Commit(true);
        CHECK(rig.Settles() && rig.Users(MeshAsset) == 1);
    }

    PaintRig rig;
    REQUIRE(rig.ShowPainted());
    REQUIRE(rig.Static(
        [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(1).IsOk(); }));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    // 그리는 LOD는 그대로라 인스턴스가 남을 수 있다. 남았으면 목록을 지운다.
    CHECK(Changes(frame).adds.Size() == 1 || (Changes(frame).instanceLods.Size() == 1 &&
                                              Changes(frame).instanceLods[0].lods.IsEmpty()));
    rig.connection->Commit(true);
    REQUIRE(rig.Run(3));
    CHECK(rig.Users(MeshAsset) == 1);
}

// 최소 LOD가 바뀌면 그리는 LOD가 그대로여도 목록을 새로 보낸다.
TEST(WorldIntegration_VirtualTextureLodsFollowTheMinimum) {
    PaintRig rig;
    REQUIRE(rig.ShowPainted());
    REQUIRE(rig.MoveCamera(StaticDistances[2]));
    REQUIRE(rig.SwitchesTo(2));
    REQUIRE(rig.SetMinimum(1));
    CHECK(rig.SendsList(1, MeshLodCount - 1));
    REQUIRE(rig.Run(2));
    CHECK(rig.Users(MeshAsset) == static_cast<int32>(MeshLodCount) - 1);
}

// 새 LOD를 기다리다 앞 인스턴스로 돌아올 때 LOD를 고정했으면 앞 인스턴스의 목록도 지운다.
TEST(WorldIntegration_VirtualTextureLodsFollowForcedLodWhileWaiting) {
    PaintRig rig;
    REQUIRE(rig.ShowPainted());
    REQUIRE(rig.MoveCamera(StaticDistances[1]));
    REQUIRE(rig.SwitchesTo(1));
    rig.resources.waitingLod = 0;
    REQUIRE(rig.MoveCamera(StaticDistances[0]));
    REQUIRE(rig.StaysFor(2));

    // 고정 LOD 번호는 1부터다. 그리던 LOD 1이 된다.
    REQUIRE(rig.Static(
        [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(2).IsOk(); }));
    bool cleared = false;
    for (int32 round = 0; round < 3; ++round) {
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        CHECK(KeepsInstances(frame));
        const Span<const render::RenderInstanceLods> lists = Changes(frame).instanceLods;
        cleared = cleared || (lists.Size() == 1 && lists[0].lods.IsEmpty());
        rig.connection->Commit(true);
    }

    CHECK(cleared && rig.Settles());
    CHECK(rig.Users(MeshAsset) == 1);
}

// 요청할 수 없는 머티리얼은 기다리지 않는다. 그 섹션만 비우고 목록을 보낸다.
TEST(WorldIntegration_VirtualTextureLodsSkipMissingMaterial) {
    PaintRig rig;
    rig.resources.twoSectionLod = 2;
    rig.resources.missingMaterial = SecondMaterialAsset;
    rig.Look(StaticDistances[0]);
    REQUIRE(rig.Begin() && rig.AddStatic() && rig.Paint());
    StaticMeshLoadInfo info = rig.MeshInfo();
    info.materialSlotCount = 2;
    REQUIRE(info.renderSlotMaterials.TryPushBack(SecondMaterialAsset) && rig.ApplyMesh(info));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(rig.Remember(frame, 0, MeshLodCount));
    const Span<const render::RenderInstanceLod> lods = Changes(frame).instanceLods[0].lods;
    REQUIRE(lods[2].sectionMaterials.Size() == 2);
    CHECK(!lods[2].sectionMaterials[0].IsNull() && lods[2].sectionMaterials[1].IsNull());
    rig.connection->Commit(true);
    CHECK(rig.Settles());
    CHECK(rig.Users(SecondMaterialAsset) == 0);
}

// 렌더 상태만 다시 만든 물체는 앞 목록을 그대로 쓴다. 머티리얼을 바꾸면 새 목록이다.
TEST(WorldIntegration_VirtualTextureLodsShareAcrossRestarts) {
    PaintRig rig;
    REQUIRE(rig.ShowPainted());
    const auto materialOf = [](const RenderSceneFrame& frame, usize lod) noexcept {
        return Changes(frame).instanceLods[0].lods[lod].sectionMaterials[0];
    };
    REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
        return mesh.MarkSystemStateDirty(SystemStateKind::Render).IsOk();
    }));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(Switches(frame) && rig.Remember(frame, 0, MeshLodCount));
    const render::RenderMaterialId before = materialOf(frame, 2);
    rig.connection->Commit(true);
    REQUIRE(rig.Settles());

    rig.resources.Ensure(SecondMaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Static([&](StaticMeshComponent& mesh) noexcept {
        SoftObjectRef<MaterialBase> material(rig.allocator);
        return material.TryAssign(SecondMaterialAsset, {}).IsOk() &&
               mesh.SetMaterial(0, material).IsOk();
    }));
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(Switches(frame) && rig.Remember(frame, 0, MeshLodCount));
    for (usize lod = 0; lod < MeshLodCount; ++lod) {
        CHECK(!materialOf(frame, lod).IsNull() && materialOf(frame, lod) != before);
    }

    rig.connection->Commit(true);
    REQUIRE(rig.Run(3));
    CHECK(rig.Users(MaterialAsset) == 0 &&
          rig.Users(MeshAsset) == static_cast<int32>(MeshLodCount));
}

// 화면에 없는 LOD만 쓰는 머티리얼이 실패했다가 살아나면 목록만 새로 보낸다.
TEST(WorldIntegration_VirtualTextureLodsRecoverFailedMaterial) {
    PaintRig rig;
    rig.resources.twoSectionLod = 2;
    rig.resources.Ensure(SecondMaterialAsset).state = MaterialRenderState::Failed;
    rig.Look(StaticDistances[0]);
    REQUIRE(rig.Begin() && rig.AddStatic() && rig.Paint());
    StaticMeshLoadInfo info = rig.MeshInfo();
    info.materialSlotCount = 2;
    REQUIRE(info.renderSlotMaterials.TryPushBack(SecondMaterialAsset) && rig.ApplyMesh(info));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(rig.Remember(frame, 0, MeshLodCount));
    Span<const render::RenderInstanceLod> lods = Changes(frame).instanceLods[0].lods;
    REQUIRE(lods[2].sectionMaterials.Size() == 2);
    CHECK(!lods[2].sectionMaterials[0].IsNull() && lods[2].sectionMaterials[1].IsNull());
    rig.connection->Commit(true);
    REQUIRE(rig.Settles());

    rig.resources.Ensure(SecondMaterialAsset).state = MaterialRenderState::Ready;
    rig.resources.listedMaterials[0] = SecondMaterialAsset;
    bool recovered = false;
    for (int32 round = 0; round < 3 && !recovered; ++round) {
        REQUIRE(rig.ViewFrame(frame));
        CHECK(KeepsInstances(frame));
        if (!Changes(frame).instanceLods.IsEmpty()) {
            lods = Changes(frame).instanceLods[0].lods;
            recovered = lods.Size() == MeshLodCount && !lods[2].sectionMaterials[1].IsNull();
        }

        rig.connection->Commit(true);
    }

    CHECK(recovered && rig.Settles());
}

// 거부된 packet의 목록은 다시 보낸다. 물체를 부수면 잡은 LOD를 모두 놓는다.
TEST(WorldIntegration_VirtualTextureLodsResendAndRelease) {
    PaintRig rig;
    rig.Look(StaticDistances[0]);
    REQUIRE(rig.Begin() && rig.AddStatic() && rig.Paint());
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(rig.Remember(frame, 0, MeshLodCount));
    rig.connection->Commit(false);
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Changes(frame).adds.Size() == 1 && rig.Remember(frame, 0, MeshLodCount));
    rig.connection->Commit(true);
    CHECK(rig.Settles());

    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Run(3));
    CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);
}

// 어느 할당이 실패해도 다음 프레임들이 목록을 보내고, 잡은 것을 남기지 않는다.
TEST(WorldIntegration_VirtualTextureLodsRecoverFromAllocationFailure) {
    uint64 attempt = 1;
    for (bool failed = true; failed && attempt < MaxTextureLodAttempts; ++attempt) {
        PaintRig rig;
        rig.Look(StaticDistances[0]);
        REQUIRE(rig.Begin() && rig.AddStatic() && rig.Paint());
        failed = rig.FailingFrame(attempt);
        REQUIRE(rig.Run(6));
        CHECK(rig.Users(MeshAsset) == static_cast<int32>(MeshLodCount));
        CHECK(rig.Settles() && rig.scene->LivePrimitives() == 1);
        REQUIRE(rig.world->DestroyComponent(rig.component));
        REQUIRE(rig.Run(3));
        CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);
    }

    CHECK(attempt > 2 && attempt < MaxTextureLodAttempts);
}

// 새 목록을 만들다 할당에 실패해도 앞에 보낸 목록을 지우지 않는다. 빈 목록이 나가면 다시 만들
// 때까지 가상 텍스처의 그림이 사라진다.
TEST(WorldIntegration_VirtualTextureLodReplacementSurvivesAllocationFailure) {
    uint64 attempt = 1;
    for (bool failed = true; failed && attempt < MaxTextureLodAttempts; ++attempt) {
        PaintRig rig;
        REQUIRE(rig.ShowPainted());
        // 그리는 LOD는 그대로 두고 목록만 바꾼다.
        REQUIRE(rig.MoveCamera(StaticDistances[2]));
        REQUIRE(rig.SwitchesTo(2));
        REQUIRE(rig.SetMinimum(1));
        usize sent = 0;
        const auto count = [&](const RenderSceneFrame& frame) noexcept {
            for (const render::RenderInstanceLods& update : Changes(frame).instanceLods) {
                CHECK(update.lods.Size() == MeshLodCount - 1);
                ++sent;
            }
        };
        RenderSceneFrame frame;
        failed = rig.FailingFrame(attempt, frame);
        if (!frame.packets.IsEmpty()) {
            count(frame);
        }

        for (int32 round = 0; round < 6; ++round) {
            REQUIRE(rig.ViewFrame(frame));
            count(frame);
            rig.connection->Commit(true);
        }

        CHECK(sent != 0 && rig.Settles());
        REQUIRE(rig.world->DestroyComponent(rig.component));
        REQUIRE(rig.Run(3));
        CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);
    }

    CHECK(attempt > 2 && attempt < MaxTextureLodAttempts);
}

} // namespace rocks::test
