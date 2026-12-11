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
using rocks::PrefabSplitPart;
using rocks::PrefabSplitState;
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
// 나누기 시험의 남는 인스턴스 원형·Guid다.
constexpr AssetId SplitAsset{Guid{0x50535041, 1}};
constexpr Guid SplitRemaining{0x50535052, 1};
constexpr Guid SplitOther{0x50535052, 2};
constexpr Guid SplitThird{0x50535052, 3};
constexpr Guid SplitFourth{0x50535052, 4};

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
    SharedPtr<const PrefabArchetype> Make(AssetId asset = DetachAsset) noexcept {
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
        input.asset = asset;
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

    // actors를 가진 남는 인스턴스 항목이다(열쇠 = instanceGuid, 원형 archetype).
    PrefabSplitPart Part(const SharedPtr<const PrefabArchetype>& archetype, Guid instance,
                         Span<const ObjectHandle> actors) noexcept {
        PrefabSplitPart part;
        auto made = UniquePtr<PrefabInstanceRecord>::TryMake(allocator, allocator);
        if (!made) {
            return part;
        }

        part.record = rocks::Move(made.Value());
        part.record->instanceGuid = instance;
        part.record->key = instance;
        part.record->asset = archetype->Asset();
        part.record->archetype = archetype;
        part.record->level = target->PersistentLevel();
        CHECK(part.record->actors.TryAppend(actors));
        part.record->liveActors = static_cast<uint32>(actors.Size());
        return part;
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

// 나누기(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O5): 본문 Actor는 영속 목록으로(장부
// 칸 0), 남는 J Actor는 실행 중 생성 목록 그대로 J 장부 칸을 받는다. 원래 항목은 낡고 원형 계수가
// 옮겨진다(J 원형이 이미 쓰이면 그 자리를 함께 쓴다). 되돌리면 원래 항목이 새 id로 같은 Actor를
// 다시 쥐고 J는 낡는다. 되돌린 항목도 마지막 Actor와 함께 사라진다.
TEST(PrefabWorld_SplitAndUnsplitInstance) {
    DetachScene scene(3);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    PrefabWorld& prefabs = *scene.prefabs;
    auto archetype = scene.Make();
    auto nested = scene.Make(SplitAsset);
    REQUIRE(archetype && nested);
    auto spawned = scene.Spawn(archetype, DetachFirst);
    auto other = scene.Spawn(nested, SplitOther);
    REQUIRE(spawned && other);
    const PrefabInstanceId id = spawned.Value().instance;
    const ObjectHandle body = spawned.Value().actors[0];
    const ObjectHandle moved = spawned.Value().actors[1];
    const Guid key = prefabs.FindInstance(id)->key;
    CHECK(prefabs.LiveActors(DetachAsset) == 2);
    CHECK(prefabs.LiveActors(SplitAsset) == 2);

    const ObjectHandle bodyActors[] = {body};
    const ObjectHandle partActors[] = {moved};
    PrefabSplitPart parts[] = {scene.Part(nested, SplitRemaining, partActors)};
    REQUIRE(parts[0].record.Get() != nullptr);
    auto split = prefabs.SplitInstance(id, bodyActors, parts);
    REQUIRE(split);
    PrefabSplitState state = rocks::Move(split.Value());
    CHECK(parts[0].record.Get() == nullptr);
    REQUIRE(state.parts.Size() == 1);
    REQUIRE(state.original.record.Get() != nullptr);
    CHECK(state.original.record->liveActors == 2);
    const PrefabInstanceId remaining = state.parts[0];
    CHECK(prefabs.FindInstance(id) == nullptr);
    CHECK(!prefabs.FindInstanceByGuid(key).IsValid());
    REQUIRE(prefabs.FindInstance(remaining) != nullptr);
    CHECK(prefabs.FindInstanceByGuid(SplitRemaining) == remaining);
    CHECK(prefabs.InstanceOf(moved) == remaining);
    CHECK(!prefabs.InstanceOf(body).IsValid());
    CHECK(prefabs.LiveActors(DetachAsset) == 0);
    CHECK(prefabs.LiveActors(SplitAsset) == 3);
    CHECK(world.GetActorLedgerEntry(body) == 0);
    CHECK(world.GetActorLedgerInstance(moved) == remaining.slot);
    CHECK(scene.InList(body, true));
    CHECK(scene.InList(moved, false));
    CHECK(prefabs.InstanceCount() == 2);

    auto restored = prefabs.UnsplitInstance(state);
    REQUIRE(restored);
    const PrefabInstanceId back = restored.Value();
    CHECK(state.original.record.Get() == nullptr);
    CHECK(state.parts.IsEmpty());
    CHECK(prefabs.FindInstance(remaining) == nullptr);
    CHECK(prefabs.FindInstanceByGuid(key) == back);
    CHECK(prefabs.InstanceOf(body) == back);
    CHECK(prefabs.InstanceOf(moved) == back);
    CHECK(prefabs.FindInstance(back)->liveActors == 2);
    CHECK(prefabs.LiveActors(DetachAsset) == 2);
    CHECK(prefabs.LiveActors(SplitAsset) == 2);
    CHECK(scene.InList(body, false));
    CHECK(prefabs.InstanceCount() == 2);

    // 되돌린 항목도 마지막 Actor와 함께 사라진다(장부 칸·계수가 맞다).
    REQUIRE(world.DestroyActor(body));
    REQUIRE(world.DestroyActor(moved));
    REQUIRE(scene.Frame());
    CHECK(prefabs.FindInstance(back) == nullptr);
    CHECK(prefabs.LiveActors(DetachAsset) == 0);
    CHECK(prefabs.LiveActors(SplitAsset) == 2);
}

// 나누기 실패는 아무것도 바꾸지 않는다: 살아 있는 Actor를 다 나누지 않음·겹침·빈 항목·남의 Actor
// InvalidArgument, 표에 같은 열쇠 AlreadyExists, 파괴 대기 본문 Actor Destroyed(장부 칸 바꾸기와 새
// 원형 사용 자리를 되돌린다). 되돌리기는 J가 Actor를 잃으면 InvalidArgument이고 state는 그대로다.
TEST(PrefabWorld_SplitRejects) {
    DetachScene scene(4);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    PrefabWorld& prefabs = *scene.prefabs;
    auto archetype = scene.Make();
    auto nested = scene.Make(SplitAsset);
    REQUIRE(archetype && nested);
    auto spawned = scene.Spawn(archetype, DetachFirst);
    auto second = scene.Spawn(archetype, DetachSecond);
    REQUIRE(spawned && second);
    const PrefabInstanceId id = spawned.Value().instance;
    const ObjectHandle body = spawned.Value().actors[0];
    const ObjectHandle moved = spawned.Value().actors[1];
    const ObjectHandle foreign = second.Value().actors[0];
    const usize usages = prefabs.UsageCount();
    auto unchanged = [&]() noexcept {
        return prefabs.FindInstance(id) != nullptr && prefabs.InstanceCount() == 2 &&
               prefabs.LiveActors(DetachAsset) == 4 && prefabs.LiveActors(SplitAsset) == 0 &&
               prefabs.UsageCount() == usages && world.GetActorLedgerInstance(moved) == id.slot &&
               world.GetActorLedgerInstance(body) == id.slot && scene.InList(body, false);
    };
    auto splitError = [&](Span<const ObjectHandle> bodyActors, Span<const ObjectHandle> partActors,
                          Guid instance) noexcept {
        PrefabSplitPart parts[] = {scene.Part(nested, instance, partActors)};
        auto split = prefabs.SplitInstance(id, bodyActors, parts);
        return split ? ErrorCode::None : split.Error();
    };

    const ObjectHandle bodyOnly[] = {body};
    const ObjectHandle movedOnly[] = {moved};
    const ObjectHandle both[] = {body, moved};
    const ObjectHandle withForeign[] = {moved, foreign};
    // 다 나누지 않음, 겹침, 남의 Actor.
    CHECK(splitError(bodyOnly, {}, SplitRemaining) == ErrorCode::InvalidArgument);
    CHECK(splitError(both, movedOnly, SplitRemaining) == ErrorCode::InvalidArgument);
    CHECK(splitError(bodyOnly, withForeign, SplitRemaining) == ErrorCode::InvalidArgument);
    CHECK(unchanged());
    // 표에 같은 열쇠(다른 인스턴스 열쇠).
    CHECK(splitError(bodyOnly, movedOnly, DetachSecond) == ErrorCode::AlreadyExists);
    CHECK(unchanged());
    // 빈 항목.
    {
        PrefabSplitPart empty[1];
        CHECK(prefabs.SplitInstance(id, both, empty).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(prefabs.SplitInstance(PrefabInstanceId{}, both, {}).Error() == ErrorCode::StaleHandle);
    CHECK(unchanged());

    // 파괴 대기 본문 Actor: 영속 목록 옮기기가 실패하고 장부 칸·새 사용 자리가 되돌아간다.
    REQUIRE(world.DestroyActor(body));
    CHECK(splitError(bodyOnly, movedOnly, SplitRemaining) == ErrorCode::Destroyed);
    CHECK(prefabs.FindInstance(id) != nullptr);
    CHECK(prefabs.LiveActors(SplitAsset) == 0);
    CHECK(prefabs.UsageCount() == usages);
    CHECK(world.GetActorLedgerInstance(moved) == id.slot);
    REQUIRE(scene.Frame());

    // 본문 없는 나누기(Actor 전부 J): 되돌리기 전에 J가 Actor를 잃으면 거부한다.
    REQUIRE(prefabs.FindInstance(id) != nullptr);
    CHECK(prefabs.FindInstance(id)->liveActors == 1);
    PrefabSplitPart parts[] = {scene.Part(nested, SplitRemaining, movedOnly)};
    auto split = prefabs.SplitInstance(id, {}, parts);
    REQUIRE(split);
    PrefabSplitState state = rocks::Move(split.Value());
    CHECK(prefabs.LiveActors(DetachAsset) == 2);
    CHECK(prefabs.LiveActors(SplitAsset) == 1);
    REQUIRE(world.DestroyActor(moved));
    REQUIRE(scene.Frame());
    CHECK(prefabs.UnsplitInstance(state).Error() == ErrorCode::InvalidArgument);
    CHECK(state.original.record.Get() != nullptr);
    CHECK(prefabs.LiveActors(SplitAsset) == 0);
}

// 빈 추적 자리를 다시 쓰는 J 둘: 나누기는 빈 자리 목록 끝부터 J를 놓고, 되돌리기는 원래 자리로
// 돌아가며 빈 자리 목록 순서까지 나누기 전과 같다(다음 spawn이 첫 J 자리를 받는다).
TEST(PrefabWorld_SplitTwoPartsReusesFreeSlots) {
    DetachScene scene(5);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    PrefabWorld& prefabs = *scene.prefabs;
    auto archetype = scene.Make();
    auto nested = scene.Make(SplitAsset);
    REQUIRE(archetype && nested);
    auto first = scene.Spawn(archetype, DetachFirst);
    auto second = scene.Spawn(archetype, DetachSecond);
    auto spawned = scene.Spawn(archetype, SplitThird);
    REQUIRE(first && second && spawned);
    for (const ObjectHandle actor : first.Value().actors) {
        REQUIRE(world.DestroyActor(actor));
    }

    for (const ObjectHandle actor : second.Value().actors) {
        REQUIRE(world.DestroyActor(actor));
    }

    REQUIRE(scene.Frame());
    REQUIRE(prefabs.InstanceCount() == 1);
    const usize usages = prefabs.UsageCount();
    const PrefabInstanceId id = spawned.Value().instance;
    const ObjectHandle left = spawned.Value().actors[0];
    const ObjectHandle right = spawned.Value().actors[1];
    const ObjectHandle leftOnly[] = {left};
    const ObjectHandle rightOnly[] = {right};
    PrefabSplitPart parts[] = {scene.Part(nested, SplitRemaining, leftOnly),
                               scene.Part(nested, SplitOther, rightOnly)};
    auto split = prefabs.SplitInstance(id, {}, parts);
    REQUIRE(split);
    PrefabSplitState state = rocks::Move(split.Value());
    REQUIRE(state.parts.Size() == 2);
    const PrefabInstanceId j0 = state.parts[0];
    const PrefabInstanceId j1 = state.parts[1];
    CHECK(j0.slot != j1.slot && j0.slot != id.slot && j1.slot != id.slot);
    CHECK(j0.slot < id.slot && j1.slot < id.slot);
    CHECK(prefabs.FindInstanceByGuid(SplitRemaining) == j0);
    CHECK(prefabs.FindInstanceByGuid(SplitOther) == j1);
    CHECK(prefabs.InstanceOf(left) == j0);
    CHECK(prefabs.InstanceOf(right) == j1);
    CHECK(prefabs.LiveActors(SplitAsset) == 2);
    CHECK(prefabs.LiveActors(DetachAsset) == 0);
    CHECK(prefabs.InstanceCount() == 2);
    CHECK(state.bodyActors.IsEmpty());

    auto back = prefabs.UnsplitInstance(state);
    REQUIRE(back);
    CHECK(back.Value().slot == id.slot);
    CHECK(prefabs.InstanceOf(left) == back.Value());
    CHECK(prefabs.InstanceOf(right) == back.Value());
    CHECK(prefabs.InstanceCount() == 1);
    CHECK(prefabs.LiveActors(SplitAsset) == 0);
    CHECK(prefabs.LiveActors(DetachAsset) == 2);
    CHECK(prefabs.UsageCount() == usages);

    auto again = scene.Spawn(archetype, SplitFourth);
    REQUIRE(again);
    CHECK(again.Value().instance.slot == j0.slot);
}

// 같은 새 원형을 쓰는 J 둘의 나누기가 장부 칸 바꾸기에서 실패하면(파괴 대기 J Actor) 얻은 원형
// 사용 자리를 거꾸로 되돌린다(첫 J는 새 자리, 둘째는 같은 자리). 원형 사용 자리가 이미 있던
// 경우도 계수가 그대로다.
TEST(PrefabWorld_SplitUndoReleasesSharedClaims) {
    DetachScene scene(6);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    PrefabWorld& prefabs = *scene.prefabs;
    auto archetype = scene.Make();
    auto nested = scene.Make(SplitAsset);
    REQUIRE(archetype && nested);
    auto spawned = scene.Spawn(archetype, DetachFirst);
    REQUIRE(spawned);
    const PrefabInstanceId id = spawned.Value().instance;
    const ObjectHandle left = spawned.Value().actors[0];
    const ObjectHandle right = spawned.Value().actors[1];
    const ObjectHandle leftOnly[] = {left};
    const ObjectHandle rightOnly[] = {right};
    REQUIRE(world.DestroyActor(right));
    auto splitError = [&]() noexcept {
        PrefabSplitPart parts[] = {scene.Part(nested, SplitRemaining, leftOnly),
                                   scene.Part(nested, SplitOther, rightOnly)};
        auto split = prefabs.SplitInstance(id, {}, parts);
        return split ? ErrorCode::None : split.Error();
    };

    // 원형 사용 자리가 없던 경우.
    usize usages = prefabs.UsageCount();
    CHECK(splitError() == ErrorCode::Destroyed);
    CHECK(prefabs.UsageCount() == usages);
    CHECK(prefabs.LiveActors(SplitAsset) == 0);
    CHECK(prefabs.LiveActors(DetachAsset) == 2);
    CHECK(prefabs.FindInstance(id) != nullptr);
    CHECK(!prefabs.FindInstanceByGuid(SplitRemaining).IsValid());
    CHECK(world.GetActorLedgerInstance(left) == id.slot);

    // 원형 사용 자리가 이미 있던 경우.
    auto other = scene.Spawn(nested, SplitThird);
    REQUIRE(other);
    usages = prefabs.UsageCount();
    CHECK(splitError() == ErrorCode::Destroyed);
    CHECK(prefabs.UsageCount() == usages);
    CHECK(prefabs.LiveActors(SplitAsset) == 2);
    CHECK(prefabs.InstanceCount() == 2);
    CHECK(world.GetActorLedgerInstance(left) == id.slot);
    REQUIRE(scene.Frame());
    CHECK(prefabs.FindInstance(id)->liveActors == 1);
    CHECK(prefabs.LiveActors(DetachAsset) == 1);
}

// 나누기의 J 항목 검사: 원형 없음·asset 없음·instanceGuid 없음·liveActors 어긋남·다른 Level·열쇠가
// instanceGuid에서 나오지 않음·정규형이 아닌 틀·J끼리 같은 열쇠는 InvalidArgument, I 열쇠와 같음은
// AlreadyExists다. 모두 아무것도 바꾸지 않는다.
TEST(PrefabWorld_SplitRejectsBadParts) {
    DetachScene scene(7);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    PrefabWorld& prefabs = *scene.prefabs;
    auto archetype = scene.Make();
    auto nested = scene.Make(SplitAsset);
    REQUIRE(archetype && nested);
    auto spawned = scene.Spawn(archetype, DetachFirst);
    REQUIRE(spawned);
    const PrefabInstanceId id = spawned.Value().instance;
    const ObjectHandle body = spawned.Value().actors[0];
    const ObjectHandle moved = spawned.Value().actors[1];
    const ObjectHandle bodyOnly[] = {body};
    const ObjectHandle movedOnly[] = {moved};
    const usize usages = prefabs.UsageCount();
    auto unchanged = [&]() noexcept {
        return prefabs.FindInstance(id) != nullptr && prefabs.InstanceCount() == 1 &&
               prefabs.LiveActors(DetachAsset) == 2 && prefabs.LiveActors(SplitAsset) == 0 &&
               prefabs.UsageCount() == usages && world.GetActorLedgerInstance(moved) == id.slot &&
               scene.InList(body, false);
    };
    enum class Spoil {
        Archetype,
        Asset,
        Instance,
        Live,
        Level,
        Key,
        Frame
    };
    auto spoiled = [&](Spoil spoil) noexcept {
        PrefabSplitPart parts[] = {scene.Part(nested, SplitRemaining, movedOnly)};
        PrefabInstanceRecord& record = *parts[0].record;
        switch (spoil) {
        case Spoil::Archetype:
            record.archetype = {};
            break;
        case Spoil::Asset:
            record.asset = AssetId{};
            break;
        case Spoil::Instance:
            record.instanceGuid = Guid{};
            break;
        case Spoil::Live:
            record.liveActors = 2;
            break;
        case Spoil::Level:
            record.level = ObjectHandle{};
            break;
        case Spoil::Key:
            record.key = SplitOther;
            break;
        case Spoil::Frame: {
            // [instanceGuid] 한 원소는 정규형이 아니다(빈 틀과 같은 뜻).
            const Guid frame[] = {SplitRemaining};
            CHECK(record.entityFrame.TryAppend(Span<const Guid>(frame)));
            break;
        }
        }

        auto split = prefabs.SplitInstance(id, bodyOnly, parts);
        return split ? ErrorCode::None : split.Error();
    };
    const Spoil spoils[] = {Spoil::Archetype, Spoil::Asset, Spoil::Instance, Spoil::Live,
                            Spoil::Level,     Spoil::Key,   Spoil::Frame};
    for (const Spoil spoil : spoils) {
        CHECK(spoiled(spoil) == ErrorCode::InvalidArgument);
        CHECK(unchanged());
    }

    // J끼리 같은 열쇠.
    {
        const ObjectHandle none[] = {body};
        PrefabSplitPart parts[] = {scene.Part(nested, SplitRemaining, movedOnly),
                                   scene.Part(nested, SplitRemaining, none)};
        CHECK(prefabs.SplitInstance(id, {}, parts).Error() == ErrorCode::InvalidArgument);
        CHECK(unchanged());
    }

    // I 열쇠와 같은 J 열쇠.
    {
        PrefabSplitPart parts[] = {scene.Part(nested, DetachFirst, movedOnly)};
        CHECK(prefabs.SplitInstance(id, bodyOnly, parts).Error() == ErrorCode::AlreadyExists);
        CHECK(unchanged());
    }
}

// 되돌리기 검사: 원래 열쇠를 다른 인스턴스가 씀 AlreadyExists, J Actor의 장부 칸이 바뀜·남의 본문
// Actor·파괴된 본문 Actor InvalidArgument. 모두 state와 J를 그대로 두고, 고친 뒤에는 되돌린다.
TEST(PrefabWorld_UnsplitRejects) {
    DetachScene scene(8);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    PrefabWorld& prefabs = *scene.prefabs;
    auto archetype = scene.Make();
    auto nested = scene.Make(SplitAsset);
    REQUIRE(archetype && nested);
    auto spawned = scene.Spawn(archetype, DetachFirst);
    REQUIRE(spawned);
    const PrefabInstanceId id = spawned.Value().instance;
    const ObjectHandle body = spawned.Value().actors[0];
    const ObjectHandle moved = spawned.Value().actors[1];
    const ObjectHandle bodyOnly[] = {body};
    const ObjectHandle movedOnly[] = {moved};
    PrefabSplitPart parts[] = {scene.Part(nested, SplitRemaining, movedOnly)};
    auto split = prefabs.SplitInstance(id, bodyOnly, parts);
    REQUIRE(split);
    PrefabSplitState state = rocks::Move(split.Value());
    const PrefabInstanceId remaining = state.parts[0];
    const uint32 entry = world.GetActorLedgerEntry(moved);
    auto kept = [&]() noexcept {
        return state.original.record.Get() != nullptr && state.parts.Size() == 1 &&
               prefabs.FindInstance(remaining) != nullptr &&
               prefabs.InstanceOf(moved) == remaining && prefabs.LiveActors(SplitAsset) == 1 &&
               prefabs.LiveActors(DetachAsset) == 0 && world.GetActorLedgerEntry(body) == 0 &&
               scene.InList(body, true);
    };

    // 원래 열쇠를 다른 인스턴스가 쓴다(다른 인스턴스를 나눈 J가 그 열쇠를 받는다 — 같은
    // instanceGuid spawn은 Entity가 겹쳐 막힌다).
    {
        auto other = scene.Spawn(archetype, DetachSecond);
        REQUIRE(other);
        const ObjectHandle otherBody[] = {other.Value().actors[0]};
        const ObjectHandle otherPart[] = {other.Value().actors[1]};
        PrefabSplitPart taking[] = {scene.Part(nested, DetachFirst, otherPart)};
        auto occupied = prefabs.SplitInstance(other.Value().instance, otherBody, taking);
        REQUIRE(occupied);
        PrefabSplitState occupiedState = rocks::Move(occupied.Value());
        CHECK(prefabs.UnsplitInstance(state).Error() == ErrorCode::AlreadyExists);
        REQUIRE(prefabs.UnsplitInstance(occupiedState));
        for (const ObjectHandle actor : other.Value().actors) {
            REQUIRE(world.DestroyActor(actor));
        }

        REQUIRE(scene.Frame());
        CHECK(kept());
    }

    // J Actor의 장부 칸이 바뀌었다.
    {
        const rocks::ActorLedgerRetag away[] = {{moved, entry, remaining.slot + 7}};
        REQUIRE(world.RetagActorLedgers(away));
        CHECK(prefabs.UnsplitInstance(state).Error() == ErrorCode::InvalidArgument);
        const rocks::ActorLedgerRetag home[] = {{moved, entry, remaining.slot}};
        REQUIRE(world.RetagActorLedgers(home));
        CHECK(kept());
    }

    // 남의 본문 Actor.
    {
        auto stranger = scene.Spawn(nested, SplitThird);
        REQUIRE(stranger);
        REQUIRE(state.bodyActors.TryPushBack(stranger.Value().actors[0]));
        CHECK(prefabs.UnsplitInstance(state).Error() == ErrorCode::InvalidArgument);
        CHECK(state.bodyActors.TryPopBack());
        for (const ObjectHandle actor : stranger.Value().actors) {
            REQUIRE(world.DestroyActor(actor));
        }

        REQUIRE(scene.Frame());
        CHECK(kept());
    }

    // 파괴된 본문 Actor: World 바꾸기 전에 거부한다.
    REQUIRE(world.DestroyActor(body));
    CHECK(prefabs.UnsplitInstance(state).Error() == ErrorCode::InvalidArgument);
    CHECK(prefabs.InstanceOf(moved) == remaining);
    CHECK(world.GetActorLedgerInstance(moved) == remaining.slot);
    CHECK(prefabs.LiveActors(SplitAsset) == 1);
    CHECK(state.original.record.Get() != nullptr);
    REQUIRE(scene.Frame());
    CHECK(prefabs.UnsplitInstance(state).Error() == ErrorCode::InvalidArgument);
    CHECK(prefabs.FindInstance(remaining) != nullptr);
}

} // namespace prefab_unpack_record_tests_file
