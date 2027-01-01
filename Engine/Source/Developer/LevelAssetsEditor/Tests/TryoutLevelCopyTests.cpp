#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "RecordingRegistryBinder.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/UniquePtr.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <World/Actor.generated.h>
#include <Object/ClassRef.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldCreationPermit.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Tryout 레벨 복제 시험이다(Docs/Design/RocksStrata/35-Tryout.ko.md 35.8절 ST10b1 — 전체
// 계획 22.6절 PI01). 편집 World(편집기 타입 Registry)의 Level을 본문으로 쓰고, 다른 타입 Registry의
// Tryout World에 편입한다: Entity Guid·값이 옮겨지고, EditorOnly Actor·Component가 빠지고, 편집
// World는 그대로다. 손상 본문·모르는 타입·World 종류 오류는 Tryout World에 Level을 남기지 않는다.
// 리플렉션 밖 native 편집 데이터는 본문 옆 블록으로 가서 등록 전에 읽힌다(RocksStrata 40.8절 NP2).
// Sparks binder는 두 함수의 임시 Registry에 Bind·Release 한 번씩이다(LevelPackage 3.7절 LP8b1).
using namespace rocks;
using namespace rocks::editor_set_test;
using registry_binder_test::HungRegistryBinder;
using registry_binder_test::RecordingRegistryBinder;
using world_fixture::LinkedLevelScript;
using world_fixture::NativeInnerComponent;
using world_fixture::NativePayloadActor;
using world_fixture::NativePayloadComponent;
using world_fixture::NativePayloadObject;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace tryout_level_copy_tests_file {
namespace {

// 저장 fixture Actor 수다(EditorOnly Actor 하나는 따로 더한다).
constexpr uint32 CopyActors = 3;
// 첫 Actor의 저장하지 않은 편집 값이다.
constexpr int32 UnsavedScore = 77;
// 복제 제외 필드(DuplicateTransient)와 남는 필드의 편집 값이다.
constexpr int32 CachedValue = 5;
constexpr int32 KeptValue = 6;
// prepare가 report를 먼저 비우는지 보려고 미리 넣어 두는 값이다.
constexpr uint32 DirtyReportValue = 99;
// 이 Level Actor의 entity가 아닌 SoftEntityId 값이다(레벨 스크립트 저장 검증 위반).
constexpr Guid ForeignEntity{0x54525953ull, 0x99ull};

// Tryout Engine의 타입 Registry를 흉내 낸다(편집기와 다른 Registry, 같은 모듈 집합).
struct TryoutTypes {
    explicit TryoutTypes(bool withFixtures) noexcept : types(allocator), modules(types, allocator) {
        registered =
            asset_test::RegisterAssetTestTypes(modules).IsOk() &&
            RegisterWorldTypes(modules).IsOk() && RegisterLevelAssetsTypes(modules).IsOk() &&
            (!withFixtures || generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk());
    }

    ~TryoutTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

UniquePtr<World> MakeCopyWorld(Allocator& allocator, TypeRegistry& types, WorldKind kind,
                               uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = kind == WorldKind::Tryout ? "TryoutCopy" : "EditCopy";
    desc.kind = kind;
    desc.context = {0x545259434f5059ull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

// WorldSettings(Level마다 하나)를 뺀 Actor 수다.
uint32 CountActors(World& world) noexcept {
    uint32 count = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        count += world.With<WorldSettings>(actor, [](WorldSettings&) noexcept {}) ? 0u : 1u;
    });
    return count;
}

uint32 CountLevels(World& world) noexcept {
    uint32 count = 0;
    world.ForEachLevel([&](ObjectHandle) noexcept { ++count; });
    return count;
}

// 편집 레벨: 저장 fixture Actor 셋(각 SaveComponent, 첫 Actor에 EditorOnly Component, 첫 Actor의
// target = 둘째 Actor), 복제 제외 필드 Actor 하나, EditorOnly Actor 하나. guids에 저장 Actor의
// Entity Guid를 만든 순서로 두고, cache에 복제 제외 Actor의 Entity Guid를 둔다.
bool BuildEditLevel(World& edit, ObjectHandle& level, Array<Guid>& guids, Guid& cache) noexcept {
    auto made = edit.CreateLevel("TryoutMain");
    if (!made) {
        return false;
    }

    level = made.Value();
    SpawnParams params;
    params.level = level;
    for (uint32 index = 0; index < CopyActors; ++index) {
        auto actor = edit.SpawnActorDeferred<SaveActor>(params);
        if (!actor || !edit.AddComponent<SaveComponent>(actor.Value()) ||
            !edit.With<SaveActor>(actor.Value(),
                                  [&](SaveActor& value) noexcept {
                                      value.score = static_cast<int32>(index + 1);
                                      return true;
                                  }) ||
            !edit.FinishSpawning(actor.Value()) ||
            !guids.TryPushBack(edit.GetEntityId(actor.Value()))) {
            return false;
        }

        if (index == 0 && !edit.AddComponent<world_fixture::EditorMarkerComponent>(actor.Value())) {
            return false;
        }
    }

    if (!edit.With<SaveActor>(edit.FindActorByEntityId(guids[0]), [&](SaveActor& value) noexcept {
            value.target.entity = guids[1];
            return true;
        })) {
        return false;
    }

    auto cached = edit.SpawnActorDeferred<world_fixture::PrefabCacheActor>(params);
    if (!cached ||
        !edit.With<world_fixture::PrefabCacheActor>(
            cached.Value(),
            [](world_fixture::PrefabCacheActor& value) noexcept {
                value.cached = CachedValue;
                value.kept = KeptValue;
                return true;
            }) ||
        !edit.FinishSpawning(cached.Value())) {
        return false;
    }

    cache = edit.GetEntityId(cached.Value());
    auto marker = edit.SpawnActorDeferred<world_fixture::EditorMarkerActor>(params);
    return marker && edit.FinishSpawning(marker.Value());
}

int32 ScoreOf(World& world, Guid entity) noexcept {
    const ObjectHandle actor = world.FindActorByEntityId(entity);
    int32 score = -1;
    if (!actor.IsNull()) {
        (void)world.With<SaveActor>(actor, [&](SaveActor& value) noexcept {
            score = value.score;
            return true;
        });
    }

    return score;
}

// native 편집 데이터 레벨(40.8절): 저장 Actor 하나(native payload Component·EditorOnly Component)와
// EditorOnly Actor 하나(native payload Component — 쿠킹이 Actor째 빼므로 노드가 아니다). payload에
// 저장 Actor의 payload Component를 둔다.
struct NativeLevel {
    ObjectHandle level{};
    ObjectHandle payload{};
    ObjectHandle strippedPayload{};
    // EditorOnly Actor의 같은 레벨 entityGuid다(노드에 없어야 한다).
    Guid strippedEntity{};
};

bool SetPayload(World& world, ObjectHandle component, Span<const uint8> bytes,
                ErrorCode failWrite = ErrorCode::None) noexcept {
    auto set =
        world.With<NativePayloadComponent>(component, [&](NativePayloadComponent& value) noexcept {
            value.failWrite = failWrite;
            value.payload.Clear();
            return value.payload.TryAppend(bytes);
        });
    return set.IsOk();
}

bool BuildNativeLevel(World& edit, Span<const uint8> bytes, NativeLevel& out) noexcept {
    auto made = edit.CreateLevel("TryoutNative");
    if (!made) {
        return false;
    }

    out.level = made.Value();
    SpawnParams params;
    params.level = out.level;
    auto actor = edit.SpawnActorDeferred<SaveActor>(params);
    if (!actor) {
        return false;
    }

    auto payload = edit.AddComponent<NativePayloadComponent>(actor.Value());
    if (!payload || !edit.AddComponent<world_fixture::EditorMarkerComponent>(actor.Value()) ||
        !SetPayload(edit, payload.Value(), bytes) || !edit.FinishSpawning(actor.Value())) {
        return false;
    }

    out.payload = payload.Value();
    auto marker = edit.SpawnActorDeferred<world_fixture::EditorMarkerActor>(params);
    if (!marker) {
        return false;
    }

    auto stripped = edit.AddComponent<NativePayloadComponent>(marker.Value());
    if (!stripped || !SetPayload(edit, stripped.Value(), bytes) ||
        !edit.FinishSpawning(marker.Value())) {
        return false;
    }

    out.strippedPayload = stripped.Value();
    auto entity = edit.With<Actor>(marker.Value(),
                                   [](Actor& value) noexcept { return value.GetEntityGuid(); });
    if (!entity) {
        return false;
    }

    out.strippedEntity = entity.Value();
    return true;
}

// 노드 고르기 시험 레벨이다(40.8절 4): hook 있는 Actor 하나와, hook 있는 Inner 셋(inner 참조 —
// 실림, editorInner EditorOnly 참조로만 — 쿠킹 구성이 따라가지 않음, 참조 없음 — 본문에 없음)을 단
// Component를 가진 Actor 하나.
struct NodeLevel {
    ObjectHandle level{};
    ObjectHandle hookActor{};
    ObjectHandle component{};
    ObjectHandle inner{};
    ObjectHandle editorInner{};
    ObjectHandle loose{};
    RootRef<NativePayloadObject> roots[3];
};

// 노드 고르기 시험 레벨의 payload다.
constexpr uint8 HookActorBytes[] = {7, 8};
constexpr uint8 InnerBytes[] = {9};
constexpr uint8 HiddenBytes[] = {4, 4};

bool SetObjectPayload(World& world, ObjectHandle object, Span<const uint8> bytes) noexcept {
    auto set = world.With<NativePayloadObject>(object, [&](NativePayloadObject& value) noexcept {
        value.payload.Clear();
        return value.payload.TryAppend(bytes);
    });
    return set.IsOk();
}

bool BuildNodeLevel(World& edit, NodeLevel& out) noexcept {
    auto made = edit.CreateLevel("TryoutNodes");
    if (!made) {
        return false;
    }

    out.level = made.Value();
    SpawnParams params;
    params.level = out.level;
    auto hook = edit.SpawnActorDeferred<NativePayloadActor>(params);
    if (!hook) {
        return false;
    }

    auto filled =
        edit.With<NativePayloadActor>(hook.Value(), [](NativePayloadActor& value) noexcept {
            return value.payload.TryAppend(
                Span<const uint8>(HookActorBytes, sizeof(HookActorBytes)));
        });
    if (!filled || !edit.FinishSpawning(hook.Value())) {
        return false;
    }

    out.hookActor = hook.Value();
    auto holder = edit.SpawnActorDeferred<SaveActor>(params);
    if (!holder) {
        return false;
    }

    auto component = edit.AddComponent<NativeInnerComponent>(holder.Value());
    if (!component || !edit.FinishSpawning(holder.Value())) {
        return false;
    }

    out.component = component.Value();
    const StringView names[] = {"Inner", "EditorInner", "Loose"};
    ObjectHandle* handles[] = {&out.inner, &out.editorInner, &out.loose};
    const Span<const uint8> payloads[] = {Span<const uint8>(InnerBytes, sizeof(InnerBytes)),
                                          Span<const uint8>(HiddenBytes, sizeof(HiddenBytes)),
                                          Span<const uint8>(HiddenBytes, sizeof(HiddenBytes))};
    for (usize index = 0; index < 3; ++index) {
        auto object = edit.Objects().NewObject<NativePayloadObject>(
            edit.Access(), ObjectTypeIdOf<NativePayloadObject>(), out.component, names[index]);
        if (!object) {
            return false;
        }

        *handles[index] = object.Value().Handle();
        out.roots[index] = Move(object.Value());
        if (!SetObjectPayload(edit, *handles[index], payloads[index])) {
            return false;
        }
    }

    auto linked =
        edit.With<NativeInnerComponent>(out.component, [&](NativeInnerComponent& value) noexcept {
            auto set =
                edit.Objects().SetReference(edit.Access(), out.component, value.inner, out.inner);
            if (set) {
                set = edit.Objects().SetReference(edit.Access(), out.component, value.editorInner,
                                                  out.editorInner);
            }

            return set;
        });
    return linked.IsOk();
}

// Tryout 쪽 hook 객체(Actor 또는 Inner)의 payload와 read hook 수다.
template <class T>
bool ReadNodePayload(World& tryout, const EntityRef& ref, ObjectHandle level, Array<uint8>& payload,
                     uint32& reads) noexcept {
    const ObjectHandle node = tryout.Resolve(ref, level);
    auto read = tryout.With<T>(node, [&](T& value) noexcept {
        reads = value.reads;
        return payload.TryAppend(value.payload.View());
    });
    return read.IsOk();
}

// Tryout 쪽 payload Component의 상태다.
struct TryoutPayload {
    bool found = false;
    Array<uint8> payload;
    uint32 reads = 0;
    bool readWhileRegistered = true;
    bool registered = false;
    NativeEditDataPurpose purpose = NativeEditDataPurpose::Undo;

    explicit TryoutPayload(Allocator& allocator) noexcept : payload(allocator) {
    }
};

void ReadTryoutPayload(World& tryout, const EntityRef& ref, ObjectHandle level,
                       TryoutPayload& out) noexcept {
    const ObjectHandle component = tryout.Resolve(ref, level);
    auto read =
        tryout.With<NativePayloadComponent>(component, [&](NativePayloadComponent& value) noexcept {
            out.found = true;
            (void)out.payload.TryAppend(value.payload.View());
            out.reads = value.reads;
            out.readWhileRegistered = value.readWhileRegistered;
            out.registered = value.IsRegistered();
            out.purpose = value.readPurpose;
        });
    out.found = out.found && read.IsOk();
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// PrepareTryoutLevel → (주 Level이면 예약) → AdoptPreparedTryoutLevel로 나눠 편입한다(40.20절
// TRP1).
bool AdoptInSteps(Allocator& allocator, World& tryout, const TryoutLevelBody& body,
                  TryoutLevelAdoption& report) noexcept {
    auto prepared = PrepareTryoutLevel(allocator, tryout, body, report, nullptr);
    if (!prepared) {
        return false;
    }

    if (prepared.Value().IsMain() && !tryout.ReserveMainLevel(prepared.Value().Level())) {
        return false;
    }

    return static_cast<bool>(AdoptPreparedTryoutLevel(tryout, Move(prepared.Value()), report));
}

// 나눈 편입과 한 번 편입의 결과 칸이 같은지다(Level handle은 World마다 달라 뺀다).
bool SameAdoptionCounts(const TryoutLevelAdoption& left,
                        const TryoutLevelAdoption& right) noexcept {
    return left.removedActors == right.removedActors &&
           left.removedComponents == right.removedComponents &&
           left.nativeDataNodes == right.nativeDataNodes &&
           left.nativeDataError == right.nativeDataError &&
           left.adopted.actors == right.adopted.actors &&
           left.adopted.failedActors == right.adopted.failedActors &&
           left.adopted.droppedEntries == right.adopted.droppedEntries &&
           left.adopted.failedPlacements == right.adopted.failedPlacements &&
           left.adopted.orphanedReferences == right.adopted.orphanedReferences;
}

} // namespace

TEST(TryoutLevelCopy_CopiesAcrossTypeRegistries) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TryoutTypes tryoutTypes(true);
    REQUIRE(tryoutTypes.registered);

    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 1);
    REQUIRE(edit.Get() != nullptr);
    ObjectHandle level{};
    Array<Guid> guids(env.allocator);
    Guid cache{};
    REQUIRE(BuildEditLevel(*edit, level, guids, cache));
    const uint32 editActors = CountActors(*edit);
    CHECK(editActors == CopyActors + 2);

    // 저장하지 않은 편집도 복제에 들어간다(디스크가 아니라 편집 World에서 읽는다).
    REQUIRE(
        edit->With<SaveActor>(edit->FindActorByEntityId(guids[0]), [](SaveActor& value) noexcept {
            value.score = UnsavedScore;
            return true;
        }));

    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level, body));
    // 본문은 편집 Level의 WorldSettings도 담는다.
    CHECK(body.actorCount == CopyActors + 3);
    CHECK(!body.bytes.IsEmpty());

    UniquePtr<World> tryout =
        MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 2);
    REQUIRE(tryout.Get() != nullptr);
    const uint32 tryoutLevels = CountLevels(*tryout);
    AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
    auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, &code);
    REQUIRE(adopted);
    CHECK(code == AssetDiagnosticCode::None);
    CHECK(adopted.Value().removedActors == 1);
    CHECK(adopted.Value().removedComponents == 1);
    CHECK(adopted.Value().adopted.actors == CopyActors + 2);
    CHECK(adopted.Value().adopted.failedActors == 0);
    CHECK(CountActors(*tryout) == CopyActors + 1);
    CHECK(CountLevels(*tryout) == tryoutLevels + 1);

    // Entity Guid 유지(WE-D4)와 값 복사.
    CHECK(ScoreOf(*tryout, guids[0]) == UnsavedScore);
    for (uint32 index = 1; index < CopyActors; ++index) {
        CHECK(ScoreOf(*tryout, guids[index]) == static_cast<int32>(index + 1));
    }

    // SoftEntityId 값도 옮긴다(같은 Guid — Tryout World에서 풀린다).
    Guid target{};
    CHECK(tryout->With<SaveActor>(tryout->FindActorByEntityId(guids[0]),
                                  [&](SaveActor& value) noexcept {
                                      target = value.target.entity;
                                      return true;
                                  }));
    CHECK(target == guids[1]);
    CHECK(!tryout->FindActorByEntityId(target).IsNull());

    // DuplicateTransient는 생성자 값, 나머지는 원본 값이다(ReflectionExtensions 9.1절).
    int32 cachedCopy = -1;
    int32 keptCopy = -1;
    CHECK(tryout->With<world_fixture::PrefabCacheActor>(
        tryout->FindActorByEntityId(cache), [&](world_fixture::PrefabCacheActor& value) noexcept {
            cachedCopy = value.cached;
            keptCopy = value.kept;
            return true;
        }));
    CHECK(cachedCopy == 0);
    CHECK(keptCopy == KeptValue);

    // 같은 본문을 다시 편입하면 같은 Entity ID라 AlreadyExists이고 Actor가 늘지 않는다.
    const uint32 afterFirst = CountActors(*tryout);
    CHECK(AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(CountActors(*tryout) == afterFirst);

    // 편집 World는 그대로다.
    CHECK(CountActors(*edit) == editActors);
    CHECK(ScoreOf(*edit, guids[0]) == UnsavedScore);

    REQUIRE(tryout->Shutdown());
    REQUIRE(edit->Shutdown());
}

