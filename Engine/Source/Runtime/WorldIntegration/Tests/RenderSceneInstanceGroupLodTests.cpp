#include "InstancedSceneCopy.h"
#include "MeshLodTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <Renderer/InstanceLodRule.h>
#include <WorldIntegration/Meshes/MeshLodSelection.h>

// 인스턴스 묶음의 LOD 목록과 묶음 값을 보내는 시험이다(Docs/Design/Renderer 55.6절).
namespace rocks::test {

namespace render_scene_instance_group_lod_tests_file {

using namespace rocks::test::instanced_scene_copy;
using namespace rocks::test::mesh_lod_test_support;
using namespace rocks::test::render_scene_test_support;

constexpr AssetId GroupPaintedAsset{Guid{0x4952474c4f440000ull, 1}};
constexpr AssetId GroupSecondMaterial{Guid{0x4952474c4f440000ull, 2}};

// 인스턴스 둘인 묶음 하나가 있는 장면이다.
struct GroupLodRig : LodRig {
    bool AddGroup() noexcept {
        Look(StaticDistances[2]);
        if (!Begin()) {
            return false;
        }

        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        ObjectHandle actor;
        component = AddMeshTo<InstancedStaticMeshComponent>(*world, actor, MaterialAsset);
        return !component.IsNull() && ApplyMesh(MeshInfo()) &&
               Group([](InstancedStaticMeshComponent& group) noexcept {
                   return group.AddInstance(RenderAt(0.0)).IsOk() &&
                          group.AddInstance(RenderAt(400.0)).IsOk();
               });
    }

    template <class Edit>
    bool Group(Edit&& edit) noexcept {
        return IsTrue(world->With<InstancedStaticMeshComponent>(component, edit));
    }

    // 묶음을 놓고 모든 LOD의 목록을 보낸다.
    bool ShowGroup() noexcept {
        RenderSceneFrame frame;
        if (!AddGroup() || !ViewFrame(frame) || Changes(frame).adds.Size() != 1) {
            return false;
        }

        const bool listed = Lists(frame, 0, 1, 2) &&
                            SendsValues(frame, render::RenderInstanceLodSelection::Instance, 1.0f);
        connection->Commit(true);
        return listed && Rests();
    }

    // frame이 LOD 번호가 lods인 목록 하나를 싣는가다. 화면 크기는 메시의 것이다.
    template <class... Lods>
    static bool Lists(const RenderSceneFrame& frame, Lods... numbers) noexcept {
        const uint32 lods[] = {static_cast<uint32>(numbers)...};
        const Span<const render::RenderInstanceLods> updates = Changes(frame).instanceLods;
        if (updates.Size() != 1 || updates[0].lods.Size() != sizeof...(numbers)) {
            return false;
        }

        usize at = 0;
        for (const uint32 lod : lods) {
            const render::RenderInstanceLod& sent = updates[0].lods[at++];
            if (sent.lod != lod || sent.mesh.IsNull() || sent.screenSize != StaticSizes[lod]) {
                return false;
            }
        }

        return true;
    }

    static bool SendsValues(const RenderSceneFrame& frame,
                            render::RenderInstanceLodSelection selection, float scale) noexcept {
        const Span<const render::RenderInstanceGroupUpdate> updates =
            Changes(frame).instanceGroupUpdates;
        return updates.Size() == 1 && updates[0].values.lodSelection == selection &&
               updates[0].values.lodScreenScale == scale;
    }

    // 다음 프레임이 묶음의 값만 보내는가다.
    bool SendsOnlyValues(render::RenderInstanceLodSelection selection, float scale) noexcept {
        RenderSceneFrame frame;
        const bool sent =
            ViewFrame(frame) && KeepsInstances(frame) && Changes(frame).instanceLods.IsEmpty() &&
            SendsValues(frame, selection, scale) && !Changes(frame).instanceGroupUpdates[0].all &&
            Changes(frame).instanceGroupUpdates[0].transformSlots.IsEmpty();
        connection->Commit(true);
        return sent && Rests();
    }

    bool SetMinimum(int32 lod) noexcept {
        return Static([lod](StaticMeshComponent& mesh) noexcept {
            mesh.SetOverrideMinLod(true);
            return mesh.SetMinLod(lod).IsOk();
        });
    }

