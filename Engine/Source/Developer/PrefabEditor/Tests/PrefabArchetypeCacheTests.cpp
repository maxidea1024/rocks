#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/UniquePtr.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 해석된 프리팹 원형 캐시의 게임 형태 시험이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.5·
// 11.6절 PF2d3): AssetManager Discard 통지를 건 캐시는 상주가 끝난 에셋의 항목만 버리고, 원형은
// 에셋 lease를 쥐지 않는다(쥔 채로 단위가 Discard된다).
using namespace rocks;
using world_fixture::SaveActor;

namespace prefab_archetype_cache_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr uint64 CacheWorldContextKind = 0x50524643ull;

// env 타입으로 World를 띄우고 SaveActor 하나의 본문을 인코딩해 둔다(원형마다 AssetId만 다르게
// 해석한다 — 캐시 시험은 원형 내용이 아니라 AssetId 항목을 본다).
struct ArchetypeSource {
    explicit ArchetypeSource(AssetEnv& env) noexcept : env(env), encoded(env.allocator) {
        ready = RegisterWorldTypes(env.modules).IsOk() && RegisterPrefabTypes(env.modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk();
        if (!ready) {
            return;
        }

        WorldDesc desc;
        desc.name = "PrefabArchetypeCache";
        desc.context = {CacheWorldContextKind, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        ready = made && made.Value()->Initialize();
        if (!ready) {
            return;
        }

        world = Move(made.Value());
        auto level = world->CreateLevel("Prefab");
        SpawnParams params;
        params.level = level ? level.Value() : ObjectHandle{};
        auto actor = world->SpawnActor<SaveActor>(params);
        ready = level && actor;
        if (!ready) {
            return;
        }

        const ObjectHandle roots[] = {actor.Value()};
        ready = EncodePrefabBody(env.allocator, world->Objects(), env.types, world->Access(), roots,
                                 {}, encoded)
                    .IsOk();
    }

    ~ArchetypeSource() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }
    }

    // asset 이름의 원형을 해석한다(키는 지금 등록으로 구한다).
    SharedPtr<const PrefabArchetype> Make(AssetId asset) noexcept {
        PrefabArchetypeInput input(env.allocator);
        input.asset = asset;
        input.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        input.objectCount = encoded.description.objectCount;
        if (!input.body.TryAppend(encoded.bytes.View()) ||
            !input.nodeInfo.TryAppend(encoded.nodeInfo.View()) ||
            !input.bodyTypes.TryAppend(encoded.description.types.View()) ||
            !input.bodySubobjects.TryAppend(encoded.description.subobjects.View())) {
            return {};
        }

        auto key = ComputePrefabResolvedRevision(
            env.allocator, env.types, ClassDefaultsConfiguration::Editor,
            PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                                  input.bodySubobjects.View()});
        if (!key) {
            return {};
        }

        input.resolvedRevision = key.Value();
        auto made = ResolvePrefabArchetype(env.allocator, env.types,
                                           ClassDefaultsConfiguration::Editor, Move(input));
        return made ? Move(made.Value()) : SharedPtr<const PrefabArchetype>();
    }

    AssetEnv& env;
    UniquePtr<World> world;
    PrefabBodyEncodeResult encoded;
    bool ready = false;
};

} // namespace

// 게임 형태(11.5절 d3): 캐시에 에셋 1·3의 원형과 에셋 2의 기억한 실패를 두고 1·2의 티켓을 놓으면 한
// Pump가 두 단위를 Discard하고(원형은 lease를 쥐지 않는다 — 쥔 채로 Discard된다) 통지가 1·2 항목만
// 버린다. 상주한 3의 항목은 남고, 캐시 밖에서 쥔 원형 1은 그대로 쓴다. 두 번째 Attach는
// AlreadyExists, Detach 뒤 통지는 캐시를 건드리지 않는다.
TEST(PrefabArchetypeCache_HoldsNoLeaseAndDropsOnDiscard) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ArchetypeSource source(env);
    REQUIRE(source.ready);
    ManagerRig rig(env);
    rig.scene.Add(1);
    rig.scene.Add(2);
    rig.scene.Add(3);
    REQUIRE(rig.Cook());
    REQUIRE(rig.Start());
    {
        PrefabArchetypeCache cache(env.allocator);
        REQUIRE(cache.AttachDiscardObserver(*rig.manager));
        CHECK(cache.AttachDiscardObserver(*rig.manager).Error() == ErrorCode::AlreadyExists);

        LoadTicket one = rig.Request(1);
        LoadTicket two = rig.Request(2);
        LoadTicket three = rig.Request(3);
        REQUIRE(rig.Settle());
        SharedPtr<const PrefabArchetype> first = source.Make(FixedId(1));
        SharedPtr<const PrefabArchetype> third = source.Make(FixedId(3));
        REQUIRE(first && third);
        REQUIRE(cache.Insert(first));
        REQUIRE(cache.Insert(third));
        const ContentHash key = first->ResolvedRevision();
        REQUIRE(cache.RememberFailure(FixedId(2), key, ErrorCode::Unsupported,
                                      AssetDiagnosticCode::NewerVersion));
        CHECK(cache.Size() == 3);

        one = LoadTicket();
        two = LoadTicket();
        REQUIRE(rig.Pump());
        CHECK(!rig.UnitOf(1).found && !rig.UnitOf(2).found);
        REQUIRE(rig.UnitOf(3).found);
        CHECK(cache.Size() == 1);
        CHECK(cache.Find(FixedId(1), key).Get() == nullptr);
        CHECK(cache.FindFailure(FixedId(2), key) == ErrorCode::None);
        CHECK(cache.Find(FixedId(3), third->ResolvedRevision()).Get() == third.Get());
        CHECK(first->Asset() == FixedId(1) && !first->Graphs().IsEmpty());

        // Detach 뒤에는 통지가 캐시를 건드리지 않는다.
        cache.DetachDiscardObserver();
        cache.DetachDiscardObserver();
        three = LoadTicket();
        REQUIRE(rig.Pump());
        CHECK(!rig.UnitOf(3).found);
        CHECK(cache.Size() == 1);
        cache.Clear();
    }
}

} // namespace prefab_archetype_cache_tests_file