// 플레이어마다 본문 하나를 준다. 사본은 원본과 같고, 원본을 넘긴 뒤에도 그대로다.
TEST(TryoutLevelCopy_CopiesTheBody) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 1);
    REQUIRE(edit.Get() != nullptr);
    ObjectHandle level{};
    Array<Guid> guids(env.allocator);
    Guid cache{};
    REQUIRE(BuildEditLevel(*edit, level, guids, cache));
    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level, body));
    body.levelInstanceGuid = Guid{7, 9};
    REQUIRE(body.placedSources.TryPushBack(AssetId{Guid{3, 4}}));
    body.streaming.enabled = true;
    StreamingActorDescriptor row(env.allocator);
    row.entity = guids[0];
    REQUIRE(row.runtimeGrid.TryAssign("Far") && row.references.TryPushBack(guids[1]));
    REQUIRE(body.streaming.descriptors.TryPushBack(Move(row)));

    TryoutLevelBody copy(env.allocator);
    // 앞에 든 것은 남지 않는다.
    REQUIRE(copy.classTypes.TryPushBack(TypeId{}) && copy.nativeData.TryEmplaceBack(env.allocator));
    REQUIRE(CopyTryoutLevelBody(body, copy));
    CHECK(copy.level == body.level && copy.levelInstanceGuid == body.levelInstanceGuid);
    CHECK(copy.main == body.main && copy.actorCount == body.actorCount);
    CHECK(copy.bytes == body.bytes && copy.classTypes == body.classTypes);
    CHECK(copy.placedSources == body.placedSources);
    CHECK(copy.types.Size() == body.types.Size());
    CHECK(copy.subobjects.Size() == body.subobjects.Size());
    CHECK(copy.nativeData.Size() == body.nativeData.Size());
    CHECK(copy.nativeNodes.Size() == body.nativeNodes.Size());
    CHECK(copy.streaming.enabled && copy.streaming.hooks == body.streaming.hooks);
    REQUIRE(copy.streaming.descriptors.Size() == 1);
    body.streaming.descriptors.Clear();
    const StreamingActorDescriptor& copied = copy.streaming.descriptors[0];
    CHECK(copied.entity == guids[0] && copied.runtimeGrid.View() == "Far");
    CHECK(copied.references.Size() == 1 && copied.references[0] == guids[1]);

    // 시험이 지어낸 스트리밍 행은 레벨과 맞지 않으므로 빼고 편입한다.
    copy.streaming.Clear();
    TryoutTypes tryoutTypes(true);
    REQUIRE(tryoutTypes.registered);
    UniquePtr<World> tryout = MakeCopyWorld(env.allocator, tryoutTypes.types, WorldKind::Tryout, 2);
    REQUIRE(tryout.Get() != nullptr);
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    CHECK(AdoptTryoutLevel(env.allocator, *tryout, copy, &code));
    CHECK(tryout->Shutdown());
    CHECK(edit->Shutdown());
}

// Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.2절 T5a: 레벨 Transform으로 옮긴 편집 Level을
// 복제하면 본문은 레벨 좌표로 쓰이고 body.levelTransform이 그 Transform을 담아, Tryout에서도 편집
// World와 같은 자리에 놓인다(편집 World 값은 그대로다).
// 사본의 클래스 목록은 본문 타입과, 본문에 객체가 없어도 값이 고른 클래스다(TypeId 순·중복 없음).
TEST(TryoutLevelCopy_ListsClassTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 1);
    REQUIRE(edit.Get() != nullptr);
    ObjectHandle level{};
    Array<Guid> guids(env.allocator);
    Guid cache{};
    REQUIRE(BuildEditLevel(*edit, level, guids, cache));
    const TypeId picked = GeneratedType<Actor>::Id();
    REQUIRE(edit->With<WorldSettings>(edit->LevelWorldSettings(level),
                                      [picked](WorldSettings& value) noexcept {
                                          value.directorOverride = ClassRef<Actor>(picked);
                                      }));
    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level, body));
    bool listed = false;
    for (usize index = 0; index < body.classTypes.Size(); ++index) {
        listed = listed || body.classTypes[index] == picked;
        CHECK(index == 0 || GuidLess(body.classTypes[index - 1], body.classTypes[index]));
    }

    CHECK(listed);
    CHECK(body.classTypes.Size() == body.types.Size() + 1);
    for (const WorldBodyType& row : body.types) {
        CHECK(!(row.type == picked));
    }
}