    // 다음 프레임이 행을 둔 채 메시만 lod로 바꾸는가다. 목록과 묶음의 값은 보내지 않는다.
    bool SwapsTo(uint32 lod) noexcept {
        RenderSceneFrame frame;
        const bool swapped = ViewFrame(frame) && Swaps(frame) &&
                             Changes(frame).instanceLods.IsEmpty() &&
                             Changes(frame).instanceGroupUpdates.IsEmpty();
        const render::RenderInstanceId id =
            swapped ? Changes(frame).meshUpdates[0].id : render::RenderInstanceId{};
        connection->Commit(true);
        return swapped && scene->FindInstanceLod(id) == lod;
    }

    // 묶음에 관한 것을 아무것도 보내지 않는가다.
    bool Rests() noexcept {
        for (int32 round = 0; round < 2; ++round) {
            RenderSceneFrame frame;
            const bool kept = ViewFrame(frame) && KeepsInstances(frame) &&
                              Changes(frame).instanceLods.IsEmpty() &&
                              Changes(frame).instanceGroupUpdates.IsEmpty();
            connection->Commit(true);
            if (!kept) {
                return false;
            }
        }

        return true;
    }
};

} // namespace render_scene_instance_group_lod_tests_file

using namespace render_scene_instance_group_lod_tests_file;

// 묶음은 첫 LOD가 준비되면 준비된 LOD로 그리고, 더 준비되면 목록을 다시 보낸다.
TEST(WorldIntegration_GroupLodsArriveAsTheyLoad) {
    for (const uint32 waiting : {1u, 2u}) {
        GroupLodRig rig;
        rig.resources.waitingLod = waiting;
        REQUIRE(rig.AddGroup());
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        CHECK(Changes(frame).adds.Size() == 1);
        CHECK(waiting == 1 ? rig.Lists(frame, 0, 2) : rig.Lists(frame, 0, 1));
        // 거부되면 다시 싣는다.
        rig.connection->Commit(false);
        REQUIRE(rig.ViewFrame(frame));
        CHECK(Changes(frame).adds.Size() == 1 && Changes(frame).instanceLods.Size() == 1);
        rig.connection->Commit(true);
        CHECK(rig.Rests());

        rig.resources.waitingLod = NumericLimits<uint32>::Max();
        for (const bool accepted : {false, true}) {
            REQUIRE(rig.ViewFrame(frame));
            CHECK(KeepsInstances(frame) && rig.Lists(frame, 0, 1, 2));
            CHECK(Changes(frame).instanceGroupUpdates.IsEmpty());
            rig.connection->Commit(accepted);
        }

        CHECK(rig.Rests());
        REQUIRE(rig.world->DestroyComponent(rig.component));
        REQUIRE(rig.Run(3));
        CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);
    }
}

// 올리지 못한 LOD가 있어도 나머지로 그린다.
TEST(WorldIntegration_GroupLodsSkipFailedLods) {
    GroupLodRig rig;
    rig.resources.waitingLod = 1;
    rig.resources.waitingLodFailed = true;
    REQUIRE(rig.AddGroup());
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(rig.Lists(frame, 0, 2));
    rig.connection->Commit(true);
    CHECK(rig.Rests());
}

// 가상 텍스처에도 그리는 묶음은 목록이 다 정해진 뒤에 한 번 보낸다. 두 쓰임이 목록 하나를 쓴다.
TEST(WorldIntegration_GroupLodsPaintedGroupWaitsForAll) {
    GroupLodRig rig;
    rig.resources.waitingLod = 2;
    REQUIRE(rig.AddGroup() && rig.Static([&](StaticMeshComponent& mesh) noexcept {
        SoftObjectRef<Object> texture(rig.allocator);
        texture.asset = GroupPaintedAsset;
        return mesh.SetVirtualTextures(Span<const SoftObjectRef<Object>>(&texture, 1)).IsOk();
    }));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(Changes(frame).adds.Size() == 1 && Changes(frame).instanceLods.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.Rests());

    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(rig.ViewFrame(frame));
    CHECK(KeepsInstances(frame) && rig.Lists(frame, 0, 1, 2));
    rig.connection->Commit(true);
    CHECK(rig.Rests());
    CHECK(rig.Users(MeshAsset) == static_cast<int32>(MeshLodCount));
}

