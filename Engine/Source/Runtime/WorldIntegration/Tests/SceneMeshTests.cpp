#include "RenderSceneTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Material/MaterialBase.generated.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

// 실행 중 만드는 장면 메시 시험이다(Docs/Design/UiToolkit 53.11.7절 UH6e2): 잘못된 입력, 렌더
// 기술과 bounds, 버퍼 수명, 한 packet 교체.
using namespace rocks;

namespace scene_mesh_tests_file {

using namespace rocks::test::render_scene_test_support;

// SceneMesh를 그리는 시험 컴포넌트다.
class RuntimeMeshComponent final : public MeshComponent {
    ROCKS_NATIVE_TYPE(RuntimeMeshComponent, MeshComponent, 0x5343454e4d455348ull,
                      0x54455354434f4d50ull)

public:
    explicit RuntimeMeshComponent(Allocator& allocator) noexcept : MeshComponent(allocator) {
    }

    SharedPtr<SceneMesh> RuntimeMesh() const noexcept override {
        return mesh_;
    }

    void SetMesh(SharedPtr<SceneMesh> mesh) noexcept {
        mesh_ = Move(mesh);
        MarkRenderStateDirtyIfPresent();
    }

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override {
        return kind == SystemStateKind::Render || MeshComponent::WantsSystemState(kind);
    }

    Result<void> CreateSystemState(SystemStateKind kind) noexcept override {
        return kind == SystemStateKind::Render ? CreateRenderPrimitive(static_cast<bool>(mesh_))
                                               : MeshComponent::CreateSystemState(kind);
    }

    void DestroySystemState(SystemStateKind kind) noexcept override {
        if (kind == SystemStateKind::Render) {
            DestroyRenderPrimitive();
        } else {
            MeshComponent::DestroySystemState(kind);
        }
    }

private:
    SharedPtr<SceneMesh> mesh_;
};

// 가로 width, 세로 height인 평면이다(법선 +X).
struct Quad {
    Quad(float width, float height) noexcept {
        const Vec2 corners[] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}};
        for (usize index = 0; index < 4; ++index) {
            vertices[index].position =
                Vec3(0.0f, corners[index].x * width, corners[index].y * height);
            vertices[index].normal = Vec3(1.0f, 0.0f, 0.0f);
            vertices[index].tangent = Vec3(0.0f, 3.0f, 4.0f);
            vertices[index].uv = corners[index];
        }

        desc.vertices = Span<const SceneMeshVertex>(vertices, 4);
        desc.indices = Span<const uint32>(indices, 6);
    }

    Quad(const Quad&) = delete;
    Quad& operator=(const Quad&) = delete;

    SceneMeshVertex vertices[4];
    uint32 indices[6] = {0, 1, 2, 0, 2, 3};
    SceneMeshDesc desc;
};

SharedPtr<SceneMesh> MakeQuad(float width, float height) noexcept {
    const Quad quad(width, height);
    auto made = SceneMesh::TryCreate(quad.desc);
    return made ? Move(made.Value()) : nullptr;
}

ErrorCode CreateError(const SceneMeshDesc& desc) noexcept {
    auto made = SceneMesh::TryCreate(desc);
    return made ? ErrorCode::None : made.Error();
}

