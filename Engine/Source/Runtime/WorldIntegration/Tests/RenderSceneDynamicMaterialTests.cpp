#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <TestSupport/Test.h>

// 메시 컴포넌트의 동적 머티리얼 인스턴스가 렌더 장면에 실리는 시험이다(Docs/Design/MaterialSystem
// 9.6절 "월드 메시 컴포넌트의 동적 인스턴스"): 부모 다음의 자기 추가, 바뀐 값만 갱신, 거부된
// packet의 재전송, 표 돌려 쓰기, 제거 순서, 없는 이름의 Warning 한 번.
namespace rocks::test {

namespace render_scene_dynamic_material_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr float FirstSpeed = 120.0f;
constexpr float SecondSpeed = 240.0f;
constexpr double ParentSpeed = 5.0;
constexpr float MaxOffset = 12.5f;
constexpr Guid SpeedId{0x5253445953504400ull, 2};
// 파라미터 테이블은 key 순서다. Speed보다 앞에 온다.
constexpr Guid ExtraId{0x5253445953504400ull, 1};
constexpr double ExtraValue = 3.0;
// 표 수가 더 늘지 않는지 보는 프레임 수다.
constexpr uint32 AnimatedFrames = 12;
constexpr uint32 AnimatedTableLimit = 3;
// 놓은 index가 다시 나올 때까지 만들어 보는 인스턴스 수다(놓은 id는 둘이다).
constexpr uint32 ReuseAttempts = 4;

// 부모 머티리얼에 scalar 파라미터 Speed 하나를 둔 장면이다.
struct DynamicRig {
    DynamicRig() noexcept : names(allocator), parameters(allocator) {
        if (!names.Initialize()) {
            return;
        }

        auto speedName = names.TryIntern("Speed");
        auto missingName = names.TryIntern("Missing");
        material::MaterialParameterInfo info(allocator);
        if (!speedName || !missingName) {
            return;
        }

        speed = speedName.Value();
        missing = missingName.Value();
        info.name = speed;
        info.key.parameterId = SpeedId;
        info.type = material::MaterialParameterType::Scalar;
        info.defaults[0] = ParentSpeed;
        if (!parameters.TryPushBack(Move(info))) {
            return;
        }

        rig.resources.materialDesc.parameters = parameters.View();
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        ready = rig.Begin();
    }

    // 슬롯 0에 인스턴스를 만들고 Speed를 정한 메시를 더한다.
    ObjectHandle AddDynamicMesh(ObjectHandle& actor, float value) noexcept {
        const ObjectHandle mesh = rig.AddMesh(actor);
        const bool made = IsTrue(rig.world->With<StaticMeshComponent>(
            mesh, [&](StaticMeshComponent& component) noexcept {
                return component.CreateDynamicMaterialInstance(0).IsOk() &&
                       component.SetMaterialScalar(0, speed, value).IsOk();
            }));
        return made ? mesh : ObjectHandle{};
    }

    bool Set(ObjectHandle mesh, Name name, float value) noexcept {
        return IsTrue(rig.world->With<StaticMeshComponent>(
            mesh, [&](StaticMeshComponent& component) noexcept {
                return component.SetMaterialScalar(0, name, value).IsOk();
            }));
    }

    // 프레임을 받아들이고 lane 마커를 지난다.
    bool Accept() noexcept {
        rig.connection->Commit(true);
        const bool settled = rig.Settle();
        rig.connection->Update();
        return settled;
    }

    SystemAllocator allocator;
    NamePool names;
    Name speed;
    Name missing;
    Array<material::MaterialParameterInfo> parameters;
    SceneRig rig;
    bool ready = false;
};

const render::RenderMaterialAdd* FindAdd(const render::SceneChangeList& changes,
                                         render::RenderMaterialId id) noexcept {
    for (const render::RenderMaterialAdd& add : changes.materialAdds) {
        if (add.id == id) {
            return &add;
        }
    }

    return nullptr;
}

bool Removes(const render::SceneChangeList& changes, render::RenderMaterialId id) noexcept {
    for (const render::RenderMaterialId removed : changes.materialRemoves) {
        if (removed == id) {
            return true;
        }
    }

    return false;
}

} // namespace render_scene_dynamic_material_tests_file

using namespace render_scene_dynamic_material_tests_file;

