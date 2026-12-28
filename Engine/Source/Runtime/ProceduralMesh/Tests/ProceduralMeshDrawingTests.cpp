// 절차 메시 컴포넌트가 장면에 그려지는 시험이다(Docs/Design/DynamicMesh 4.4·4.8절): 구간과 메시
// section의 짝, 바꾼 것마다 보내는 것, 숨김과 장면이 없는 World, 고쳐 그리는 값.
#include "../../WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "ProceduralMeshComponentTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

namespace procedural_mesh_drawing_tests_file {

using namespace procedural_mesh_component_test_support;
using namespace rocks::test::render_scene_test_support;

// 렌더러가 보는 메시의 값을 읽는다.
struct DrawnMesh {
    explicit DrawnMesh(const SceneMesh& source) noexcept
        : mesh(source),
          desc(source.MakeRenderDesc(render::RenderBufferRef{SlotHandle{1, 1}}, streams)) {
    }

    Vec3 Position(uint32 vertex) const noexcept {
        Vec3 out;
        platform::MemoryCopy(&out,
                             mesh.BufferBytes().Data() + desc.streams[0].offset +
                                 usize{desc.streams[0].stride} * vertex,
                             sizeof(out));
        return out;
    }

    uint32 Index(uint32 at) const noexcept {
        uint32 out = 0;
        platform::MemoryCopy(&out,
                             mesh.BufferBytes().Data() + desc.indices.offset + at * sizeof(uint32),
                             sizeof(out));
        return out;
    }

    const SceneMesh& mesh;
    render::RenderVertexStreamDesc streams[SceneMesh::MaxStreams];
    render::RenderMeshDesc desc;
};

// 렌더 장면이 있는 World와 원점의 절차 메시 컴포넌트 하나다. 물리는 없다.
struct DrawBench {
    // connected가 거짓이면 렌더 연결 없이 시작한다(전용 서버).
    bool Begin(bool connected = true) noexcept {
        if (!RegisterProceduralMeshTypes(rig.modules)) {
            return false;
        }

        if (connected ? !rig.Begin() : !(rig.world->Initialize() && rig.world->BeginPlay())) {
            return false;
        }

        auto spawned = rig.world->SpawnActor<SceneActor>();
        if (!spawned) {
            return false;
        }

        auto added = rig.world->AddComponent<ProceduralMeshComponent>(spawned.Value());
        if (!added) {
            return false;
        }

        component = added.Value();
        return !connected || Prime(rig);
    }

    template <class Change>
    bool Edit(Change&& change) noexcept {
        return rig.world->With<ProceduralMeshComponent>(component, change).IsOk();
    }

    // World를 allocator로 다시 만든다. Begin 앞에 부른다. World는 allocator보다 먼저 끝나야 하므로
    // 시험이 끝날 때 rig.world를 비운다.
    bool UseWorldAllocator(Allocator& allocator) noexcept {
        rig.world.Reset();
        WorldDesc desc;
        desc.name = "ProceduralMeshDrawing";
        desc.context = {0x50524f44, 1};
        desc.timeStep = {StepSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(rig.subsystems, SceneRigSubsystemCount);
        auto made = UniquePtr<World>::TryMake(rig.allocator, allocator, rig.types, desc);
        if (!made) {
            return false;
        }

        rig.world = Move(made.Value());
        return true;
    }

    bool CreateQuad(int32 index, const Quad& quad) noexcept {
        return Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.CreateMeshSection(index, quad.Streams(), Span<const uint32>(QuadIndices));
        });
    }

