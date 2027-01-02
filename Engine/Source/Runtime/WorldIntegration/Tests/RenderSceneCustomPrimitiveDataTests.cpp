#include "MeshLodTestSupport.h"
#include "RuntimeMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/ArrowComponent.generated.h>
#include <WorldIntegration/Components/ArrowComponent.h>

// custom primitive data가 장면 packet으로 나가는 규칙과 파라미터 이름으로 넣는 함수의
// 시험이다(Docs/Design/Renderer 58.7절, 58.9절 시험 4).
namespace rocks::test {

namespace render_scene_custom_primitive_data_tests_file {

using namespace rocks::test::mesh_lod_test_support;
using namespace rocks::test::runtime_material_test_support;

constexpr AssetId DataReplacementMaterial{Guid{0x5253435000000000ull, 1}};
constexpr usize DataLimit = PrimitiveComponent::MaxCustomPrimitiveDataFloats;

// 정적 메시 하나가 있는 장면이다.
struct DataRig : LodRig {
    bool Show() noexcept {
        RenderSceneFrame frame;
        if (!Begin() || !AddStatic() || !Static([](StaticMeshComponent& mesh) noexcept {
                mesh.SetMobility(ComponentMobility::Movable);
                return true;
            }) ||
            !Frame(frame) || Changes(frame).adds.Size() != 1) {
            return false;
        }

        instance = Changes(frame).adds[0].id;
        connection->Commit(true);
        return true;
    }

    bool Set(usize index, float value) noexcept {
        return Static([&](StaticMeshComponent& mesh) noexcept {
            return mesh.SetCustomPrimitiveDataFloat(index, value).IsOk();
        });
    }

    render::RenderInstanceId instance;
};

// 인스턴스를 그대로 두고 id의 값만 values로 바꾸는 packet인가다.
bool SendsOnly(const RenderSceneFrame& frame, render::RenderInstanceId id,
               std::initializer_list<float> values) noexcept {
    const Span<const render::RenderCustomPrimitiveDataUpdate> updates =
        Changes(frame).customPrimitiveDataUpdates;
    if (!KeepsInstances(frame) || updates.Size() != 1 || !(updates[0].id == id) ||
        updates[0].values.Size() != values.size()) {
        return false;
    }

    usize index = 0;
    for (const float value : values) {
        if (updates[0].values[index++] != value) {
            return false;
        }
    }

    return true;
}

bool SendsNoData(const RenderSceneFrame& frame) noexcept {
    return Changes(frame).customPrimitiveDataUpdates.IsEmpty();
}

} // namespace render_scene_custom_primitive_data_tests_file

using namespace render_scene_custom_primitive_data_tests_file;

// 추가는 그때의 값을 싣는다. 그 뒤의 변경은 프레임에 몇 번이든 갱신 하나이고, 렌더 상태는 그대로다.
TEST(WorldIntegration_CustomPrimitiveDataSendsValuesOnly) {
    DataRig rig;
    REQUIRE(rig.Begin() && rig.AddStatic());
    REQUIRE(rig.Set(1, 2.0f));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1);
    const Span<const float> added = Changes(frame).adds[0].desc.customPrimitiveData;
    REQUIRE(added.Size() == 2);
    CHECK(added[0] == 0.0f && added[1] == 2.0f);
    CHECK(SendsNoData(frame));
    const render::RenderInstanceId instance = Changes(frame).adds[0].id;
    rig.connection->Commit(true);

    REQUIRE(rig.Set(0, 3.0f) && rig.Set(0, 4.0f));
    REQUIRE(rig.Frame(frame));
    CHECK(SendsOnly(frame, instance, {4.0f, 2.0f}));
    // packet은 컴포넌트가 아니라 프레임의 메모리를 가리킨다.
    REQUIRE(rig.Set(0, 9.0f));
    CHECK(Changes(frame).customPrimitiveDataUpdates[0].values[0] == 4.0f);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(SendsOnly(frame, instance, {9.0f, 2.0f}));
    rig.connection->Commit(true);

    // 같은 값은 보내지 않고, 실행 중 값을 버리면 빈 기본값을 보낸다.
    REQUIRE(rig.Set(0, 9.0f) && rig.Frame(frame));
    CHECK(KeepsInstances(frame) && SendsNoData(frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
        mesh.ResetCustomPrimitiveData();
        return true;
    }));
    REQUIRE(rig.Frame(frame));
    CHECK(SendsOnly(frame, instance, {}));
    rig.connection->Commit(true);
}

