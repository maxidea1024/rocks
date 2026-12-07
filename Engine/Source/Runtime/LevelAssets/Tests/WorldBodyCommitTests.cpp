#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelBody.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldBody/WorldBody.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 공용 본문 해석의 root 목록 시험이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.2절 PF2a 완료
// 조건). WorldBody는 World에 기대지 않지만 시험 객체로 World 타입(Level·Actor)과
// WorldTestFixtures를 쓰므로 LevelAssets 시험에 둔다: root 둘(Fixed 노드 정책으로 인코딩한 Level
// 둘)을 한 번에 공개하고, 빈 목록·범위 밖·중복·Outer 있는 노드·건너뛴 노드·out 길이 불일치는 객체를
// 만들기 전에 InvalidArgument다.
using namespace rocks;
using world_fixture::SaveComponent;
namespace world_body_commit_tests_file {

namespace {

constexpr ContextId SourceContext{0x574243ull, 1};
constexpr ContextId TargetContext{0x574243ull, 2};

// 시험 타입을 등록한 TypeRegistry다(fixtures가 거짓이면 World·LevelAssets 타입만).
struct BodyTypes {
    explicit BodyTypes(bool fixtures) noexcept : types(allocator), modules(types, allocator) {
        registered =
            RegisterWorldTypes(modules).IsOk() && RegisterLevelAssetsTypes(modules).IsOk() &&
            (!fixtures || generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk());
    }

    ~BodyTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

// 정책 없는 Registry의 root 객체들을 Fixed 정책으로 인코딩한다(Outer 없는 노드만).
template <class First, class Second>
bool EncodeFixed(BodyTypes& fixture, WorldBodyEncodeResult& out) noexcept {
    ObjectRegistry source(fixture.allocator, fixture.types, SourceContext);
    const ObjectAccessContext access = source.OwnerAccess();
    bool encoded = false;
    {
        auto first = source.NewObject<First>(access, GeneratedType<First>::Id());
        auto second = source.NewObject<Second>(access, GeneratedType<Second>::Id());
        if (first && second) {
            WorldBodyEncodeOptions options;
            options.limits = MakeLevelGraphLimits();
            options.nodes = WorldBodyNodePolicy::Fixed;
            const ObjectHandle roots[] = {first.Value().Handle(), second.Value().Handle()};
            encoded = EncodeWorldBody(fixture.allocator, source, fixture.types, access, roots,
                                      options, out)
                          .IsOk();
        }
    }

    return source.Shutdown(access).IsOk() && encoded;
}

WorldBodyLoadOptions EditorOptions(bool skip) noexcept {
    WorldBodyLoadOptions options;
    options.limits = MakeLevelGraphLimits();
    options.configuration = ClassDefaultsConfiguration::Editor;
    options.skipUnknownTypes = skip;
    return options;
}

// bytes를 target에 해석하고 rootNodes로 Commit한다(out 길이 outCount — rootNodes와 다를 수 있다).
// 실패하면 transaction을 되돌린다. committed는 공개된 Level root 수다.
ErrorCode CommitRoots(BodyTypes& fixture, ObjectRegistry& target, const WorldBodyEncodeResult& body,
                      bool skip, Span<const uint32> rootNodes, usize outCount,
                      usize* committed = nullptr) noexcept {
    WorldBodyTables tables{body.description.types.View(), body.description.subobjects.View()};
    auto stage = BeginWorldBody(fixture.allocator, target, fixture.types, target.OwnerAccess(),
                                body.bytes.View(), tables, EditorOptions(skip));
    if (!stage) {
        return stage.Error();
    }

    if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
        return valid.Error();
    }

    RootRef<Object> held[4];
    ConstructionContext transaction(target, target.OwnerAccess());
    auto done = CommitWorldBody(*stage.Value(), transaction, rootNodes,
                                Span<RootRef<Object>>(held, outCount), {});
    if (!done) {
        transaction.Rollback();
        return done.Error();
    }

    usize live = 0;
    for (usize index = 0; index < outCount; ++index) {
        if (!held[index].Handle().IsNull() &&
            target.Resolve<Level>(target.OwnerAccess(), held[index].Handle())) {
            ++live;
        }
    }

    if (committed != nullptr) {
        *committed = live;
    }