// 정점·index가 없거나, 범위 밖이거나, 유한하지 않거나, 방향이 0이면 만들지 않는다.
TEST(WorldIntegration_SceneMeshRejectsInvalidInput) {
    Quad quad(10.0f, 20.0f);
    CHECK(CreateError(quad.desc) == ErrorCode::None);
    CHECK(CreateError(SceneMeshDesc{}) == ErrorCode::InvalidArgument);

    SceneMeshDesc partial = quad.desc;
    partial.indices = Span<const uint32>(quad.indices, 5);
    CHECK(CreateError(partial) == ErrorCode::InvalidArgument);
    quad.indices[5] = 4;
    CHECK(CreateError(quad.desc) == ErrorCode::InvalidArgument);
    quad.indices[5] = 3;

    for (const SceneMeshSection section : {SceneMeshSection{0, 0}, SceneMeshSection{3, 2},
                                           SceneMeshSection{0xFFFFFFFFu, 0xFFFFFFFFu}}) {
        SceneMeshDesc sections = quad.desc;
        sections.sections = Span<const SceneMeshSection>(&section, 1);
        CHECK(CreateError(sections) == ErrorCode::InvalidArgument);
    }

    quad.vertices[1].position.x = platform::BitCast<float>(0x7F800000u);
    CHECK(CreateError(quad.desc) == ErrorCode::InvalidArgument);
    quad.vertices[1].position.x = 0.0f;
    quad.vertices[1].normal = Vec3(0.0f, 0.0f, 0.0f);
    CHECK(CreateError(quad.desc) == ErrorCode::InvalidArgument);
    quad.vertices[1].normal = Vec3(1.0f, 0.0f, 0.0f);
    quad.vertices[1].tangent = Vec3(0.0f, 0.0f, 0.0f);
    CHECK(CreateError(quad.desc) == ErrorCode::InvalidArgument);
    quad.vertices[1].tangent = Vec3(0.0f, 1.0f, 0.0f);
    quad.vertices[1].uv.y = platform::BitCast<float>(0x7FC00000u);
    CHECK(CreateError(quad.desc) == ErrorCode::InvalidArgument);
    quad.vertices[1].uv.y = 1.0f;
    CHECK(CreateError(quad.desc) == ErrorCode::None);
}

// 렌더 기술의 stream이 올린 byte를 가리키고, 방향은 정규화해 담는다. bounds는 정점의 상자와 구다.
TEST(WorldIntegration_SceneMeshRenderDesc) {
    Quad quad(30.0f, 40.0f);
    const SceneMeshSection sections[] = {{0, 1}, {3, 1}};
    quad.desc.sections = Span<const SceneMeshSection>(sections, 2);
    quad.vertices[2].color = Color(1, 2, 3, 4);
    quad.vertices[1].bitangentSign = -1.0f;
    auto made = SceneMesh::TryCreate(quad.desc);
    REQUIRE(made);
    const SceneMesh& mesh = *made.Value();
    const render::RenderBufferRef buffer{SlotHandle{7, 1}};
    render::RenderVertexStreamDesc streams[SceneMesh::StreamCount];
    const render::RenderMeshDesc desc = mesh.MakeRenderDesc(buffer, streams);
    REQUIRE(desc.streams.Size() == SceneMesh::StreamCount && desc.sections.Size() == 2);
    CHECK(desc.vertexCount == 4 && desc.texCoordCount == 1 && mesh.SectionCount() == 2);
    CHECK(desc.sections[1].firstIndex == 3 && desc.sections[1].indexCount == 3);
    const auto read = [&](const render::RenderVertexStreamDesc& stream, usize vertex, auto& out,
                          usize count) noexcept {
        platform::MemoryCopy(
            out, mesh.BufferBytes().Data() + stream.offset + stream.stride * vertex, count);
    };
    float position[3] = {};
    read(desc.streams[0], 2, position, sizeof(position));
    CHECK(position[1] == 30.0f && position[2] == 40.0f);
    int16 tangent[4] = {};
    read(desc.streams[1], 0, tangent, sizeof(tangent));
    // (0, 3, 4)를 정규화한 (0, 0.6, 0.8)이다.
    CHECK(tangent[0] == 0 && tangent[1] == 19660 && tangent[2] == 26214);
    int16 normal[4] = {};
    read(desc.streams[2], 3, normal, sizeof(normal));
    CHECK(normal[0] == 32767 && normal[3] == 32767);
    // bitangent 부호는 법선의 w에 담는다.
    read(desc.streams[2], 1, normal, sizeof(normal));
    CHECK(normal[0] == 32767 && normal[3] == -32767);
    float uv[2] = {};
    read(desc.streams[3], 1, uv, sizeof(uv));
    CHECK(uv[0] == 0.0f && uv[1] == 1.0f);
    uint8 color[4] = {};
    read(desc.streams[4], 2, color, sizeof(color));
    CHECK(color[0] == 1 && color[3] == 4);
    uint32 last = 0;
    CHECK(desc.indices.offset + 6 * sizeof(uint32) == mesh.BufferBytes().Size());
    platform::MemoryCopy(
        &last, mesh.BufferBytes().Data() + desc.indices.offset + 5 * sizeof(uint32), sizeof(last));
    CHECK(last == 3);
    CHECK(desc.bounds.center == Vec3d(0.0, 15.0, 20.0));
    CHECK(desc.bounds.extent == Vec3d(0.0, 15.0, 20.0));
    CHECK(math::Abs(desc.bounds.sphereRadius - 25.0) < 1e-9);
}

