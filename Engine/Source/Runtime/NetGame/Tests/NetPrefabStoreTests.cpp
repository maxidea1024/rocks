#include "../../AssetRuntime/Tests/ManagerTestSupport.h"
#include "../../AssetRuntime/Tests/SavedEntriesPreparer.h"
#include "../Private/NetPrefabStore.h"
#include "NetHostTextTestSupport.h"
#include "NetWorldReceiverTestSupport.h"

#include <Base/InitializerList.h>
#include <NetGame/NetGame.module.generated.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetTransport/NetFrameReader.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldBody/WorldBody.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 클라이언트가 서버의 prefab을 읽어 오는 부분의 시험이다(Docs/Design/GameNetworking 6.59절). 쿠킹한
// 패키지를 AssetManager로 읽는다.
namespace rocks::net::test::net_prefab_store_tests_file {

using namespace rocks::asset_test;
using world_fixture::ReplicatedActor;

namespace {

constexpr double Step = 1.0 / 60.0;
constexpr uint64 ContextHigh = 0x4e505354ull;
constexpr uint32 WarnAfterMs = 5000;
constexpr uint64 Millisecond = 1'000'000;
// 패키지의 id다. Rock은 PrefabAsset이 아니고, Broken은 읽으면 실패한다.
constexpr uint64 Rocket = 1;
constexpr uint64 Rock = 2;
constexpr uint64 Broken = 3;
constexpr uint64 Unknown = 99;

Guid PrefabOf(uint64 id) noexcept {
    return FixedId(id).value;
}

// 쿠킹한 에셋 셋과 AssetManager, 그것을 쓰는 World 하나다.
struct StoreRig {
    // refreshable이면 편집기처럼 에셋을 다시 저장할 수 있다(Save).
    explicit StoreRig(bool refreshable = false) noexcept
        : rig(env), next(env), preparer(env.allocator), rocket(env.allocator),
          broken(env.allocator), saved(env.allocator) {
        REQUIRE(env.Ready());
        REQUIRE(RegisterPrefabTypes(env.modules));
        REQUIRE(generated::NetGame::RegisterModuleTypes(env.modules));
        REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
        REQUIRE(TryRegisterNetReplicationStats());
        source = MakeWorld("StoreSource", {});
        Cook(rocket, Rocket);
        Cook(broken, Broken);
        rig.scene.Add(Rocket).cookedPackage = rocket.View();
        rig.scene.Add(Rock);
        rig.scene.Add(Broken).cookedPackage = broken.View();
        REQUIRE(rig.Cook());
        // 목록에는 있지만 파일을 읽지 못한다.
        auto* unreadable = rig.io.FindFile(rig.scene.PathOf(Broken));
        REQUIRE(unreadable != nullptr);
        unreadable->completeError = ErrorCode::IoError;
        if (refreshable) {
            for (const CookedManifestEntry& entry : rig.scene.manifest.entries) {
                REQUIRE(preparer.Save(entry));
            }

            rig.config.preparer = &preparer;
        }

        REQUIRE(rig.Start());
    }

    // Rocket을 루트가 둘인 것으로 다시 저장한다. 한 번만 부른다.
    void Save() noexcept {
        Cook(saved, Rocket, 2);
        next.Add(Rocket).cookedPackage = saved.View();
        REQUIRE(next.Cook());
        const StringView path = next.PathOf(Rocket);
        if (auto* file = rig.io.FindFile(path); file != nullptr) {
            file->bytes = next.FileAt(0).View();
        } else {
            REQUIRE(rig.io.Add(path, next.FileAt(0).View()));
        }

        REQUIRE(preparer.Save(next.manifest.entries[0]));
        const AssetId asset = FixedId(Rocket);
        REQUIRE(rig.manager->RefreshAssets(Span<const AssetId>(&asset, 1)));
        Settle();
    }

    // 준비 중인 것까지 끝낸다.
    void Settle() noexcept {
        for (uint32 round = 0; round < 4; ++round) {
            REQUIRE(rig.Settle());
        }
    }

    ~StoreRig() {
        for (UniquePtr<World>* world : {&client, &server, &source}) {
            if (*world) {
                CHECK((*world)->Shutdown());
            }

            world->Reset();
        }
    }

    UniquePtr<World> MakeWorld(const char* name, Span<const WorldSubsystemType> types) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.kind = WorldKind::Game;
        desc.context = {ContextHigh, ++worlds};
        desc.objects.names = &env.names;
        desc.timeStep = {Step, 0.25, 8};
        desc.subsystems = types;
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        CHECK(made);
        CHECK(made.Value()->Initialize());
        return Move(made.Value());
    }