TEST(TryoutLevelCopy_KeepsLevelTransform) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TryoutTypes tryoutTypes(true);
    REQUIRE(tryoutTypes.registered);
    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 3);
    REQUIRE(edit.Get() != nullptr);

    // 원본 Level: root SceneComponent (100, 0, 0)인 Actor 하나. 저장했다가 (500, 0, 0)으로 옮겨
    // 레벨 인스턴스로 편입한다.
    auto source = edit->CreateLevel("TryoutMovedSource");
    REQUIRE(source);
    SpawnParams params;
    params.level = source.Value();
    auto holder = edit->SpawnActor<Actor>(params);
    REQUIRE(holder);
    auto root = edit->AddComponent<SceneComponent>(holder.Value());
    REQUIRE(root);
    REQUIRE(edit->With<Actor>(holder.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(root.Value());
    }));
    REQUIRE(edit->With<SceneComponent>(root.Value(), [](SceneComponent& c) noexcept {
        return c.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0));
    }));
    auto bytes = SaveObjectGraph(env.allocator, edit->Objects(), edit->Access(), source.Value());
    REQUIRE(bytes);
    auto permit = edit->BeginExternalCreation();
    REQUIRE(permit);
    ObjectGraphLoadOptions loadOptions;
    loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(env.allocator, edit->Objects(), env.types, edit->Access(),
                                  bytes.Value().View(), loadOptions);
    REQUIRE(loaded);
    const ObjectHandle level = loaded.Value().Handle();
    LevelAdoptOptions options;
    options.levelInstanceGuid = Guid{0x54524d56ull, 1};
    options.levelTransform.translation = Vec3d(500.0, 0.0, 0.0);
    auto adopted = edit->AdoptLevel(Move(loaded.Value()), Move(options));
    permit.Value().Release();
    REQUIRE(adopted);
    ObjectHandle movedActor{};
    REQUIRE(edit->With<Level>(level, [&](Level& value) noexcept {
        for (const ObjectHandle actor : value.Actors()) {
            auto rooted = edit->With<Actor>(
                actor, [](Actor& each) noexcept { return !each.RootComponent().IsNull(); });
            const bool settings =
                static_cast<bool>(edit->With<WorldSettings>(actor, [](WorldSettings&) noexcept {}));
            if (rooted && rooted.Value() && !settings) {
                movedActor = actor;
            }
        }
    }));
    REQUIRE(!movedActor.IsNull());
    const Guid entity = edit->GetEntityId(movedActor);

    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level, body));
    CHECK(body.levelTransform.translation == Vec3d(500.0, 0.0, 0.0));
    CHECK(body.levelInstanceGuid == (Guid{0x54524d56ull, 1}));

    UniquePtr<World> tryout =
        MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 4);
    REQUIRE(tryout.Get() != nullptr);
    auto copied = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr);
    REQUIRE(copied);
    auto copiedTransform = tryout->GetLevelTransform(copied.Value().adopted.level);
    REQUIRE(copiedTransform);
    CHECK(copiedTransform.Value().translation == Vec3d(500.0, 0.0, 0.0));
    const ObjectHandle copy = tryout->FindActorByEntityId(entity);
    REQUIRE(!copy.IsNull());
    Vec3d copyLocation;
    ObjectHandle copyRoot{};
    REQUIRE(tryout->With<Actor>(copy,
                                [&](Actor& actor) noexcept { copyRoot = actor.RootComponent(); }));
    REQUIRE(tryout->With<SceneComponent>(
        copyRoot, [&](SceneComponent& c) noexcept { copyLocation = c.WorldLocation(); }));
    CHECK(copyLocation == Vec3d(600.0, 0.0, 0.0));
    // 편집 World 값은 그대로다(인코딩이 되돌린다).
    ObjectHandle editRoot{};
    REQUIRE(edit->With<Actor>(movedActor,
                              [&](Actor& actor) noexcept { editRoot = actor.RootComponent(); }));
    REQUIRE(edit->With<SceneComponent>(editRoot, [](SceneComponent& c) noexcept {
        CHECK(c.RelativeLocation() == Vec3d(600.0, 0.0, 0.0));
    }));

    REQUIRE(tryout->Shutdown());
    REQUIRE(edit->Shutdown());
}

