#include "ControlRigComponentScene.h"

#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>

#include <Base/InitializerList.h>

// 저장된 잇기가 새로 만든 쪽을 가리키는지 본다(Docs/Design/ControlRig 12.8절). 편집기의 Actor
// 복제도 프리팹과 같은 World 본문을 쓴다.
namespace rocks::test {
namespace control_rig_prefab_tests_file {

using namespace control_rig_component_fixture;

constexpr AssetId PrefabId{Guid{0x43525046, 1}};
constexpr uint64 NodeGuidHigh = 0x43524e44;
constexpr ClassDefaultsConfiguration Defaults = ClassDefaultsConfiguration::Editor;

// Actor 둘을 프리팹으로 만들어 같은 World에 놓는다. rig는 자기 Actor의 "Part"와 다른 Actor의 루트를
// 움직인다.
struct PrefabScene : ComponentScene {
    PrefabScene() noexcept : cache(allocator), nodes_(allocator) {
        // 게임이 도는 동안 만든 것은 프리팹에 담지 못한다.
        waitsToPlay = true;
        isRegistered = isRegistered && RegisterPrefabTypes(modules);
    }

    ~PrefabScene() noexcept {
        prefabs.Reset();
        cache.Clear();
    }

    bool Start() noexcept {
        Bone("arm", NoElement, At(0.0, 5.0, 10.0));
        if (!ComponentScene::Start()) {
            return false;
        }

        part = AddPart(actor, "Part");
        other = AddActor();
        PrefabWorldDesc desc;
        desc.world = world.Get();
        desc.cache = &cache;
        desc.configuration = Defaults;
        auto made = PrefabWorld::Create(allocator, desc);
        if (!made || part.IsNull() || other.IsNull()) {
            return false;
        }

        prefabs = Move(made.Value());
        return true;
    }

    // 컴포넌트마다 번호를 하나씩 준다.
    static Result<Guid> GuidOf(ObjectHandle node, void* user) noexcept {
        auto& scene = *static_cast<PrefabScene*>(user);
        for (usize index = 0; index < scene.nodes_.Size(); ++index) {
            if (scene.nodes_[index] == node) {
                return Result<Guid>::Success(Guid{NodeGuidHigh, index + 1});
            }
        }

        const auto added = scene.nodes_.TryPushBack(node);
        return added ? Result<Guid>::Success(Guid{NodeGuidHigh, scene.nodes_.Size()})
                     : Result<Guid>::Failure(added.Error());
    }

    SharedPtr<const PrefabArchetype> Make() noexcept {
        const ObjectHandle roots[] = {actor, other};
        PrefabBodyEncodeResult body(allocator);
        const auto encoded =
            EncodePrefabBody(allocator, world->Objects(), types, world->Access(), roots,
                             PrefabNodeGuids{&PrefabScene::GuidOf, this}, body);
        CHECK(encoded);
        PrefabArchetypeInput input(allocator);
        input.asset = PrefabId;
        input.contentRevision =
            ComputePrefabContentRevision(body.bytes.View(), body.nodeInfo.View());
        input.objectCount = body.description.objectCount;
        if (!encoded || !input.body.TryAppend(body.bytes.View()) ||
            !input.nodeInfo.TryAppend(body.nodeInfo.View()) ||
            !input.bodyTypes.TryAppend(body.description.types.View()) ||
            !input.bodySubobjects.TryAppend(body.description.subobjects.View())) {
            return {};
        }

        const auto revision = ComputePrefabResolvedRevision(
            allocator, types, Defaults,
            PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                                  input.bodySubobjects.View()});
        if (!revision) {
            return {};
        }

        input.resolvedRevision = revision.Value();
        auto made = ResolvePrefabArchetype(allocator, types, Defaults, Move(input));
        CHECK(made);
        return made ? Move(made.Value()) : SharedPtr<const PrefabArchetype>();
    }