    // prefab을 쓸 수 있는 World다. manager가 거짓이면 AssetManager에 붙이지 않는다.
    UniquePtr<World> MakePrefabWorld(const char* name, bool manager = true) noexcept {
        subsystems[0] = PrefabSubsystem::Type();
        auto world = MakeWorld(name, Span<const WorldSubsystemType>(subsystems, 1));
        if (manager && world) {
            CHECK(world->GetSubsystem<PrefabSubsystem>()->BindManager(*rig.manager));
        }

        return world;
    }

    void Cook(Array<uint8>& out, uint64 id, uint32 count = 1) noexcept {
        auto level = source->CreateLevel("Prefab");
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        ObjectHandle roots[2];
        for (uint32 index = 0; index < count; ++index) {
            auto actor = source->SpawnActor<ReplicatedActor>(params);
            REQUIRE(actor);
            roots[index] = actor.Value();
            REQUIRE(
                source->With<ReplicatedActor>(roots[index], [](ReplicatedActor& value) noexcept {
                    value.score = 9;
                    return value.SetReplicated(true);
                }));
        }

        PrefabBodyEncodeResult encoded(env.allocator);
        REQUIRE(EncodePrefabBody(env.allocator, source->Objects(), env.types, source->Access(),
                                 Span<const ObjectHandle>(roots, count), PrefabNodeGuids{},
                                 encoded));
        WorldBodyDescription description(env.allocator);
        REQUIRE(DescribeWorldBody(env.allocator, source->Objects(), env.types, source->Access(),
                                  encoded.bytes.View(), ClassDefaultsConfiguration::Cooked,
                                  MakePrefabGraphLimits(), description));
        RegistryOptions options;
        options.names = &env.names;
        options.policy.packageNativeType = NativeTypeKey<rocks::Package>();
        options.policy.rejectWorldOnly = true;
        auto registry = UniquePtr<ObjectRegistry>::TryMake(env.allocator, env.allocator, env.types,
                                                           ContextId{ContextHigh + 1, id}, options);
        REQUIRE(registry);
        ObjectRegistry& objects = *registry.Value();
        auto made = NewPackage(objects, objects.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        REQUIRE(made);
        PrefabAsset* prefab = Pointer<PrefabAsset>(
            objects, Make<PrefabAsset>(objects, GeneratedType<PrefabAsset>::Id(),
                                       made.Value().Handle(), ""));
        REQUIRE(prefab != nullptr);
        TestBulkSource bulk;
        prefab->body = bulk.Add(1, encoded.bytes.View(), PackageBulkPlacement::Package);
        prefab->objectCount = description.objectCount;
        prefab->contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        prefab->cookedRevision.bytes[0] = 1;
        PrefabCookedGraph graph(env.allocator);
        graph.byteCount = static_cast<uint32>(encoded.bytes.Size());
        graph.nodeCount = description.objectCount;
        REQUIRE((prefab->nodeInfo.TryAppend(encoded.nodeInfo.View()) &&
                 prefab->bodyTypes.TryAppend(description.types.View()) &&
                 prefab->bodySubobjects.TryAppend(description.subobjects.View()) &&
                 graph.types.TryAppend(description.types.View()) &&
                 graph.subobjects.TryAppend(description.subobjects.View()) &&
                 prefab->cookedGraphs.TryPushBack(Move(graph))));
        PackageWriteOptions write = CookedOptions();
        write.bulkSource = &bulk;
        const Array<uint8> bytes = Write(env.allocator, objects, made.Value().Handle(), write);
        REQUIRE((!bytes.IsEmpty() && out.TryAppend(bytes.View())));
    }

    AssetEnv env;
    ManagerRig rig;
    LoaderScene next;
    SavedEntriesPreparer preparer;
    Array<uint8> rocket;
    Array<uint8> broken;
    Array<uint8> saved;
    uint64 worlds = 0;
    WorldSubsystemType subsystems[1];
    UniquePtr<World> source;
    UniquePtr<World> server;
    UniquePtr<World> client;
};

// 받는 쪽을 연 클라이언트 World다.
struct StoreClient {
    explicit StoreClient(StoreRig& rig, bool manager = true) noexcept : rig(rig) {
        rig.client = rig.MakePrefabWorld("StoreClient", manager);
        rig.client->SetHasAuthority(false);
        REQUIRE(rig.client->BeginPlay());
        auto made = UniquePtr<NetWorldReceiver>::TryMake(NetAllocator(), *rig.client);
        REQUIRE(made);
        receiver = Move(made.Value());
        REQUIRE(receiver->TryOpen({}));
    }