TEST(TryoutLevelCopy_FailuresLeaveNoLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));

    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 3);
    REQUIRE(edit.Get() != nullptr);
    ObjectHandle level{};
    Array<Guid> guids(env.allocator);
    Guid cache{};
    REQUIRE(BuildEditLevel(*edit, level, guids, cache));
    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level, body));

    // 편집 World가 아니면 쓰지 않는다.
    {
        TryoutTypes tryoutTypes(true);
        REQUIRE(tryoutTypes.registered);
        UniquePtr<World> game =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Game, 4);
        REQUIRE(game.Get() != nullptr);
        const uint32 levels = CountLevels(*game);
        TryoutLevelBody wrong(env.allocator);
        CHECK(EncodeLevelForTryout(env.allocator, *game, level, wrong).Error() ==
              ErrorCode::InvalidArgument);
        // Tryout World가 아니면 편입하지 않는다.
        CHECK(AdoptTryoutLevel(tryoutTypes.allocator, *game, body, nullptr).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(CountLevels(*game) == levels);
        REQUIRE(game->Shutdown());
    }

    // 한쪽 Registry에만 있는 타입(fixture 모듈이 없는 Tryout Engine)은 NotFound다.
    {
        TryoutTypes missing(false);
        REQUIRE(missing.registered);
        UniquePtr<World> tryout =
            MakeCopyWorld(missing.allocator, missing.types, WorldKind::Tryout, 5);
        REQUIRE(tryout.Get() != nullptr);
        const uint32 levels = CountLevels(*tryout);
        CHECK(AdoptTryoutLevel(missing.allocator, *tryout, body, nullptr).Error() ==
              ErrorCode::NotFound);
        CHECK(CountLevels(*tryout) == levels);
        CHECK(CountActors(*tryout) == 0);
        REQUIRE(tryout->Shutdown());
    }

    // 손상 본문은 편입하지 않는다.
    {
        TryoutTypes tryoutTypes(true);
        REQUIRE(tryoutTypes.registered);
        UniquePtr<World> tryout =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 6);
        REQUIRE(tryout.Get() != nullptr);
        const uint32 levels = CountLevels(*tryout);
        TryoutLevelBody corrupt(env.allocator);
        corrupt.level = body.level;
        REQUIRE(corrupt.bytes.TryAppend(body.bytes.View()));
        REQUIRE(corrupt.types.TryAppend(body.types.View()));
        REQUIRE(corrupt.subobjects.TryAppend(body.subobjects.View()));
        REQUIRE(corrupt.bytes.TryResize(corrupt.bytes.Size() / 2));
        AssetDiagnosticCode corruptCode = AssetDiagnosticCode::None;
        CHECK(AdoptTryoutLevel(tryoutTypes.allocator, *tryout, corrupt, &corruptCode).Error() ==
              ErrorCode::CorruptData);
        CHECK(corruptCode == AssetDiagnosticCode::CorruptPackage);
        CHECK(CountLevels(*tryout) == levels);
        CHECK(CountActors(*tryout) == 0);
        REQUIRE(tryout->Shutdown());
    }

    REQUIRE(edit->Shutdown());
}

