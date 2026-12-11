#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectSlotHold.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 추적 항목 떼기·다시 넣기 시험이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.4절 — Unpack과 그
// undo): 떼면 항목이 낡고 산 Actor가 영속 목록으로 가며 계수가 줄고, 다시 넣으면 새 id로 같은
// Actor가 실행 중 생성 목록에 돌아온다. 실패하면 아무것도 바뀌지 않는다.
namespace prefab_unpack_record_tests_file {

using rocks::Actor;
using rocks::Allocator;
using rocks::Array;
using rocks::AssetId;
using rocks::ClassDefaultsConfiguration;
using rocks::ErrorCode;
using rocks::Guid;
using rocks::Level;
using rocks::ModuleRegistration;
using rocks::ObjectHandle;
using rocks::ObjectSlotHold;
using rocks::PrefabArchetype;
using rocks::PrefabArchetypeCache;
using rocks::PrefabDetachedInstance;
using rocks::PrefabInstanceId;
using rocks::PrefabInstanceRecord;
using rocks::PrefabWorld;
using rocks::PrefabWorldDesc;
using rocks::Result;
using rocks::SharedPtr;
using rocks::Span;
using rocks::SpawnParams;
using rocks::SpawnPrefabParams;
using rocks::SystemAllocator;
using rocks::TypeRegistry;
using rocks::uint32;
using rocks::uint64;
using rocks::UniquePtr;
using rocks::usize;
using rocks::World;
using rocks::WorldDesc;
using rocks::WorldKind;
using rocks::world_fixture::SaveActor;

namespace {

constexpr uint64 DetachContextKind = 0x50444554ull;
constexpr AssetId DetachAsset{Guid{0x50444541, 1}};
constexpr Guid DetachFirst{0x50444547, 1};
constexpr Guid DetachSecond{0x50444547, 2};

// 원형을 만드는 World(source)와 편집 World(target), 편집기 구성 PrefabWorld다.
struct DetachScene {
    explicit DetachScene(uint64 context) noexcept
        : types(allocator), modules(types, allocator), cache(allocator) {
        registered = rocks::RegisterWorldTypes(modules).IsOk() &&
                     rocks::RegisterPrefabTypes(modules).IsOk() &&
                     rocks::generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        source = MakeWorld("DetachSource", context * 2, WorldKind::Game);
        target = MakeWorld("DetachTarget", context * 2 + 1, WorldKind::Editor);
    }

    ~DetachScene() {
        prefabs.Reset();
        if (target.Get() != nullptr && targetReady) {
            CHECK(target->Shutdown());
        }

        if (source.Get() != nullptr && sourceReady) {
            CHECK(source->Shutdown());
        }

        target.Reset();
        source.Reset();
        cache.Clear();
        CHECK(modules.Unregister().IsOk());
    }

    UniquePtr<World> MakeWorld(const char* name, uint64 context, WorldKind kind) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.kind = kind;
        desc.context = {DetachContextKind, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return made ? rocks::Move(made.Value()) : UniquePtr<World>();
    }

    bool Ready() noexcept {
        if (!registered || source.Get() == nullptr || target.Get() == nullptr) {
            return false;
        }

        sourceReady = source->Initialize().IsOk();
        targetReady = target->Initialize().IsOk();
        auto level = sourceReady ? source->CreateLevel("Source")
                                 : Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        if (!targetReady || !level) {
            return false;
        }

        sourceLevel = level.Value();
        PrefabWorldDesc desc;
        desc.world = target.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto made = PrefabWorld::Create(allocator, desc);
        if (!made) {
            return false;
        }

        prefabs = rocks::Move(made.Value());
        return true;
    }

    // SaveActor 둘을 root로 한 원형이다.
    SharedPtr<const PrefabArchetype> Make() noexcept {
        SpawnParams params;
        params.level = sourceLevel;
        auto first = source->SpawnActor<SaveActor>(params);
        auto second = source->SpawnActor<SaveActor>(params);
        if (!first || !second) {
            return {};
        }

        const ObjectHandle roots[] = {first.Value(), second.Value()};
        rocks::PrefabBodyEncodeResult encoded(allocator);
        if (!rocks::EncodePrefabBody(allocator, source->Objects(), types, source->Access(), roots,
                                     {}, encoded)) {
            return {};
        }

        rocks::PrefabArchetypeInput input(allocator);
        input.asset = DetachAsset;
        input.contentRevision =
            rocks::ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        input.objectCount = encoded.description.objectCount;
        if (!input.body.TryAppend(encoded.bytes.View()) ||
            !input.nodeInfo.TryAppend(encoded.nodeInfo.View()) ||
            !input.bodyTypes.TryAppend(encoded.description.types.View()) ||
            !input.bodySubobjects.TryAppend(encoded.description.subobjects.View())) {
            return {};
        }

        auto key = rocks::ComputePrefabResolvedRevision(
            allocator, types, ClassDefaultsConfiguration::Editor,
            rocks::PrefabResolveKeyInput{input.contentRevision, input.objectCount,
                                         input.bodyTypes.View(), input.bodySubobjects.View()});
        if (!key) {
            return {};
        }

        input.resolvedRevision = key.Value();
        auto made = rocks::ResolvePrefabArchetype(allocator, types,
                                                  ClassDefaultsConfiguration::Editor, Move(input));
        return made ? rocks::Move(made.Value()) : SharedPtr<const PrefabArchetype>();
    }