// 장치가 지금까지 받은 op 호출 수다.
usize CountCalls(const render::testing::RecordingDevice& device,
                 render::testing::RecordingDevice::Op op) noexcept {
    usize count = 0;
    for (const render::testing::RecordingDevice::Call& call : device.Calls()) {
        count += call.op == op ? 1u : 0u;
    }

    return count;
}

struct RuntimeMeshScene {
    RuntimeMeshScene() noexcept {
        auto registered = RegisterNativeClass<RuntimeMeshComponent>(rig.types);
        ready = registered.IsOk();
        if (registered) {
            token = registered.Value();
        }
    }

    ~RuntimeMeshScene() {
        // 타입 등록을 풀기 전에 이 컴포넌트를 가진 월드를 모두 없앤다.
        rig.secondWorld.Reset();
        rig.world.Reset();
        if (ready) {
            CHECK(rig.types.Unregister(token).IsOk());
        }
    }

    bool Begin() noexcept {
        if (!ready || !rig.Begin()) {
            return false;
        }

        auto spawned = rig.world->SpawnActor<SceneActor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = rig.world->AddComponent<RuntimeMeshComponent>(actor);
        if (!added) {
            return false;
        }

        component = added.Value();
        return Prime(rig);
    }

    // world의 새 액터에 컴포넌트를 더한다(실패하면 null handle).
    static ObjectHandle Spawn(World& world) noexcept {
        auto spawned = world.SpawnActor<SceneActor>();
        if (!spawned) {
            return {};
        }

        auto added = world.AddComponent<RuntimeMeshComponent>(spawned.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    static bool SetMesh(World& world, ObjectHandle target, SharedPtr<SceneMesh> mesh) noexcept {
        return world
            .With<RuntimeMeshComponent>(
                target,
                [&mesh](RuntimeMeshComponent& value) noexcept { value.SetMesh(Move(mesh)); })
            .IsOk();
    }

    bool SetMesh(SharedPtr<SceneMesh> mesh) noexcept {
        return SetMesh(*rig.world, component, Move(mesh));
    }

    // 지금까지 만든 버퍼와 놓은 버퍼 수다.
    usize CreatedBuffers() const noexcept {
        return CountCalls(rig.device, render::testing::RecordingDevice::Op::CreateBuffer);
    }

    usize RetiredBuffers() const noexcept {
        return CountCalls(rig.device, render::testing::RecordingDevice::Op::RetireBuffer);
    }

    const render::SceneChangeList* Build() noexcept {
        return rig.Frame(frame) && frame.packets.Size() == 1 ? &frame.packets[0].changes : nullptr;
    }

    SceneRig rig;
    TypeRegistrationToken token{};
    bool ready = false;
    ObjectHandle actor;
    ObjectHandle component;
    RenderSceneFrame frame;
};

// 메시를 넣으면 메시와 인스턴스가 한 packet에 추가되고, 바꾸면 앞 것의 제거와 새 것의 추가가 한
// packet에 실린다. 거절된 packet은 다시 실린다. 앞 메시는 바꾼 packet이 받아들여진 뒤에 제거하고
// lane 표지 뒤에 놓는다.
TEST(WorldIntegration_RenderSceneRuntimeMeshReplacedInOnePacket) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->adds.IsEmpty() && changes->pendingLoads == 0);
    scene.rig.connection->Commit(true);

