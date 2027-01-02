#include "RuntimeMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <TestSupport/Test.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Materials/SceneMaterialRef.h>

// 메시 컴포넌트의 런타임 머티리얼 시험이다(Docs/Design/Terrain 14.4.2절 TNR1c2): 만들기·놓기·함께
// 쓰기, 값만 바꾼 packet, 모든 슬롯에 값 넣기.
using namespace rocks;
using namespace rocks::test::render_scene_test_support;
using namespace rocks::test::runtime_material_test_support;

namespace mesh_runtime_material_tests_file {

// 메시 슬롯에 파라미터가 하나도 없는 머티리얼이다.
constexpr AssetId PlainMaterial{Guid{0x524d504100000000ull, 20}};
// 아직 읽지 않은 머티리얼이다.
constexpr AssetId UnreadMaterial{Guid{0x524d504100000000ull, 21}};

constexpr float WetnessValue = 0.75f;

// 준비된 부모(MaterialAsset)를 쓰는 장면이다.
struct MeshBench {
    MeshBench() noexcept : parent(rig.allocator) {
        parent.Install(rig.resources);
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
        ready = parent.ready && rig.Begin();
    }

    // component에 action을 부른다. 부르지 못하면 시험이 실패한다.
    template <class Action>
    void With(ObjectHandle component, const Action& action) noexcept {
        bool called = false;
        (void)rig.world->With<StaticMeshComponent>(component,
                                                   [&](StaticMeshComponent& mesh) noexcept {
                                                       action(mesh);
                                                       called = true;
                                                   });
        CHECK(called);
    }

    Name Parameter(StringView text) noexcept {
        auto interned = parent.names.TryIntern(text);
        return interned ? interned.Value() : Name{};
    }

    uint32 Users(RuntimeMaterialId id) const noexcept {
        const RuntimeMaterialStore::Record* record = rig.scene->RuntimeMaterials().Find(id);
        return record != nullptr ? record->users : 0;
    }

