#include "../Private/NetSchemaDigest.h"
#include "NetGameTestSupport.h"
#include "NetHostTextTestSupport.h"
#include "NetWorldReplicationTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <NetReplication/NetSchemaTable.h>
#include <ReflectionTestFixtures/NetInputFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <World/Component.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/ReplicaDefaultsFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// 두 쪽이 같은 타입을 같은 형식과 기본값으로 복제하는지 가리는 해시의 시험이다
// (Docs/Design/GameNetworking 6.69·6.70절).
namespace rocks::net::test::net_schema_digest_tests_file {

using namespace net_game;
using world_fixture::ReplicaDefaults;
using world_fixture::ReplicaDefaultsActor;
using world_fixture::ReplicaDefaultsPart;
using world_fixture::TunableActor;

namespace {

// 해시를 구한 뒤에 등록하는 클래스다.
class LateJoinActor final : public Actor {
    ROCKS_NATIVE_TYPE(LateJoinActor, Actor, 0x51d07be2a94c4f16ull, 0x8a3e60f7c5b2194dull)

public:
    explicit LateJoinActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

class LateSpareActor final : public Actor {
    ROCKS_NATIVE_TYPE(LateSpareActor, Actor, 0x2e94b1c6d07f4a58ull, 0xb16f3d82e5094c7aull)

public:
    explicit LateSpareActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// LateJoinActor와 ID의 앞 8 byte가 같다.
class LateTwinActor final : public Actor {
    ROCKS_NATIVE_TYPE(LateTwinActor, Actor, 0x51d07be2a94c4f16ull, 0x8a3e60f7c5b2194eull)

public:
    explicit LateTwinActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 시험이 끝나면 fixture의 값을 되돌린다.
struct DefaultsScope {
    explicit DefaultsScope(const ReplicaDefaults& defaults) noexcept {
        world_fixture::SetReplicaDefaults(defaults);
    }

    ~DefaultsScope() {
        world_fixture::SetReplicaDefaults({});
        TunableActor::SetTunedLevel(0);
    }

    DefaultsScope(const DefaultsScope&) = delete;
    DefaultsScope& operator=(const DefaultsScope&) = delete;
};

// 기본값만 다르게 빌드한 프로세스 하나다. 타입을 새로 등록하므로 기억된 기본값이 없다.
struct Build {
    explicit Build(const ReplicaDefaults& defaults = {}, int32 tuned = 0) noexcept
        : scope(defaults), server({}, false) {
        TunableActor::SetTunedLevel(tuned);
        REQUIRE(digest.TryBuild(server.world->Objects()));
    }

    // 타입 하나의 해시다. 없으면 0이다.
    ContentHash Of(TypeId type) const noexcept {
        for (const NetTypeHash& known : digest.Types()) {
            if (known.type == type) {
                return known.hash;
            }
        }

        return {};
    }

    DefaultsScope scope;
    ServerWorld server;
    NetSchemaDigest digest;
};

// First를 먼저, Second를 다음에 등록한 프로세스의 해시다.
template <class First, class Second>
NetSessionHash HashInOrder() noexcept {
    ServerWorld server({}, false);
    server.typeSet.Hold(RegisterNativeClass<First>(server.types));
    auto second = RegisterNativeClass<Second>(server.types);
    CHECK(second);
    NetSchemaDigest digest;
    CHECK(digest.TryBuild(server.world->Objects()));
    CHECK(second && server.types.Unregister(second.Value()));
    return digest.Hash();
}

NetSessionHash HashOf(const ReplicaDefaults& defaults, int32 tuned = 0) noexcept {
    return Build(defaults, tuned).digest.Hash();
}

// before에서 now로 바뀐 것을 적은 글이다.
struct Changes {
    Changes(const NetSchemaDigest& before, const NetSchemaDigest& now, TypeRegistry& names) noexcept
        : text(NetAllocator()) {
        CHECK(before.DescribeChanges(now, names, text));
    }