    const NetClientReplication& Replication() const noexcept {
        return receiver->Replication();
    }

    StoreRig& rig;
    UniquePtr<NetWorldReceiver> receiver;
};

ErrorCode Ask(NetPrefabStore& store, uint64 id) noexcept {
    auto found = store.Find(PrefabOf(id));
    return found ? ErrorCode::None : found.Error();
}

} // namespace

// 처음 물으면 읽기 시작하고, 다 읽으면 언제나 같은 원형을 준다.
TEST(NetPrefabStore_LoadsOnce) {
    GameLogCounter logs(NetAllocator());
    StoreRig rig;
    StoreClient client(rig);
    NetPrefabStore store(*rig.client);
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(Ask(store, Rocket) == ErrorCode::NotReady);
    }

    REQUIRE(rig.rig.Settle());
    auto first = store.Find(PrefabOf(Rocket));
    REQUIRE(first);
    CHECK((first.Value()->Roots().Size() == 1 && first.Value()->NetLayout() != 0));
    CHECK(store.Prefabs() == rig.client->GetSubsystem<PrefabSubsystem>()->Prefabs());
    auto second = store.Find(PrefabOf(Rocket));
    REQUIRE(second);
    CHECK((second.Value().Get() == first.Value().Get() && store.Count() == 1));
    CHECK((store.TakeFailures() == 0 && logs.errors == 0 && logs.warnings == 0));
    // 쥐고 있으므로 쓰는 것이 없어도 내려가지 않는다.
    REQUIRE(rig.rig.Settle());
    CHECK(rig.rig.IsLoaded(Rocket));
}

// prefab이 아니거나 모르거나 깨진 에셋은 한 번 알리고 다시 읽지 않는다.
TEST(NetPrefabStore_FailsOnce) {
    for (const uint64 id : {Rock, Unknown, Broken}) {
        GameLogCounter logs(NetAllocator());
        StoreRig rig;
        StoreClient client(rig);
        NetPrefabStore store(*rig.client);
        const ErrorCode asked = Ask(store, id);
        CHECK(asked == (id == Broken ? ErrorCode::NotReady : ErrorCode::NotFound));
        REQUIRE(rig.rig.Settle());
        for (uint32 round = 0; round < 3; ++round) {
            CHECK(Ask(store, id) == ErrorCode::NotFound);
            REQUIRE(rig.rig.Settle());
        }

        CHECK(!rig.rig.IsLoaded(id));
        CHECK((logs.errors == 1 && store.Count() == 1));
        CHECK((store.TakeFailures() == 1 && store.TakeFailures() == 0));
        StringBuilder<> text(NetAllocator());
        CHECK(store.Describe(client.Replication(), text));
        CHECK(Has(text.View(), "1 unusable"));
    }
}

// 메모리 같은 잠깐의 실패는 에셋의 탓이 아니다. 다시 물으면 다시 읽는다.
TEST(NetPrefabStore_ReadsAgainAfterPassingFailures) {
    for (const ErrorCode passing : {ErrorCode::OutOfMemory, ErrorCode::Busy}) {
        GameLogCounter logs(NetAllocator());
        StoreRig rig;
        StoreClient client(rig);
        NetPrefabStore store(*rig.client);
        auto* file = rig.rig.io.FindFile(rig.rig.scene.PathOf(Rocket));
        REQUIRE(file != nullptr);
        file->completeError = passing;
        CHECK(Ask(store, Rocket) == ErrorCode::NotReady);
        REQUIRE(rig.rig.Settle());
        file->completeError = ErrorCode::None;
        // 기다리는 객체가 없으면 잊는다. 읽지도 않으면서 읽는 중이라고 하지 않는다.
        store.Update(client.Replication(), Millisecond, WarnAfterMs);
        CHECK(store.Count() == 0);
        store.Update(client.Replication(), 2 * WarnAfterMs * Millisecond, WarnAfterMs);
        CHECK(Ask(store, Rocket) == ErrorCode::NotReady);
        REQUIRE(rig.rig.Settle());
        CHECK(Ask(store, Rocket) == ErrorCode::None);
        CHECK((store.TakeFailures() == 0 && logs.errors == 0 && logs.warnings == 0));
    }
}