    PrefabArchetypeCache cache;
    UniquePtr<PrefabWorld> prefabs;
    ObjectHandle part;
    ObjectHandle other;

private:
    Array<ObjectHandle> nodes_;
};

TEST(ControlRigPrefab_LinksPointAtTheirOwnInstance) {
    PrefabScene scene;
    REQUIRE(scene.Start());
    (void)scene.Link(scene.Output("Part", RigElementKind::Bone, "arm"));
    ControlRigLink away = scene.Output("", RigElementKind::Bone, "arm");
    away.usesOtherActor = true;
    away.actor = WeakObjectRef<Actor>(scene.other);
    (void)scene.Link(away);
    ControlRigMeshLink mesh;
    mesh.usesOtherActor = true;
    mesh.actor = WeakObjectRef<Actor>(scene.other);
    mesh.componentName = scene.Text("Body");
    scene.With([&](ControlRigComponent& value) noexcept { CHECK(value.AddMeshLink(mesh)); });
    const auto archetype = scene.Make();
    REQUIRE(archetype);
    REQUIRE(scene.world->BeginPlay());
    const auto nodeOf = [&](ObjectHandle source) noexcept {
        Guid guid;
        if (source == scene.other) {
            CHECK(scene.world->With<Actor>(
                source, [&](const Actor& value) noexcept { guid = value.GetEntityGuid(); }));
        } else {
            guid = PrefabScene::GuidOf(source, &scene).Value();
        }

        const auto found = archetype->FindNode(guid);
        CHECK(found);
        return found ? found.Value() : 0;
    };

    // 원형을 만든 뒤 원본을 멀리 둔다. 새 rig가 원본을 움직이면 자리로 드러난다.
    scene.Put(scene.component, At(0.0, 0.0, 5000.0));
    constexpr double Places[] = {1000.0, 2000.0};
    for (const double place : Places) {
        Array<ObjectHandle> made(scene.allocator);
        REQUIRE(made.TryResize(archetype->NodeInfo().Size()));
        SpawnPrefabParams params;
        params.level = scene.world->PersistentLevel();
        params.transform.translation = Vec3d(place, 0.0, 0.0);
        REQUIRE(SpawnPrefabArchetype(*scene.prefabs, archetype, params, made.View()));
        const ObjectHandle rig = made[nodeOf(scene.component)];
        const ObjectHandle part = made[nodeOf(scene.part)];
        const ObjectHandle other = made[nodeOf(scene.other)];
        CHECK(rig != scene.component && part != scene.part && other != scene.other);
        scene.WithRig(rig, [&](ControlRigComponent& value) noexcept {
            REQUIRE(value.Links().Size() == 2);
            CHECK(value.Links()[0].componentName == scene.Text("Part"));
            CHECK(!value.Links()[0].usesOtherActor);
            CHECK(value.Links()[1].usesOtherActor);
            CHECK(value.Links()[1].actor.Handle() == other);
            REQUIRE(value.MeshLinks().Size() == 1);
            CHECK(value.MeshLinks()[0].componentName == scene.Text("Body"));
            CHECK(value.MeshLinks()[0].actor.Handle() == other);
            detail::ControlRigComponentTestAccess::Use(value, scene.data);
        });
        scene.Step();
        scene.WithRig(rig, [&](const ControlRigComponent& value) noexcept {
            CHECK(value.LinkState(0) == ControlRigLinkState::Linked);
            CHECK(value.LinkState(1) == ControlRigLinkState::Linked);
        });
        CHECK(NearTransform(scene.Place(part), At(place, 5.0, 10.0)));
        CHECK(NearTransform(scene.Place(scene.RootOf(other)), At(place, 5.0, 10.0)));
    }

    CHECK(NearTransform(scene.Place(scene.part), At(0.0, 5.0, 5010.0)));
    CHECK(NearTransform(scene.Place(scene.RootOf(scene.other)), At(0.0, 5.0, 5010.0)));
}

} // namespace control_rig_prefab_tests_file
} // namespace rocks::test