    bool MoveQuad(int32 index, const Quad& quad) noexcept {
        return Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.UpdateMeshSection(index, quad.Streams());
        });
    }

    bool Show(int32 index, bool visible) noexcept {
        return Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.SetMeshSectionVisible(index, visible);
        });
    }

    SharedPtr<SceneMesh> Drawn() noexcept {
        SharedPtr<SceneMesh> drawn;
        CHECK(rig.world->With<ProceduralMeshComponent>(
            component,
            [&](ProceduralMeshComponent& mesh) noexcept { drawn = mesh.RuntimeMesh(); }));
        return drawn;
    }

    // 한 프레임을 만들고 렌더러가 받아들인다. 바뀐 것은 changes에 남는다.
    bool Frame() noexcept {
        changes = nullptr;
        if (!rig.Frame(frame) || frame.packets.Size() != 1) {
            return false;
        }

        changes = &frame.packets[0].changes;
        return Accept(rig);
    }

    // 마지막 프레임이 이 메시에 아무것도 싣지 않았다.
    bool SentNothing() const noexcept {
        return changes->adds.IsEmpty() && changes->removes.IsEmpty() &&
               changes->meshAdds.IsEmpty() && changes->boundsUpdates.IsEmpty() &&
               changes->sectionStateUpdates.IsEmpty() && changes->transforms.IsEmpty();
    }

    SceneRig rig;
    ObjectHandle component;
    RenderSceneFrame frame;
    const render::SceneChangeList* changes = nullptr;
};

TEST(ProceduralMeshDrawing_SectionsKeepTheirNumbers) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    CHECK(!bench.Drawn());
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.CreateQuad(2, Quad(200.0f, 50.0f)));
    REQUIRE(bench.CreateQuad(3, Quad(400.0f, 0.0f)));
    REQUIRE(bench.Show(3, false));
    // 메시는 장면을 맞출 때 만든다. 여러 번 바꿔도 한 번이다.
    CHECK(!bench.Drawn());
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);
    CHECK(mesh->SectionCount() == 4 && mesh->VertexCount() == 12 && mesh->UvCount() == 4);
    CHECK(mesh->IsSectionVisible(0) && !mesh->IsSectionVisible(1) && mesh->IsSectionVisible(2) &&
          !mesh->IsSectionVisible(3));
    const DrawnMesh drawn(*mesh);
    CHECK(drawn.Position(4) == Vec3(200.0f, 0.0f, 50.0f));
    CHECK(drawn.desc.sections[1].indexCount == 0 && drawn.desc.sections[2].firstIndex == 6 &&
          drawn.desc.sections[2].indexCount == 6);
    for (uint32 at = 0; at < 6; ++at) {
        CHECK(drawn.Index(at) == QuadIndices[at] && drawn.Index(6 + at) == 4 + QuadIndices[at]);
    }

    REQUIRE(bench.changes->adds.Size() == 1);
    CHECK(bench.changes->adds[0].desc.sectionMaterials.Size() == 4);
    const Span<const uint8> states = bench.changes->adds[0].desc.sectionStates;
    REQUIRE(states.Size() == 4);
    CHECK(states[0] == 0 && states[1] == render::RenderSectionHidden && states[2] == 0 &&
          states[3] == render::RenderSectionHidden);
    CHECK(bench.changes->meshAdds.Size() == 1);
}

