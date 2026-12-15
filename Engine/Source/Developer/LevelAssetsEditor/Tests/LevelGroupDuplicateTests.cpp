#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <ContentHashing/DeriveGuid.h>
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

// 레벨 묶음 복제의 다른 레벨 값 시험이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G9
// PA1f3c2): First와 Second가 서로의 Actor를 가리키는 두 레벨을 한 묶음으로 복제하면 두 사본 값과
// entityLevels 행이 서로의 사본 Actor를 가리킨다. 지운 Actor를 가리키는 낡은 행은 그대로다.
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

// level의 entityLevels에 (entity, target) 행이 있는지다.
bool HasRow(const LevelAsset& level, Guid entity, uint64 target) noexcept {
    for (const LevelEntityLevel& row : level.entityLevels) {
        if (row.entity == entity && row.level.asset == FixedId(target)) {
            return true;
        }
    }

    return false;
}

// 행이 (high, low) 순인지다.
bool RowsSorted(const LevelAsset& level) noexcept {
    for (usize index = 1; index < level.entityLevels.Size(); ++index) {
        const Guid& left = level.entityLevels[index - 1].entity;
        const Guid& right = level.entityLevels[index].entity;
        const bool less = left.high != right.high ? left.high < right.high : left.low < right.low;
        if (!less) {
            return false;
        }
    }

    return true;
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

} // namespace