// 편집기에서 다시 저장한 prefab은 읽은 것도 실패한 것도 새로 읽는다.
TEST(NetPrefabStore_FollowsRefreshedAssets) {
    StoreRig rig(true);
    StoreClient client(rig);
    NetPrefabStore store(*rig.client);
    GameLogCounter logs(NetAllocator());
    CHECK((Ask(store, Rocket) == ErrorCode::NotReady && Ask(store, Broken) == ErrorCode::NotReady));
    StringBuilder<> text(NetAllocator());
    CHECK(store.Describe(client.Replication(), text));
    CHECK((Has(text.View(), "2 loading") && !Has(text.View(), "does not have")));
    rig.Settle();
    const auto old = store.Find(PrefabOf(Rocket));
    REQUIRE((old && old.Value()->Roots().Size() == 1));
    CHECK((Ask(store, Broken) == ErrorCode::NotFound && logs.errors == 1));
    // 바뀐 것이 없으면 그대로다.
    store.Update(client.Replication(), Millisecond, WarnAfterMs);
    CHECK((store.Count() == 2 && Ask(store, Rocket) == ErrorCode::None));

    auto* file = rig.rig.io.FindFile(rig.rig.scene.PathOf(Broken));
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::None;
    rig.Save();
    store.Update(client.Replication(), 2 * Millisecond, WarnAfterMs);
    CHECK(store.Count() == 0);
    CHECK((Ask(store, Rocket) == ErrorCode::NotReady && Ask(store, Broken) == ErrorCode::NotReady));
    rig.Settle();
    const auto fresh = store.Find(PrefabOf(Rocket));
    REQUIRE(fresh);
    CHECK(fresh.Value()->Roots().Size() == 2);
    CHECK(fresh.Value()->NetLayout() != old.Value()->NetLayout());
    CHECK((Ask(store, Broken) == ErrorCode::None && logs.errors == 1));
}

// AssetManager가 없는 World에서는 쓸 수 없다고 한 번 알린다.
TEST(NetPrefabStore_NeedsAnAssetManager) {
    GameLogCounter logs(NetAllocator());
    StoreRig rig;
    StoreClient client(rig, false);
    NetPrefabStore store(*rig.client);
    CHECK((Ask(store, Rocket) == ErrorCode::NotFound && Ask(store, Rocket) == ErrorCode::NotFound));
    CHECK(logs.errors == 1);
}

// 오래 걸리면 에셋마다 한 번 경고하고 계속 기다린다.
TEST(NetPrefabStore_WarnsWhenSlow) {
    GameLogCounter logs(NetAllocator());
    StoreRig rig;
    StoreClient client(rig);
    NetPrefabStore store(*rig.client);
    uint64 now = 100 * Millisecond;
    store.Update(client.Replication(), now, WarnAfterMs);
    CHECK(Ask(store, Rocket) == ErrorCode::NotReady);
    now += (WarnAfterMs - 1) * Millisecond;
    store.Update(client.Replication(), now, WarnAfterMs);
    CHECK(logs.warnings == 0);
    for (uint32 round = 0; round < 3; ++round) {
        now += Millisecond;
        store.Update(client.Replication(), now, WarnAfterMs);
        CHECK(logs.warnings == 1);
    }

    CHECK(Ask(store, Rocket) == ErrorCode::NotReady);
    StringBuilder<> text(NetAllocator());
    CHECK(store.Describe(client.Replication(), text));
    CHECK((Has(text.View(), "1 loading") && Has(text.View(), "loading for 5002 ms")));
    REQUIRE(rig.rig.Settle());
    CHECK((Ask(store, Rocket) == ErrorCode::None && logs.errors == 0));
}

// 읽는 도중에 사라져도 늦은 답이 해를 끼치지 않는다.
TEST(NetPrefabStore_ClosesWhileLoading) {
    GameLogCounter logs(NetAllocator());
    StoreRig rig;
    StoreClient client(rig);
    {
        NetPrefabStore store(*rig.client);
        CHECK(Ask(store, Rocket) == ErrorCode::NotReady);
    }

    REQUIRE(rig.rig.Settle());
    NetPrefabStore again(*rig.client);
    CHECK(Ask(again, Rocket) == ErrorCode::NotReady);
    REQUIRE(rig.rig.Settle());
    CHECK(Ask(again, Rocket) == ErrorCode::None);
    CHECK(logs.errors == 0);
}