// 정점만 바꾸면 메시를 그대로 쓰고 그 구간의 정점과 경계만 보낸다.
TEST(ProceduralMeshDrawing_UpdatesSendOneSection) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)) && bench.CreateQuad(1, Quad(200.0f, 0.0f)));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);

    REQUIRE(bench.MoveQuad(1, Quad(200.0f, 80.0f)));
    CHECK(mesh->VertexRevision() == 1);
    const SceneMeshVertexRange range = mesh->VerticesChangedSince(0);
    CHECK(range.first == 4 && range.count == 4);
    REQUIRE(bench.Frame());
    CHECK(bench.Drawn() == mesh);
    CHECK(bench.changes->adds.IsEmpty() && bench.changes->removes.IsEmpty() &&
          bench.changes->meshAdds.IsEmpty());
    REQUIRE(bench.changes->boundsUpdates.Size() == 1);
    CHECK(bench.changes->boundsUpdates[0].localBounds.center == Vec3d(150.0, 50.0, 40.0));
    CHECK(DrawnMesh(*mesh).Position(4) == Vec3(200.0f, 0.0f, 80.0f));

    // 위치 말고 다른 배열도 같다.
    const Color colors[] = {Color(1, 2, 3, 4), Color(1, 2, 3, 4), Color(1, 2, 3, 4),
                            Color(1, 2, 3, 4)};
    ProceduralMeshStreams streams;
    streams.colors = Span<const Color>(colors);
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& component) noexcept {
        return component.UpdateMeshSection(0, streams);
    }));
    CHECK(mesh->VertexRevision() == 2);
    REQUIRE(bench.Edit([](ProceduralMeshComponent& component) noexcept {
        return component.RecalculateMeshSectionTangents(0);
    }));
    CHECK(mesh->VertexRevision() == 3);
    REQUIRE(bench.Frame());
    CHECK(bench.Drawn() == mesh && bench.changes->meshAdds.IsEmpty());
    REQUIRE(bench.Frame());
    CHECK(bench.SentNothing());
}

TEST(ProceduralMeshDrawing_VisibilityKeepsTheMesh) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)) && bench.CreateQuad(1, Quad(200.0f, 0.0f)));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);
    for (const bool visible : {false, true}) {
        REQUIRE(bench.Show(1, visible));
        REQUIRE(bench.Frame());
        CHECK(bench.Drawn() == mesh && mesh->IsSectionVisible(1) == visible);
        CHECK(bench.changes->adds.IsEmpty() && bench.changes->meshAdds.IsEmpty());
        REQUIRE(bench.changes->sectionStateUpdates.Size() == 1);
        // 모두 보이면 비어 있다.
        const Span<const uint8> states = bench.changes->sectionStateUpdates[0].states;
        CHECK(visible ? states.IsEmpty()
                      : states.Size() == 2 && states[0] == 0 &&
                            states[1] == render::RenderSectionHidden);
    }

    // 다시 만든 메시도 숨긴 구간을 지킨다.
    REQUIRE(bench.Show(1, false) && bench.CreateQuad(0, Quad(0.0f, 10.0f)));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Drawn() && bench.Drawn() != mesh);
    CHECK(!bench.Drawn()->IsSectionVisible(1));
}

// 모양이 바뀌면 새 메시로 바꾼다. 장면을 맞출 때까지는 앞 메시다. 비우면 그리지 않는다.
TEST(ProceduralMeshDrawing_ShapeChangesMakeANewMesh) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> first = bench.Drawn();
    REQUIRE(first);
    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 0.0f)));
    // 낡은 메시에는 새 정점을 쓰지 않는다. 새 메시가 지금 값을 읽는다.
    REQUIRE(bench.MoveQuad(0, Quad(0.0f, 30.0f)) && bench.Show(0, false));
    CHECK(bench.Drawn() == first && first->VertexRevision() == 0 && first->IsSectionVisible(0));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> second = bench.Drawn();
    REQUIRE(second && second != first);
    CHECK(second->SectionCount() == 2 && !second->IsSectionVisible(0));
    CHECK(DrawnMesh(*second).Position(0) == Vec3(0.0f, 0.0f, 30.0f));
    CHECK(bench.changes->adds.Size() == 1 && bench.changes->removes.Size() == 1);

    REQUIRE(bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    REQUIRE(bench.Frame());
    CHECK(!bench.Drawn());
    CHECK(bench.changes->adds.IsEmpty() && bench.changes->removes.Size() == 1);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.Frame());
    CHECK(bench.Drawn() && bench.changes->adds.Size() == 1);
}