    SceneRig rig;
    ParentMaterial parent;
    bool ready = false;
};

// 만들면 지금 머티리얼이 부모가 되고, 다시 만들면 같은 것이다. SetMaterial은 같은 에셋이어도 놓고,
// 원본을 주면 그 에셋의 새 런타임 머티리얼이 된다.
TEST(WorldIntegration_MeshRuntimeMaterialCreate) {
    MeshBench bench;
    REQUIRE(bench.ready);
    ObjectHandle actor;
    const ObjectHandle component = bench.rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    const RuntimeMaterialStore& store = bench.rig.scene->RuntimeMaterials();
    bench.With(component, [&](StaticMeshComponent& mesh) noexcept {
        CHECK(mesh.RuntimeMaterial(0).IsNull() && mesh.RuntimeMaterial(-1).IsNull());
        CHECK(mesh.RenderMaterial(0) == SceneMaterialRef(MaterialAsset));
        auto made = mesh.CreateRuntimeMaterial(0);
        REQUIRE(made);
        const RuntimeMaterialId first = made.Value();
        CHECK(mesh.RuntimeMaterial(0) == first && mesh.RenderMaterial(0).runtime == first);
        CHECK(store.Count() == 1 && bench.Users(first) == 1);
        CHECK(store.Find(first)->parent == MaterialAsset);
        auto again = mesh.CreateRuntimeMaterial(0);
        REQUIRE(again);
        CHECK(again.Value() == first && bench.Users(first) == 1);
        // 같은 번호를 다시 넣어도 사용자는 그대로다.
        CHECK(mesh.SetRuntimeMaterial(0, first).IsOk());
        CHECK(bench.Users(first) == 1);

        SoftObjectRef<MaterialBase> same(bench.rig.allocator);
        same.asset = MaterialAsset;
        REQUIRE(mesh.SetMaterial(0, same));
        CHECK(mesh.RuntimeMaterial(0).IsNull() && store.Count() == 0);
        CHECK(mesh.RenderMaterial(0) == SceneMaterialRef(MaterialAsset));

        auto other = mesh.CreateRuntimeMaterial(0, ParentAsset);
        REQUIRE(other);
        CHECK(store.Count() == 1 && store.Find(other.Value())->parent == ParentAsset);
        auto third = mesh.CreateRuntimeMaterial(0, ParentAsset);
        REQUIRE(third);
        CHECK(!(third.Value() == other.Value()) && store.Count() == 1);
    });
    REQUIRE(bench.rig.world->DestroyComponent(component));
    RenderSceneFrame frame;
    REQUIRE(bench.rig.Frame(frame));
    bench.rig.connection->Commit(true);
    CHECK(store.Count() == 0);
}

// 슬롯을 없애면 런타임 머티리얼을 놓고 메시 슬롯 머티리얼로 돌아간다.
TEST(WorldIntegration_MeshRuntimeMaterialReleasedByTruncate) {
    MeshBench bench;
    REQUIRE(bench.ready);
    ObjectHandle actor;
    const ObjectHandle component = bench.rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    const RuntimeMaterialStore& store = bench.rig.scene->RuntimeMaterials();
    bench.With(component, [&](StaticMeshComponent& mesh) noexcept {
        REQUIRE(mesh.CreateRuntimeMaterial(0, ParentAsset));
        REQUIRE(mesh.CreateRuntimeMaterial(2, ParentAsset));
        CHECK(store.Count() == 2 && mesh.NumOverrideMaterials() == 3);
        CHECK(mesh.TruncateOverrideMaterials(1));
        CHECK(store.Count() == 1 && mesh.RuntimeMaterial(2).IsNull() &&
              !mesh.RuntimeMaterial(0).IsNull());
        CHECK(mesh.TruncateOverrideMaterials(0));
        CHECK(store.Count() == 0 && mesh.RenderMaterial(0) == SceneMaterialRef(MaterialAsset));
        // 놓은 자리를 다시 쓴다.
        CHECK(mesh.CreateRuntimeMaterial(2, ParentAsset) && store.Count() == 1);
    });
    RenderSceneFrame frame;
    REQUIRE(bench.rig.Frame(frame));
    bench.rig.connection->Commit(true);
}

// 오류는 값을 그대로 둔다: 등록 전 NotReady, null 번호와 음수 슬롯 InvalidArgument, 다른 World의
// 번호 NotFound, 머티리얼이 없는 슬롯 NotFound.
TEST(WorldIntegration_MeshRuntimeMaterialErrors) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.rig.AttachSecondWorld());
    auto foreign = bench.rig.secondScene->RuntimeMaterials().Create(MaterialAsset);
    REQUIRE(foreign);

    StaticMeshComponent loose(bench.rig.allocator);
    CHECK(loose.CreateRuntimeMaterial(0).Error() == ErrorCode::NotReady);
    CHECK(loose.NumOverrideMaterials() == 0);
    // 만들지 못해도 고른 원본은 override로 남는다.
    CHECK(loose.CreateRuntimeMaterial(0, ParentAsset).Error() == ErrorCode::NotReady);
    CHECK(loose.NumOverrideMaterials() == 1 && loose.RuntimeMaterial(0).IsNull());
    CHECK(loose.RenderMaterial(0) == SceneMaterialRef(ParentAsset));
    CHECK(loose.SetRuntimeMaterial(0, foreign.Value()).Error() == ErrorCode::NotReady);
    CHECK(loose.SetScalarOnMaterials(bench.Parameter("Wetness"), 1.0f).Error() ==
          ErrorCode::NotReady);

    ObjectHandle actor;
    const ObjectHandle component = bench.rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    bench.With(component, [&](StaticMeshComponent& mesh) noexcept {
        auto made = mesh.CreateRuntimeMaterial(0);
        REQUIRE(made);
        CHECK(mesh.SetRuntimeMaterial(0, RuntimeMaterialId{}).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(mesh.SetRuntimeMaterial(-1, made.Value()).Error() == ErrorCode::InvalidArgument);
        CHECK(mesh.SetRuntimeMaterial(0, foreign.Value()).Error() == ErrorCode::NotFound);
        CHECK(mesh.CreateRuntimeMaterial(-1).Error() == ErrorCode::InvalidArgument);
        CHECK(mesh.CreateRuntimeMaterial(3).Error() == ErrorCode::NotFound);
        CHECK(mesh.SetScalarOnMaterials(Name{}, 1.0f).Error() == ErrorCode::InvalidArgument);
        // 읽을 수 있는 슬롯 밖이면 만들지 않는다.
        constexpr int32 beyond = static_cast<int32>(ComponentMaterialSlotCount);
        CHECK(mesh.CreateRuntimeMaterial(beyond, ParentAsset).Error() ==
              ErrorCode::CapacityExceeded);
        CHECK(mesh.SetRuntimeMaterial(beyond, made.Value()).Error() == ErrorCode::CapacityExceeded);
        CHECK(bench.rig.scene->RuntimeMaterials().Count() == 1);
        CHECK(mesh.RuntimeMaterial(0) == made.Value() && bench.Users(made.Value()) == 1);
    });
    REQUIRE(bench.rig.secondScene->RuntimeMaterials().Release(foreign.Value()));
}