    Result<rocks::PrefabSpawnResult> Spawn(const SharedPtr<const PrefabArchetype>& archetype,
                                           Guid instance) noexcept {
        SpawnPrefabParams params;
        params.level = target->PersistentLevel();
        params.instanceGuid = instance;
        params.tracked = true;
        return rocks::SpawnPrefabArchetype(*prefabs, archetype, params);
    }

    // 지속 Level에서 actor가 영속 목록(placed)·실행 중 생성 목록에 있는지다.
    bool InList(ObjectHandle actor, bool placed) noexcept {
        auto found = target->With<Level>(target->PersistentLevel(), [&](Level& level) noexcept {
            const auto& list = placed ? level.Actors() : level.SpawnedActors();
            for (usize index = 0; index < list.Size(); ++index) {
                if (list[index] == actor) {
                    return true;
                }
            }

            return false;
        });
        return found && found.Value();
    }

    bool Frame() noexcept {
        return target->Tick(1.0 / 60.0).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    PrefabArchetypeCache cache;
    bool registered = false;
    bool sourceReady = false;
    bool targetReady = false;
    UniquePtr<World> source;
    UniquePtr<World> target;
    UniquePtr<PrefabWorld> prefabs;
    ObjectHandle sourceLevel;
};

} // namespace

// 떼면 항목이 낡고(FindInstance·InstanceOf 무효) 산 Actor만 영속 목록으로 가며(장부 칸 0) 원형
// 계수가 그 수만큼 준다 — 같은 원형의 다른 인스턴스는 그대로다. 풀린 Actor는 hold 삭제를 받는다.
// 다시 넣으면 새 id로 같은 Actor가 실행 중 생성 목록에 돌아오고 계수·장부 칸이 되살아나며 hold
// 삭제는 다시 거부된다.
TEST(PrefabWorld_DetachAndAttachInstance) {
    DetachScene scene(1);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    PrefabWorld& prefabs = *scene.prefabs;
    auto archetype = scene.Make();
    REQUIRE(archetype);
    auto first = scene.Spawn(archetype, DetachFirst);
    auto second = scene.Spawn(archetype, DetachSecond);
    REQUIRE(first && second);
    const PrefabInstanceId id = first.Value().instance;
    const PrefabInstanceId other = second.Value().instance;
    REQUIRE(first.Value().actors.Size() == 2);
    const ObjectHandle dropped = first.Value().actors[0];
    const ObjectHandle kept = first.Value().actors[1];
    CHECK(prefabs.LiveActors(DetachAsset) == 4);
    // 일부 Actor를 지운 인스턴스다(liveActors < actors).
    REQUIRE(world.DestroyActor(dropped));
    REQUIRE(scene.Frame());
    REQUIRE(prefabs.FindInstance(id) != nullptr);
    CHECK(prefabs.FindInstance(id)->liveActors == 1);
    const Guid key = prefabs.FindInstance(id)->key;

    auto detached = prefabs.DetachInstance(id);
    REQUIRE(detached);
    PrefabDetachedInstance state = rocks::Move(detached.Value());
    REQUIRE(state.record.Get() != nullptr);
    CHECK(!state.lease.IsValid());
    CHECK(state.record->actors.Size() == 1);
    CHECK(state.record->actors[0] == kept);
    CHECK(state.record->liveActors == 1);
    CHECK(prefabs.FindInstance(id) == nullptr);
    CHECK(!prefabs.InstanceOf(kept).IsValid());
    CHECK(!prefabs.FindInstanceByGuid(key).IsValid());
    CHECK(prefabs.InstanceCount() == 1);
    CHECK(prefabs.LiveActors(DetachAsset) == 2);
    CHECK(prefabs.FindInstance(other) != nullptr);
    CHECK(world.GetActorLedgerEntry(kept) == 0);
    CHECK(world.GetActorLedgerInstance(kept) == 0);
    CHECK(scene.InList(kept, true));
    CHECK(!scene.InList(kept, false));
    CHECK(prefabs.DetachInstance(id).Error() == ErrorCode::StaleHandle);

    auto attached = prefabs.AttachInstance(state);
    REQUIRE(attached);
    const PrefabInstanceId back = attached.Value();
    CHECK(back != id);
    CHECK(state.record.Get() == nullptr);
    const PrefabInstanceRecord* record = prefabs.FindInstance(back);
    REQUIRE(record != nullptr);
    CHECK(record->instanceGuid == DetachFirst);
    CHECK(prefabs.InstanceOf(kept) == back);
    CHECK(prefabs.FindInstanceByGuid(key) == back);
    CHECK(prefabs.InstanceCount() == 2);
    CHECK(prefabs.LiveActors(DetachAsset) == 3);
    CHECK(world.GetActorLedgerEntry(kept) != 0);
    CHECK(world.GetActorLedgerInstance(kept) == back.slot);
    CHECK(scene.InList(kept, false));
    CHECK(!scene.InList(kept, true));
    ObjectSlotHold hold;
    CHECK(world.DestroyActor(kept, hold).Error() == ErrorCode::Unsupported);
    CHECK(hold.IsEmpty());

    // 다시 넣은 항목도 마지막 Actor와 함께 사라진다(장부 칸이 맞다).
    REQUIRE(world.DestroyActor(kept));
    REQUIRE(scene.Frame());
    CHECK(prefabs.FindInstance(back) == nullptr);
    CHECK(prefabs.LiveActors(DetachAsset) == 2);

    // 인스턴스 전체를 떼면 원형 자리가 비지 않는다(다른 인스턴스가 없으면 비운다) — 풀린 Actor는
    // hold 삭제를 받는다.
    auto whole = prefabs.DetachInstance(other);
    REQUIRE(whole);
    CHECK(prefabs.LiveActors(DetachAsset) == 0);
    CHECK(prefabs.InstanceCount() == 0);
    const ObjectHandle loose = whole.Value().record->actors[0];
    CHECK(world.DestroyActor(loose, hold));
    CHECK(!hold.IsEmpty());
    REQUIRE(world.Settle());
    hold.Release();
}

// 다시 넣기 실패는 아무것도 바꾸지 않는다: null·빈 항목 InvalidArgument, 같은 열쇠 항목
// AlreadyExists, 파괴 대기 Actor Destroyed(붙인 표·계수를 되돌린다). 원인을 없애면 다시 넣는다.
TEST(PrefabWorld_AttachRejectsKeyInUse) {
    DetachScene scene(2);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    PrefabWorld& prefabs = *scene.prefabs;
    auto archetype = scene.Make();
    REQUIRE(archetype);
    auto first = scene.Spawn(archetype, DetachFirst);
    auto second = scene.Spawn(archetype, DetachSecond);
    REQUIRE(first && second);
    const PrefabInstanceId other = second.Value().instance;
    auto detached = prefabs.DetachInstance(first.Value().instance);
    REQUIRE(detached);
    PrefabDetachedInstance state = rocks::Move(detached.Value());
    const Guid key = state.record->key;

    PrefabDetachedInstance empty;
    CHECK(prefabs.AttachInstance(empty).Error() == ErrorCode::InvalidArgument);

    // 같은 열쇠의 항목이 있다.
    state.record->key = prefabs.FindInstance(other)->key;
    CHECK(prefabs.AttachInstance(state).Error() == ErrorCode::AlreadyExists);
    REQUIRE(state.record.Get() != nullptr);
    CHECK(prefabs.InstanceCount() == 1);
    CHECK(prefabs.LiveActors(DetachAsset) == 2);
    state.record->key = key;

    // 파괴 대기 Actor: 목록 옮기기가 실패하고 표·계수가 그대로다.
    const ObjectHandle doomed = state.record->actors[0];
    REQUIRE(world.DestroyActor(doomed));
    CHECK(prefabs.AttachInstance(state).Error() == ErrorCode::Destroyed);
    REQUIRE(state.record.Get() != nullptr);
    CHECK(prefabs.InstanceCount() == 1);
    CHECK(prefabs.LiveActors(DetachAsset) == 2);
    CHECK(!prefabs.FindInstanceByGuid(key).IsValid());
    CHECK(world.GetActorLedgerEntry(state.record->actors[1]) == 0);
    CHECK(scene.InList(state.record->actors[1], true));

    // 다른 인스턴스가 없을 때 실패하면 새로 만든 사용 자리도 비운다.
    REQUIRE(scene.Frame());
    auto whole = prefabs.DetachInstance(other);
    REQUIRE(whole);
    CHECK(prefabs.AttachInstance(state).Error() == ErrorCode::StaleHandle);
    CHECK(prefabs.LiveActors(DetachAsset) == 0);
    CHECK(prefabs.InstanceCount() == 0);
    CHECK(prefabs.AttachInstance(whole.Value()));
    CHECK(prefabs.LiveActors(DetachAsset) == 2);
}

} // namespace prefab_unpack_record_tests_file