// 서버가 다른 에셋을 끝없이 대도 기억하는 것과 로그가 늘지 않는다.
TEST(NetPrefabStore_BoundsWhatAServerCanAskFor) {
    GameLogCounter logs(NetAllocator());
    StoreRig rig;
    StoreClient client(rig);
    NetPrefabStore store(*rig.client);
    for (uint64 id = 0; id < NetPrefabStore::MaxAssets; ++id) {
        CHECK(Ask(store, Unknown + id) == ErrorCode::NotFound);
    }

    CHECK(logs.errors == NetPrefabStore::MaxAssets);
    for (uint64 id = 0; id < 100; ++id) {
        CHECK(Ask(store, Rocket + id * 10'000'000) == ErrorCode::NotFound);
    }

    CHECK(logs.errors == NetPrefabStore::MaxAssets + 1);
    CHECK(store.Count() == NetPrefabStore::MaxAssets);
}

// 어느 할당이 실패해도 다시 물으면 된다.
TEST(NetPrefabStore_SurvivesAllocationFailure) {
    bool failed = true;
    uint32 failures = 0;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 1'000);
        GameLogCounter logs(NetAllocator());
        StoreRig rig;
        StoreClient client(rig);
        rocks::test::NFailAllocator failing(rig.env.allocator);
        ScopedNetAllocatorOverride memory(failing);
        NetPrefabStore store(*rig.client);
        failing.FailOnAttempt(attempt);
        const ErrorCode asked = Ask(store, Rocket);
        REQUIRE(rig.rig.Settle());
        const ErrorCode loaded = Ask(store, Rocket);
        failed = failing.Attempts() >= attempt;
        failures += failed ? 1 : 0;
        failing.DisableFailure();
        CHECK((asked == ErrorCode::NotReady || asked == ErrorCode::OutOfMemory));
        CHECK((loaded == ErrorCode::None || loaded == ErrorCode::NotReady ||
               loaded == ErrorCode::OutOfMemory));
        for (uint32 round = 0; round < 3; ++round) {
            (void)Ask(store, Rocket);
            REQUIRE(rig.rig.Settle());
        }

        CHECK((Ask(store, Rocket) == ErrorCode::None && logs.errors == 0));
    }

    CHECK(failures > 0);
}

// 끝에서 끝까지: 서버가 에셋에서 만든 Actor를 클라이언트가 읽어서 만든다.
TEST(NetPrefabStore_ActorsFollowFromCookedAssets) {
    GameLogCounter logs(NetAllocator());
    StoreRig rig;
    rig.server = rig.MakePrefabWorld("StoreServer");
    REQUIRE(rig.server->BeginPlay());
    NetWorldReplication replication(*rig.server, nullptr);
    REQUIRE(replication.TryOpen({}));
    StoreClient client(rig);
    auto connection = replication.AddConnection(1);
    REQUIRE(connection);
    // 서버의 게임이 읽은 것이다.
    LoadTicket ticket = rig.rig.Request(Rocket);
    REQUIRE(rig.rig.Settle());
    auto lease = rig.rig.manager->AcquireResidentLease(FixedId(Rocket));
    REQUIRE(lease);
    SpawnPrefabParams params;
    params.level = rig.server->PersistentLevel();
    auto spawned =
        SpawnPrefab(*rig.server->GetSubsystem<PrefabSubsystem>()->Prefabs(), lease.Value(), params);
    REQUIRE((spawned && spawned.Value().actors.Size() == 1));
    const ObjectHandle actor = spawned.Value().actors[0];
    REQUIRE(rig.server->Tick(Step));
    replication.Prepare();
    replication.Capture(1, {.tickMs = 100.0});
    const NetObjectId id = replication.Replication().Find(actor);
    REQUIRE(!id.IsNull());
    uint8 body[NetMaxBodyBytes]{};
    NetPacketWriter packet(Span<uint8>(body), 64);
    CHECK(!replication.WriteState(connection.Value(), packet));
    NetFrameReader frames(packet.Body());
    NetFrameView frame;
    while (frames.Next(frame)) {
        NetBitReader reader(frame.content);
        CHECK(client.receiver->ReadState(reader, nullptr));
    }

    client.receiver->Settle(nullptr, 1);
    CHECK(client.Replication().Find(id).IsNull());
    CHECK(client.Replication().CountWaitingFor(PrefabOf(Rocket)) == 1);
    StringBuilder<> text(NetAllocator());
    CHECK(client.receiver->DescribeAssets(text));
    CHECK(Has(text.View(), "1 objects wait"));
    REQUIRE(rig.rig.Settle());
    client.receiver->Settle(nullptr, 2);
    const ObjectHandle mine = client.Replication().Find(id);
    REQUIRE(!mine.IsNull());
    REQUIRE(rig.client->Tick(Step));
    CHECK(ScoreOf(*rig.client, mine) == 9);
    CHECK((logs.errors == 0 && logs.replicationErrors == 0));
}

} // namespace rocks::net::test::net_prefab_store_tests_file