// 보낸 목록은 새 목록이 다 정해질 때까지 남는다. 그리던 거친 LOD가 잠깐 사라지지 않는다.
TEST(WorldIntegration_GroupLodsKeepTheListUntilTheNextIsWhole) {
    GroupLodRig rig;
    rig.resources.twoSectionLod = 2;
    rig.resources.Ensure(GroupSecondMaterial).state = MaterialRenderState::Failed;
    REQUIRE(rig.AddGroup());
    StaticMeshLoadInfo info = rig.MeshInfo();
    info.materialSlotCount = 2;
    REQUIRE(info.renderSlotMaterials.TryPushBack(GroupSecondMaterial) && rig.ApplyMesh(info));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(rig.Lists(frame, 0, 1, 2));
    rig.connection->Commit(true);
    REQUIRE(rig.Rests());

    // 머티리얼이 살아나 새 목록을 만드는데 LOD 1이 늦는다.
    rig.resources.waitingLod = 1;
    rig.resources.Ensure(GroupSecondMaterial).state = MaterialRenderState::Ready;
    rig.resources.listedMaterials[0] = GroupSecondMaterial;
    CHECK(rig.Rests());
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    bool sent = false;
    for (int32 round = 0; round < 3 && !sent; ++round) {
        REQUIRE(rig.ViewFrame(frame));
        CHECK(KeepsInstances(frame));
        sent = rig.Lists(frame, 0, 1, 2) &&
               !Changes(frame).instanceLods[0].lods[2].sectionMaterials[1].IsNull();
        rig.connection->Commit(true);
    }

    CHECK(sent && rig.Rests());
}

// 설정과 필드는 묶음의 값만 다시 보낸다.
TEST(WorldIntegration_GroupLodsSettingsSendValues) {
    using Selection = render::RenderInstanceLodSelection;
    GroupLodRig rig;
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready && rig.ShowGroup());
    // LOD 0으로 고정해도 인스턴스의 메시는 그대로다.
    REQUIRE(settings.Assign("render.force_lod", "0"));
    CHECK(rig.SendsOnlyValues(Selection::Fixed, 1.0f));
    REQUIRE(settings.Assign("render.force_lod", "-1"));
    CHECK(rig.SendsOnlyValues(Selection::Instance, 1.0f));

    REQUIRE(settings.Assign("render.static_mesh.lod_distance_scale", "3"));
    CHECK(rig.SendsOnlyValues(Selection::Instance, 3.0f));
    const auto setScale = [&rig](float scale) noexcept {
        return rig.Group([scale](InstancedStaticMeshComponent& group) noexcept {
            return group.SetLodDistanceScale(scale).IsOk();
        });
    };
    REQUIRE(setScale(2.0f));
    CHECK(rig.SendsOnlyValues(Selection::Instance, 1.5f));
    REQUIRE(setScale(-1.0f));
    CHECK(rig.SendsOnlyValues(Selection::Instance, 3.0f));
    // 역수가 넘치면 가장 큰 유한한 값이다. 음수 배율은 0이다.
    REQUIRE(setScale(1.0e-39f));
    CHECK(rig.SendsOnlyValues(Selection::Instance, NumericLimits<float>::Max()));
    REQUIRE(setScale(1.0f));
    REQUIRE(settings.Assign("render.static_mesh.lod_distance_scale", "-3"));
    CHECK(rig.SendsOnlyValues(Selection::Instance, 0.0f));
    REQUIRE(settings.Assign("render.static_mesh.lod_distance_scale", "1"));
    CHECK(rig.SendsOnlyValues(Selection::Instance, 1.0f));

    REQUIRE(rig.Group([](InstancedStaticMeshComponent& group) noexcept {
        group.SetUseGpuLodSelection(false);
        return !group.UsesGpuLodSelection();
    }));
    CHECK(rig.SendsOnlyValues(Selection::Group, 1.0f));
}