// 거부된 갱신은 마지막 값으로 다시 나가고, 거부된 추가는 추가가 지금 값을 싣는다.
TEST(WorldIntegration_CustomPrimitiveDataResendsRejected) {
    DataRig rig;
    REQUIRE(rig.Begin() && rig.AddStatic());
    RenderSceneFrame frame;
    REQUIRE(rig.Set(0, 1.0f) && rig.Frame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1);
    rig.connection->Commit(false);
    REQUIRE(rig.Set(0, 2.0f) && rig.Frame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1 && SendsNoData(frame));
    CHECK(Changes(frame).adds[0].desc.customPrimitiveData[0] == 2.0f);
    const render::RenderInstanceId instance = Changes(frame).adds[0].id;
    rig.connection->Commit(true);

    REQUIRE(rig.Set(0, 3.0f) && rig.Frame(frame));
    CHECK(SendsOnly(frame, instance, {3.0f}));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(SendsOnly(frame, instance, {3.0f}));
    rig.connection->Commit(false);
    REQUIRE(rig.Set(0, 4.0f) && rig.Frame(frame));
    CHECK(SendsOnly(frame, instance, {4.0f}));
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(SendsNoData(frame));
    rig.connection->Commit(true);
}

// 메시를 바꾸기를 기다리는 동안의 값은 화면의 행에 간다. 교체와 같은 packet의 값도 그 행에 한 번만
// 가고, 교체가 받아들여지기 전에 바뀐 값은 다음 packet이 싣는다.
TEST(WorldIntegration_CustomPrimitiveDataDuringMeshSwap) {
    DataRig rig;
    REQUIRE(rig.Show());
    rig.resources.waitingLod = 1;
    REQUIRE(rig.Static(
        [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(2).IsOk(); }));
    RenderSceneFrame frame;
    REQUIRE(rig.Set(0, 1.0f) && rig.Frame(frame));
    CHECK(SendsOnly(frame, rig.instance, {1.0f}));
    rig.connection->Commit(true);

    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(rig.Set(0, 2.0f) && rig.Frame(frame));
    REQUIRE(Changes(frame).meshUpdates.Size() == 1);
    REQUIRE(Changes(frame).customPrimitiveDataUpdates.Size() == 1);
    CHECK(Changes(frame).customPrimitiveDataUpdates[0].id == rig.instance);
    CHECK(Changes(frame).customPrimitiveDataUpdates[0].values[0] == 2.0f);
    REQUIRE(rig.Set(0, 3.0f));
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(SendsOnly(frame, rig.instance, {3.0f}));
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(SendsNoData(frame));
    rig.connection->Commit(true);
}

// 입자 행도 추가와 갱신에 컴포넌트의 값을 싣는다.
TEST(WorldIntegration_CustomPrimitiveDataOfParticles) {
    LodRig rig;
    REQUIRE(rig.Begin());
    auto actor = rig.world->SpawnActor<SceneActor>();
    REQUIRE(actor);
    auto host = rig.world->AddComponent<ArrowComponent>(actor.Value());
    REQUIRE(host);
    const auto set = [&rig, &host](float value) noexcept {
        return rig.world->With<ArrowComponent>(
            host.Value(), [value](ArrowComponent& arrow) noexcept {
                CHECK(arrow.SetCustomPrimitiveDataFloat(0, value));
            });
    };
    REQUIRE(set(1.0f));
    auto added = rig.scene->AddParticlePrimitive(host.Value(), render::RenderLocalBounds{});
    REQUIRE(added);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1);
    REQUIRE(Changes(frame).adds[0].desc.customPrimitiveData.Size() == 1);
    CHECK(Changes(frame).adds[0].desc.customPrimitiveData[0] == 1.0f);
    const render::RenderInstanceId instance = Changes(frame).adds[0].id;
    rig.connection->Commit(true);

    REQUIRE(set(2.0f));
    rig.scene->MarkCustomPrimitiveDataDirty(added.Value());
    rig.scene->MarkCustomPrimitiveDataDirty(RenderPrimitiveId{});
    REQUIRE(rig.Frame(frame));
    CHECK(SendsOnly(frame, instance, {2.0f}));
    rig.connection->Commit(true);
}