    SharedPtr<SceneMesh> first = MakeQuad(10.0f, 10.0f);
    REQUIRE(first && scene.SetMesh(first));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->meshAdds.Size() == 1 && changes->adds.Size() == 1);
    const render::RenderMeshId firstId = changes->meshAdds[0].id;
    CHECK(changes->adds[0].desc.mesh == firstId);
    CHECK(changes->adds[0].desc.sectionMaterials.Size() == 1 &&
          changes->adds[0].desc.sectionMaterials[0].IsNull());
    CHECK(!changes->meshAdds[0].desc.streams[0].buffer.IsNull());
    const render::RenderInstanceId firstInstance = changes->adds[0].id;
    scene.rig.connection->Commit(true);

    SharedPtr<SceneMesh> second = MakeQuad(20.0f, 10.0f);
    REQUIRE(second && scene.SetMesh(second));
    for (const bool accepted : {false, true}) {
        changes = scene.Build();
        REQUIRE(changes != nullptr);
        REQUIRE(changes->meshAdds.Size() == 1 && changes->adds.Size() == 1 &&
                changes->removes.Size() == 1);
        CHECK(changes->removes[0] == firstInstance && changes->meshRemoves.IsEmpty());
        CHECK(changes->adds[0].desc.mesh == changes->meshAdds[0].id);
        CHECK(!(changes->meshAdds[0].id == firstId));
        scene.rig.connection->Commit(accepted);
    }

    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->adds.IsEmpty() && changes->removes.IsEmpty() && changes->meshAdds.IsEmpty());
    REQUIRE(changes->meshRemoves.Size() == 1);
    CHECK(changes->meshRemoves[0] == firstId);
    scene.rig.connection->Commit(true);
    CHECK(scene.rig.connection->LiveSceneMeshes() == 1 &&
          scene.rig.connection->PendingReleases() == 1);
    CHECK(first.UseCount() == 2);
    REQUIRE(scene.rig.Settle());
    CHECK(scene.RetiredBuffers() == 0);
    scene.rig.connection->Update();
    CHECK(scene.rig.connection->PendingReleases() == 0 && first.UseCount() == 1);
    CHECK(scene.RetiredBuffers() == 1);

    // 그리는 메시를 없애면 인스턴스와 메시가 빠진다.
    REQUIRE(scene.SetMesh(nullptr));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->adds.IsEmpty() && changes->removes.Size() == 1 &&
          changes->meshRemoves.Size() == 1);
    REQUIRE(Accept(scene.rig));
    CHECK(scene.rig.connection->LiveSceneMeshes() == 0 && second.UseCount() == 1);
    CHECK(scene.CreatedBuffers() == 2 && scene.RetiredBuffers() == 2);
}

// 컴포넌트를 옮기면 다시 만들지 않고 변환만 보낸다.
TEST(WorldIntegration_RenderSceneRuntimeMeshMoves) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin() && scene.SetMesh(MakeQuad(10.0f, 10.0f)));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1);
    const render::RenderInstanceId instance = changes->adds[0].id;
    scene.rig.connection->Commit(true);

    REQUIRE(IsTrue(scene.rig.world->With<RuntimeMeshComponent>(
        scene.component, [](RuntimeMeshComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(20.0, 0.0, 0.0)).IsOk();
        })));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->adds.IsEmpty() && changes->removes.IsEmpty());
    REQUIRE(changes->transforms.Size() == 1);
    CHECK(changes->transforms[0].id == instance);
    CHECK(changes->transforms[0].localToWorld.GetTranslation().x == 20.0);
    scene.rig.connection->Commit(true);
}

// 같은 메시로 render state를 다시 만들면 인스턴스만 바뀌고 메시와 버퍼는 그대로다.
TEST(WorldIntegration_RenderSceneRuntimeMeshKeptAcrossRecreate) {
    RuntimeMeshScene scene;
    SharedPtr<SceneMesh> mesh = MakeQuad(10.0f, 10.0f);
    REQUIRE(mesh && scene.Begin() && scene.SetMesh(mesh));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->meshAdds.Size() == 1);
    const render::RenderMeshId id = changes->meshAdds[0].id;
    REQUIRE(Accept(scene.rig));

    REQUIRE(scene.SetMesh(mesh));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->meshAdds.IsEmpty() && changes->meshRemoves.IsEmpty());
    REQUIRE(changes->adds.Size() == 1 && changes->removes.Size() == 1);
    CHECK(changes->adds[0].desc.mesh == id);
    REQUIRE(Accept(scene.rig));
    CHECK(scene.CreatedBuffers() == 1 && scene.RetiredBuffers() == 0);

    // 제거가 이미 실렸으면(받아들여지기를 기다리는 중) 새 id와 버퍼로 다시 더한다.
    REQUIRE(scene.SetMesh(nullptr));
    REQUIRE(scene.Build() != nullptr);
    scene.rig.connection->Commit(true);
    REQUIRE(scene.SetMesh(mesh));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->meshAdds.Size() == 1);
    CHECK(!(changes->meshAdds[0].id == id) && changes->meshRemoves.IsEmpty());
    REQUIRE(Accept(scene.rig));
    CHECK(scene.CreatedBuffers() == 2 && scene.RetiredBuffers() == 1);
}