    StringBuilder<1024> text;
};

} // namespace

TEST(NetSchemaDigest_RepeatsAndCoversTheTable) {
    // 메모리를 가로채는 World 둘이 엇갈려 살지 않게 앞의 것은 해시만 남긴다.
    const NetSessionHash other = HashOf({});
    Build first;
    CHECK(!(other == NetSessionHash{}) && first.digest.Hash() == other);
    NetSchemaDigest again;
    REQUIRE(again.TryBuild(first.server.world->Objects()));
    CHECK(Changes(first.digest, again, first.server.types).text.View().IsEmpty());
    // 다시 구해도, World가 쓰는 표로 구해도 같다.
    const NetSessionHash hash = first.digest.Hash();
    REQUIRE(first.digest.TryBuild(first.server.world->Objects()));
    CHECK(first.digest.Hash() == hash);
    REQUIRE(first.server.Open());
    const NetSchemaTable& table = first.server.replication->Types().Table();
    NetSchemaDigest open;
    REQUIRE(open.TryBuild(first.server.world->Objects(), table));
    CHECK(open.Hash() == hash);
    REQUIRE(open.Types().Size() == table.Count());
    for (uint32 number = 0; number < table.Count(); ++number) {
        CHECK(open.Types()[number].type == table.At(number)->Type().Id());
        CHECK(!(open.Types()[number].hash == ContentHash{}));
    }

    // 두 쪽이 모듈을 올린 차례는 다를 수 있다.
    const NetSessionHash ordered = HashInOrder<LateJoinActor, LateSpareActor>();
    CHECK((ordered == HashInOrder<LateSpareActor, LateJoinActor>()));
    CHECK(!(ordered == hash));
}

// 배포 빌드에는 없을 수 있는 타입과 값이다.
TEST(NetSchemaDigest_IgnoresWhatOnlyTheEditorHas) {
    ServerWorld server;
    CHECK(!server.replication->Types().Contains(
        ObjectTypeIdOf<world_fixture::EditorMarkerComponent>()));
    CHECK(
        !server.replication->Types().Contains(ObjectTypeIdOf<world_fixture::EditorMarkerActor>()));
    CHECK(server.replication->Types().Contains(ObjectTypeIdOf<ReplicaDefaultsActor>()));
    CHECK(HashOf({.note = 5}) == HashOf({}));
}

// 레벨에 놓이고 손대지 않은 객체는 보내지 않는다. 기본값만 다른 빌드도 달라야 한다.
TEST(NetSchemaDigest_CoversEveryDefault) {
    const Build base;
    const TypeId actor = ObjectTypeIdOf<ReplicaDefaultsActor>();
    const TypeId tunable = ObjectTypeIdOf<TunableActor>();
    REQUIRE((!(base.Of(actor) == ContentHash{}) && !(base.Of(tunable) == ContentHash{})));

    // Transient라 저장 기준에 없는 값, 소유 클래스가 component에 준 그런 값과 자리다.
    const ReplicaDefaults changed[] = {{.level = 3}, {.boost = 3}, {.partHeight = 50.0}};
    for (const ReplicaDefaults& defaults : changed) {
        const Build other(defaults);
        CHECK(!(other.digest.Hash() == base.digest.Hash()));
        CHECK(!(other.Of(actor) == base.Of(actor)) && other.Of(tunable) == base.Of(tunable));
        // component의 클래스는 그대로다. 바뀐 것은 소유 클래스가 준 값이다.
        CHECK(other.Of(ObjectTypeIdOf<ReplicaDefaultsPart>()) ==
              base.Of(ObjectTypeIdOf<ReplicaDefaultsPart>()));
    }

    // component의 생성자가 주는 값이다. 소유 클래스가 덮으므로 바뀐 것은 component뿐이다.
    const Build part({.partBoost = 3});
    CHECK(!(part.digest.Hash() == base.digest.Hash()) && part.Of(actor) == base.Of(actor));
    CHECK(!(part.Of(ObjectTypeIdOf<ReplicaDefaultsPart>()) ==
            base.Of(ObjectTypeIdOf<ReplicaDefaultsPart>())));

    // 복제하지 않는 component의 복제하지 않는 값이다. 레벨은 이것과 다른 값만 저장한다.
    Build tuned({}, 4);
    CHECK(!(tuned.digest.Hash() == base.digest.Hash()));
    CHECK((!(tuned.Of(tunable) == base.Of(tunable)) && tuned.Of(actor) == base.Of(actor)));
    CHECK(Changes(base.digest, tuned.digest, tuned.server.types).text.View() ==
          StringView("changed TunableActor"));
}

TEST(NetSchemaDigest_NamesTheTypesThatChanged) {
    Build build;
    const NetSchemaDigest& before = build.digest;
    NetSchemaDigest one;
    build.server.typeSet.Hold(RegisterNativeClass<LateJoinActor>(build.server.types));
    REQUIRE(one.TryBuild(build.server.world->Objects()));
    CHECK(!(one.Hash() == before.Hash()));
    CHECK(one.Types().Size() == before.Types().Size() + 1);
    CHECK(Changes(before, one, build.server.types).text.View() ==
          StringView("added LateJoinActor"));
    CHECK(Changes(one, before, build.server.types).text.View() ==
          StringView("removed LateJoinActor"));
    // 등록이 풀린 타입은 이름이 없어 ID로 적는다. 이름은 다른 등록부에서 찾는다.
    TypeRegistry empty(build.server.allocator);
    const Changes unnamed(before, one, empty);
    CHECK(Has(unnamed.text.View(), "added ") && !Has(unnamed.text.View(), "LateJoinActor"));

    // 많으면 여덟만 적는다.
    const NetSchemaDigest nothing;
    const Changes all(nothing, before, build.server.types);
    StringBuilder<32> rest(NetAllocator());
    REQUIRE(before.Types().Size() > 8);
    rest.AppendFormat(" and {} more", before.Types().Size() - 8);
    CHECK(all.text.View().EndsWith(rest.View()));
}

// 입력 struct도 두 쪽이 같아야 한다. 복제하는 클래스의 번호에는 끼지 않는다.
TEST(NetSchemaDigest_CoversTheInputs) {
    using reflection_fixture::InputMove;
    Build build;
    TypeRegistry& types = build.server.types;
    build.server.typeSet.Hold(GeneratedType<reflection_fixture::ReplicatedStance>::Register(types));
    build.server.typeSet.Hold(GeneratedType<InputMove>::Register(types));
    NetReplicatedTypes found;
    REQUIRE(found.TryBuild(types));
    REQUIRE(found.Table().Inputs().Size() == 1);
    CHECK(found.Table().FindInput(TypeIdOf<InputMove>()));
    CHECK(!found.Contains(TypeIdOf<InputMove>()));

    NetSchemaDigest digest;
    REQUIRE(digest.TryBuild(build.server.world->Objects()));
    CHECK(!(digest.Hash() == build.digest.Hash()));
    CHECK(digest.Types().Size() == found.Table().Count() + 1);
    for (usize index = 1; index < digest.Types().Size(); ++index) {
        CHECK(GuidLess(digest.Types()[index - 1].type, digest.Types()[index].type));
    }

    CHECK(Changes(build.digest, digest, types).text.View() == StringView("added InputMove"));
}

// 담을 수 없는 입력이 하나라도 있으면 World를 열지 않는다.
TEST(NetSchemaDigest_RefusesAnInputThatIsTooLarge) {
    Build build;
    build.server.typeSet.Hold(
        GeneratedType<reflection_fixture::InputTooLarge>::Register(build.server.types));
    NetReplicatedTypes found;
    CHECK(found.TryBuild(build.server.types).Error() == ErrorCode::CapacityExceeded);
}

// 거절당한 상대에게 보내는 목록에는 ID의 앞 8 byte만 든다. 겹치면 엉뚱한 타입을 가리킬 수 있다.
TEST(NetSchemaDigest_WarnsAboutTypesTheListsCannotTellApart) {
    Build build;
    TypeRegistry& types = build.server.types;
    NetSchemaDigest digest;
    build.server.typeSet.Hold(RegisterNativeClass<LateJoinActor>(types));
    {
        GameLogCounter logs(build.server.allocator);
        REQUIRE(digest.TryBuild(build.server.world->Objects()));
        CHECK(logs.warnings == 0);
    }

    auto twin = RegisterNativeClass<LateTwinActor>(types);
    REQUIRE(twin);
    {
        GameLogCounter logs(build.server.allocator);
        const NetSessionHash before = digest.Hash();
        CHECK(digest.TryBuild(build.server.world->Objects()));
        CHECK(!(digest.Hash() == before));
        CHECK(logs.warnings == (ROCKS_BUILD_RELEASE == 0 ? 1U : 0U));
        CHECK(Has(StringView(logs.last), "LateJoinActor and LateTwinActor") ==
              (ROCKS_BUILD_RELEASE == 0));
    }

    CHECK(types.Unregister(twin.Value()));
}

// 실행할 때마다 다른 값은 견줄 수 없다. 조용히 넘기면 아무도 접속하지 못하는 까닭을 모른다.
TEST(NetSchemaDigest_RefusesDefaultsThatNeverRepeat) {
    ServerWorld server({}, false);
    GameLogCounter logs(server.allocator);
    NetSchemaDigest digest;
    {
        const DefaultsScope scope({.levelStep = 1});
        CHECK(digest.TryBuild(server.world->Objects()).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(logs.errors == 1 && Has(StringView(logs.last), "ReplicaDefaultsActor"));
    CHECK(digest.Hash() == NetSessionHash{} && digest.Types().IsEmpty());
    // 값을 고치면 구할 수 있다.
    REQUIRE(digest.TryBuild(server.world->Objects()));
    CHECK(logs.errors == 1 && !digest.Types().IsEmpty());
}

// 기본값을 언제나 거절하는 클래스는 만들 수도 저장할 수도 없다. 그것 때문에 서버가 서지 못하면 안
// 된다. 한쪽만 거절하면 다른 빌드다.
TEST(NetSchemaDigest_KeepsClassesWhoseDefaultsAreRefused) {
    const Build base;
    CHECK(!(base.Of(ObjectTypeIdOf<world_fixture::SubobjectUnswappedActor>()) == ContentHash{}));
    const TypeId actor = ObjectTypeIdOf<ReplicaDefaultsActor>();
    const Build refused({.refusal = ErrorCode::InvalidArgument});
    CHECK(!(refused.Of(actor) == base.Of(actor)));
    CHECK(refused.digest.Hash() == HashOf({.refusal = ErrorCode::InvalidArgument}));
    const Build other({.refusal = ErrorCode::NotReady});
    CHECK(!(other.Of(actor) == refused.Of(actor)));
    // World 없이는 적용할 수 없는 hook이 거절하기 전에 준 값이다. 저장 기준이 없고 Transient라
    // 저장되지도 않는다.
    const Build given({.boost = 3, .refusal = ErrorCode::NotReady});
    CHECK(!(given.Of(actor) == other.Of(actor)));
}

TEST(NetSchemaDigest_FailsWithoutMemory) {
    // 기억된 기본값도 없앤 채 견주려고 시도마다 새로 등록하지는 않는다. 할당의 수는 줄지만 모든
    // 길을 한 번씩은 지난다.
    ServerWorld server({}, false);
    const NetSessionHash expected = HashOf({});
    NetSchemaDigest digest;
    uint64 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        server.failing.FailOnAttempt(attempt);
        auto built = digest.TryBuild(server.world->Objects());
        const bool reached = server.failing.Attempts() >= attempt;
        server.failing.DisableFailure();
        if (!reached) {
            REQUIRE(built);
            CHECK(digest.Hash() == expected);
            break;
        }

        // 메모리가 없을 때의 해시가 다르면 같은 빌드가 까닭 없이 거절된다.
        CHECK(built ? digest.Hash() == expected
                    : built.Error() == ErrorCode::OutOfMemory && digest.Types().IsEmpty() &&
                          digest.Hash() == NetSessionHash{});
        failures += !built;
        attempt += attempt / 64;
    }

    CHECK(failures > 0);
}

// 서버는 제 타입의 해시를 알리고, 다르게 빌드한 접속자를 들이지 않는다.
TEST(NetSchemaDigest_ServerRefusesAnotherBuild) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    const NetSessionHash hash = SchemaHashOf(*table.engine);
    CHECK(table.Host().ServerSession()->SchemaHash() == hash);
    NetSessionClientDesc desc;
    desc.request.schemaHash = hash;
    desc.request.schemaHash.bytes[0] ^= 1;
    PeerClient& other = table.Join(0, Move(desc));
    REQUIRE(table.RunUntil([&]() noexcept { return other.closed == 1; }));
    CHECK(other.reason == NetCloseReason::SchemaMismatch && other.accepted == 0);
    CHECK(table.state.logins == 0);
    PeerClient& same = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return same.started == 1; }));
    same.session.Disconnect();
    REQUIRE(table.RunUntil([&]() noexcept { return table.Host().PlayerCount() == 0; }));