// prepare·편입 나눔(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.20절 TRP1): 나눈 두 함수의
// 결과가 같은 본문을 다른 Tryout World에 한 번에 편입한 것과 같고, 준비 뒤 주 예약이면 유효
// WorldSettings가 복제 본문의 것이며, 준비만 하고 버리면 예약이 풀리고 Level이 남지 않는다(GC 뒤
// handle이 풀리지 않는다). Prepare는 report의 모든 칸을 먼저 비운다. Tryout World가 아니면
// InvalidArgument이고 report는 빈다. 빈 준비·다른 World의 준비의 편입은 InvalidArgument다.
TEST(TryoutLevelCopy_PrepareThenAdopt) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TryoutTypes tryoutTypes(true);
    REQUIRE(tryoutTypes.registered);

    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 14);
    REQUIRE(edit.Get() != nullptr);
    ObjectHandle level{};
    Array<Guid> guids(env.allocator);
    Guid cache{};
    REQUIRE(BuildEditLevel(*edit, level, guids, cache));
    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level, body));
    // CreateLevel은 주 Level을 정하지 않으므로 Encode 결과는 main=false다. 맵 열기 prepare의 주
    // 편입(예약 포함)을 보려고 참으로 둔다.
    CHECK(!body.main);
    body.main = true;

    // 버린 준비: 예약이 풀리고 Level이 남지 않는다.
    {
        UniquePtr<World> tryout =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 15);
        REQUIRE(tryout.Get() != nullptr);
        const uint32 levels = CountLevels(*tryout);
        ObjectHandle dropped{};
        {
            TryoutLevelAdoption report;
            auto prepared =
                PrepareTryoutLevel(tryoutTypes.allocator, *tryout, body, report, nullptr);
            REQUIRE(prepared);
            dropped = prepared.Value().Level();
            REQUIRE(tryout->ReserveMainLevel(dropped));
            CHECK(tryout->ReservedMainLevel() == dropped);
        }

        CHECK(tryout->ReservedMainLevel().IsNull());
        CHECK(tryout->MainLevel().IsNull());
        CHECK(CountLevels(*tryout) == levels);
        CHECK(CountActors(*tryout) == 0);
        REQUIRE(tryout->Objects().Collect(tryout->Access()));
        CHECK(!tryout->Objects().Resolve<Object>(tryout->Access(), dropped).IsOk());
        REQUIRE(tryout->Shutdown());
    }

    // 견줄 기준: 같은 본문을 다른 Tryout World에 한 번에 편입한 결과다.
    UniquePtr<World> reference =
        MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 18);
    REQUIRE(reference.Get() != nullptr);
    auto whole = AdoptTryoutLevel(tryoutTypes.allocator, *reference, body, nullptr);
    REQUIRE(whole);
    CHECK(reference->MainLevel() == whole.Value().adopted.level);

    // 준비 → 예약(유효 WorldSettings는 복제 본문의 것) → 편입.
    UniquePtr<World> tryout =
        MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 16);
    REQUIRE(tryout.Get() != nullptr);
    const uint32 tryoutLevels = CountLevels(*tryout);
    const ObjectHandle persistentSettings = tryout->WorldSettingsActor();
    // Prepare가 모든 칸을 먼저 비우는지 보려고 성공 경로에서 덮어쓰지 않는 칸도 더럽혀 둔다.
    TryoutLevelAdoption report;
    report.removedActors = DirtyReportValue;
    report.adopted.actors = DirtyReportValue;
    report.adopted.failedPlacements = DirtyReportValue;
    report.nativeDataNodes = DirtyReportValue;
    report.nativeDataError = ErrorCode::CorruptData;
    AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
    auto prepared = PrepareTryoutLevel(tryoutTypes.allocator, *tryout, body, report, &code);
    REQUIRE(prepared);
    CHECK(code == AssetDiagnosticCode::None);
    CHECK(prepared.Value().IsMain());
    CHECK(report.removedActors == whole.Value().removedActors);
    CHECK(report.removedComponents == whole.Value().removedComponents);
    CHECK(report.nativeDataNodes == 0);
    CHECK(report.nativeDataError == ErrorCode::None);
    CHECK(report.adopted.level.IsNull());
    CHECK(report.adopted.actors == 0);
    CHECK(report.adopted.failedPlacements == 0);
    CHECK(CountLevels(*tryout) == tryoutLevels);
    const ObjectHandle prepareLevel = prepared.Value().Level();
    CHECK(tryout->WorldSettingsActor() == persistentSettings);
    REQUIRE(tryout->ReserveMainLevel(prepareLevel));
    const ObjectHandle mapSettings = tryout->WorldSettingsActor();
    CHECK(!mapSettings.IsNull());
    CHECK(mapSettings != persistentSettings);

    // 다른 Tryout World의 준비는 InvalidArgument이고 prepared·report·예약은 그대로다.
    CHECK(AdoptPreparedTryoutLevel(*reference, Move(prepared.Value()), report).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(prepared.Value().IsValid());
    CHECK(report.adopted.level.IsNull());
    CHECK(tryout->ReservedMainLevel() == prepareLevel);

    REQUIRE(AdoptPreparedTryoutLevel(*tryout, Move(prepared.Value()), report));
    CHECK(!prepared.Value().IsValid());
    CHECK(report.adopted.level == prepareLevel);
    CHECK(SameAdoptionCounts(report, whole.Value()));
    CHECK(report.adopted.actors == CopyActors + 2);
    CHECK(report.adopted.failedActors == 0);
    CHECK(tryout->MainLevel() == prepareLevel);
    CHECK(tryout->ReservedMainLevel().IsNull());
    CHECK(tryout->WorldSettingsActor() == mapSettings);
    CHECK(tryout->LevelWorldSettings(prepareLevel) == mapSettings);
    CHECK(CountActors(*tryout) == CopyActors + 1);
    CHECK(CountActors(*tryout) == CountActors(*reference));
    CHECK(CountLevels(*tryout) == tryoutLevels + 1);
    CHECK(ScoreOf(*tryout, guids[1]) == 2);

    // 빈 준비(이미 편입한 것)는 InvalidArgument이고 report는 그대로다.
    CHECK(AdoptPreparedTryoutLevel(*tryout, Move(prepared.Value()), report).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(report.adopted.level == prepareLevel);
    REQUIRE(tryout->Shutdown());
    REQUIRE(reference->Shutdown());

    // Tryout World가 아니면 InvalidArgument이고 report는 빈다.
    UniquePtr<World> game =
        MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Game, 17);
    REQUIRE(game.Get() != nullptr);
    TryoutLevelAdoption wrong;
    wrong.removedActors = DirtyReportValue;
    CHECK(PrepareTryoutLevel(tryoutTypes.allocator, *game, body, wrong, nullptr).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(wrong.removedActors == 0);
    REQUIRE(game->Shutdown());
    REQUIRE(edit->Shutdown());
}

// native 편집 데이터(40.8절): 본문 Actor 아래 hook 객체만 노드이고(EditorOnly Actor 아래는 빠짐),
// Tryout World에서 등록 전에 용도 Tryout으로 읽혀 payload가 그대로다. 노드가 없는 레벨은
// 블록·노드가 빈다. 읽기 실패 형은 편입은 되고 nativeDataError CorruptData·payload 빈 상태, 쓰기
// 실패 형은 Encode 실패(본문이 빈다).
TEST(TryoutLevelCopy_CarriesNativeEditData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TryoutTypes tryoutTypes(true);
    REQUIRE(tryoutTypes.registered);
    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 7);
    REQUIRE(edit.Get() != nullptr);

    // native 노드가 없는 레벨.
    {
        ObjectHandle level{};
        Array<Guid> guids(env.allocator);
        Guid cache{};
        REQUIRE(BuildEditLevel(*edit, level, guids, cache));
        REQUIRE(SyncLevelsForTryout(*edit));
        TryoutLevelBody body(env.allocator);
        REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level, body));
        CHECK(body.nativeData.IsEmpty() && body.nativeNodes.IsEmpty());
        UniquePtr<World> tryout =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 8);
        REQUIRE(tryout.Get() != nullptr);
        auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr);
        REQUIRE(adopted);
        CHECK(adopted.Value().nativeDataNodes == 0);
        CHECK(adopted.Value().nativeDataError == ErrorCode::None);
        REQUIRE(tryout->Shutdown());
    }

    const uint8 bytes[] = {3, 1, 4, 1, 5};
    NativeLevel native;
    REQUIRE(BuildNativeLevel(*edit, bytes, native));
    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, native.level, body));
    REQUIRE(body.nativeNodes.Size() == 1);
    CHECK(!body.nativeData.IsEmpty());
    // EditorOnly Actor 아래 payload는 노드가 아니다(쿠킹이 Actor째 뺀다).
    CHECK(native.strippedEntity != Guid{});
    for (const EntityRef& ref : body.nativeNodes) {
        CHECK(ref.entity != native.strippedEntity);
    }
    {
        UniquePtr<World> tryout =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 9);
        REQUIRE(tryout.Get() != nullptr);
        auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr);
        REQUIRE(adopted);
        CHECK(adopted.Value().removedActors == 1);
        CHECK(adopted.Value().nativeDataNodes == 1);
        CHECK(adopted.Value().nativeDataError == ErrorCode::None);
        TryoutPayload copied(tryoutTypes.allocator);
        ReadTryoutPayload(*tryout, body.nativeNodes[0], adopted.Value().adopted.level, copied);
        CHECK(copied.found);
        CHECK(SameBytes(copied.payload.View(), bytes));
        CHECK(copied.reads == 1 && !copied.readWhileRegistered && copied.registered);
        CHECK(copied.purpose == NativeEditDataPurpose::Tryout);

        // 나눈 편입(40.20절 TRP1)도 native 노드 수·첫 오류·payload가 같다.
        UniquePtr<World> steps =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 19);
        REQUIRE(steps.Get() != nullptr);
        TryoutLevelAdoption report;
        REQUIRE(AdoptInSteps(tryoutTypes.allocator, *steps, body, report));
        CHECK(SameAdoptionCounts(report, adopted.Value()));
        TryoutPayload stepped(tryoutTypes.allocator);
        ReadTryoutPayload(*steps, body.nativeNodes[0], report.adopted.level, stepped);
        CHECK(stepped.found);
        CHECK(SameBytes(stepped.payload.View(), bytes));
        CHECK(stepped.reads == 1 && !stepped.readWhileRegistered && stepped.registered);
        REQUIRE(steps->Shutdown());
        REQUIRE(tryout->Shutdown());
    }

    // 읽기 실패 형(poison): 편입은 되고 첫 오류가 결과에 남는다.
    const uint8 poisoned[] = {world_fixture::NativePayloadPoison, 2};
    REQUIRE(SetPayload(*edit, native.payload, poisoned));
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, native.level, body));
    {
        UniquePtr<World> tryout =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 10);
        REQUIRE(tryout.Get() != nullptr);
        auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr);
        REQUIRE(adopted);
        CHECK(adopted.Value().nativeDataError == ErrorCode::CorruptData);
        TryoutPayload copied(tryoutTypes.allocator);
        ReadTryoutPayload(*tryout, body.nativeNodes[0], adopted.Value().adopted.level, copied);
        CHECK(copied.found && copied.payload.IsEmpty() && copied.reads == 1);

        // 나눈 편입도 같은 첫 오류다.
        UniquePtr<World> steps =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 20);
        REQUIRE(steps.Get() != nullptr);
        TryoutLevelAdoption report;
        REQUIRE(AdoptInSteps(tryoutTypes.allocator, *steps, body, report));
        CHECK(report.nativeDataError == ErrorCode::CorruptData);
        CHECK(SameAdoptionCounts(report, adopted.Value()));
        REQUIRE(steps->Shutdown());
        REQUIRE(tryout->Shutdown());
    }

    // 쓰기 실패 형: Encode가 실패하고 본문이 빈다.
    REQUIRE(SetPayload(*edit, native.payload, bytes, ErrorCode::OutOfMemory));
    CHECK(EncodeLevelForTryout(env.allocator, *edit, native.level, body).Error() ==
          ErrorCode::OutOfMemory);
    CHECK(body.bytes.IsEmpty() && body.nativeData.IsEmpty() && body.nativeNodes.IsEmpty());
    REQUIRE(edit->Shutdown());
}