// 둘이 하나를 함께 쓰면 값도 하나고, 마지막 사용자가 놓을 때 사라진다. 만든 쪽이 따로 잡은 사용자는
// 컴포넌트와 관계없이 남는다.
TEST(WorldIntegration_MeshRuntimeMaterialShared) {
    MeshBench bench;
    REQUIRE(bench.ready);
    ObjectHandle firstActor;
    ObjectHandle secondActor;
    const ObjectHandle first = bench.rig.AddMesh(firstActor);
    const ObjectHandle second = bench.rig.AddMesh(secondActor);
    REQUIRE((!first.IsNull() && !second.IsNull()));
    RenderMaterialScene* materials = bench.rig.world->GetRenderMaterialScene();
    REQUIRE(materials != nullptr);
    auto made = materials->CreateRuntimeMaterial(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    for (const ObjectHandle component : {first, second}) {
        bench.With(component, [&](StaticMeshComponent& mesh) noexcept {
            CHECK(mesh.SetRuntimeMaterial(0, id).IsOk());
        });
    }

    CHECK(bench.Users(id) == 3);
    RenderSceneFrame frame;
    REQUIRE(bench.rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.adds.Size() == 2);
    CHECK(added.adds[0].desc.sectionMaterials[0] == added.adds[1].desc.sectionMaterials[0]);
    CHECK(FindAdd(frame, added.adds[0].desc.sectionMaterials[0]) != nullptr);
    bench.rig.connection->Commit(true);

    REQUIRE(bench.rig.world->DestroyComponent(first));
    REQUIRE(bench.rig.Frame(frame));
    bench.rig.connection->Commit(true);
    CHECK(bench.Users(id) == 2);
    materials->ReleaseRuntimeMaterial(id);
    CHECK(bench.Users(id) == 1);
    REQUIRE(bench.rig.world->DestroyComponent(second));
    REQUIRE(bench.rig.Frame(frame));
    bench.rig.connection->Commit(true);
    CHECK(bench.Users(id) == 0 && materials->RuntimeMaterialParent(id).IsNull());
}

// 같은 부모의 두 메시가 다른 값으로 그려진다. 값만 바꾸면 메시도 머티리얼도 다시 추가하지 않고 그
// 머티리얼의 값 교체 하나만 간다.
TEST(WorldIntegration_MeshRuntimeMaterialValueOnlyPacket) {
    MeshBench bench;
    REQUIRE(bench.ready);
    RenderMaterialScene* materials = bench.rig.world->GetRenderMaterialScene();
    REQUIRE(materials != nullptr);
    const Name wetness = bench.Parameter("Wetness");
    RuntimeMaterialId ids[2];
    for (usize index = 0; index < 2; ++index) {
        ObjectHandle actor;
        const ObjectHandle component = bench.rig.AddMesh(actor);
        REQUIRE(!component.IsNull());
        bench.With(component, [&](StaticMeshComponent& mesh) noexcept {
            auto made = mesh.CreateRuntimeMaterial(0);
            REQUIRE(made);
            ids[index] = made.Value();
        });
        CHECK(materials->SetScalar(ids[index], wetness, index == 0 ? 0.1f : 0.9f).IsOk());
    }

    RenderSceneFrame frame;
    REQUIRE(bench.rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.adds.Size() == 2);
    CHECK(!(added.adds[0].desc.sectionMaterials[0] == added.adds[1].desc.sectionMaterials[0]));
    const render::RenderMaterialAdd* first = FindAdd(frame, added.adds[0].desc.sectionMaterials[0]);
    const render::RenderMaterialAdd* second =
        FindAdd(frame, added.adds[1].desc.sectionMaterials[0]);
    REQUIRE((first != nullptr && second != nullptr));
    CHECK(first->desc.parameters[WetnessParameter].defaults[0] !=
          second->desc.parameters[WetnessParameter].defaults[0]);
    bench.rig.connection->Commit(true);
    REQUIRE(bench.rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    bench.rig.connection->Commit(true);

    REQUIRE(materials->SetScalar(ids[1], wetness, WetnessValue));
    REQUIRE(bench.rig.Frame(frame));
    const render::SceneChangeList& changed = frame.packets[0].changes;
    CHECK(changed.adds.IsEmpty() && changed.removes.IsEmpty() && changed.materialAdds.IsEmpty() &&
          changed.materialRemoves.IsEmpty());
    REQUIRE(changed.materialUpdates.Size() == 1);
    CHECK(changed.materialUpdates[0].parameters[WetnessParameter].defaults[0] == WetnessValue);
    bench.rig.connection->Commit(true);
    REQUIRE(bench.rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    bench.rig.connection->Commit(true);
}

// 모든 슬롯에 넣기: 파라미터가 있는 슬롯과 아직 모르는 슬롯은 런타임 머티리얼이 되고, 없는 것을
// 아는 슬롯은 에셋 그대로다. 메시를 모르면 NotReady다.
TEST(WorldIntegration_MeshRuntimeMaterialOnMaterials) {
    MeshBench bench;
    REQUIRE(bench.ready);
    const render::RenderMaterialDesc plain;
    FakeResources::Entry& plainEntry = bench.rig.resources.Ensure(PlainMaterial);
    plainEntry.state = MaterialRenderState::Ready;
    plainEntry.desc = &plain;
    // 두 머티리얼은 장면이 이미 쓰고 있어 파라미터를 안다.
    REQUIRE(bench.rig.connection->UseMaterial(MaterialAsset));
    REQUIRE(bench.rig.connection->UseMaterial(PlainMaterial));

    auto actor = bench.rig.world->SpawnActor<SceneActor>();
    REQUIRE(actor);
    auto added = bench.rig.world->AddComponent<StaticMeshComponent>(actor.Value());
    REQUIRE(added);
    const Name wetness = bench.Parameter("Wetness");
    const Name tint = bench.Parameter("Tint");
    const RuntimeMaterialStore& store = bench.rig.scene->RuntimeMaterials();
    bench.With(added.Value(), [&](StaticMeshComponent& mesh) noexcept {
        CHECK(mesh.SetScalarOnMaterials(wetness, 1.0f).Error() == ErrorCode::NotReady);
        // override가 있어도 메시 슬롯을 모르면 일부에만 넣지 않는다.
        SoftObjectRef<MaterialBase> early(bench.rig.allocator);
        early.asset = MaterialAsset;
        REQUIRE(mesh.SetMaterial(0, early));
        CHECK(mesh.SetScalarOnMaterials(wetness, 1.0f).Error() == ErrorCode::NotReady);
        CHECK(mesh.RuntimeMaterial(0).IsNull() && store.Count() == 0);
        REQUIRE(mesh.SetMaterial(0, SoftObjectRef<MaterialBase>(bench.rig.allocator)));

        SoftObjectRef<StaticMesh> asset(bench.rig.allocator);
        asset.asset = MeshAsset;
        StaticMeshLoadInfo info(bench.rig.allocator);
        info.materialSlotCount = 3;
        REQUIRE(mesh.SetStaticMesh(asset));
        for (const AssetId material : {MaterialAsset, PlainMaterial, UnreadMaterial}) {
            REQUIRE(info.renderSlotMaterials.TryPushBack(material));
        }

        REQUIRE(mesh.ApplyLoadedMeshInfo(MeshAsset, info));
        CHECK(mesh.SetScalarOnMaterials(wetness, WetnessValue).IsOk());
        CHECK(!mesh.RuntimeMaterial(0).IsNull() && mesh.RuntimeMaterial(1).IsNull() &&
              !mesh.RuntimeMaterial(2).IsNull());
        CHECK(mesh.RenderMaterial(1) == SceneMaterialRef(PlainMaterial));
        CHECK(store.Count() == 2);
        for (const int32 slot : {0, 2}) {
            const RuntimeMaterialValue* value =
                store.FindValue(mesh.RuntimeMaterial(slot), RuntimeMaterialParameter(wetness));
            REQUIRE(value != nullptr);
            CHECK(value->numbers[0] == WetnessValue && value->optional);
        }

        // 이미 런타임인 슬롯은 그대로 쓴다.
        const RuntimeMaterialId first = mesh.RuntimeMaterial(0);
        CHECK(mesh.SetVectorOnMaterials(tint, LinearColor(1.0f, 0.5f, 0.25f, 1.0f)).IsOk());
        CHECK(mesh.RuntimeMaterial(0) == first && store.Count() == 2);
        CHECK(store.Find(first)->values.Size() == 2);
        // Tint는 Scalar가 아니다. 아는 슬롯은 넣지 않는다.
        CHECK(mesh.SetScalarOnMaterials(tint, 1.0f).IsOk());
        const RuntimeMaterialValue* kept = store.FindValue(first, RuntimeMaterialParameter(tint));
        REQUIRE(kept != nullptr);
        CHECK(kept->type == material::MaterialParameterType::Vector && kept->numbers[1] == 0.5);
    });
    bench.rig.connection->UnuseMaterial(MaterialAsset);
    bench.rig.connection->UnuseMaterial(PlainMaterial);
}

} // namespace mesh_runtime_material_tests_file
