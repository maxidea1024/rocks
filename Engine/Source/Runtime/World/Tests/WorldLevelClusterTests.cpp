#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

// 편입한 Level의 GC 클러스터 시험이다(Docs/Design/LevelPackage/06-World.ko.md 6.9절 LP-W14): 본문을
// 만드는 트랜잭션의 prepare에서 World::JoinLevelCluster가 Level을 루트로, 완전한 필드 배치 Actor와
// 그 아래를 소속으로 넣고, native 파생 Actor와 그 아래는 밖에 둔다. 편입(clustered) 뒤
// AddComponent도 같은 규칙으로 가입한다. 클러스터를 끈 World는 아무것도 하지 않는다.
using namespace rocks;
namespace world_level_cluster_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// native 파생 Actor다(조상 필드 배치만 — 클러스터에 들어가지 못한다).
class NativeClusterActor final : public Actor {
    ROCKS_NATIVE_TYPE(NativeClusterActor, Actor, 0x71020f8cd30af22cull, 0xf5eea4c5c84172d7ull)

public:
    explicit NativeClusterActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

struct ClusterFixture {
    ClusterFixture() noexcept : types(allocator), modules(types, allocator) {
        // native 파생은 부모(Actor)가 등록된 뒤에 등록한다.
        if (!RegisterWorldTypes(modules).IsOk()) {
            return;
        }

        auto token = RegisterNativeClass<NativeClusterActor>(types);
        if (token) {
            nativeToken = token.Value();
            hasToken = true;
        }

        registered = hasToken;
    }