    return ErrorCode::None;
}

} // namespace

// root 둘: Fixed 정책 본문(Level 둘 — 노드 0·1)을 rootNodes {1, 0}으로 공개하면 out 순서대로 두
// Level의 RootRef다. 한 root만 골라도 된다.
TEST(WorldBody_CommitMultipleRoots) {
    BodyTypes fixture(false);
    REQUIRE(fixture.registered);
    WorldBodyEncodeResult body(fixture.allocator);
    REQUIRE((EncodeFixed<Level, Level>(fixture, body)));
    CHECK(body.description.objectCount == 2);
    {
        ObjectRegistry target(fixture.allocator, fixture.types, TargetContext);
        const uint32 both[] = {1, 0};
        usize committed = 0;
        CHECK(CommitRoots(fixture, target, body, false, both, 2, &committed) == ErrorCode::None);
        CHECK(committed == 2);
        CHECK(target.Shutdown(target.OwnerAccess()));
    }

    {
        ObjectRegistry target(fixture.allocator, fixture.types, TargetContext);
        const uint32 one[] = {1};
        usize committed = 0;
        CHECK(CommitRoots(fixture, target, body, false, one, 1, &committed) == ErrorCode::None);
        CHECK(committed == 1);
        CHECK(target.Shutdown(target.OwnerAccess()));
    }
}

// 잘못된 root 번호는 객체를 만들기 전에 InvalidArgument다: 빈 목록, 범위 밖, 중복, Outer 있는
// 노드(레벨 본문 Actor의 Component), 건너뛴 노드(모르는 타입 root — skipUnknownTypes), out 길이
// 불일치. 거부한 Stage로 새 transaction에 다시 Commit하면 된다(거부가 객체를 만들지 않았다).
TEST(WorldBody_CommitRejectsBadRootNodes) {
    BodyTypes fixture(true);
    REQUIRE(fixture.registered);
    WorldBodyEncodeResult pair(fixture.allocator);
    REQUIRE((EncodeFixed<Level, Level>(fixture, pair)));
    ObjectRegistry target(fixture.allocator, fixture.types, TargetContext);
    const Span<const uint32> empty;
    const uint32 outside[] = {2};
    const uint32 twice[] = {0, 0};
    const uint32 first[] = {0};
    CHECK(CommitRoots(fixture, target, pair, false, empty, 0) == ErrorCode::InvalidArgument);
    CHECK(CommitRoots(fixture, target, pair, false, outside, 1) == ErrorCode::InvalidArgument);
    CHECK(CommitRoots(fixture, target, pair, false, twice, 2) == ErrorCode::InvalidArgument);
    CHECK(CommitRoots(fixture, target, pair, false, first, 2) == ErrorCode::InvalidArgument);

    // 거부 뒤 같은 Stage의 재시도: 첫 transaction은 범위 밖 번호로 고정·되돌리고, 둘째가 공개한다.
    {
        ObjectRegistry retry(fixture.allocator, fixture.types, TargetContext);
        WorldBodyTables tables{pair.description.types.View(), pair.description.subobjects.View()};
        auto stage = BeginWorldBody(fixture.allocator, retry, fixture.types, retry.OwnerAccess(),
                                    pair.bytes.View(), tables, EditorOptions(false));
        REQUIRE(stage);
        REQUIRE(ValidateWorldBody(*stage.Value()));
        RootRef<Object> held[2];
        {
            ConstructionContext rejected(retry, retry.OwnerAccess());
            CHECK(CommitWorldBody(*stage.Value(), rejected, outside, Span<RootRef<Object>>(held, 1),
                                  {})
                      .Error() == ErrorCode::InvalidArgument);
            rejected.Rollback();
        }

        const uint32 both[] = {0, 1};
        ConstructionContext accepted(retry, retry.OwnerAccess());
        CHECK(CommitWorldBody(*stage.Value(), accepted, both, Span<RootRef<Object>>(held, 2), {}));
        CHECK(!held[0].Handle().IsNull() && !held[1].Handle().IsNull());
        held[0].Reset();
        held[1].Reset();
        stage.Value().Reset();
        CHECK(retry.Shutdown(retry.OwnerAccess()));
    }

    // Outer 있는 노드: Level·Actor·Component(Include — 마지막 노드는 Outer가 Actor인 Component).
    {
        WorldDesc desc;
        desc.name = "WorldBodyRoots";
        desc.context = {0x574243ull, 3};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto world =
            UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, fixture.types, desc);
        REQUIRE(world);
        REQUIRE(world.Value()->Initialize());
        auto level = world.Value()->CreateLevel("Roots");
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto actor = world.Value()->SpawnActor<Actor>(params);
        REQUIRE(actor);
        REQUIRE(world.Value()->AddComponent<SaveComponent>(actor.Value()));
        LevelBodyEncodeResult nested(fixture.allocator);
        REQUIRE(EncodeLevelBody(fixture.allocator, world.Value()->Objects(), fixture.types,
                                world.Value()->Access(), level.Value(), LevelSaveConfig::Editor,
                                nested));
        WorldBodyEncodeResult body(fixture.allocator);
        body.bytes = Move(nested.bytes);
        body.description = Move(nested.description);
        REQUIRE(body.description.objectCount >= 3);
        const uint32 component[] = {static_cast<uint32>(body.description.objectCount - 1)};
        CHECK(CommitRoots(fixture, target, body, false, component, 1) ==
              ErrorCode::InvalidArgument);
        REQUIRE(world.Value()->Shutdown());
    }

    // 건너뛴 노드: Level과 SaveComponent(root)를 fixtures 없는 Registry로 건너뛰며 읽는다.
    WorldBodyEncodeResult skipped(fixture.allocator);
    REQUIRE((EncodeFixed<Level, SaveComponent>(fixture, skipped)));
    {
        BodyTypes narrow(false);
        REQUIRE(narrow.registered);
        ObjectRegistry plain(narrow.allocator, narrow.types, TargetContext);
        const uint32 unknown[] = {1};
        const uint32 known[] = {0};
        CHECK(CommitRoots(narrow, plain, skipped, true, unknown, 1) == ErrorCode::InvalidArgument);
        usize committed = 0;
        CHECK(CommitRoots(narrow, plain, skipped, true, known, 1, &committed) == ErrorCode::None);
        CHECK(committed == 1);
        CHECK(plain.Shutdown(plain.OwnerAccess()));
    }

    CHECK(target.Shutdown(target.OwnerAccess()));
}

} // namespace world_body_commit_tests_file