// 렌더러가 받아들인 적이 없는 메시는 제거를 보내지 않고 바로 놓는다.
TEST(WorldIntegration_RenderSceneRuntimeMeshDroppedBeforeSent) {
    RuntimeMeshScene scene;
    SharedPtr<SceneMesh> mesh = MakeQuad(10.0f, 10.0f);
    REQUIRE(mesh && scene.Begin() && scene.SetMesh(mesh));
    REQUIRE(scene.Build() != nullptr);
    scene.rig.connection->Commit(false);
    REQUIRE(scene.SetMesh(nullptr));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->meshAdds.IsEmpty() && changes->meshRemoves.IsEmpty() &&
          changes->adds.IsEmpty() && changes->removes.IsEmpty());
    scene.rig.connection->Commit(true);
    CHECK(scene.rig.connection->LiveSceneMeshes() == 0 &&
          scene.rig.connection->PendingReleases() == 0);
    CHECK(mesh.UseCount() == 1 && scene.RetiredBuffers() == 1);
}

// 두 컴포넌트와 두 월드가 한 메시를 나누면 렌더 메시는 하나다. 월드를 모두 떼면 제거하고, 그 전에
// 다시 붙이면 그대로 쓴다.
TEST(WorldIntegration_RenderSceneRuntimeMeshShared) {
    RuntimeMeshScene scene;
    SharedPtr<SceneMesh> mesh = MakeQuad(10.0f, 10.0f);
    REQUIRE(mesh && scene.Begin() && scene.rig.AttachSecondWorld());
    const ObjectHandle other = RuntimeMeshScene::Spawn(*scene.rig.world);
    const ObjectHandle second = RuntimeMeshScene::Spawn(*scene.rig.secondWorld);
    REQUIRE(!other.IsNull() && !second.IsNull());
    REQUIRE(scene.SetMesh(mesh) && RuntimeMeshScene::SetMesh(*scene.rig.world, other, mesh) &&
            RuntimeMeshScene::SetMesh(*scene.rig.secondWorld, second, mesh));
    // 두 월드의 packet에서 추가·제거한 메시 수와 인스턴스 추가 수를 센다.
    usize meshAdds = 0;
    usize meshRemoves = 0;
    usize adds = 0;
    const auto build = [&]() noexcept {
        meshAdds = 0;
        meshRemoves = 0;
        adds = 0;
        if (!scene.rig.Frame(scene.frame)) {
            return false;
        }

        for (const render::RendererFramePacket& packet : scene.frame.packets) {
            meshAdds += packet.changes.meshAdds.Size();
            meshRemoves += packet.changes.meshRemoves.Size();
            adds += packet.changes.adds.Size();
        }

        return true;
    };
    REQUIRE(build());
    CHECK(meshAdds == 1 && adds == 3 && scene.CreatedBuffers() == 1);
    REQUIRE(Accept(scene.rig));

    // 한 컴포넌트와 한 월드가 놓아도 남은 사용자가 있다.
    REQUIRE(RuntimeMeshScene::SetMesh(*scene.rig.world, other, nullptr));
    REQUIRE(scene.rig.secondScene->AttachConnection(nullptr));
    REQUIRE(build());
    CHECK(meshAdds == 0 && meshRemoves == 0);
    REQUIRE(Accept(scene.rig));

    // 마지막 월드를 떼었다가 다음 프레임 전에 다시 붙인다.
    REQUIRE(scene.rig.scene->AttachConnection(nullptr));
    REQUIRE(scene.rig.scene->AttachConnection(scene.rig.connection.Get()));
    REQUIRE(build());
    CHECK(meshAdds == 0 && meshRemoves == 0 && adds == 1);
    REQUIRE(Accept(scene.rig));

    // 떼고 두면 월드가 없어도 제거를 보낸다.
    REQUIRE(scene.rig.scene->AttachConnection(nullptr));
    REQUIRE(build());
    CHECK(meshRemoves == 1 && scene.rig.connection->LiveSceneMeshes() == 0);
    REQUIRE(Accept(scene.rig));
    CHECK(scene.CreatedBuffers() == 1 && scene.RetiredBuffers() == 1);
}