// 다른 LOD로 고정하면 값을 Fixed로 보내고, 준비가 끝나면 행을 둔 채 그 LOD로 바꾼다. 풀면 돌아온다.
// 행에 있는 목록은 그대로 쓴다.
TEST(WorldIntegration_GroupLodsForcedLodSwapsTheInstance) {
    using Selection = render::RenderInstanceLodSelection;
    GroupLodRig rig;
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready && rig.ShowGroup());
    const auto swaps = [&rig](const char* lod, uint32 mesh, Selection selection,
                              SettingsFixture& target) noexcept {
        RenderSceneFrame frame;
        if (!target.Assign("render.force_lod", lod) || !rig.ViewFrame(frame)) {
            return false;
        }

        const bool prepares = KeepsInstances(frame) && Changes(frame).meshPrepares.Size() == 1 &&
                              Changes(frame).instanceLods.IsEmpty() &&
                              rig.SendsValues(frame, selection, 1.0f) &&
                              !Changes(frame).instanceGroupUpdates[0].all;
        rig.connection->Commit(true);
        return prepares && rig.SwapsTo(mesh);
    };
    CHECK(swaps("1", 1, Selection::Fixed, settings));
    CHECK(rig.Rests());
    CHECK(swaps("-1", 0, Selection::Instance, settings));
    CHECK(rig.Rests());
}

// 최소 LOD가 바뀌면 새 메시와 새 목록이 한 packet에 간다. 나눠 보내면 그 사이 모든 인스턴스를 한
// LOD로 그린다. 거부되면 둘 다 다시 싣는다.
TEST(WorldIntegration_GroupLodsListComesWithTheSwap) {
    GroupLodRig rig;
    REQUIRE(rig.ShowGroup() && rig.SetMinimum(1));
    // 새 메시를 준비하는 동안에는 앞 목록으로 그린다. 새 목록은 행의 메시로 시작하지 않는다.
    RenderSceneFrame preparing;
    REQUIRE(rig.ViewFrame(preparing));
    CHECK(KeepsInstances(preparing) && Changes(preparing).meshPrepares.Size() == 1 &&
          Changes(preparing).instanceLods.IsEmpty());
    rig.connection->Commit(true);
    for (const bool accepted : {false, true}) {
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        REQUIRE(Swaps(frame) && rig.Lists(frame, 1, 2));
        CHECK(Changes(frame).instanceLods[0].id == Changes(frame).meshUpdates[0].id);
        CHECK(Changes(frame).instanceLods[0].lods[0].mesh == Changes(frame).meshUpdates[0].mesh);
        CHECK(Changes(frame).instanceGroupUpdates.IsEmpty());
        rig.connection->Commit(accepted);
    }

    CHECK(rig.Rests());
    CHECK(rig.Users(MeshAsset) == static_cast<int32>(MeshLodCount) - 1);
    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Run(3));
    CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);
}

// 새 목록이 늦으면 메시부터 바꾸고, 목록은 다 정해진 뒤에 같은 행으로 보낸다.
TEST(WorldIntegration_GroupLodsListFollowsTheSwap) {
    GroupLodRig rig;
    REQUIRE(rig.ShowGroup());
    // 앞 목록이 쥔 LOD를 놓고 새로 올리는 것처럼 LOD 2가 늦는다.
    rig.resources.waitingLod = 2;
    REQUIRE(rig.SetMinimum(1));
    CHECK(rig.RequestsPrepare() && rig.SwapsTo(1));
    CHECK(rig.Rests());

    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(KeepsInstances(frame) && rig.Lists(frame, 1, 2));
    rig.connection->Commit(true);
    CHECK(rig.Rests());
    CHECK(rig.Users(MeshAsset) == static_cast<int32>(MeshLodCount) - 1);
}

// 컴포넌트의 고정 LOD가 인스턴스의 메시와 같으면 인스턴스는 그대로다. 그래도 고르는 방법이 바뀐
// 것을 보낸다.
TEST(WorldIntegration_GroupLodsForcedFieldSendsValues) {
    using Selection = render::RenderInstanceLodSelection;
    GroupLodRig rig;
    REQUIRE(rig.ShowGroup());
    const auto force = [&rig](int32 model) noexcept {
        return rig.Static([model](StaticMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(model).IsOk();
        });
    };
    REQUIRE(force(1));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    CHECK(KeepsInstances(frame) && rig.SendsValues(frame, Selection::Fixed, 1.0f));
    rig.connection->Commit(true);
    CHECK(rig.Rests());

    REQUIRE(force(0));
    bool isSelecting = false;
    bool isListed = false;
    for (int32 round = 0; round < 3 && !(isSelecting && isListed); ++round) {
        REQUIRE(rig.ViewFrame(frame));
        CHECK(KeepsInstances(frame));
        isSelecting = isSelecting || rig.SendsValues(frame, Selection::Instance, 1.0f);
        isListed = isListed || rig.Lists(frame, 0, 1, 2);
        rig.connection->Commit(true);
    }

    CHECK(isSelecting && isListed && rig.Rests());
}

