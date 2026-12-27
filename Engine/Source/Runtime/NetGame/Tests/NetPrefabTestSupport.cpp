#include "NetPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

namespace rocks::net::test {
namespace net_prefab_test_support_file {

constexpr uint64 AuthorContext = 0x4e50;
constexpr uint64 NodeHigh = 0x4e50'4e4f'4445ull;

// 같은 prefab을 두 번 지어도 노드의 ID가 같게 한다.
Result<Guid> NextNode(ObjectHandle, void* user) noexcept {
    return Result<Guid>::Success(Guid{NodeHigh, ++*static_cast<uint64*>(user)});
}

} // namespace net_prefab_test_support_file

using namespace net_prefab_test_support_file;

PrefabShelf::PrefabShelf(World& world, TypeRegistry& types, NamePool& names,
                         Allocator& objects) noexcept
    : types_(types), names_(names), cache_(objects), entries_(objects) {
    PrefabWorldDesc desc;
    desc.world = &world;
    desc.cache = &cache_;
    desc.configuration = ClassDefaultsConfiguration::Editor;
    auto made = PrefabWorld::Create(objects, desc);
    REQUIRE(made);
    prefabs_ = Move(made.Value());
}

Result<SharedPtr<const PrefabArchetype>> PrefabShelf::Find(const Guid& prefab) noexcept {
    using Found = Result<SharedPtr<const PrefabArchetype>>;
    ++asked;
    const Entry* entry = entries_.Find(prefab);
    if (entry == nullptr) {
        return Found::Failure(ErrorCode::NotFound);
    }

    return entry->error != ErrorCode::None ? Found::Failure(entry->error)
                                           : Found::Success(entry->archetype);
}

void PrefabShelf::Put(Allocator& allocator,
                      Array<UniquePtr<PrefabArchetypeInput>>& inputs) noexcept {
    REQUIRE(!inputs.IsEmpty());
    PrefabResolveInput input(allocator);
    input.root = inputs[0]->asset;
    input.names = &names_;
    for (UniquePtr<PrefabArchetypeInput>& made : inputs) {
        PrefabResolveEntry entry;
        entry.asset = made->asset;
        entry.key = made->resolvedRevision;
        entry.input = Move(made);
        REQUIRE(input.entries.TryPushBack(Move(entry)));
    }

    inputs.Clear();
    const Guid prefab = input.root.value;
    PrefabResolveOutput out(allocator);
    AssetDiagnostic failure;
    REQUIRE(ResolvePrefabResolveInput(allocator, types_, ClassDefaultsConfiguration::Editor,
                                      Move(input), out, &failure));
    REQUIRE(entries_.InsertOrAssign(prefab, Entry{.archetype = out.root}));
}

void PrefabShelf::Answer(const Guid& prefab, ErrorCode error) noexcept {
    Entry* entry = entries_.Find(prefab);
    REQUIRE(entry != nullptr);
    entry->error = error;
}

SharedPtr<const PrefabArchetype> PrefabShelf::Get(const Guid& prefab) const noexcept {
    const Entry* entry = entries_.Find(prefab);
    CHECK(entry != nullptr);
    return entry != nullptr ? entry->archetype : SharedPtr<const PrefabArchetype>();
}

PrefabAuthor::PrefabAuthor() noexcept : scene(AuthorContext) {
    REQUIRE(scene.Ready());
}

void PrefabAuthor::Flag(ObjectHandle actor, bool replicated) noexcept {
    CHECK(Source().With<Actor>(
        actor, [replicated](Actor& value) noexcept { return value.SetReplicated(replicated); }));
}

void PrefabAuthor::Sort(Span<ObjectHandle> roots) noexcept {
    for (usize last = roots.Size(); last > 1; --last) {
        for (usize index = 1; index < last; ++index) {
            if (GuidLess(Source().GetEntityId(roots[index]),
                         Source().GetEntityId(roots[index - 1]))) {
                const ObjectHandle later = roots[index - 1];
                roots[index - 1] = roots[index];
                roots[index] = later;
            }
        }
    }
}

PrefabLink::PrefabLink(bool playing, const NetServerReplicationDesc& desc,
                       Span<const WorldSubsystemType> subsystems) noexcept
    : PlacementLink(playing, subsystems, nullptr, desc),
      serverShelf(*server.world, server.types, server.names, server.objects),
      clientShelf(*client.world, client.types, client.names, client.objects) {
    client.receiver->SetPrefabSource(clientShelf);
}

void PrefabLink::Publish(const Guid& prefab, Span<const ObjectHandle> roots, Sides sides) noexcept {
    for (const Sides side : {Sides::Server, Sides::Client}) {
        if (sides != Sides::Both && sides != side) {
            continue;
        }

        Fill(side == Sides::Server ? serverShelf : clientShelf, prefab, roots);
    }
}

void PrefabLink::Fill(PrefabShelf& shelf, const Guid& prefab,
                      Span<const ObjectHandle> roots) noexcept {
    uint64 node = 0;
    Array<UniquePtr<PrefabArchetypeInput>> inputs(scene.allocator);
    REQUIRE(inputs.TryPushBack(
        scene.PlainInput(roots, AssetId{prefab}, PrefabNodeGuids{&NextNode, &node})));
    shelf.Put(scene.allocator, inputs);
}

void PrefabLink::PublishNested(const Guid& prefab, Span<const ObjectHandle> roots,
                               const Guid& instance, const Guid& inner,
                               Span<const ObjectHandle> innerRoots,
                               const Transform& transform) noexcept {
    for (PrefabShelf* shelf : {&serverShelf, &clientShelf}) {
        uint64 node = 0;
        const PrefabNodeGuids guids{&NextNode, &node};
        Array<UniquePtr<PrefabArchetypeInput>> inputs(scene.allocator);
        auto outer = scene.PlainInput(roots, AssetId{prefab}, guids);
        PrefabPlacement placement = scene.Nested(instance, AssetId{inner});
        placement.transform = transform;
        REQUIRE(outer->nested.TryPushBack(Move(placement)));
        REQUIRE(inputs.TryPushBack(Move(outer)));
        REQUIRE(inputs.TryPushBack(scene.PlainInput(innerRoots, AssetId{inner}, guids)));
        shelf->Put(scene.allocator, inputs);
    }
}

Result<PrefabSpawnResult> PrefabLink::TrySpawn(const Guid& prefab,
                                               SpawnPrefabParams params) noexcept {
    params.level = params.level.IsNull() ? Server().PersistentLevel() : params.level;
    return SpawnPrefabArchetype(*serverShelf.Prefabs(), serverShelf.Get(prefab), params);
}

ObjectHandle PrefabLink::SpawnOne(const Guid& prefab, SpawnPrefabParams params) noexcept {
    auto spawned = TrySpawn(prefab, params);
    CHECK(spawned && spawned.Value().actors.Size() == 1);
    return spawned && !spawned.Value().actors.IsEmpty() ? spawned.Value().actors[0]
                                                        : ObjectHandle{};
}

bool PrefabLink::IsSent(ObjectHandle component) noexcept {
    const ObjectHandle owner = Server().GetOwningActor(component);
    const auto flagged = Server().With<Component>(
        component, [](Component& value) noexcept { return value.IsReplicated(); });
    // 자기 복제 필드가 있으면 표지가 없어도 보낸다.
    return component != RootOf(Server(), owner) &&
           ((flagged && flagged.Value()) || !server.Server().FindReference(component).IsNull());
}

bool PrefabLink::HasSameParts(ObjectHandle actor) noexcept {
    const ObjectHandle mine = Remote(actor);
    const usize count = ComponentCountOf(Server(), actor);
    bool same = !mine.IsNull() && ComponentCountOf(Client(), mine) == count;
    for (usize index = 0; same && index < count; ++index) {
        const ObjectHandle there = ComponentAt(Server(), actor, index);
        const uint32 number = Server().GetPlacedIndex(there);
        if (number == 0) {
            continue;
        }

        const ObjectHandle here = Client().FindPlacedComponent(mine, number);
        auto wanted = Server().Objects().AcquireType(Server().Access(), there);
        auto found = Client().Objects().AcquireType(Client().Access(), here);
        same = wanted && found && wanted.Value().Id() == found.Value().Id();
    }

    if (!same) {
        printf("  actor %u has %u components here and %u on the server\n", actor.slot,
               static_cast<uint32>(mine.IsNull() ? 0 : ComponentCountOf(Client(), mine)),
               static_cast<uint32>(count));
    }

    return same;
}

ConvoyRoots PublishConvoy(PrefabLink& link, bool replicated, const Guid& prefab) noexcept {
    ConvoyRoots roots;
    for (uint32 index = 0; index < ConvoySize; ++index) {
        roots.actors[index] = link.Author<world_fixture::PlacedActor>(replicated);
    }

    link.Sort(roots.actors);
    for (uint32 index = 0; index < ConvoySize; ++index) {
        MoveActor(link.Source(), roots.actors[index], Vec3d(100.0 * index, 0.0, 0.0));
        if (index != 0) {
            AttachActor(link.Source(), roots.actors[index],
                        ArmOf(link.Source(), roots.actors[index - 1]));
        }
    }

    link.Publish(prefab, roots.View());
    return roots;
}

usize ComponentCountOf(World& world, ObjectHandle actor) noexcept {
    auto count =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.Components().Size(); });
    CHECK(count);
    return count ? count.Value() : 0;
}

ObjectHandle ComponentAt(World& world, ObjectHandle actor, usize index) noexcept {
    auto found = world.With<Actor>(
        actor, [index](Actor& value) noexcept { return value.Components()[index]; });
    CHECK(found);
    return found ? found.Value() : ObjectHandle{};
}

} // namespace rocks::net::test