    // World를 바꾸는 사이 모듈이 타입을 더했다. 새 World의 표가 다르므로 해시도 다르다.
    REQUIRE(RegisterNativeClass<LateJoinActor>(table.engine->Types()));
    CHECK(table.Host().ServerSession()->SchemaHash() == hash);
    REQUIRE(table.Open("Harbor"));
    const NetSessionHash grown = table.Host().ServerSession()->SchemaHash();
    CHECK(!(grown == hash) && grown == SchemaHashOf(*table.engine));
    NetSessionClientDesc old;
    old.request.schemaHash = hash;
    PeerClient& late = table.Join(2, Move(old));
    REQUIRE(table.RunUntil([&]() noexcept { return late.closed == 1; }));
    CHECK(late.reason == NetCloseReason::SchemaMismatch);
}

// 듣고 있는 서버가 다음 World를 열지 못했다. World가 없는 동안은 아무도 들이지 않고, 다시 열면 그
// World의 해시로 받는다.
TEST(NetSchemaDigest_ServerSurvivesAWorldItCannotDescribe) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    const NetSessionHash hash = SchemaHashOf(*table.engine);
    {
        const DefaultsScope scope({.levelStep = 1});
        CHECK(table.Open("Harbor").Error() == ErrorCode::InvalidArgument);
    }