// 두 메시가 같은 부모를 쓰고 하나만 동적이면 추가가 둘(부모·인스턴스)이고, 인스턴스만 바꾼 값을
// 갖는다. 값이 바뀐 프레임에만 갱신이 실린다.
TEST(WorldIntegration_RenderSceneDynamicMaterialOwnValues) {
    DynamicRig scene;
    REQUIRE(scene.ready);
    ObjectHandle sharedActor;
    ObjectHandle dynamicActor;
    REQUIRE(!scene.rig.AddMesh(sharedActor).IsNull());
    const ObjectHandle mesh = scene.AddDynamicMesh(dynamicActor, FirstSpeed);
    REQUIRE(!mesh.IsNull());

    RenderSceneFrame frame;
    REQUIRE(scene.rig.Frame(frame) && frame.packets.Size() == 1);
    const render::SceneChangeList& changes = frame.packets[0].changes;
    REQUIRE(changes.adds.Size() == 2);
    const render::RenderMaterialId shared = changes.adds[0].desc.sectionMaterials[0];
    const render::RenderMaterialId own = changes.adds[1].desc.sectionMaterials[0];
    CHECK(!(shared == own));
    const render::RenderMaterialAdd* sharedAdd = FindAdd(changes, shared);
    const render::RenderMaterialAdd* ownAdd = FindAdd(changes, own);
    REQUIRE(sharedAdd != nullptr && ownAdd != nullptr && sharedAdd < ownAdd);
    CHECK(sharedAdd->desc.parameters[0].defaults[0] == ParentSpeed);
    CHECK(ownAdd->desc.parameters[0].defaults[0] == static_cast<double>(FirstSpeed));
    CHECK(changes.materialUpdates.IsEmpty());
    CHECK(scene.rig.connection->LiveDynamicMaterials() == 1);
    REQUIRE(scene.Accept());

    // 바뀐 것이 없으면 아무것도 싣지 않는다. 같은 값을 다시 적어도 그렇다.
    REQUIRE(scene.Set(mesh, scene.speed, FirstSpeed));
    REQUIRE(scene.rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    CHECK(frame.packets[0].changes.materialAdds.IsEmpty());
    REQUIRE(scene.Accept());

    REQUIRE(scene.Set(mesh, scene.speed, SecondSpeed));
    REQUIRE(scene.rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.materialUpdates[0].id == own);
    CHECK(frame.packets[0].changes.materialUpdates[0].parameters[0].defaults[0] ==
          static_cast<double>(SecondSpeed));
    CHECK(frame.packets[0].changes.adds.IsEmpty());
    REQUIRE(scene.Accept());
}

// 갱신은 값만 바뀌어도 텍스처·텍스처 크기·최대 변위를 추가 때와 같게 싣는다. 하나라도 빠지면
// 렌더러가 갱신을 버리거나(수가 다르다) 값이 초기값으로 돌아간다.
TEST(WorldIntegration_RenderSceneDynamicMaterialUpdateKeepsDesc) {
    DynamicRig scene;
    REQUIRE(scene.ready);
    const render::RenderTextureRef textures[] = {render::RenderTextureRef{},
                                                 render::RenderTextureRef{}};
    const render::RenderTextureExtent extents[] = {{256, 128, 1}, {64, 64, 4}};
    render::RenderMaterialDesc& parent = scene.rig.resources.materialDesc;
    parent.referencedTextureCount = 2;
    parent.textures = textures;
    parent.textureExtents = extents;
    parent.maxWorldPositionOffset = MaxOffset;
    ObjectHandle actor;
    const ObjectHandle mesh = scene.AddDynamicMesh(actor, FirstSpeed);
    REQUIRE(!mesh.IsNull());
    RenderSceneFrame frame;
    REQUIRE(scene.rig.Frame(frame) && scene.Accept());

    REQUIRE(scene.Set(mesh, scene.speed, SecondSpeed));
    REQUIRE(scene.rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    const render::RenderMaterialUpdate& update = frame.packets[0].changes.materialUpdates[0];
    CHECK(update.textures.Size() == 2);
    REQUIRE(update.textureExtents.Size() == 2);
    CHECK(update.textureExtents[0].x == 256 && update.textureExtents[1].z == 4);
    CHECK(update.maxWorldPositionOffset == MaxOffset);
    REQUIRE(scene.Accept());
}

// 받아들여지지 않은 추가·갱신은 다음 packet에 다시 실린다.
TEST(WorldIntegration_RenderSceneDynamicMaterialRejectedPacket) {
    DynamicRig scene;
    REQUIRE(scene.ready);
    ObjectHandle actor;
    const ObjectHandle mesh = scene.AddDynamicMesh(actor, FirstSpeed);
    REQUIRE(!mesh.IsNull());

    RenderSceneFrame frame;
    REQUIRE(scene.rig.Frame(frame));
    const usize adds = frame.packets[0].changes.materialAdds.Size();
    scene.rig.connection->Commit(false);
    REQUIRE(scene.rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialAdds.Size() == adds);
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    REQUIRE(scene.Accept());

    REQUIRE(scene.Set(mesh, scene.speed, SecondSpeed));
    REQUIRE(scene.rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.Size() == 1);
    scene.rig.connection->Commit(false);
    REQUIRE(scene.rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.materialUpdates[0].parameters[0].defaults[0] ==
          static_cast<double>(SecondSpeed));
    REQUIRE(scene.Accept());
    REQUIRE(scene.rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialUpdates.IsEmpty());
    REQUIRE(scene.Accept());
}

// 매 프레임 바꿔도 보낸 표는 packet이 도는 동안 그대로고, 표 수는 늘지 않는다.
TEST(WorldIntegration_RenderSceneDynamicMaterialTableRotation) {
    DynamicRig scene;
    REQUIRE(scene.ready);
    ObjectHandle actor;
    const ObjectHandle mesh = scene.AddDynamicMesh(actor, 0.0f);
    REQUIRE(!mesh.IsNull());
    RenderSceneFrame frame;
    REQUIRE(scene.rig.Frame(frame) && scene.Accept());

    const material::MaterialParameterInfo* tables[AnimatedFrames] = {};
    uint32 distinct = 0;
    const material::MaterialParameterInfo* previous = nullptr;
    for (uint32 index = 0; index < AnimatedFrames; ++index) {
        const float value = static_cast<float>(index + 1);
        REQUIRE(scene.Set(mesh, scene.speed, value));
        REQUIRE(scene.rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
        const material::MaterialParameterInfo* table =
            frame.packets[0].changes.materialUpdates[0].parameters.Data();
        CHECK(table != previous);
        // 렌더러가 아직 빌린 앞 표는 바뀌지 않았다.
        if (previous != nullptr) {
            CHECK(previous->defaults[0] == static_cast<double>(value - 1.0f));
        }

        bool known = false;
        for (uint32 entry = 0; entry < distinct; ++entry) {
            known = known || tables[entry] == table;
        }

        if (!known) {
            tables[distinct++] = table;
        }

        previous = table;
        REQUIRE(scene.Accept());
    }

    CHECK(distinct <= AnimatedTableLimit);
}

// 컴포넌트를 지우면 인스턴스와 부모가 제거에 실리고, 마커가 지난 뒤 부모 자원을 놓는다.
TEST(WorldIntegration_RenderSceneDynamicMaterialRelease) {
    DynamicRig scene;
    REQUIRE(scene.ready);
    ObjectHandle actor;
    REQUIRE(!scene.AddDynamicMesh(actor, FirstSpeed).IsNull());
    RenderSceneFrame frame;
    REQUIRE(scene.rig.Frame(frame));
    const render::RenderMaterialId own = frame.packets[0].changes.adds[0].desc.sectionMaterials[0];
    REQUIRE(scene.Accept());

    REQUIRE(scene.rig.world->DestroyActor(actor).IsOk());
    REQUIRE(scene.rig.Frame(frame));
    CHECK(scene.rig.connection->LiveDynamicMaterials() == 0);
    CHECK(frame.packets[0].changes.removes.Size() == 1);
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 2);
    CHECK(Removes(frame.packets[0].changes, own));
    CHECK(scene.rig.resources.Ensure(MaterialAsset).users == 1);
    REQUIRE(scene.Accept());
    CHECK(scene.rig.resources.Ensure(MaterialAsset).users == 0);
}

// 제거가 받아들여지면 id index는 곧바로 다시 쓰이고 옛 값 표는 lane 마커 뒤에 사라진다. 그 사이에
// 만든 인스턴스가 같은 index를 받아도 옛 항목과 섞이지 않고, 옛 항목이 사라진 뒤에도 남는다.
TEST(WorldIntegration_RenderSceneDynamicMaterialIndexReuse) {
    DynamicRig scene;
    REQUIRE(scene.ready);
    ObjectHandle actor;
    REQUIRE(!scene.AddDynamicMesh(actor, FirstSpeed).IsNull());
    RenderSceneFrame frame;
    REQUIRE(scene.rig.Frame(frame));
    const render::RenderMaterialId old = frame.packets[0].changes.adds[0].desc.sectionMaterials[0];
    REQUIRE(scene.Accept());
    REQUIRE(scene.rig.world->DestroyActor(actor).IsOk());
    REQUIRE(scene.rig.Frame(frame));

    // 마커를 살피는 Update를 부르지 않는다: 옛 항목이 남아 있다.
    RenderSceneConnection& connection = *scene.rig.connection;
    connection.Commit(true);
    DynamicMaterialValues values(scene.allocator);
    REQUIRE(values.SetScalar(scene.speed, SecondSpeed).IsOk());
    render::RenderMaterialId reused;
    for (uint32 attempt = 0; attempt < ReuseAttempts && reused.slot.IsNull(); ++attempt) {
        auto made = connection.UseDynamicMaterial(MaterialAsset);
        REQUIRE(made);
        const auto applied = connection.ApplyDynamicMaterial(made.Value(), values);
        CHECK(applied && applied.Value());
        if (made.Value().slot.index == old.slot.index) {
            reused = made.Value();
        }
    }

    REQUIRE(!reused.slot.IsNull());
    CHECK(reused.slot.generation != old.slot.generation);
    connection.Update();
    const auto kept = connection.ApplyDynamicMaterial(reused, values);
    CHECK(kept && kept.Value());
    CHECK(connection.ApplyDynamicMaterial(old, values).Error() == ErrorCode::NotFound);
}

// 부모를 다시 저장하면 인스턴스도 부모와 같은 packet에서 교체된다: 새 부모의 파라미터 모양에
// 자기 값을 다시 얹고, 거부되면 다시 싣는다. 옛 판은 둘 다 받아들여진 뒤에 놓인다.
TEST(WorldIntegration_RenderSceneDynamicMaterialFollowsParentReplace) {
    DynamicRig scene;
    REQUIRE(scene.ready);
    ObjectHandle actor;
    const ObjectHandle mesh = scene.AddDynamicMesh(actor, FirstSpeed);
    REQUIRE(!mesh.IsNull());
    RenderSceneFrame frame;
    REQUIRE(scene.rig.Frame(frame));
    const render::RenderMaterialId own = frame.packets[0].changes.adds[0].desc.sectionMaterials[0];
    REQUIRE(scene.Accept());

    // 새 부모는 Speed 앞에 파라미터 하나가 더 있다.
    Array<material::MaterialParameterInfo> grown(scene.allocator);
    material::MaterialParameterInfo extra(scene.allocator);
    extra.name = scene.missing;
    extra.key.parameterId = ExtraId;
    extra.type = material::MaterialParameterType::Scalar;
    extra.defaults[0] = ExtraValue;
    REQUIRE(grown.TryPushBack(Move(extra)));
    material::MaterialParameterInfo speed(scene.allocator);
    speed.name = scene.speed;
    speed.key.parameterId = SpeedId;
    speed.type = material::MaterialParameterType::Scalar;
    speed.defaults[0] = ParentSpeed;
    REQUIRE(grown.TryPushBack(Move(speed)));
    render::RenderMaterialDesc next = scene.rig.resources.materialDesc;
    next.parameters = grown.View();
    scene.rig.resources.Ensure(MaterialAsset).desc = &next;
    scene.rig.resources.listedMaterials[0] = MaterialAsset;

    for (const bool accepted : {false, true}) {
        REQUIRE(scene.rig.Frame(frame));
        const render::SceneChangeList& changes = frame.packets[0].changes;
        CHECK(changes.materialAdds.IsEmpty() && changes.materialRemoves.IsEmpty());
        CHECK(changes.materialUpdates.IsEmpty() && changes.adds.IsEmpty());
        REQUIRE(changes.materialReplaces.Size() == 2);
        CHECK(!(changes.materialReplaces[0].id == own));
        CHECK(changes.materialReplaces[1].id == own);
        const Span<const material::MaterialParameterInfo> sent =
            changes.materialReplaces[1].desc.parameters;
        REQUIRE(sent.Size() == 2);
        CHECK(sent[0].defaults[0] == ExtraValue);
        CHECK(sent[1].defaults[0] == static_cast<double>(FirstSpeed));
        CHECK(scene.rig.resources.released.materials == 0);
        scene.rig.connection->Commit(accepted);
    }

    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialReplaces.IsEmpty());
    CHECK(scene.rig.resources.released.materials == 1);
    REQUIRE(scene.Accept());

    // 교체 뒤의 값 갱신은 새 모양으로 간다.
    REQUIRE(scene.Set(mesh, scene.speed, SecondSpeed));
    REQUIRE(scene.rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    const render::RenderMaterialUpdate& update = frame.packets[0].changes.materialUpdates[0];
    REQUIRE(update.id == own && update.parameters.Size() == 2);
    CHECK(update.parameters[1].defaults[0] == static_cast<double>(SecondSpeed));
    REQUIRE(scene.Accept());
}

// 부모가 준비되기 전에 적은 값도 준비된 뒤 첫 추가에 실린다. 실패한 부모는 null로 그리고 인스턴스를
// 놓는다.
TEST(WorldIntegration_RenderSceneDynamicMaterialWaitsForParent) {
    DynamicRig scene;
    REQUIRE(scene.ready);
    FakeResources::Entry& parent = scene.rig.resources.Ensure(MaterialAsset);
    parent.state = MaterialRenderState::Loading;
    ObjectHandle actor;
    REQUIRE(!scene.AddDynamicMesh(actor, SecondSpeed).IsNull());
    RenderSceneFrame frame;
    REQUIRE(scene.rig.Frame(frame));
    CHECK(frame.packets[0].changes.adds.IsEmpty());
    REQUIRE(scene.Accept());

    parent.state = MaterialRenderState::Ready;
    REQUIRE(scene.rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    const render::RenderMaterialAdd* own = FindAdd(
        frame.packets[0].changes, frame.packets[0].changes.adds[0].desc.sectionMaterials[0]);
    REQUIRE(own != nullptr);
    CHECK(own->desc.parameters[0].defaults[0] == static_cast<double>(SecondSpeed));
    REQUIRE(scene.Accept());
    REQUIRE(scene.rig.world->DestroyActor(actor).IsOk());
    REQUIRE(scene.rig.Frame(frame) && scene.Accept());

    parent.state = MaterialRenderState::Failed;
    REQUIRE(!scene.AddDynamicMesh(actor, FirstSpeed).IsNull());
    REQUIRE(scene.rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    CHECK(frame.packets[0].changes.adds[0].desc.sectionMaterials[0] == render::RenderMaterialId{});
    CHECK(scene.rig.connection->LiveDynamicMaterials() == 0);
    REQUIRE(scene.Accept());
}

// 부모에 없는 이름은 Warning 한 번이고 다른 값은 적용한다. 인스턴스 없는 슬롯에 값을 적으면 오류다.
TEST(WorldIntegration_RenderSceneDynamicMaterialUnknownName) {
    class Warnings final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            count += event.level == LogLevel::Warning &&
                             event.category == StringView("WorldIntegration.Materials")
                         ? 1u
                         : 0u;
            return Result<void>::Success();
        }

        uint32 count = 0;
    };

    SystemAllocator logAllocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    // sink는 LogSystem보다 오래 산다.
    Warnings warnings;
    LogSystem logs(logAllocator, config);
    REQUIRE(logs.Start().IsOk() && logs.AddSink(warnings).IsOk());
    LogInstallScope installed(logs);

    DynamicRig scene;
    REQUIRE(scene.ready);
    ObjectHandle actor;
    const ObjectHandle mesh = scene.AddDynamicMesh(actor, FirstSpeed);
    REQUIRE(!mesh.IsNull());
    REQUIRE(scene.Set(mesh, scene.missing, 1.0f));
    RenderSceneFrame frame;
    REQUIRE(scene.rig.Frame(frame) && scene.Accept());
    REQUIRE(scene.Set(mesh, scene.missing, 2.0f));
    REQUIRE(scene.Set(mesh, scene.speed, SecondSpeed));
    REQUIRE(scene.rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.materialUpdates[0].parameters[0].defaults[0] ==
          static_cast<double>(SecondSpeed));
    REQUIRE(scene.Accept());
    (void)logs.Pump();
    CHECK(warnings.count == 1);

    CHECK(IsTrue(scene.rig.world->With<StaticMeshComponent>(
        mesh, [&](StaticMeshComponent& component) noexcept {
            return component.SetMaterialScalar(1, scene.speed, 1.0f).Error() ==
                       ErrorCode::NotFound &&
                   component.CreateDynamicMaterialInstance(-1).Error() ==
                       ErrorCode::InvalidArgument &&
                   component.SetMaterialScalar(0, Name{}, 1.0f).Error() ==
                       ErrorCode::InvalidArgument;
        })));
}

} // namespace rocks::test