    ~ClusterFixture() {
        source.Reset();
        target.Reset();
        if (hasToken) {
            CHECK(types.Unregister(nativeToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    UniquePtr<World> MakeWorld(WorldKind kind, uint32 instance, bool clusters) noexcept {
        WorldDesc desc;
        desc.name = "Cluster";
        desc.context = {0x434c5354ull, instance};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.levelClusters = clusters;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken nativeToken{};
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> source;
    UniquePtr<World> target;
};

// prepare 콜백이 넘기는 상태다.
struct JoinState {
    World* world = nullptr;
    bool called = false;
    bool clustered = false;
};

Result<void> JoinPrepare(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                         void* user) noexcept {
    auto* state = static_cast<JoinState*>(user);
    state->called = true;
    auto joined = state->world->JoinLevelCluster(transaction, nodes);
    if (!joined) {
        return Result<void>::Failure(joined.Error());
    }

    state->clustered = joined.Value();
    return Result<void>::Success();
}

bool IsMember(World& world, ObjectHandle object) noexcept {
    auto member = world.Objects().InspectClusterMembership(world.Access(), object);
    return member && member.Value();
}

// 원본 편집 World의 Level에서 각 Actor의 n번째 Component다.
ObjectHandle ComponentAt(World& world, ObjectHandle actor, usize index) noexcept {
    ObjectHandle listed[4];
    auto count = world.GetComponents(actor, listed);
    return count && index < count.Value() ? listed[index] : ObjectHandle{};
}

} // namespace

// 완전한 배치 Actor와 그 Component는 소속, native Actor와 그 Component는 밖이다. 편입 뒤
// AddComponent도 Actor 판정을 따른다.
TEST(LevelCluster_JoinsCompleteActorsAndTheirInners) {
    for (bool clusters : {true, false}) {
        ClusterFixture fixture;
        REQUIRE(fixture.registered);
        fixture.source = fixture.MakeWorld(WorldKind::Editor, 1, true);
        fixture.target = fixture.MakeWorld(WorldKind::Game, 2, clusters);
        REQUIRE(fixture.source && fixture.target);
        World& source = *fixture.source;
        World& target = *fixture.target;
        REQUIRE(source.Initialize());
        REQUIRE(target.Initialize());

        auto plain = source.SpawnActor<Actor>();
        auto native = source.SpawnActor<NativeClusterActor>();
        REQUIRE(plain && native);
        REQUIRE(source.AddComponent<SceneComponent>(plain.Value()));
        REQUIRE(source.AddComponent<SceneComponent>(native.Value()));
        auto bytes = SaveObjectGraph(fixture.allocator, source.Objects(), source.Access(),
                                     source.PersistentLevel());
        REQUIRE(bytes);

        auto permit = target.BeginExternalCreation();
        REQUIRE(permit);
        JoinState state;
        state.world = &target;
        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        load.prepare = &JoinPrepare;
        load.prepareUser = &state;
        auto root = LoadObjectGraph(fixture.allocator, target.Objects(), fixture.types,
                                    target.Access(), bytes.Value().View(), load);
        REQUIRE(root);
        CHECK(state.called);
        CHECK(state.clustered == clusters);
        LevelAdoptOptions options;
        options.clustered = state.clustered;
        auto adopted = target.AdoptLevel(Move(root.Value()), Move(options));
        REQUIRE(adopted);
        permit.Value().Release();
        // 원본 persistent Level의 WorldSettings(0번)가 함께 온다.
        REQUIRE(adopted.Value().actors == 3);
        CHECK(adopted.Value().failedActors == 0);

        // 편입한 Actor를 타입으로 가른다(Level 배열 순서 = 원본 순서).
        const ObjectHandle level = adopted.Value().level;
        Array<ObjectHandle> actors(fixture.allocator);
        REQUIRE(target.With<Level>(
            level, [&](Level& value) noexcept { return actors.TryAppend(value.Actors()); }));
        REQUIRE(actors.Size() == 3);
        CHECK(actors[0] == target.LevelWorldSettings(level));
        const ObjectHandle adoptedPlain = actors[1];
        const ObjectHandle adoptedNative = actors[2];
        CHECK(target.Resolve<NativeClusterActor>(adoptedNative));
        const ObjectHandle plainScene = ComponentAt(target, adoptedPlain, 0);
        const ObjectHandle nativeScene = ComponentAt(target, adoptedNative, 0);
        REQUIRE(!plainScene.IsNull() && !nativeScene.IsNull());
        CHECK(IsMember(target, adoptedPlain) == clusters);
        CHECK(IsMember(target, plainScene) == clusters);
        CHECK(!IsMember(target, adoptedNative));
        CHECK(!IsMember(target, nativeScene));

        // 편입 뒤 AddComponent도 같은 판정이다.
        auto laterPlain = target.AddComponent<SceneComponent>(adoptedPlain);
        auto laterNative = target.AddComponent<SceneComponent>(adoptedNative);
        REQUIRE(laterPlain && laterNative);
        CHECK(IsMember(target, laterPlain.Value()) == clusters);
        CHECK(!IsMember(target, laterNative.Value()));
        REQUIRE(target.Shutdown());
        REQUIRE(source.Shutdown());
    }
}

// nodes가 비었거나 첫 노드가 Level이 아니면 InvalidArgument다(트랜잭션은 Rollback된다).
TEST(LevelCluster_RejectsNodesWithoutLevelFirst) {
    ClusterFixture fixture;
    REQUIRE(fixture.registered);
    fixture.target = fixture.MakeWorld(WorldKind::Game, 3, true);
    REQUIRE(fixture.target);
    World& target = *fixture.target;
    REQUIRE(target.Initialize());
    auto permit = target.BeginExternalCreation();
    REQUIRE(permit);
    ConstructionContext transaction(target.Objects(), target.Access(),
                                    permit.Value().CreationKey());
    auto empty = target.JoinLevelCluster(transaction, Span<const ObjectHandle>());
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    auto actor = transaction.Create<Actor>(ObjectTypeIdOf<Actor>());
    REQUIRE(actor);
    const ObjectHandle nodes[] = {actor.Value()};
    auto notLevel = target.JoinLevelCluster(transaction, nodes);
    CHECK(!notLevel && notLevel.Error() == ErrorCode::InvalidArgument);
    transaction.Rollback();
    permit.Value().Release();
    REQUIRE(target.Shutdown());
}

} // namespace world_level_cluster_tests_file
