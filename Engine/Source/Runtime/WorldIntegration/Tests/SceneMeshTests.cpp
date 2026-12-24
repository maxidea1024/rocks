#include "RenderSceneTestSupport.h"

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
            vertices[index].tangent = Vec3(0.0f, 2.0f, 0.0f);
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
}

// 렌더 기술의 stream이 올린 byte를 가리키고, 방향은 정규화해 담는다. bounds는 정점의 상자와 구다.
TEST(WorldIntegration_SceneMeshRenderDesc) {
    Quad quad(30.0f, 40.0f);
    const SceneMeshSection sections[] = {{0, 1}, {3, 1}};
    quad.desc.sections = Span<const SceneMeshSection>(sections, 2);
    quad.vertices[2].color = Color(1, 2, 3, 4);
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
    CHECK(tangent[0] == 0 && tangent[1] == 32767);
    int16 normal[4] = {};
    read(desc.streams[2], 3, normal, sizeof(normal));
    CHECK(normal[0] == 32767 && normal[3] == 32767);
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

struct RuntimeMeshScene {
    RuntimeMeshScene() noexcept {
        auto registered = RegisterNativeClass<RuntimeMeshComponent>(rig.types);
        ready = registered.IsOk();
        if (registered) {
            token = registered.Value();
        }
    }

    ~RuntimeMeshScene() {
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

    bool SetMesh(SharedPtr<SceneMesh> mesh) noexcept {
        return rig.world
            ->With<RuntimeMeshComponent>(
                component,
                [&mesh](RuntimeMeshComponent& value) noexcept { value.SetMesh(Move(mesh)); })
            .IsOk();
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
// packet에 실린다. 거절된 packet은 다시 실리고, 앞 메시는 lane 표지 뒤에 놓는다.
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
                changes->removes.Size() == 1 && changes->meshRemoves.Size() == 1);
        CHECK(changes->removes[0] == firstInstance && changes->meshRemoves[0] == firstId);
        CHECK(changes->adds[0].desc.mesh == changes->meshAdds[0].id);
        CHECK(!(changes->meshAdds[0].id == firstId));
        scene.rig.connection->Commit(accepted);
    }

    CHECK(scene.rig.connection->LiveSceneMeshes() == 1 &&
          scene.rig.connection->PendingReleases() == 1);
    CHECK(first.UseCount() == 2);
    REQUIRE(scene.rig.Settle());
    scene.rig.connection->Update();
    CHECK(scene.rig.connection->PendingReleases() == 0 && first.UseCount() == 1);

    // 그리는 메시를 없애면 인스턴스와 메시가 빠진다.
    REQUIRE(scene.SetMesh(nullptr));
    changes = scene.Build();
    REQUIRE(changes != nullptr);
    CHECK(changes->adds.IsEmpty() && changes->removes.Size() == 1 &&
          changes->meshRemoves.Size() == 1);
    REQUIRE(Accept(scene.rig));
    CHECK(scene.rig.connection->LiveSceneMeshes() == 0 && second.UseCount() == 1);
}

// section 번호가 머티리얼 슬롯이다. override와 동적 머티리얼이 그대로 듣는다.
TEST(WorldIntegration_RenderSceneRuntimeMeshMaterials) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    scene.rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    Quad quad(10.0f, 10.0f);
    const SceneMeshSection sections[] = {{0, 1}, {3, 1}};
    quad.desc.sections = Span<const SceneMeshSection>(sections, 2);
    auto mesh = SceneMesh::TryCreate(quad.desc);
    auto instance = SceneMaterialInstance::TryCreate(MaterialAsset);
    REQUIRE(mesh && instance && scene.SetMesh(mesh.Value()));
    REQUIRE(IsTrue(scene.rig.world->With<RuntimeMeshComponent>(
        scene.component, [&instance](RuntimeMeshComponent& value) noexcept {
            return value.SetMaterialInstance(1, instance.Value()).IsOk();
        })));
    const render::SceneChangeList* changes = scene.Build();
    REQUIRE(changes != nullptr);
    REQUIRE(changes->adds.Size() == 1);
    const Span<const render::RenderMaterialId> materials = changes->adds[0].desc.sectionMaterials;
    REQUIRE(materials.Size() == 2);
    CHECK(materials[0].IsNull() && !materials[1].IsNull());
    // 부모와 인스턴스가 함께 추가된다.
    CHECK(changes->materialAdds.Size() == 2);
    scene.rig.connection->Commit(true);
}

} // namespace scene_mesh_tests_file
