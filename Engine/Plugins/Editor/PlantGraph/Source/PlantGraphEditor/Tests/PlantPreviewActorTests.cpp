// 미리보기 World에 식물을 놓는 시험이다(Docs/Design/Foliage 21.12절).
#include "../../../../../../Source/Editor/EditorViewport/Tests/PreviewTestHost.h"

#include <Core/Move.h>
#include <PlantGraphEditor/Private/Preview/PlantPreviewActor.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ProceduralMesh/ProceduralMeshModule.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace rocks::test::plant_preview_actor_file {

namespace {

using namespace rocks::plant;
using editor_viewport_test::PreviewHost;

void AddTrunk(Allocator& allocator, PlantPreviewDraft& draft, uint64 material) noexcept {
    PlantPreviewTrunk trunk(allocator);
    for (uint32 corner = 0; corner < 3; ++corner) {
        ProceduralMeshVertex vertex;
        vertex.position = Vec3(corner == 1 ? 10.0f : 0.0f, corner == 2 ? 10.0f : 0.0f,
                               static_cast<float>(material));
        CHECK(trunk.section.vertices.TryPushBack(vertex));
        CHECK(trunk.section.indices.TryPushBack(corner));
    }

    CHECK(trunk.material.TryAssign(AssetId{Guid{7, material}}, StringView()));
    CHECK(draft.trunks.TryPushBack(Move(trunk)));
}

void AddLeaves(Allocator& allocator, PlantPreviewDraft& draft, uint64 mesh, usize count) noexcept {
    PlantPreviewLeaves leaves(allocator);
    CHECK(leaves.mesh.TryAssign(AssetId{Guid{8, mesh}}, StringView()));
    for (usize index = 0; index < count; ++index) {
        CHECK(leaves.transforms.TryPushBack(Transform(
            Quatd::Identity(), Vec3d(0.0, 0.0, static_cast<double>(index)), Vec3d::One())));
    }

    CHECK(draft.leaves.TryPushBack(Move(leaves)));
}

struct ActorBench {
    ActorBench() noexcept : modules(host.types, host.allocator), actor(host.allocator) {
        REQUIRE(host.registered && RegisterProceduralMeshTypes(modules).IsOk());
        auto made = host.MakeWorld("Plant");
        REQUIRE(made);
        world = Move(made.Value());
    }

    ~ActorBench() noexcept {
        actor.Forget();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    usize Sections(usize trunk) noexcept {
        auto read = world->With<ProceduralMeshComponent>(
            actor.Trunks()[trunk],
            [](ProceduralMeshComponent& value) noexcept { return value.NumSections(); });
        CHECK(read);
        return read ? read.Value() : 0;
    }

    int32 Instances(usize leaves) noexcept {
        auto read = world->With<InstancedStaticMeshComponent>(
            actor.Leaves()[leaves],
            [](InstancedStaticMeshComponent& value) noexcept { return value.GetInstanceCount(); });
        CHECK(read);
        return read ? read.Value() : -1;
    }

    PreviewHost host;
    ModuleRegistration modules;
    UniquePtr<World> world;
    PlantPreviewActor actor;
};

} // namespace

TEST(PlantPreviewActor_KeepsComponentsAndEmptiesTheRest) {
    ActorBench bench;
    Allocator& allocator = bench.host.allocator;
    PlantPreviewDraft first(allocator);
    AddTrunk(allocator, first, 1);
    AddTrunk(allocator, first, 2);
    AddLeaves(allocator, first, 1, 3);
    AddLeaves(allocator, first, 2, 5);
    REQUIRE(bench.actor.Show(*bench.world, first));
    REQUIRE(bench.actor.Trunks().Size() == 2 && bench.actor.Leaves().Size() == 2);
    CHECK(bench.Sections(0) == 1 && bench.Sections(1) == 1);
    CHECK(bench.Instances(0) == 3 && bench.Instances(1) == 5);
    // 옮겨 갔다.
    CHECK(first.trunks[0].section.vertices.IsEmpty());

    const ObjectHandle kept = bench.actor.Trunks()[0];
    PlantPreviewDraft second(allocator);
    AddTrunk(allocator, second, 3);
    AddLeaves(allocator, second, 2, 4);
    REQUIRE(bench.actor.Show(*bench.world, second));
    CHECK(bench.actor.Trunks().Size() == 2 && bench.actor.Trunks()[0] == kept);
    CHECK(bench.Sections(0) == 1 && bench.Sections(1) == 0);
    CHECK(bench.Instances(0) == 4 && bench.Instances(1) == 0);
    auto read = bench.world->With<ProceduralMeshComponent>(
        kept, [](ProceduralMeshComponent& value) noexcept {
            const SoftObjectRef<MaterialBase>* const material = value.OverrideMaterial(0);
            return material != nullptr && material->asset.value.low == 3 &&
                   value.MeshSection(0)->vertices[0].position.z == 3.0f;
        });
    CHECK(read && read.Value());

    PlantPreviewDraft empty(allocator);
    REQUIRE(bench.actor.Show(*bench.world, empty));
    CHECK(bench.Sections(0) == 0 && bench.Instances(0) == 0);
}

} // namespace rocks::test::plant_preview_actor_file