// 숨은 동안에는 메시를 놓고, 보이면 지금 값으로 만든다.
TEST(ProceduralMeshDrawing_HiddenComponentsHoldNoMesh) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Drawn());
    const auto show = [&](bool visible) noexcept {
        return bench.rig.world
            ->With<ProceduralMeshComponent>(
                bench.component,
                [&](ProceduralMeshComponent& mesh) noexcept { mesh.SetVisibility(visible); })
            .IsOk();
    };
    REQUIRE(show(false) && bench.Frame());
    CHECK(!bench.Drawn() && bench.changes->removes.Size() == 1);
    REQUIRE(bench.MoveQuad(0, Quad(0.0f, 70.0f)));
    REQUIRE(show(true) && bench.Frame());
    REQUIRE(bench.Drawn());
    CHECK(DrawnMesh(*bench.Drawn()).Position(0) == Vec3(0.0f, 0.0f, 70.0f));
    CHECK(bench.changes->adds.Size() == 1);
}

// 렌더 연결이 없는 World는 사본을 만들지 않는다. 연결이 붙으면 만든다.
TEST(ProceduralMeshDrawing_NoConnectionNoMesh) {
    DrawBench bench;
    REQUIRE(bench.Begin(false));
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.rig.world->Tick(StepSeconds));
    CHECK(!bench.Drawn());

    REQUIRE(bench.rig.StartConnection());
    bench.rig.scene = bench.rig.world->GetSubsystem<RenderSceneSubsystem>();
    REQUIRE(bench.rig.scene != nullptr &&
            bench.rig.scene->AttachConnection(bench.rig.connection.Get()));
    REQUIRE(bench.Frame());
    CHECK(bench.Drawn() && bench.changes->adds.Size() == 1);
}

// 머티리얼을 바꾸면 메시와 버퍼를 그대로 쓴다.
TEST(ProceduralMeshDrawing_MaterialsReuseTheMesh) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    bench.rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)) && bench.CreateQuad(1, Quad(200.0f, 0.0f)));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& component) noexcept {
        SoftObjectRef<MaterialBase> material(bench.rig.allocator);
        material.asset = MaterialAsset;
        return component.SetMaterial(1, material);
    }));
    REQUIRE(bench.Frame());
    CHECK(bench.Drawn() == mesh && bench.changes->meshAdds.IsEmpty());
    REQUIRE(bench.changes->adds.Size() == 1);
    const Span<const render::RenderMaterialId> materials =
        bench.changes->adds[0].desc.sectionMaterials;
    REQUIRE(materials.Size() == 2);
    CHECK(!(materials[0] == materials[1]));
}

// 그릴 수 없는 법선은 고쳐 그리고 한 번 알린다. 고칠 것 없이 다시 만들면 다음에 또 알린다.
TEST(ProceduralMeshDrawing_RepairsAreReportedOnce) {
    LogCounts logs;
    DrawBench bench;
    REQUIRE(logs.ready && bench.Begin());
    const Quad quad(0.0f, 0.0f);
    const Vec3 broken[] = {Vec3(), Vec3(), Vec3(), Vec3()};
    ProceduralMeshStreams streams = quad.Streams();
    streams.normals = Span<const Vec3>(broken);
    const auto create = [&]() noexcept {
        return bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.CreateMeshSection(0, streams, Span<const uint32>(QuadIndices));
        });
    };
    const uint32 before = logs.Warnings();
    REQUIRE(create() && bench.Frame());
    REQUIRE(bench.Drawn());
    CHECK(logs.Warnings() == before + 1);
    REQUIRE(create() && bench.Frame());
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.UpdateMeshSection(0, streams);
    }));
    CHECK(logs.Warnings() == before + 1);

    // 저장한 값은 그대로다.
    CHECK(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        CHECK(mesh.MeshSection(0)->vertices[0].normal == Vec3());
        return Result<void>::Success();
    }));

    REQUIRE(bench.CreateQuad(0, quad) && bench.Frame());
    CHECK(logs.Warnings() == before + 1);
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.UpdateMeshSection(0, streams);
    }));
    CHECK(logs.Warnings() == before + 2);
}