// 노드 고르기(40.8절 4 개정 9): 노드는 Tryout에 실리는 본문 노드다 — hook 있는 Actor 자신(빈
// 경로)과 참조로 닿는 Inner(Component 아래 다단 경로)가 본문 노드 순서로 실리고, EditorOnly
// 필드로만 닿는 Inner와 참조 없는 Inner는 노드가 아니다. 본문의 노드 경로가 어긋나면 그 노드만
// NotFound이고 다른 노드는 읽힌다.
TEST(TryoutLevelCopy_NativeNodesFollowTheBody) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TryoutTypes tryoutTypes(true);
    REQUIRE(tryoutTypes.registered);
    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 11);
    REQUIRE(edit.Get() != nullptr);

    NodeLevel nodes;
    REQUIRE(BuildNodeLevel(*edit, nodes));
    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, nodes.level, body));
    REQUIRE(body.nativeNodes.Size() == 2);
    // 본문 노드 순서: Level의 Actor(hook Actor 먼저) 다음에 Component의 Inner다.
    CHECK(edit->Resolve(body.nativeNodes[0], nodes.level) == nodes.hookActor);
    CHECK(body.nativeNodes[0].subPath.View().IsEmpty());
    CHECK(edit->Resolve(body.nativeNodes[1], nodes.level) == nodes.inner);
    // 다단 경로는 조각마다 이름 하나다(Component 이름 + "." + Inner 이름 — MakeEntityRef).
    String expected(env.allocator);
    REQUIRE(edit->Objects().GetName(edit->Access(), nodes.component, expected));
    REQUIRE(expected.TryAppend(World::EntityRefPathSeparator));
    REQUIRE(expected.TryAppend(StringView("Inner")));
    CHECK(body.nativeNodes[1].subPath.View() == expected.View());

    {
        UniquePtr<World> tryout =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 12);
        REQUIRE(tryout.Get() != nullptr);
        auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr);
        REQUIRE(adopted);
        CHECK(adopted.Value().nativeDataNodes == 2);
        CHECK(adopted.Value().nativeDataError == ErrorCode::None);
        const ObjectHandle level = adopted.Value().adopted.level;
        Array<uint8> actorPayload(tryoutTypes.allocator);
        uint32 actorReads = 0;
        REQUIRE(ReadNodePayload<NativePayloadActor>(*tryout, body.nativeNodes[0], level,
                                                    actorPayload, actorReads));
        CHECK(actorReads == 1);
        CHECK(SameBytes(actorPayload.View(),
                        Span<const uint8>(HookActorBytes, sizeof(HookActorBytes))));
        Array<uint8> innerPayload(tryoutTypes.allocator);
        uint32 innerReads = 0;
        REQUIRE(ReadNodePayload<NativePayloadObject>(*tryout, body.nativeNodes[1], level,
                                                     innerPayload, innerReads));
        CHECK(innerReads == 1);
        CHECK(SameBytes(innerPayload.View(), Span<const uint8>(InnerBytes, sizeof(InnerBytes))));
        REQUIRE(tryout->Shutdown());
    }

    // 본문의 둘째 노드 경로를 바꾼다: 그 노드만 NotFound이고 첫 노드는 읽힌다.
    body.nativeNodes[1].subPath.Clear();
    REQUIRE(body.nativeNodes[1].subPath.TryAppend(StringView("Missing")));
    {
        UniquePtr<World> tryout =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 13);
        REQUIRE(tryout.Get() != nullptr);
        auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr);
        REQUIRE(adopted);
        CHECK(adopted.Value().nativeDataNodes == 2);
        CHECK(adopted.Value().nativeDataError == ErrorCode::NotFound);
        Array<uint8> actorPayload(tryoutTypes.allocator);
        uint32 actorReads = 0;
        REQUIRE(ReadNodePayload<NativePayloadActor>(
            *tryout, body.nativeNodes[0], adopted.Value().adopted.level, actorPayload, actorReads));
        CHECK(actorReads == 1);
        CHECK(SameBytes(actorPayload.View(),
                        Span<const uint8>(HookActorBytes, sizeof(HookActorBytes))));
        REQUIRE(tryout->Shutdown());
    }

    // 시험이 쥔 root를 놓아야 편집 World가 닫힌다.
    for (RootRef<NativePayloadObject>& root : nodes.roots) {
        root.Reset();
    }

    REQUIRE(edit->Shutdown());
}

