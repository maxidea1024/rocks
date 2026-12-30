#pragma once

#include "RenderSceneTestSupport.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

// 실행 중 만드는 장면 메시 시험이 함께 쓰는 컴포넌트와 장면이다(SceneMeshTests,
// SceneMeshUpdateTests).
namespace rocks::test::scene_mesh_test_support {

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

inline SharedPtr<SceneMesh> MakeQuad(float width, float height) noexcept {
    const Quad quad(width, height);
    auto made = SceneMesh::TryCreate(quad.desc);
    return made ? Move(made.Value()) : nullptr;
}

// 장치가 지금까지 받은 op 호출 수다.
inline usize CountCalls(const render::testing::RecordingDevice& device,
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

} // namespace rocks::test::scene_mesh_test_support
