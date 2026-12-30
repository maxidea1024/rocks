#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

// World registry의 WorldOnly 생성 키와 바깥 생성 허가 시험이다(Docs/Design/LevelPackage/
// 06-World.ko.md 6.7절, LP1w): 키 없는·다른 World 키 생성 거부, 허가 문맥 생성, 발급 조건, 남은
// 허가와 Shutdown, 이동·놓기.
using namespace rocks;
namespace world_creation_permit_tests_file {

namespace {

// WorldOnly가 아닌 타입이다(키 없이도 World registry에 만들어진다).
struct PlainObject final : Object {
    void Trace(TraceVisitor&) const noexcept {
    }
};

constexpr Guid PlainObjectType{0x5045524d4954ull, 0x100};

struct PermitFixture {
    PermitFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        first = Make("PermitFirst", 0x50455231ull);
        second = Make("PermitSecond", 0x50455232ull);
    }

    ~PermitFixture() {
        first.Reset();
        second.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    UniquePtr<World> Make(StringView name, uint64 context,
                          const RegistryPolicy& policy = {}) noexcept {
        WorldDesc desc;
        desc.objects.policy = policy;
        desc.name = name;
        desc.context = {context, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> first;
    UniquePtr<World> second;
};

} // namespace

TEST(WorldCreationPermit_WorldOnlyCreationNeedsThisWorldKey) {
    PermitFixture fixture;
    REQUIRE(fixture.registered && fixture.first && fixture.second);
    World& world = *fixture.first;
    World& other = *fixture.second;
    REQUIRE(world.Initialize());
    REQUIRE(other.Initialize());
    {
        // 키 없이 World registry에 WorldOnly 객체를 만들 수 없다(장부 밖 객체를 막는다).
        auto keyless = world.Objects().NewObject<Actor>(world.Access(), ObjectTypeIdOf<Actor>());
        CHECK(!keyless && keyless.Error() == ErrorCode::Unsupported);

        // 다른 World의 키도 안 된다.
        auto foreign = other.BeginExternalCreation();
        REQUIRE(foreign);
        auto crossed = world.Objects().NewObject<Actor>(world.Access(), ObjectTypeIdOf<Actor>(), {},
                                                        {}, foreign.Value().CreationKey());
        CHECK(!crossed && crossed.Error() == ErrorCode::Unsupported);

        // 이 World의 허가로는 된다.
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        auto keyed = world.Objects().NewObject<Actor>(world.Access(), ObjectTypeIdOf<Actor>(), {},
                                                      {}, permit.Value().CreationKey());
        CHECK(keyed);
    }

    CHECK(world.ExternalCreationPermits() == 0);
    CHECK(other.ExternalCreationPermits() == 0);
}

TEST(WorldCreationPermit_ContextCreatesWorldObjects) {
    PermitFixture fixture;
    REQUIRE(fixture.registered && fixture.first);
    World& world = *fixture.first;
    REQUIRE(world.Initialize());
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    {
        auto context = permit.Value().CreateContext(fixture.allocator);
        REQUIRE(context);
        auto level = context.Value()->Create<Level>(ObjectTypeIdOf<Level>());
        REQUIRE(level);
        auto committed = context.Value()->Commit();
        REQUIRE(committed);
        // 만든 객체는 장부 밖이라 World API가 Level로 받지 않는다(편입해야 한다).
        CHECK(!world.HasLevel(committed.Value().Handle()));
    }

    // 키 없는 문맥은 같은 생성을 거부한다.
    {
        ConstructionContext keyless(world.Objects(), world.Access());
        auto level = keyless.Create<Level>(ObjectTypeIdOf<Level>());
        CHECK(!level && level.Error() == ErrorCode::Unsupported);
    }

    // 빈 허가는 문맥을 만들지 않는다.
    WorldCreationPermit empty;
    auto none = empty.CreateContext(fixture.allocator);
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
    CHECK(empty.CreationKey() == nullptr);
}

TEST(WorldCreationPermit_IssueConditionsFollowWorldState) {
    PermitFixture fixture;
    REQUIRE(fixture.registered && fixture.first);
    World& world = *fixture.first;
    auto early = world.BeginExternalCreation();
    CHECK(!early && early.Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Initialize());
    CHECK(world.BeginExternalCreation());
    REQUIRE(world.Shutdown());
    auto late = world.BeginExternalCreation();
    CHECK(!late && late.Error() == ErrorCode::ShuttingDown);
}

TEST(WorldCreationPermit_ShutdownWaitsForOutstandingPermits) {
    PermitFixture fixture;
    REQUIRE(fixture.registered && fixture.first);
    World& world = *fixture.first;
    REQUIRE(world.Initialize());
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    CHECK(world.ExternalCreationPermits() == 1);
    auto busy = world.Shutdown();
    CHECK(!busy && busy.Error() == ErrorCode::Busy);
    CHECK(world.State() == WorldState::Initialized);

    // 이동하면 허가는 하나 그대로이고, 놓으면 0이다(두 번 놓아도 된다).
    WorldCreationPermit moved = Move(permit.Value());
    CHECK(!permit.Value().IsValid());
    CHECK(moved.IsValid());
    CHECK(world.ExternalCreationPermits() == 1);
    WorldCreationPermit assigned;
    assigned = Move(moved);
    CHECK(world.ExternalCreationPermits() == 1);
    assigned.Release();
    assigned.Release();
    CHECK(world.ExternalCreationPermits() == 0);
    CHECK(world.Shutdown());
}

TEST(WorldCreationPermit_NonWorldOnlyTypesNeedNoKey) {
    PermitFixture fixture;
    REQUIRE(fixture.registered && fixture.first);
    REQUIRE(fixture.types
                .Register(TypeSchema{PlainObjectType, 1, {}, {}}, MakeRuntimeTypeOps<PlainObject>())
                .IsOk());
    World& world = *fixture.first;
    REQUIRE(world.Initialize());
    auto plain = world.Objects().NewObject<PlainObject>(world.Access(), PlainObjectType);
    CHECK(plain);
}

TEST(WorldCreationPermit_GraphLoadNeedsThisWorldKey) {
    PermitFixture fixture;
    REQUIRE(fixture.registered && fixture.first && fixture.second);
    World& world = *fixture.first;
    World& other = *fixture.second;
    REQUIRE(world.Initialize());
    REQUIRE(other.Initialize());
    auto level = world.CreateLevel("Saved");
    REQUIRE(level);
    auto bytes = SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), level.Value());
    REQUIRE(bytes);
    {
        auto keyless = LoadObjectGraph(fixture.allocator, world.Objects(), fixture.types,
                                       world.Access(), bytes.Value().View());
        CHECK(!keyless && keyless.Error() == ErrorCode::Unsupported);
    }