// Sparks binder(LevelPackage 3.7절 LP8b1, ScriptRuntime 54.3절 — TypeRegistry에 건다): Encode는
// native 노드 확인 다시 쓰기의 임시 Registry에만 묶고(노드 후보가 없으면 부르지 않음), Adopt는 편집
// 본문 다시 쓰기의 임시 Registry에 묶는다 — 둘 다 Bind·Release 한 번, World Registry가 아님, 그때
// 객체 0, 같은 Registry. Bind 실패는 그 오류이고 Release가 없다: Encode는 본문이 비고, Adopt는 진단
// None·Level·Actor가 남지 않는다. 오류를 지우면 다음 호출이 다시 묶고 푼다.
TEST(TryoutLevelCopy_BindsScriptRegistries) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TryoutTypes tryoutTypes(true);
    REQUIRE(tryoutTypes.registered);
    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 14);
    REQUIRE(edit.Get() != nullptr);

    // native 노드가 없는 레벨: Encode에 임시 Registry가 없어 부르지 않는다.
    TryoutLevelBody plain(env.allocator);
    {
        RecordingRegistryBinder plainBinder;
        HungRegistryBinder hung(env.types, plainBinder);
        REQUIRE(hung.ready);
        ObjectHandle level{};
        Array<Guid> guids(env.allocator);
        Guid cache{};
        REQUIRE(BuildEditLevel(*edit, level, guids, cache));
        REQUIRE(SyncLevelsForTryout(*edit));
        REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level, plain));
        CHECK(plain.nativeNodes.IsEmpty());
        CHECK(plainBinder.binds == 0u && plainBinder.releases == 0u);
    }

    const uint8 bytes[] = {2, 7, 1, 8};
    NativeLevel native;
    REQUIRE(BuildNativeLevel(*edit, bytes, native));
    REQUIRE(SyncLevelsForTryout(*edit));

    // 편집 쪽: native 노드 확인 다시 쓰기에 Bind·Release 한 번.
    RecordingRegistryBinder editBinder;
    TryoutLevelBody body(env.allocator);
    {
        HungRegistryBinder hung(env.types, editBinder);
        REQUIRE(hung.ready);
        REQUIRE(EncodeLevelForTryout(env.allocator, *edit, native.level, body));
    }

    REQUIRE(body.nativeNodes.Size() == 1);
    CHECK(editBinder.binds == 1u && editBinder.releases == 1u);
    CHECK(editBinder.bindRegistry != nullptr);
    CHECK(editBinder.bindRegistry != &edit->Objects());
    // 편집 쪽 임시 Registry는 편집 World의 TypeRegistry다.
    CHECK(editBinder.bindTypes == &edit->Objects().Types());
    CHECK(editBinder.bindLiveObjects == 0u && editBinder.releaseLiveObjects == 0u);
    CHECK(editBinder.releaseMatches && !editBinder.bound && !editBinder.nested);

    // Tryout 쪽: 편집 본문 다시 쓰기에 Bind·Release 한 번, 편입은 그대로 된다.
    {
        UniquePtr<World> tryout =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 15);
        REQUIRE(tryout.Get() != nullptr);
        RecordingRegistryBinder tryoutBinder;
        HungRegistryBinder hung(tryoutTypes.types, tryoutBinder);
        REQUIRE(hung.ready);
        AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
        auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, &code);
        REQUIRE(adopted);
        CHECK(code == AssetDiagnosticCode::None);
        CHECK(adopted.Value().nativeDataError == ErrorCode::None);
        CHECK(tryoutBinder.binds == 1u && tryoutBinder.releases == 1u);
        CHECK(tryoutBinder.bindRegistry != nullptr);
        CHECK(tryoutBinder.bindRegistry != &tryout->Objects());
        // Tryout 쪽 임시 Registry는 Tryout Engine의 TypeRegistry다(편집기 binder가 아니라 그 Engine
        // session이 묶어야 한다 — 3.7절 LP8b).
        CHECK(tryoutBinder.bindTypes == &tryoutTypes.types);
        CHECK(tryoutBinder.bindTypes != editBinder.bindTypes);
        CHECK(tryoutBinder.bindLiveObjects == 0u && tryoutBinder.releaseLiveObjects == 0u);
        CHECK(tryoutBinder.releaseMatches && !tryoutBinder.bound && !tryoutBinder.nested);
        REQUIRE(tryout->Shutdown());
    }

    // 편집 쪽 Bind 실패: 그 오류, 본문이 비고 Release가 없다. 오류를 지우면 다시 묶고 푼다.
    RecordingRegistryBinder failingEdit;
    failingEdit.bindError = ErrorCode::Busy;
    HungRegistryBinder hungEdit(env.types, failingEdit);
    REQUIRE(hungEdit.ready);
    TryoutLevelBody failed(env.allocator);
    CHECK(EncodeLevelForTryout(env.allocator, *edit, native.level, failed).Error() ==
          ErrorCode::Busy);
    CHECK(failed.bytes.IsEmpty() && failed.nativeData.IsEmpty() && failed.nativeNodes.IsEmpty());
    CHECK(failingEdit.binds == 1u && failingEdit.releases == 0u);
    failingEdit.bindError = ErrorCode::None;
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, native.level, failed));
    CHECK(failingEdit.binds == 2u && failingEdit.releases == 1u);
    CHECK(!failed.bytes.IsEmpty() && failed.nativeNodes.Size() == 1);

    // Tryout 쪽 Bind 실패: 그 오류·진단 None, Level·Actor가 남지 않고 Release가 없다. 오류를
    // 지우면 다음 편입이 다시 묶고 푼다.
    {
        UniquePtr<World> tryout =
            MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 16);
        REQUIRE(tryout.Get() != nullptr);
        const uint32 levels = CountLevels(*tryout);
        RecordingRegistryBinder failingTryout;
        failingTryout.bindError = ErrorCode::Busy;
        HungRegistryBinder hung(tryoutTypes.types, failingTryout);
        REQUIRE(hung.ready);
        AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
        CHECK(AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, &code).Error() ==
              ErrorCode::Busy);
        CHECK(code == AssetDiagnosticCode::None);
        CHECK(CountLevels(*tryout) == levels);
        CHECK(CountActors(*tryout) == 0);
        CHECK(failingTryout.binds == 1u && failingTryout.releases == 0u);
        failingTryout.bindError = ErrorCode::None;
        REQUIRE(AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr));
        CHECK(failingTryout.binds == 2u && failingTryout.releases == 1u);
        CHECK(CountLevels(*tryout) == levels + 1);
        REQUIRE(tryout->Shutdown());
    }

    REQUIRE(edit->Shutdown());
}

// 레벨 스크립트도 복제한다(Docs/Design/LevelScript 11.8절): Tryout 사본의 GetLevelScript는 사본
// Level 안의 Actor(같은 Entity Guid, 편집 World의 것과 다른 객체)이고 깨어 있으며, 같은 Level을
// 가리키는 SoftEntityId 값은 그대로 옮긴다. 편집 World의 것은 그대로다. 다른 entity를 가리키는 레벨
// 스크립트 값은 복제 전 저장 검증(EditorSave)이 InvalidArgument로 막는다.
TEST(LevelScript_TryoutCopyRebindsInsideCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TryoutTypes tryoutTypes(true);
    REQUIRE(tryoutTypes.registered);

    UniquePtr<World> edit = MakeCopyWorld(env.allocator, env.types, WorldKind::Editor, 31);
    REQUIRE(edit.Get() != nullptr);
    auto made = edit->CreateLevel("TryoutScript");
    REQUIRE(made);
    const ObjectHandle level = made.Value();
    SpawnParams params;
    params.level = level;
    auto actor = edit->SpawnActor<SaveActor>(params);
    REQUIRE(actor);
    const Guid actorEntity = edit->GetEntityId(actor.Value());
    auto script = edit->SetLevelScript(level, ClassRef<LevelScript>::Of<LinkedLevelScript>());
    REQUIRE(script);
    const Guid scriptEntity = edit->GetEntityId(script.Value());
    REQUIRE(edit->With<LinkedLevelScript>(script.Value(), [&](LinkedLevelScript& value) noexcept {
        value.target.entity = actorEntity;
        return true;
    }));

    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(env.allocator);
    REQUIRE(EncodeLevelForTryout(env.allocator, *edit, level, body));
    UniquePtr<World> tryout =
        MakeCopyWorld(tryoutTypes.allocator, tryoutTypes.types, WorldKind::Tryout, 32);
    REQUIRE(tryout.Get() != nullptr);
    auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr);
    REQUIRE(adopted);
    const ObjectHandle copyLevel = adopted.Value().adopted.level;
    const ObjectHandle copyScript = tryout->GetLevelScript(copyLevel);
    REQUIRE(!copyScript.IsNull());
    CHECK(copyScript != script.Value());
    CHECK(tryout->FindActorByEntityId(scriptEntity) == copyScript);
    auto owner = tryout->GetActorLevel(copyScript);
    CHECK(owner && owner.Value() == copyLevel);
    auto state = tryout->GetActorState(copyScript);
    CHECK(state && state.Value() == ActorState::Initialized);
    Guid target{};
    CHECK(tryout->With<LinkedLevelScript>(copyScript, [&](LinkedLevelScript& value) noexcept {
        target = value.target.entity;
        return true;
    }));
    CHECK(target == actorEntity);
    CHECK(!tryout->FindActorByEntityId(target).IsNull());
    CHECK(edit->GetLevelScript(level) == script.Value());

    // 다른 entity를 가리키면 복제하지 않는다.
    REQUIRE(edit->With<LinkedLevelScript>(script.Value(), [](LinkedLevelScript& value) noexcept {
        value.target.entity = ForeignEntity;
        return true;
    }));
    TryoutLevelBody rejected(env.allocator);
    CHECK(EncodeLevelForTryout(env.allocator, *edit, level, rejected).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rejected.bytes.IsEmpty());

    REQUIRE(tryout->Shutdown());
    REQUIRE(edit->Shutdown());
}

} // namespace tryout_level_copy_tests_file
