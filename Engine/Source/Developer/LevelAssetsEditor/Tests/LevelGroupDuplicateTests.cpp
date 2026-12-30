#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelDuplicateRecord.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 레벨 묶음 복제의 다른 레벨 값 시험이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G9
// PA1f3c2): First와 Second가 서로의 Actor를 가리키는 두 레벨을 한 묶음으로 복제하면 두 사본 값과
// entityLevels 행이 서로의 사본 Actor를 가리킨다. 지운 Actor를 가리키는 낡은 행과 묶음 밖 레벨
// 행은 entity가 그대로다.
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::SaveActor;
namespace level_group_duplicate_tests_file {

namespace {

constexpr uint64 FirstId = 5420;
constexpr uint64 SecondId = 5421;
constexpr uint64 FirstCopyId = 5422;
constexpr uint64 SecondCopyId = 5423;
constexpr uint64 FirstLooseId = 5424;
constexpr uint64 SecondLooseId = 5425;
constexpr uint64 OutsideId = 5426;

// 고정 Entity ID다. 행은 (high, low) 순이므로 b(1)·outside(2)·gone(3) 순으로 저장되고, 사본에서
// b가 DeriveGuid 값(high가 큰 값)으로 바뀌면 outside·gone 뒤로 간다(다시 정렬 길을 결정적으로
// 지난다).
constexpr Guid AEntity{0x4100000000000000ull, 0xa1};
constexpr Guid StaleEntity{0x4200000000000000ull, 0xa2};
constexpr Guid FarEntity{0x4300000000000000ull, 0xa3};
constexpr Guid BEntity{1, 0xb1};
constexpr Guid OutsideEntity{2, 0xc1};
constexpr Guid GoneEntity{3, 0xb2};
// 레벨 기록 hook이 모르는 kind다.
constexpr Guid UnknownRecordKind{0x4c4744554e4b4e4full, 1};

UniquePtr<World> MakeCrossLevelWorld(AssetEnv& env, uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = "LevelGroupDuplicate";
    desc.kind = WorldKind::Editor;
    desc.context = {0x4c4744ull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

// 묶음 원본 찾기다(세션과 같은 꼴 — 열린 패키지의 대표 객체).
Result<ObjectHandle> FindCrossLevelSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

// 묶음 원본 bulk 읽기다(세션과 같은 꼴 — 열린 패키지의 저장소).
Result<Span<const uint8>> ReadCrossLevelBulk(void* user, AssetId original,
                                             const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

// 열린 id 레벨 패키지의 LevelAsset이다(열지 못하면 null).
const LevelAsset* CrossLevelAsset(EditorPackageSet& set, uint64 id) noexcept {
    auto package = set.Open(FixedId(id));
    if (!package) {
        return nullptr;
    }

    auto representative = set.Registry().FindChild(set.Access(), package.Value(), StringView());
    return representative ? Pointer<LevelAsset>(set.Registry(), representative.Value()) : nullptr;
}

// level의 index번째 행이 (entity, target)인지다.
bool RowIs(const LevelAsset& level, usize index, Guid entity, uint64 target) noexcept {
    return index < level.entityLevels.Size() && level.entityLevels[index].entity == entity &&
           level.entityLevels[index].level.asset == FixedId(target);
}

// actor의 SaveActor target Entity다(읽지 못하면 빈 Guid).
Guid TargetOf(World& world, ObjectHandle actor) noexcept {
    Guid target{};
    (void)world.With<SaveActor>(actor, [&](SaveActor& value) noexcept {
        target = value.target.entity;
        return true;
    });
    return target;
}

bool NoDuplicateWarning(Span<const EditorWarning> warnings) noexcept {
    for (const EditorWarning& warning : warnings) {
        if (warning.kind == EditorWarningKind::DuplicateWarning) {
            return false;
        }
    }

    return true;
}

// level에 entity Actor를 spawn하고 target을 가리키게 한다(실패하면 null).
ObjectHandle SpawnPointing(World& world, ObjectHandle level, Guid entity, Guid target) noexcept {
    SpawnParams params;
    params.level = level;
    params.entityGuid = entity;
    auto actor = world.SpawnActor<SaveActor>(params);
    if (!actor || !world
                       .With<SaveActor>(actor.Value(),
                                        [&](SaveActor& value) noexcept {
                                            value.target.entity = target;
                                            return true;
                                        })
                       .IsOk()) {
        return ObjectHandle{};
    }

    return actor.Value();
}

// 메시지에 needle이 든 로그 수를 센다.
class CrossLevelLogCounter final : public RuntimeLogSink {
public:
    explicit CrossLevelLogCounter(const char* text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize bytes = strlen(needle);
        const StringView text = event.message;
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    const char* needle = nullptr;
    uint32 count = 0;
};

// 시험 구간 동안 로그를 두 needle로 센다.
struct CrossLevelLogs {
    CrossLevelLogs(const char* first, const char* second) noexcept
        : record(first), duplicate(second), logs(logAllocator, Config()), installed(logs) {
        started =
            logs.Start().IsOk() && logs.AddSink(record).IsOk() && logs.AddSink(duplicate).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    CrossLevelLogCounter record;
    CrossLevelLogCounter duplicate;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

} // namespace

// First Actor a가 Second Actor b를, b가 a를 가리키고(순환) First Actor stale이 Second에서 지운
// Actor gone을, far가 묶음 밖 Outside Actor를 가리킨다. Second를 먼저 복제해도 두 사본 값·행이
// 서로의 사본 Actor이고, 낡은 행·묶음 밖 행은 entity가 그대로다(미해결 경고 아님). 바꾼 행은 다시
// 정렬하고 원본 First 메모리 행은 그대로다. Second 기록이 사본 Actor Entity와 맞고 모르는 kind는
// NotFound다. 묶음 bulk 읽기 길이 없으면 First 복제가 NotFound(Error 로그 둘)이고 사본이 없다.
TEST(LevelEditing_GroupDuplicateCrossLevelCycle) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-group-cross-level");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.Rebuild());
    AssetTypeHookTable hooks(env.allocator, env.types);
    auto registration = RegisterLevelAssetHooks(hooks);
    REQUIRE(registration);
    EditorPackageSetConfig config = Config(env, project);
    config.hooks = &hooks;
    EditorPackageSet set(env.allocator, config);
    REQUIRE(set.Initialize());
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(project.layout, 0));
    struct Made {
        uint64 id;
        const char* path;
    };
    const Made levels[] = {{FirstId, "/Game/Maps/First"},
                           {SecondId, "/Game/Maps/Second"},
                           {OutsideId, "/Game/Maps/Outside"}};
    for (const Made& made : levels) {
        auto logical = ParseLogicalPath(env.allocator, made.path);
        REQUIRE(logical);
        REQUIRE(NewLevelAsset(env.allocator, set, env.types, logical.Value(), FixedId(made.id)));
    }

    {
        UniquePtr<World> world = MakeCrossLevelWorld(env, 1);
        REQUIRE(world.Get() != nullptr);
        auto first = OpenLevel(env.allocator, set, *world, FixedId(FirstId));
        auto second = OpenLevel(env.allocator, set, *world, FixedId(SecondId), nullptr, false);
        auto outside = OpenLevel(env.allocator, set, *world, FixedId(OutsideId), nullptr, false);
        REQUIRE(first && second && outside);
        const ObjectHandle firstLevel = first.Value().level;
        const ObjectHandle secondLevel = second.Value().level;
        REQUIRE(!SpawnPointing(*world, firstLevel, AEntity, BEntity).IsNull());
        REQUIRE(!SpawnPointing(*world, firstLevel, StaleEntity, GoneEntity).IsNull());
        REQUIRE(!SpawnPointing(*world, firstLevel, FarEntity, OutsideEntity).IsNull());
        REQUIRE(!SpawnPointing(*world, secondLevel, BEntity, AEntity).IsNull());
        const ObjectHandle gone = SpawnPointing(*world, secondLevel, GoneEntity, Guid{});
        REQUIRE(!gone.IsNull());
        REQUIRE(!SpawnPointing(*world, outside.Value().level, OutsideEntity, Guid{}).IsNull());
        REQUIRE(
            SaveLevel(env.allocator, set, lock, *world, outside.Value().level, FixedId(OutsideId)));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, firstLevel, FixedId(FirstId)));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, secondLevel, FixedId(SecondId)));
        // gone을 지우고 Second만 다시 저장한다 — First의 gone 행은 낡는다.
        REQUIRE(world->DestroyActor(gone));
        REQUIRE(world->Settle());
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, secondLevel, FixedId(SecondId)));
        REQUIRE(world->Shutdown());
    }

    {
        const LevelAsset* first = CrossLevelAsset(set, FirstId);
        REQUIRE(first != nullptr);
        REQUIRE(first->entityLevels.Size() == 3);
        CHECK(RowIs(*first, 0, BEntity, SecondId) && RowIs(*first, 1, OutsideEntity, OutsideId) &&
              RowIs(*first, 2, GoneEntity, SecondId));
    }

    PackageAssetRemap table[] = {{FixedId(FirstId), FixedId(FirstCopyId)},
                                 {FixedId(SecondId), FixedId(SecondCopyId)}};
    if (GuidLess(table[1].from.value, table[0].from.value)) {
        const PackageAssetRemap held = table[0];
        table[0] = table[1];
        table[1] = held;
    }

    const ObjectAccessContext setAccess = set.Access();
    AssetDuplicateGroup group(env.allocator, set.Registry(), setAccess, hooks, table,
                              &FindCrossLevelSource, &set, &ReadCrossLevelBulk);
    auto firstCopy = ParseLogicalPath(env.allocator, "/Game/Kit/First");
    auto secondCopy = ParseLogicalPath(env.allocator, "/Game/Kit/Second");
    REQUIRE(firstCopy && secondCopy);
    Array<EditorWarning> secondWarnings(env.allocator);
    Array<EditorWarning> firstWarnings(env.allocator);
    REQUIRE(set.Duplicate(FixedId(SecondId), secondCopy.Value(), FixedId(SecondCopyId),
                          Span<const PackageAssetRemap>(table), lock, &secondWarnings, nullptr,
                          &group));
    REQUIRE(set.Duplicate(FixedId(FirstId), firstCopy.Value(), FixedId(FirstCopyId),
                          Span<const PackageAssetRemap>(table), lock, &firstWarnings, nullptr,
                          &group));
    CHECK(NoDuplicateWarning(secondWarnings.View()));
    CHECK(NoDuplicateWarning(firstWarnings.View()));

    const Guid aCopy =
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(FirstCopyId).value, AEntity);
    const Guid bCopy =
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(SecondCopyId).value, BEntity);
    // b 사본이 묶음 밖·낡은 행 뒤로 간다(다시 정렬 길의 전제).
    REQUIRE(bCopy.high > GoneEntity.high);
    {
        // Second 기록: b → b 사본과 Second의 WorldSettings(Docs/Design/WorldSettings 4.1절 — 복제
        // 레벨의 것도 새 Entity Guid), 지운 gone은 없다. 모르는 kind는 NotFound다.
        auto found = group.Record(FixedId(SecondId), LevelDuplicateRecordKind);
        REQUIRE(found);
        const auto& record = static_cast<const LevelDuplicateRecord&>(*found.Value());
        REQUIRE(record.entities.Size() == 2);
        uint32 mappedB = 0;
        for (const auto& entity : record.entities) {
            CHECK(entity.from != GoneEntity);
            if (entity.from == BEntity) {
                mappedB += entity.to == bCopy ? 1u : 0u;
            }
        }

        CHECK(mappedB == 1);
        auto unknown = group.Record(FixedId(SecondId), UnknownRecordKind);
        REQUIRE(!unknown);
        CHECK(unknown.Error() == ErrorCode::NotFound);
    }

    {
        const LevelAsset* first = CrossLevelAsset(set, FirstCopyId);
        const LevelAsset* second = CrossLevelAsset(set, SecondCopyId);
        REQUIRE(first != nullptr && second != nullptr);
        REQUIRE(first->entityLevels.Size() == 3);
        CHECK(RowIs(*first, 0, OutsideEntity, OutsideId));
        CHECK(RowIs(*first, 1, GoneEntity, SecondCopyId));
        CHECK(RowIs(*first, 2, bCopy, SecondCopyId));
        REQUIRE(second->entityLevels.Size() == 1);
        CHECK(RowIs(*second, 0, aCopy, FirstCopyId));
        // 원본 First의 메모리 행은 쓰기 뒤 되돌아왔다.
        const LevelAsset* original = CrossLevelAsset(set, FirstId);
        REQUIRE(original != nullptr);
        REQUIRE(original->entityLevels.Size() == 3);
        CHECK(RowIs(*original, 0, BEntity, SecondId) &&
              RowIs(*original, 1, OutsideEntity, OutsideId) &&
              RowIs(*original, 2, GoneEntity, SecondId));
    }

    {
        UniquePtr<World> world = MakeCrossLevelWorld(env, 2);
        REQUIRE(world.Get() != nullptr);
        auto first = OpenLevel(env.allocator, set, *world, FixedId(FirstCopyId));
        auto second = OpenLevel(env.allocator, set, *world, FixedId(SecondCopyId), nullptr, false);
        REQUIRE(first && second);
        const ObjectHandle a = world->FindActorByEntityId(aCopy);
        const ObjectHandle b = world->FindActorByEntityId(bCopy);
        REQUIRE(!a.IsNull() && !b.IsNull());
        CHECK(TargetOf(*world, a) == bCopy && TargetOf(*world, b) == aCopy);
        auto aLevel = world->GetActorLevel(a);
        auto bLevel = world->GetActorLevel(b);
        CHECK(aLevel && aLevel.Value() == first.Value().level);
        CHECK(bLevel && bLevel.Value() == second.Value().level);
        const Guid copyValue = FixedId(FirstCopyId).value;
        const ObjectHandle stale = world->FindActorByEntityId(
            DeriveGuid(World::DuplicatedEntityDomain, copyValue, StaleEntity));
        const ObjectHandle far = world->FindActorByEntityId(
            DeriveGuid(World::DuplicatedEntityDomain, copyValue, FarEntity));
        REQUIRE(!stale.IsNull() && !far.IsNull());
        CHECK(TargetOf(*world, stale) == GoneEntity);
        CHECK(TargetOf(*world, far) == OutsideEntity);
        REQUIRE(world->Shutdown());
    }

    // 묶음 bulk 읽기 길이 없으면 Second 기록을 셀 수 없어 First 복제가 NotFound이고 사본이 없다
    // (기록 hook과 복제 hook이 Error 로그를 하나씩 남긴다).
    {
        PackageAssetRemap loose[] = {{FixedId(FirstId), FixedId(FirstLooseId)},
                                     {FixedId(SecondId), FixedId(SecondLooseId)}};
        if (GuidLess(loose[1].from.value, loose[0].from.value)) {
            const PackageAssetRemap held = loose[0];
            loose[0] = loose[1];
            loose[1] = held;
        }

        AssetDuplicateGroup unread(env.allocator, set.Registry(), setAccess, hooks, loose,
                                   &FindCrossLevelSource, &set, nullptr);
        auto loosePath = ParseLogicalPath(env.allocator, "/Game/Kit/FirstLoose");
        REQUIRE(loosePath);
        CrossLevelLogs logs("Level duplicate record for copy",
                            "could not read the group record of level");
        REQUIRE(logs.started);
        auto refused =
            set.Duplicate(FixedId(FirstId), loosePath.Value(), FixedId(FirstLooseId),
                          Span<const PackageAssetRemap>(loose), lock, nullptr, nullptr, &unread);
        REQUIRE(!refused);
        CHECK(refused.Error() == ErrorCode::NotFound);
        CHECK(!project.index.FindById(FixedId(FirstLooseId)));
        logs.Pump();
        CHECK(logs.record.count == 1 && logs.duplicate.count == 1);
    }
}

} // namespace level_group_duplicate_tests_file