    REQUIRE(table.Host().ServerSession() != nullptr);
    CHECK(table.Host().ServerSession()->SchemaHash() == hash);
    PeerClient& early = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return early.closed == 1; }));
    CHECK(early.reason == NetCloseReason::Rejected && early.accepted == 0);
    CHECK(table.state.logins == 0);
    REQUIRE(table.Open("Harbor"));
    PeerClient& late = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return late.started == 1; }));
}

// 엔진이 접속하는 쪽이다. 서버와 다르면 까닭을 알고 메뉴에 남는다.
TEST(NetSchemaDigest_ClientIsRefusedByAnotherBuild) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    table.Serve("Arena");
    NetSessionHash other = table.server.session.SchemaHash();
    other.bytes[0] ^= 1;
    table.server.session.SetSchemaHash(other);
    World* menu = table.Current();
    REQUIRE(table.Host().TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Offline));
    const NetHostEnd& end = table.Host().LastEnd();
    CHECK((end.reason == NetCloseReason::SchemaMismatch && end.byServer && end.beforeJoin));
    CHECK(table.Current() == menu && table.server.ready == 0);
    // 같은 빌드로 바뀌면 들어간다.
    table.ShareSchema(table.server.session);
    REQUIRE(table.Host().TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
}

// 접속을 청한 뒤 타입이 늘었다. 서버가 받아들인 것은 앞의 표이므로 그대로 읽으면 번호가 어긋난다.
TEST(NetSchemaDigest_ClientNoticesTypesAddedWhileJoining) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    table.Serve("Arena");
    TypeRegistry& types = table.engine->Types();
    NetHost& host = table.Host();
    // 접속하는 동안 표를 쥐지 않으므로 내릴 수 있다. 다시 내렸으면 바뀌지 않은 것이다.
    REQUIRE(host.TryConnect(table.connect));
    auto token = RegisterNativeClass<LateJoinActor>(types);
    REQUIRE(token);
    CHECK(types.Unregister(token.Value()));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
    host.Disconnect();
    REQUIRE(table.RunUntilState(NetHostState::Offline));

    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(RegisterNativeClass<LateJoinActor>(types));
    {
        GameLogCounter logs(table.allocator);
        REQUIRE(table.RunUntil([&]() noexcept { return logs.errors > 0; }));
        CHECK(Has(StringView(logs.last), "added LateJoinActor"));
        REQUIRE(table.RunUntilState(NetHostState::Offline));
    }

    CHECK((host.LastEnd().reason == NetCloseReason::SchemaMismatch && !host.LastEnd().byServer));
    CHECK(!host.LastEnd().beforeJoin && !host.LastEnd().text.IsEmpty());
    CHECK(table.server.leftReason == NetCloseReason::SchemaMismatch);
    CHECK(table.Current()->Name() == StringView("Menu"));
    CHECK((table.Mode() == NetMode::Standalone && table.Current()->State() == WorldState::Playing));
    // 서버도 같은 모듈을 올렸으면 다음 접속은 된다.
    table.ShareSchema(table.server.session);
    REQUIRE(host.TryConnect(table.connect));
    REQUIRE(table.RunUntilState(NetHostState::Playing));
}

// 접속을 청할 때 구하지 못하면 접속이 시작되지 않는다. 서버는 듣지 않는다.
TEST(NetSchemaDigest_UnusableDefaultsStopBothRoles) {
    {
        Table table(NetMode::Standalone);
        REQUIRE(table.Start());
        table.Serve("Arena");
        const DefaultsScope scope({.levelStep = 1});
        CHECK(table.Host().TryConnect(table.connect).Error() == ErrorCode::InvalidArgument);
        CHECK(table.Host().State() == NetHostState::Offline &&
              table.Host().LastEnd().error == ErrorCode::None);
        world_fixture::SetReplicaDefaults({});
        REQUIRE(table.Host().TryConnect(table.connect));
    }

    Table table(NetMode::DedicatedServer);
    const DefaultsScope scope({.levelStep = 1});
    CHECK(table.Start().Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::net::test::net_schema_digest_tests_file