// 이름은 그 종류의 파라미터가 custom primitive data를 읽는 첫 슬롯에서 찾는다.
TEST(WorldIntegration_CustomPrimitiveDataByName) {
    constexpr uint32 ScalarIndex = 5;
    // 마지막 둘만 남는 번호다.
    constexpr uint32 VectorIndex = DataLimit - 2;
    DataRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    REQUIRE(rig.Show());
    const Name wetness = parent.Named("Wetness").name;
    const Name tint = parent.Named("Tint").name;
    const Name missing = parent.Named("NoSuchParameter").name;
    const LinearColor color(0.1f, 0.2f, 0.3f, 0.4f);
    const auto on = [&rig](const auto& action) noexcept {
        return rig.Static([&action](StaticMeshComponent& mesh) noexcept {
            action(mesh);
            return true;
        });
    };
    // 파라미터는 있지만 custom primitive data를 읽지 않는다.
    REQUIRE(on([&](StaticMeshComponent& mesh) noexcept {
        CHECK(mesh.CustomPrimitiveDataIndexForScalar(wetness).Error() == ErrorCode::NotFound);
        CHECK(mesh.SetScalarForCustomPrimitiveData(wetness, 1.0f).Error() == ErrorCode::NotFound);
        CHECK(mesh.CustomPrimitiveData().IsEmpty());
    }));

    parent.ReadPrimitiveData(static_cast<int32>(ScalarIndex), static_cast<int32>(VectorIndex));
    REQUIRE(on([&](StaticMeshComponent& mesh) noexcept {
        auto scalar = mesh.CustomPrimitiveDataIndexForScalar(wetness);
        auto vector = mesh.CustomPrimitiveDataIndexForVector(tint);
        REQUIRE(scalar && vector);
        CHECK(scalar.Value() == ScalarIndex && vector.Value() == VectorIndex);
        // 종류가 다르거나 없는 이름이다.
        CHECK(mesh.CustomPrimitiveDataIndexForVector(wetness).Error() == ErrorCode::NotFound);
        CHECK(mesh.CustomPrimitiveDataIndexForScalar(tint).Error() == ErrorCode::NotFound);
        CHECK(mesh.SetScalarForCustomPrimitiveData(missing, 1.0f).Error() == ErrorCode::NotFound);
        CHECK(mesh.SetScalarForCustomPrimitiveData(Name{}, 1.0f).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(mesh.CustomPrimitiveData().IsEmpty());

        CHECK(mesh.SetScalarForCustomPrimitiveData(wetness, 0.5f));
        CHECK(mesh.SetVectorForCustomPrimitiveData(tint, color));
        CHECK(mesh.DefaultCustomPrimitiveData().IsEmpty());
        const Span<const float> data = mesh.CustomPrimitiveData();
        REQUIRE(data.Size() == DataLimit);
        CHECK(data[ScalarIndex] == 0.5f);
        CHECK(data[VectorIndex] == color.r && data[VectorIndex + 1] == color.g);

        // 런타임 머티리얼은 부모의 번호를 쓴다.
        REQUIRE(mesh.CreateRuntimeMaterial(0));
        auto runtime = mesh.CustomPrimitiveDataIndexForScalar(wetness);
        CHECK(runtime && runtime.Value() == ScalarIndex);

        CHECK(mesh.SetScalarForDefaultCustomPrimitiveData(wetness, 0.25f));
        CHECK(mesh.SetVectorForDefaultCustomPrimitiveData(tint, color));
        REQUIRE(mesh.DefaultCustomPrimitiveData().Size() == DataLimit);
        CHECK(mesh.CustomPrimitiveData()[ScalarIndex] == 0.25f);
    }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

// 등록하지 않았거나 머티리얼을 읽지 못했으면 NotReady이고, 읽기에 실패한 머티리얼은 건너뛴다.
TEST(WorldIntegration_CustomPrimitiveDataByNameWaitsForMaterials) {
    DataRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.ReadPrimitiveData(0, 1);
    parent.Install(rig.resources);
    REQUIRE(rig.Show());
    const Name wetness = parent.Named("Wetness").name;
    StaticMeshComponent loose(rig.allocator);
    CHECK(loose.CustomPrimitiveDataIndexForScalar(wetness).Error() == ErrorCode::NotReady);

    REQUIRE(rig.Static([&](StaticMeshComponent& mesh) noexcept {
        SoftObjectRef<MaterialBase> material(rig.allocator);
        material.asset = DataReplacementMaterial;
        return mesh.SetMaterial(0, material).IsOk();
    }));
    const auto errorNow = [&]() noexcept {
        ErrorCode error = ErrorCode::None;
        (void)rig.Static([&](StaticMeshComponent& mesh) noexcept {
            auto found = mesh.CustomPrimitiveDataIndexForScalar(wetness);
            error = found ? ErrorCode::None : found.Error();
            return true;
        });
        return error;
    };
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(errorNow() == ErrorCode::NotReady);
    rig.resources.Ensure(DataReplacementMaterial).state = MaterialRenderState::Failed;
    CHECK(errorNow() == ErrorCode::NotFound);
    rig.resources.Ensure(DataReplacementMaterial).state = MaterialRenderState::Ready;
    CHECK(errorNow() == ErrorCode::None);
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

} // namespace rocks::test