// 월드를 뗀 뒤 프레임을 만들지 않고 연결을 없애도 버퍼와 머티리얼을 놓는다.
TEST(WorldIntegration_RenderSceneRuntimeMeshReleasedWithConnection) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    scene.rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    SharedPtr<SceneMesh> mesh = MakeQuad(10.0f, 10.0f);
    REQUIRE(mesh && scene.SetMesh(mesh));
    REQUIRE(IsTrue(scene.rig.world->With<RuntimeMeshComponent>(
        scene.component, [](RuntimeMeshComponent& value) noexcept {
            return value.CreateRuntimeMaterial(0, MaterialAsset).IsOk();
        })));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));
    CHECK(scene.rig.resources.Ensure(MaterialAsset).users == 1);
    REQUIRE(scene.rig.scene->AttachConnection(nullptr));
    scene.rig.connection.Reset();
    REQUIRE(scene.rig.Settle());
    CHECK(scene.RetiredBuffers() == 1);
    CHECK(scene.rig.resources.Ensure(MaterialAsset).users == 0);
}

// lane을 먼저 닫는 호스트의 종료다: 월드가 사라진 뒤 Shutdown이 메시 버퍼를 놓아야 lane의 자원
// 확인이 통과한다. 월드가 남아 있으면 놓지 않고, 부른 뒤에는 월드를 붙이지 못한다.
TEST(WorldIntegration_RenderSceneRuntimeMeshReleasedBeforeLaneCloses) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    scene.rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    SharedPtr<SceneMesh> mesh = MakeQuad(10.0f, 10.0f);
    REQUIRE(mesh && scene.SetMesh(mesh));
    REQUIRE(scene.Build() != nullptr);
    REQUIRE(Accept(scene.rig));

    scene.rig.connection->Shutdown();
    REQUIRE(scene.rig.Settle());
    CHECK(scene.RetiredBuffers() == 0 && scene.rig.connection->LiveSceneMeshes() == 1);

    REQUIRE(scene.rig.scene->AttachConnection(nullptr));
    scene.rig.connection->Shutdown();
    CHECK(scene.rig.connection->LiveSceneMeshes() == 0);
    CHECK(!scene.rig.scene->AttachConnection(scene.rig.connection.Get()));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.RetiredBuffers() == 1);
    CHECK(scene.rig.lane.CloseResources().IsOk());

    // 다시 불러도, 소멸해도 두 번 놓지 않는다.
    scene.rig.connection->Shutdown();
    scene.rig.connection.Reset();
    CHECK(scene.RetiredBuffers() == 1);
}