// 온전하지 않은 구간은 빈 구간으로 그리고, 위치를 고치면 그린다.
TEST(ProceduralMeshDrawing_BrokenSectionsStayEmpty) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    Allocator& allocator = bench.rig.allocator;
    Array<ProceduralMeshSection> sections(allocator);
    Array<ProceduralCollisionConvex> convexes(allocator);
    const Quad quad(0.0f, 0.0f);
    for (int32 index = 0; index < 2; ++index) {
        ProceduralMeshSection section(allocator);
        for (const Vec3& position : quad.positions) {
            ProceduralMeshVertex vertex;
            vertex.position = position;
            REQUIRE(section.vertices.TryPushBack(vertex));
        }

        REQUIRE(section.indices.TryAppend(Span<const uint32>(QuadIndices)));
        REQUIRE(sections.TryPushBack(Move(section)));
    }

    sections[0].vertices[2].position.z = platform::PlatformMath::Infinity<float>();
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.ReplaceContents(Move(sections), Move(convexes));
    }));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);
    CHECK(mesh->SectionCount() == 2 && mesh->VertexCount() == 4);
    CHECK(!mesh->IsSectionVisible(0) && mesh->IsSectionVisible(1));

    // 앞 구간을 그리지 않으므로 뒤 구간의 정점은 0번부터다.
    REQUIRE(bench.MoveQuad(1, Quad(0.0f, 25.0f)));
    CHECK(DrawnMesh(*mesh).Position(0) == Vec3(0.0f, 0.0f, 25.0f));

    REQUIRE(bench.MoveQuad(0, Quad(0.0f, 5.0f)));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Drawn() && bench.Drawn() != mesh);
    CHECK(bench.Drawn()->VertexCount() == 8 && bench.Drawn()->IsSectionVisible(0));
    CHECK(DrawnMesh(*bench.Drawn()).Position(0) == Vec3(0.0f, 0.0f, 5.0f));
}

#if ROCKS_WITH_EDITOR_DATA
// 되돌리기도 다시 그린다.
TEST(ProceduralMeshDrawing_UndoRedraws) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)) && bench.CreateQuad(1, Quad(200.0f, 0.0f)));
    World& world = *bench.rig.world;
    PropertyPathBuffer path;
    {
        auto lease = bench.rig.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
        REQUIRE(lease && ParsePropertyPath(lease.Value(), "sections", path));
    }

    const Guid fields[] = {path.View().steps[0].fieldId};
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), bench.component, fields[0], before));
    REQUIRE(bench.Edit([](ProceduralMeshComponent& component) noexcept {
        return component.SetMeshSectionVisible(1, false);
    }));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> hidden = bench.Drawn();
    REQUIRE(hidden && !hidden->IsSectionVisible(1));

    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {bench.component, Span<const Guid>(fields), Span<DetachedValue* const>(boxes)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets)));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Drawn() && bench.Drawn() != hidden);
    CHECK(bench.Drawn()->IsSectionVisible(0) && bench.Drawn()->IsSectionVisible(1));
}
#endif

TEST(ProceduralMeshDrawing_WireframeUsesTheUnrealColor) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)) && bench.Frame());
    REQUIRE(bench.changes->adds.Size() == 1);
    CHECK(bench.changes->adds[0].desc.wireframeColor == Color(0, 188, 255, 255));
}