// First Actor a가 Second Actor b를, b가 a를 가리키고(순환) First Actor stale이 Second에서 지운
// Actor gone을 가리킨다(First의 낡은 행). Second를 먼저 복제해도 두 사본 값·행이 서로의 사본
// Actor이고, 낡은 행·값은 그대로다(미해결 경고 아님). Second 기록이 사본 Actor Entity와 맞는다.
// 묶음 bulk 읽기 길이 없으면 First 복제가 NotFound이고 사본이 없다.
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
    auto firstPath = ParseLogicalPath(env.allocator, "/Game/Maps/First");
    auto secondPath = ParseLogicalPath(env.allocator, "/Game/Maps/Second");
    REQUIRE(firstPath && secondPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, firstPath.Value(), FixedId(FirstId)));
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, secondPath.Value(), FixedId(SecondId)));

    Guid aEntity{};
    Guid bEntity{};
    Guid goneEntity{};
    {
        UniquePtr<World> world = MakeCrossLevelWorld(env, 1);
        REQUIRE(world.Get() != nullptr);
        auto first = OpenLevel(env.allocator, set, *world, FixedId(FirstId));
        auto second = OpenLevel(env.allocator, set, *world, FixedId(SecondId));
        REQUIRE(first && second);
        SpawnParams inFirst;
        inFirst.level = first.Value().level;
        SpawnParams inSecond;
        inSecond.level = second.Value().level;
        auto a = world->SpawnActor<SaveActor>(inFirst);
        auto stale = world->SpawnActor<SaveActor>(inFirst);
        auto b = world->SpawnActor<SaveActor>(inSecond);
        auto gone = world->SpawnActor<SaveActor>(inSecond);
        REQUIRE(a && stale && b && gone);
        aEntity = world->GetEntityId(a.Value());
        bEntity = world->GetEntityId(b.Value());
        goneEntity = world->GetEntityId(gone.Value());
        REQUIRE(world->With<SaveActor>(a.Value(), [&](SaveActor& actor) noexcept {
            actor.target.entity = bEntity;
            return true;
        }));
        REQUIRE(world->With<SaveActor>(stale.Value(), [&](SaveActor& actor) noexcept {
            actor.target.entity = goneEntity;
            return true;
        }));
        REQUIRE(world->With<SaveActor>(b.Value(), [&](SaveActor& actor) noexcept {
            actor.target.entity = aEntity;
            return true;
        }));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, first.Value().level, FixedId(FirstId)));
        REQUIRE(
            SaveLevel(env.allocator, set, lock, *world, second.Value().level, FixedId(SecondId)));
        // gone을 지우고 Second만 다시 저장한다 — First의 gone 행은 낡는다.
        REQUIRE(world->DestroyActor(gone.Value()));
        REQUIRE(world->Settle());
        REQUIRE(
            SaveLevel(env.allocator, set, lock, *world, second.Value().level, FixedId(SecondId)));
        REQUIRE(world->Shutdown());
    }

    {
        const LevelAsset* first = CrossLevelAsset(set, FirstId);
        REQUIRE(first != nullptr);
        CHECK(first->entityLevels.Size() == 2);
        CHECK(HasRow(*first, bEntity, SecondId) && HasRow(*first, goneEntity, SecondId));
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
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(FirstCopyId).value, aEntity);
    const Guid bCopy =
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(SecondCopyId).value, bEntity);
    {
        // Second 기록: b → b 사본, 지운 gone은 없다.
        auto found = group.Record(FixedId(SecondId), LevelDuplicateRecordKind);
        REQUIRE(found);
        const auto& record = static_cast<const LevelDuplicateRecord&>(*found.Value());
        CHECK(record.entities.Size() == 1);
        bool mapsB = false;
        for (const EntityRemap& entry : record.entities) {
            mapsB = mapsB || (entry.from == bEntity && entry.to == bCopy);
            CHECK(entry.from != goneEntity);
        }

        CHECK(mapsB);
    }

    {
        const LevelAsset* first = CrossLevelAsset(set, FirstCopyId);
        const LevelAsset* second = CrossLevelAsset(set, SecondCopyId);
        REQUIRE(first != nullptr && second != nullptr);
        CHECK(first->entityLevels.Size() == 2 && RowsSorted(*first));
        CHECK(HasRow(*first, bCopy, SecondCopyId) && HasRow(*first, goneEntity, SecondCopyId));
        CHECK(second->entityLevels.Size() == 1 && HasRow(*second, aCopy, FirstCopyId));
    }

    {
        UniquePtr<World> world = MakeCrossLevelWorld(env, 2);
        REQUIRE(world.Get() != nullptr);
        auto first = OpenLevel(env.allocator, set, *world, FixedId(FirstCopyId));
        auto second = OpenLevel(env.allocator, set, *world, FixedId(SecondCopyId));
        REQUIRE(first && second);
        const ObjectHandle a = world->FindActorByEntityId(aCopy);
        const ObjectHandle b = world->FindActorByEntityId(bCopy);
        REQUIRE(!a.IsNull() && !b.IsNull());
        CHECK(TargetOf(*world, a) == bCopy && TargetOf(*world, b) == aCopy);
        auto aLevel = world->GetActorLevel(a);
        auto bLevel = world->GetActorLevel(b);
        CHECK(aLevel && aLevel.Value() == first.Value().level);
        CHECK(bLevel && bLevel.Value() == second.Value().level);
        auto stale = world->With<Level>(first.Value().level, [&](Level& value) noexcept {
            for (const ObjectHandle actor : value.Actors()) {
                if (actor != a) {
                    return actor;
                }
            }

            return ObjectHandle{};
        });
        REQUIRE(stale && !stale.Value().IsNull());
        CHECK(TargetOf(*world, stale.Value()) == goneEntity);
        REQUIRE(world->Shutdown());
    }

    // 묶음 bulk 읽기 길이 없으면 Second 기록을 셀 수 없어 First 복제가 NotFound이고 사본이 없다.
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
        auto refused =
            set.Duplicate(FixedId(FirstId), loosePath.Value(), FixedId(FirstLooseId),
                          Span<const PackageAssetRemap>(loose), lock, nullptr, nullptr, &unread);
        REQUIRE(!refused);
        CHECK(refused.Error() == ErrorCode::NotFound);
        CHECK(!project.index.FindById(FixedId(FirstLooseId)));
    }
}

} // namespace level_group_duplicate_tests_file