    {
        auto foreign = other.BeginExternalCreation();
        REQUIRE(foreign);
        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = foreign.Value().CreationKey();
        auto crossed = LoadObjectGraph(fixture.allocator, world.Objects(), fixture.types,
                                       world.Access(), bytes.Value().View(), options);
        CHECK(!crossed && crossed.Error() == ErrorCode::Unsupported);
    }

    {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        auto loaded = LoadObjectGraph(fixture.allocator, world.Objects(), fixture.types,
                                      world.Access(), bytes.Value().View(), options);
        CHECK(loaded);
    }
}

TEST(WorldCreationPermit_PlayingWorldIssuesAndShutdownKeepsState) {
    PermitFixture fixture;
    REQUIRE(fixture.registered && fixture.first);
    World& world = *fixture.first;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    auto busy = world.Shutdown();
    CHECK(!busy && busy.Error() == ErrorCode::Busy);
    // 상태를 바꾸지 않는다(EndPlay도 부르지 않는다 — 허가를 쥔 쪽이 편입을 끝낼 수 있다).
    CHECK(world.State() == WorldState::Playing);
    permit.Value().Release();
    CHECK(world.Shutdown());
}

TEST(WorldCreationPermit_AssignmentReleasesTheReplacedPermit) {
    PermitFixture fixture;
    REQUIRE(fixture.registered && fixture.first && fixture.second);
    World& world = *fixture.first;
    World& other = *fixture.second;
    REQUIRE(world.Initialize());
    REQUIRE(other.Initialize());
    auto a = world.BeginExternalCreation();
    auto b = world.BeginExternalCreation();
    auto c = other.BeginExternalCreation();
    REQUIRE(a && b && c);
    CHECK(world.ExternalCreationPermits() == 2);
    // 살아 있는 허가 위에 대입하면 그 허가를 놓는다.
    a.Value() = Move(b.Value());
    CHECK(world.ExternalCreationPermits() == 1);
    // 다른 World의 허가를 대입하면 이 World 허가는 놓이고 다른 World 수는 그대로다.
    a.Value() = Move(c.Value());
    CHECK(world.ExternalCreationPermits() == 0);
    CHECK(other.ExternalCreationPermits() == 1);
    // 자기 이동 대입은 아무것도 바꾸지 않는다.
    WorldCreationPermit* alias = &a.Value();
    a.Value() = Move(*alias);
    CHECK(a.Value().IsValid());
    CHECK(other.ExternalCreationPermits() == 1);
    // 놓은 허가는 문맥·키를 주지 않는다.
    a.Value().Release();
    CHECK(other.ExternalCreationPermits() == 0);
    auto context = a.Value().CreateContext(fixture.allocator);
    CHECK(!context && context.Error() == ErrorCode::InvalidArgument);
    CHECK(a.Value().CreationKey() == nullptr);
}

TEST(WorldCreationPermit_ConflictingRegistryPolicyIsRejected) {
    PermitFixture fixture;
    REQUIRE(fixture.registered);
    static const uint8 foreignKey = 0;
    RegistryPolicy keyed;
    keyed.worldOnlyCreationKey = &foreignKey;
    auto withKey = fixture.Make("PermitKeyed", 0x50455233ull, keyed);
    REQUIRE(withKey);
    auto keyedInit = withKey->Initialize();
    CHECK(!keyedInit && keyedInit.Error() == ErrorCode::InvalidArgument);

    RegistryPolicy rejecting;
    rejecting.rejectWorldOnly = true;
    auto withReject = fixture.Make("PermitRejecting", 0x50455234ull, rejecting);
    REQUIRE(withReject);
    auto rejectInit = withReject->Initialize();
    CHECK(!rejectInit && rejectInit.Error() == ErrorCode::InvalidArgument);
}

} // namespace world_creation_permit_tests_file