// 정점 사본을 잡지 못하면 메시를 통째로 새로 만들어 지금 값을 그린다.
TEST(ProceduralMeshDrawing_FailedUpdateRebuilds) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    DrawBench bench;
    REQUIRE(bench.UseWorldAllocator(failing));
    REQUIRE(bench.Begin());
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.Frame());
    const SharedPtr<SceneMesh> mesh = bench.Drawn();
    REQUIRE(mesh);
    // 다음 편집이 쓸 저장소를 미리 잡게 한다.
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 1.0f)) && bench.Frame());
    const SharedPtr<SceneMesh> second = bench.Drawn();
    REQUIRE(second && second != mesh);

    failing.FailOnAttempt(1);
    const bool moved = bench.MoveQuad(0, Quad(0.0f, 60.0f));
    const bool failed = failing.Attempts() != 0;
    failing.DisableFailure();
    REQUIRE(moved && failed);
    CHECK(second->VertexRevision() == 0);
    REQUIRE(bench.Frame());
    REQUIRE(bench.Drawn() && bench.Drawn() != second);
    CHECK(DrawnMesh(*bench.Drawn()).Position(0) == Vec3(0.0f, 0.0f, 60.0f));
    bench.rig.world.Reset();
}

// 메시를 만들지 못하면 한 번 알리고, 정점이나 보이기만 바꿔도 다시 만들어 본다.
TEST(ProceduralMeshDrawing_FailedBuildsAreTriedAgain) {
    for (const bool moves : {true, false}) {
        SystemAllocator system;
        rocks::test::NFailAllocator failing(system);
        LogCounts logs;
        DrawBench bench;
        REQUIRE(logs.ready && bench.UseWorldAllocator(failing));
        REQUIRE(bench.Begin());
        REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)) && bench.CreateQuad(1, Quad(20.0f, 0.0f)));
        REQUIRE(bench.Frame());
        REQUIRE(bench.Drawn());

        // 프레임에서 몇 번째 할당이 메시의 것인지는 정해 두지 않고, 그려지지 않을 때까지 옮긴다.
        constexpr uint32 MaxAttempts = 64;
        const uint32 before = logs.Errors();
        uint32 attempt = 1;
        for (; attempt <= MaxAttempts && bench.Drawn(); ++attempt) {
            REQUIRE(bench.CreateQuad(0, Quad(0.0f, static_cast<float>(attempt))));
            failing.FailOnAttempt(attempt);
            // 다른 할당이 실패해 프레임을 만들지 못할 수도 있다. 그러면 다음 프레임에 다시 싣는다.
            const bool built = bench.rig.Frame(bench.frame);
            failing.DisableFailure();
            bench.rig.connection->Commit(built);
            REQUIRE(bench.rig.Settle());
        }

        REQUIRE(!bench.Drawn());
        CHECK(logs.Errors() == before + 1);
        if (moves) {
            REQUIRE(bench.MoveQuad(0, Quad(0.0f, 90.0f)));
        } else {
            REQUIRE(bench.Show(1, false));
        }

        REQUIRE(bench.Frame());
        REQUIRE(bench.Drawn());
        CHECK(bench.Drawn()->IsSectionVisible(1) == moves);
        CHECK(!moves || DrawnMesh(*bench.Drawn()).Position(0) == Vec3(0.0f, 0.0f, 90.0f));
        CHECK(logs.Errors() == before + 1);
        bench.rig.world.Reset();
    }
}

// 정점을 바꾼 뒤에 렌더 연결을 떼었다 붙이면 지금 정점으로 다시 그린다.
TEST(ProceduralMeshDrawing_ReattachedScenesDrawTheLatestVertices) {
    DrawBench bench;
    REQUIRE(bench.Begin());
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)) && bench.Frame());
    REQUIRE(bench.MoveQuad(0, Quad(0.0f, 30.0f)) && bench.Frame());
    REQUIRE(bench.rig.scene->AttachConnection(nullptr));
    REQUIRE(bench.rig.world->Tick(StepSeconds));
    REQUIRE(bench.rig.scene->AttachConnection(bench.rig.connection.Get()));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Drawn());
    CHECK(DrawnMesh(*bench.Drawn()).Position(0) == Vec3(0.0f, 0.0f, 30.0f));
    REQUIRE(bench.changes->adds.Size() == 1);
}

} // namespace procedural_mesh_drawing_tests_file