// section 번호가 머티리얼 슬롯이다. override와 런타임 머티리얼이 그대로 듣는다.
TEST(WorldIntegration_RenderSceneRuntimeMeshMaterials) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    scene.rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    Quad quad(10.0f, 10.0f);
    const SceneMeshSection sections[] = {{0, 1}, {3, 1}};
    quad.desc.sections = Span<const SceneMeshSection>(sections, 2);
    auto mesh = SceneMesh::TryCreate(quad.desc);
    REQUIRE(mesh && scene.SetMesh(mesh.Value()));
    REQUIRE(IsTrue(scene.rig.world->With<RuntimeMeshComponent>(
        scene.component, [](RuntimeMeshComponent& value) noexcept {
            return value.CreateRuntimeMaterial(1, MaterialAsset).IsOk();
        })));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1);
    const Span<const render::RenderMaterialId> materials = changes->adds[0].desc.sectionMaterials;
    REQUIRE(materials.Size() == 2);
    CHECK(materials[0].IsNull() && !materials[1].IsNull());
    const render::RenderMaterialId runtimeId = materials[1];
    REQUIRE(Accept(scene.rig));

    // 메시를 바꿔도 런타임 머티리얼은 그대로 쓴다.
    SharedPtr<SceneMesh> next;
    {
        Quad wide(20.0f, 10.0f);
        wide.desc.sections = Span<const SceneMeshSection>(sections, 2);
        auto made = SceneMesh::TryCreate(wide.desc);
        REQUIRE(made);
        next = Move(made.Value());
    }

    REQUIRE(scene.SetMesh(next));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1 && changes->meshAdds.Size() == 1);
    CHECK(changes->materialAdds.IsEmpty() && changes->materialRemoves.IsEmpty());
    REQUIRE(changes->adds[0].desc.sectionMaterials.Size() == 2);
    CHECK(changes->adds[0].desc.sectionMaterials[1] == runtimeId);
    REQUIRE(Accept(scene.rig));

    // 슬롯 수는 section 수다. override 머티리얼은 그 슬롯에만 듣고, 머티리얼이 없는 슬롯에서는
    // 런타임 머티리얼을 만들 수 없다. 에셋을 다시 넣으면 런타임 머티리얼이 빠진다.
    REQUIRE(scene.rig.world->With<RuntimeMeshComponent>(
        scene.component, [&scene](RuntimeMeshComponent& value) noexcept {
            CHECK(value.NumMaterials() == 2);
            CHECK(value.CreateRuntimeMaterial(0).Error() == ErrorCode::NotFound);
            SoftObjectRef<MaterialBase> plain(scene.rig.allocator);
            plain.asset = MaterialAsset;
            CHECK(value.SetMaterial(0, plain).IsOk());
            CHECK(value.SetMaterial(1, plain).IsOk());
        }));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1 && changes->adds[0].desc.sectionMaterials.Size() == 2);
    CHECK(!changes->adds[0].desc.sectionMaterials[0].IsNull());
    CHECK(!(changes->adds[0].desc.sectionMaterials[0] == runtimeId));
    CHECK(changes->adds[0].desc.sectionMaterials[1] == changes->adds[0].desc.sectionMaterials[0]);
    REQUIRE(Accept(scene.rig));
}

// 실행 중 만든 메시는 밀도를 재지 않으므로 텍스처의 모든 mip을 요구한다. 없애면 기록도 빠진다.
TEST(WorldIntegration_RenderSceneRuntimeMeshTextureUses) {
    SystemAllocator allocator;
    // 기록자는 장면보다 오래 산다.
    rocks::test::texture_use_test_support::RecordedTextureUses recorded(allocator);
    RuntimeMeshScene scene;
    scene.rig.resources.textureUses = &recorded;
    REQUIRE(scene.Begin());
    const AssetId textures[] = {FlatAsset};
    FakeResources::Entry& entry = scene.rig.resources.Ensure(MaterialAsset);
    entry.state = MaterialRenderState::Ready;
    entry.textures = textures;
    REQUIRE(scene.SetMesh(MakeQuad(10.0f, 10.0f)));
    REQUIRE(scene.rig.world->With<RuntimeMeshComponent>(
        scene.component, [&scene](RuntimeMeshComponent& value) noexcept {
            SoftObjectRef<MaterialBase> material(scene.rig.allocator);
            material.asset = MaterialAsset;
            CHECK(value.SetMaterial(0, material).IsOk());
        }));
    REQUIRE(scene.Build() != nullptr && Accept(scene.rig));
    REQUIRE(recorded.LiveCount() == 1);
    const TextureUse* use = recorded.UseOf(FlatAsset);
    REQUIRE(use != nullptr);
    CHECK(use->kind == TextureUseKind::FullMips);

    REQUIRE(scene.SetMesh(nullptr));
    REQUIRE(scene.Build() != nullptr && Accept(scene.rig));
    REQUIRE(scene.Build() != nullptr && Accept(scene.rig));
    CHECK(recorded.LiveCount() == 0);
}

} // namespace scene_mesh_tests_file