// 고를 것이 없는 묶음은 목록 없이 Fixed다.
TEST(WorldIntegration_GroupLodsOnlyWhereNeeded) {
    enum class Reason : uint8 {
        ForcedLod,
        Polyte,
        LastLodOnly,
        NoScreenSizes
    };
    for (const Reason reason :
         {Reason::ForcedLod, Reason::Polyte, Reason::LastLodOnly, Reason::NoScreenSizes}) {
        GroupLodRig rig;
        REQUIRE(rig.AddGroup());
        StaticMeshLoadInfo info = rig.MeshInfo();
        info.hasPolyte = reason == Reason::Polyte;
        if (reason == Reason::NoScreenSizes) {
            info.lodScreenSizes.Clear();
        }

        REQUIRE(rig.ApplyMesh(info));
        REQUIRE(rig.Static([&](StaticMeshComponent& mesh) noexcept {
            mesh.SetOverrideMinLod(reason == Reason::LastLodOnly);
            return mesh.SetMinLod(2).IsOk() &&
                   mesh.SetForcedLodModel(reason == Reason::ForcedLod ? 1 : 0).IsOk();
        }));
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        CHECK(Changes(frame).adds.Size() == 1 && Changes(frame).instanceLods.IsEmpty());
        CHECK(rig.SendsValues(frame, render::RenderInstanceLodSelection::Fixed, 1.0f));
        rig.connection->Commit(true);
        CHECK(rig.Rests() && rig.Users(MeshAsset) == 1);
    }
}

// 렌더러의 식이 정적 메시를 고르는 식과 같은 답을 준다. 문턱이 LOD 순으로 줄지 않는 메시와 1 cm보다
// 가까운 구도 본다.
TEST(WorldIntegration_GroupLodsRuleMatchesStaticMeshes) {
    RandomStream random(20261229);
    const auto pick = [&random](double low, double high) noexcept {
        return low + (high - low) * random.NextDouble01();
    };
    uint32 chosen[render::RenderMaxInstanceLods] = {};
    for (uint32 round = 0; round < 20000; ++round) {
        MeshLodView view;
        view.origin = Vec3d(pick(-500.0, 500.0), pick(-500.0, 500.0), pick(-500.0, 500.0));
        view.isPerspective = round % 4 != 0;
        view.screenMultiple = view.isPerspective ? pick(0.2, 2.0) : pick(0.0001, 0.01);
        view.lodDistanceFactor = pick(0.5, 2.0);
        const Vec3d center = round % 16 == 1 ? view.origin + Vec3d(0.1, 0.0, 0.0)
                                             : view.origin + Vec3d(pick(-4000.0, 4000.0),
                                                                   pick(-4000.0, 4000.0), 0.0);
        const double radius = pick(0.1, 300.0);
        const float scale = static_cast<float>(pick(0.25, 4.0));
        const usize count = 2 + round % (render::RenderMaxInstanceLods - 1);
        float sizes[render::RenderMaxInstanceLods];
        render::SceneInstanceLod lods[render::RenderMaxInstanceLods];
        for (usize lod = 0; lod < count; ++lod) {
            sizes[lod] = static_cast<float>(
                pick(0.0, round % 3 == 0 ? 1.0 : 1.0 / (static_cast<double>(lod) + 1.0)));
            lods[lod].lod = static_cast<uint32>(lod);
            lods[lod].screenSize = sizes[lod];
        }

        const int32 expected =
            SelectStaticMeshLod(Span<const MeshLodView>(&view, 1), center, radius,
                                Span<const float>(sizes, count), 0, scale);
        const render::InstanceLodCamera camera{view.origin, view.screenMultiple,
                                               view.isPerspective ? 1.0 : 0.0,
                                               view.lodDistanceFactor};
        const render::InstanceLodRule rule(
            camera, Span<const render::SceneInstanceLod>(lods, count), scale);
        const uint32 actual = rule.Choose(radius, (center - view.origin).LengthSquared());
        REQUIRE(static_cast<int32>(actual) == expected);
        ++chosen[actual];
    }

    // 모든 LOD가 여러 번 골라졌다.
    for (const uint32 times : chosen) {
        CHECK(times > 20);
    }
}

} // namespace rocks::test
