#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "RecordingNavigation.h"

#include <Base/Compiler.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <AssetRuntime/DuplicatedTextId.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <Localization/Text.h>
#include <Platform/Fatal.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/DuplicateTextFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 편집기 레벨 저장·열기 시험이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.2절 LP3, 4.4절 LP6):
// 빈 레벨 두 개(Other·Main)를 새로 만들어 편집 World에 열고 Actor를 더해 저장한다. Main의 Actor는
// 일반 에셋 Base(Hard — assetReferences), 색인에 없는 에셋(경고·목록 밖), Other Actor의 Entity
// ID(entityLevels 행 — 대상 Level의 패키지), 패키지 없는 Level의 Actor Entity ID(대상 미정 —
// 경고)를 가리킨다. 저장한 두 레벨을 다른 편집 World에 열면 Actor 수가 같고 읽기 전용이 아니다.
// 다시 저장하면 대상이 상주하지 않는 값은 이전 행을 이어 쓴다. 읽기 전용 표시한 패키지는 저장이
// 거부한다.
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::PrefabSoftActor;
using world_fixture::SaveActor;
namespace level_editing_tests_file {

namespace {

constexpr uint64 OtherId = 5401;
constexpr uint64 MainId = 5402;
constexpr uint64 MissingAssetId = 5499;
constexpr uint64 CopyId = 5403;
constexpr uint64 SecondCopyId = 5404;
constexpr uint64 StaleCopyId = 5405;
constexpr Guid ForeignEntity{0x0f0e0000aa550000ull, 0x42};

UniquePtr<World> MakeEditorWorld(AssetEnv& env, uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = "LevelEditing";
    desc.kind = WorldKind::Editor;
    desc.context = {0x4c4544ull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

bool HasTag(const AssetIndexEntry& entry, StringView key, StringView value) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == key && tag.value.View() == value) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(LevelEditing_SaveOpenRoundTripAndEntityLevels) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("level-editing");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.files.Ready());
    REQUIRE(project.files.AddFile("Base.rasset", sources.base.View()));
    REQUIRE(project.Rebuild());
    AssetTypeHookTable hooks(env.allocator, env.types);
    auto registration = RegisterLevelAssetHooks(hooks);
    REQUIRE(registration);
    EditorPackageSetConfig config = Config(env, project);
    config.hooks = &hooks;
    EditorPackageSet set(env.allocator, config);
    REQUIRE(set.Initialize());
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(project.layout, 0));
    struct NewLevel {
        uint64 id;
        const char* logical;
    };
    const NewLevel levels[] = {{OtherId, "/Game/Maps/Other"}, {MainId, "/Game/Maps/Main"}};
    for (const NewLevel& made : levels) {
        auto path = ParseLogicalPath(env.allocator, made.logical);
        REQUIRE(path);
        REQUIRE(NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(made.id)));
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto basePackage = set.Open(FixedId(BaseId));
    REQUIRE(basePackage);
    auto base = registry.FindChild(access, basePackage.Value(), StringView());
    REQUIRE(base);

    {
        UniquePtr<World> world = MakeEditorWorld(env, 1);
        REQUIRE(world.Get() != nullptr);
        // Other: Actor 하나를 더해 저장한다.
        auto other = OpenLevel(env.allocator, set, *world, FixedId(OtherId));
        REQUIRE(other);
        CHECK(other.Value().actors == 1 && !other.Value().readOnly);
        SpawnParams inOther;
        inOther.level = other.Value().level;
        auto target = world->SpawnActor<SaveActor>(inOther);
        REQUIRE(target);
        const Guid targetEntity = world->GetEntityId(target.Value());
        auto savedOther =
            SaveLevel(env.allocator, set, lock, *world, other.Value().level, FixedId(OtherId));
        REQUIRE(savedOther);
        CHECK(savedOther.Value().actors == 2);

        // 패키지 없는 Level의 Actor다(entityLevels 대상 미정).
        auto loose = world->CreateLevel("Loose");
        REQUIRE(loose);
        SpawnParams inLoose;
        inLoose.level = loose.Value();
        auto looseActor = world->SpawnActor<SaveActor>(inLoose);
        REQUIRE(looseActor);
        const Guid looseEntity = world->GetEntityId(looseActor.Value());

        // Main: Base·없는 에셋·다른 Level 값 둘.
        auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId), nullptr, false);
        REQUIRE(main);
        SpawnParams inMain;
        inMain.level = main.Value().level;
        auto first = world->SpawnActor<SaveActor>(inMain);
        auto second = world->SpawnActor<SaveActor>(inMain);
        REQUIRE(first && second);
        REQUIRE(world->With<SaveActor>(first.Value(), [&](SaveActor& actor) noexcept {
            actor.target.entity = targetEntity;
            return actor.asset.TryAssign(FixedId(BaseId), "").IsOk();
        }));
        REQUIRE(world->With<SaveActor>(second.Value(), [&](SaveActor& actor) noexcept {
            actor.target.entity = looseEntity;
            return actor.asset.TryAssign(FixedId(MissingAssetId), "").IsOk();
        }));
        auto savedMain =
            SaveLevel(env.allocator, set, lock, *world, main.Value().level, FixedId(MainId));
        REQUIRE(savedMain);
        CHECK(savedMain.Value().actors == 3 && savedMain.Value().missingReferences == 1 &&
              savedMain.Value().unresolvedEntityLevels == 1);

        // 저장한 LevelAsset: assetReferences = Base, entityLevels = (target, Other), 태그.
        auto mainPackage = set.Open(FixedId(MainId));
        REQUIRE(mainPackage);
        auto representative = registry.FindChild(access, mainPackage.Value(), StringView());
        REQUIRE(representative);
        const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
        REQUIRE(asset != nullptr);
        CHECK(asset->assetReferences.Size() == 1 && asset->assetReferences[0] == base.Value());
        REQUIRE(asset->entityLevels.Size() == 1);
        CHECK(asset->entityLevels[0].entity == targetEntity &&
              asset->entityLevels[0].level.asset == FixedId(OtherId));
        CHECK(asset->actorCount == 3);
        auto entry = project.index.FindById(FixedId(MainId));
        REQUIRE(entry);
        CHECK(HasTag(*entry.Value(), LevelActorsTagKey, "3"));
        // entityLevels 행의 레벨은 Soft 의존이다(4.4절 — 함께 읽지 않는다), Base는 Hard다.
        bool otherSoft = false;
        bool baseHard = false;
        for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
            otherSoft = otherSoft || (dependency.asset == FixedId(OtherId) &&
                                      dependency.kind == PackageDependencyKind::Soft);
            baseHard = baseHard || (dependency.asset == FixedId(BaseId) &&
                                    dependency.kind == PackageDependencyKind::Hard);
        }

        CHECK(otherSoft && baseHard);
        REQUIRE(world->Shutdown());
    }

    {
        // 다른 편집 World에 Main만 연다: Actor 둘, 읽기 전용 아님. 다시 저장하면 Other가 상주하지
        // 않아도 이전 행을 이어 쓴다(대상 미정은 여전히 하나).
        UniquePtr<World> world = MakeEditorWorld(env, 2);
        REQUIRE(world.Get() != nullptr);
        auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId));
        REQUIRE(main);
        CHECK(main.Value().actors == 3 && !main.Value().readOnly &&
              main.Value().skippedObjects == 0 && main.Value().droppedEntries == 0);
        auto level = world->GetLevelAsset(main.Value().level);
        CHECK(level && level.Value() == FixedId(MainId));
        auto again =
            SaveLevel(env.allocator, set, lock, *world, main.Value().level, FixedId(MainId));
        REQUIRE(again);
        CHECK(again.Value().unresolvedEntityLevels == 1);
        auto mainPackage = set.Open(FixedId(MainId));
        REQUIRE(mainPackage);
        auto representative = registry.FindChild(access, mainPackage.Value(), StringView());
        REQUIRE(representative);
        const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
        REQUIRE(asset != nullptr);
        REQUIRE(asset->entityLevels.Size() == 1);
        CHECK(asset->entityLevels[0].level.asset == FixedId(OtherId));

        // 행 검증(4.4절): 이전 행의 대상이 레벨이 아니면(Base) 저장이 TypeMismatch다.
        {
            struct WrongRow {
                Guid entity;
                AssetId level;
            };
            const WrongRow wrong{asset->entityLevels[0].entity, FixedId(BaseId)};
            auto rewrite = [](ObjectRegistry& owner, const ObjectAccessContext& context,
                              ObjectHandle handle, void* user) noexcept -> Result<void> {
                const WrongRow& row = *static_cast<const WrongRow*>(user);
                auto borrowed = owner.ResolveForWrite<LevelAsset>(context, handle);
                if (!borrowed) {
                    return Result<void>::Failure(borrowed.Error());
                }

                LevelAsset& level = *borrowed.Value().Get().Value();
                return level.entityLevels[0].level.TryAssign(row.level, StringView());
            };
            REQUIRE(set.WriteSaveFields(FixedId(MainId), rewrite, const_cast<WrongRow*>(&wrong)));
            AssetDiagnostic mismatch;
            CHECK(SaveLevel(env.allocator, set, lock, *world, main.Value().level, FixedId(MainId),
                            &mismatch)
                      .Error() == ErrorCode::TypeMismatch);
            CHECK(mismatch.code == AssetDiagnosticCode::TypeMismatch &&
                  mismatch.related == FixedId(BaseId));
        }

        // 다른 레벨 패키지로 편입한 Level은 이 패키지에 덮어쓰지 않는다.
        CHECK(SaveLevel(env.allocator, set, lock, *world, main.Value().level, FixedId(OtherId))
                  .Error() == ErrorCode::InvalidArgument);

        // 읽기 전용 표시한 패키지는 메모리를 바꾸기 전에 저장이 거부한다(NewerVersion).
        REQUIRE(set.MarkReadOnly(FixedId(MainId)));
        AssetDiagnostic failure;
        CHECK(SaveLevel(env.allocator, set, lock, *world, main.Value().level, FixedId(MainId),
                        &failure)
                  .Error() == ErrorCode::Unsupported);
        CHECK(failure.code == AssetDiagnosticCode::NewerVersion);
        CHECK(set.MarkReadOnly(FixedId(MissingAssetId)).Error() == ErrorCode::NotFound);
        REQUIRE(world->Shutdown());
    }
}

// 저장 안전 지점·저장 검증(LP3 — 06-World 6.3·6.4절): 파괴 대기가 있으면 Busy이고(Settle 뒤
// 저장된다), 다른 Level 객체 강한 참조는 CrossLevelReference, EditorOnly root는 EditorOnlyRoot로
// 거부한다(위반마다 Error 로그, detail = 위반 수). 거부한 저장은 패키지를 dirty로 만들지 않는다.
TEST(LevelEditing_SaveChecksSettleAndViolations) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-save-checks");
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
    auto otherPath = ParseLogicalPath(env.allocator, "/Game/Maps/Other");
    auto mainPath = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
    REQUIRE(otherPath && mainPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, otherPath.Value(), FixedId(OtherId)));
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, mainPath.Value(), FixedId(MainId)));

    UniquePtr<World> world = MakeEditorWorld(env, 5);
    REQUIRE(world.Get() != nullptr);
    auto other = OpenLevel(env.allocator, set, *world, FixedId(OtherId));
    auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId), nullptr, false);
    REQUIRE(other && main);
    SpawnParams inOther;
    inOther.level = other.Value().level;
    SpawnParams inMain;
    inMain.level = main.Value().level;
    auto foreign = world->SpawnActor<SaveActor>(inOther);
    auto keep = world->SpawnActor<SaveActor>(inMain);
    auto doomed = world->SpawnActor<SaveActor>(inMain);
    REQUIRE(foreign && keep && doomed);
    const ObjectHandle mainLevel = main.Value().level;
    REQUIRE(SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId)));
    auto clean = [&]() noexcept {
        const EditorPackageInfo* info = set.Find(FixedId(MainId));
        return info != nullptr && !info->dirty;
    };

    // 1. 파괴 대기 — Busy, 정리 뒤 저장.
    REQUIRE(world->DestroyActor(doomed.Value()));
    CHECK(!world->IsSettled());
    AssetDiagnostic busyFailure;
    auto busy =
        SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId), &busyFailure);
    CHECK(!busy && busy.Error() == ErrorCode::Busy);
    CHECK(busyFailure.error == ErrorCode::Busy && busyFailure.asset == FixedId(MainId));
    CHECK(clean());
    REQUIRE(world->Settle());
    auto settled = SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId));
    REQUIRE(settled);
    CHECK(settled.Value().actors == 2);

    // 2. 다른 Level Actor 강한 참조 — CrossLevelReference.
    auto probe = world->AddComponent<world_fixture::ReferenceProbeComponent>(keep.Value());
    REQUIRE(probe);
    auto setStrong = [&](ObjectHandle target) noexcept {
        return world->With<world_fixture::ReferenceProbeComponent>(
            probe.Value(), [&](world_fixture::ReferenceProbeComponent& value) noexcept {
                return world->Objects()
                    .SetReference(world->Access(), probe.Value(), value.strong, target)
                    .IsOk();
            });
    };
    REQUIRE(setStrong(foreign.Value()));
    AssetDiagnostic crossFailure;
    auto crossed =
        SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId), &crossFailure);
    CHECK(!crossed && crossed.Error() == ErrorCode::InvalidArgument);
    CHECK(crossFailure.code == AssetDiagnosticCode::CrossLevelReference);
    CHECK(crossFailure.asset == FixedId(MainId) && crossFailure.detail == 1);
    CHECK(clean());
    REQUIRE(setStrong(ObjectHandle{}));
    CHECK(SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId)));

    // 3. EditorOnly root — EditorOnlyRoot.
    auto rooted = world->SpawnActor<Actor>(inMain);
    REQUIRE(rooted);
    auto marker = world->AddComponent<world_fixture::EditorMarkerScene>(rooted.Value());
    REQUIRE(marker);
    REQUIRE(world->With<Actor>(rooted.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(marker.Value());
    }));
    AssetDiagnostic rootFailure;
    auto rootSaved =
        SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId), &rootFailure);
    CHECK(!rootSaved && rootSaved.Error() == ErrorCode::InvalidArgument);
    CHECK(rootFailure.code == AssetDiagnosticCode::EditorOnlyRoot && rootFailure.detail == 1);
    CHECK(clean());
    REQUIRE(world->DestroyActor(rooted.Value()));
    REQUIRE(world->Settle());
    auto restored = SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId));
    REQUIRE(restored);
    CHECK(restored.Value().actors == 2);
    REQUIRE(world->Shutdown());
}

// 복제 hook 결과를 담는 sink다(결정성 — 같은 입력이면 같은 byte). ReadBulk는 원본 패키지
// 저장소에서 읽는다.
class CaptureDuplicate final : public AssetDuplicateSink {
public:
    CaptureDuplicate(Allocator& allocator, PackageBulkSource& source) noexcept
        : source_(source), bytes(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        return source_.ReadBulk(ref);
    }

    Result<void> ReplaceBulk(const BulkDataRef&, Array<uint8>&& raw) noexcept override {
        bytes = Move(raw);
        return Result<void>::Success();
    }

    Result<void> ReplaceFields(UniquePtr<AssetDuplicateFields>&& given) noexcept override {
        fields = Move(given);
        return Result<void>::Success();
    }

    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        warned = code;
        warnedDetail = detail;
        return Result<void>::Success();
    }

private:
    PackageBulkSource& source_;

public:
    Array<uint8> bytes;
    UniquePtr<AssetDuplicateFields> fields;
    AssetDiagnosticCode warned = AssetDiagnosticCode::None;
    uint64 warnedDetail = 0;
};

// 레벨 복제(4.2절 LP7 — LevelAsset 복제 hook): Main(Actor 셋 — 첫째는 둘째, 둘째는 Other의 Actor,
// 셋째는 어디에도 없는 Entity ID를 가리키고, 첫째는 자기 레벨 패키지를 Soft로 가리킨다)을 복제하면
// 사본의 Entity ID는 DeriveGuid(DuplicatedEntityDomain, 사본 id, 옛 값)이고, 같은 Level 값은 새
// 쌍으로, 다른 Level 값은 그대로, 자기 레벨 Soft 값은 사본 id가 된다. 행 없는 값(셋째)은 경고
// UnresolvedEntityReference(값 수 1)다. 원본과 사본을 한 World에 함께 열어도 AlreadyExists가 없다.
// 다른 사본 id면 Entity ID가 다르고, 같은 사본 id면 hook byte가 같다. 원본 메모리 객체는 바뀌지
// 않는다.
TEST(LevelEditing_DuplicateRemapsEntities) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-duplicate");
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
    auto otherPath = ParseLogicalPath(env.allocator, "/Game/Maps/Other");
    auto mainPath = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
    REQUIRE(otherPath && mainPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, otherPath.Value(), FixedId(OtherId)));
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, mainPath.Value(), FixedId(MainId)));

    Guid firstEntity{};
    Guid secondEntity{};
    Guid thirdEntity{};
    Guid otherEntity{};
    {
        UniquePtr<World> world = MakeEditorWorld(env, 3);
        REQUIRE(world.Get() != nullptr);
        auto other = OpenLevel(env.allocator, set, *world, FixedId(OtherId));
        REQUIRE(other);
        SpawnParams inOther;
        inOther.level = other.Value().level;
        auto otherActor = world->SpawnActor<SaveActor>(inOther);
        REQUIRE(otherActor);
        otherEntity = world->GetEntityId(otherActor.Value());
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, other.Value().level, FixedId(OtherId)));
        auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId), nullptr, false);
        REQUIRE(main);
        SpawnParams inMain;
        inMain.level = main.Value().level;
        auto first = world->SpawnActor<SaveActor>(inMain);
        auto second = world->SpawnActor<SaveActor>(inMain);
        auto third = world->SpawnActor<SaveActor>(inMain);
        REQUIRE(first && second && third);
        firstEntity = world->GetEntityId(first.Value());
        secondEntity = world->GetEntityId(second.Value());
        thirdEntity = world->GetEntityId(third.Value());
        REQUIRE(world->With<SaveActor>(first.Value(), [&](SaveActor& actor) noexcept {
            actor.target.entity = secondEntity;
            return actor.asset.TryAssign(FixedId(MainId), "").IsOk();
        }));
        REQUIRE(world->With<SaveActor>(second.Value(), [&](SaveActor& actor) noexcept {
            actor.target.entity = otherEntity;
            return true;
        }));
        REQUIRE(world->With<SaveActor>(third.Value(), [&](SaveActor& actor) noexcept {
            actor.target.entity = ForeignEntity;
            return true;
        }));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, main.Value().level, FixedId(MainId)));
        REQUIRE(world->Shutdown());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    BulkDataRef originalBody{};
    {
        auto package = set.Open(FixedId(MainId));
        REQUIRE(package);
        auto representative = registry.FindChild(access, package.Value(), StringView());
        REQUIRE(representative);
        const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
        REQUIRE(asset != nullptr);
        originalBody = asset->body;
        CHECK(asset->entityLevels.Size() == 1);

        // 결정성: 같은 사본 id로 hook을 두 번 부르면 byte가 같다.
        const EditorPackageInfo* info = set.Find(FixedId(MainId));
        REQUIRE(info != nullptr && info->store != nullptr);
        auto type = registry.AcquireType(access, representative.Value());
        REQUIRE(type);
        CaptureDuplicate once(env.allocator, *info->store);
        CaptureDuplicate twice(env.allocator, *info->store);
        REQUIRE(hooks.PrepareDuplicate(registry, access, representative.Value(), type.Value().Id(),
                                       FixedId(CopyId), once));
        REQUIRE(hooks.PrepareDuplicate(registry, access, representative.Value(), type.Value().Id(),
                                       FixedId(CopyId), twice));
        bool same = !once.bytes.IsEmpty() && once.bytes.Size() == twice.bytes.Size();
        for (usize index = 0; same && index < once.bytes.Size(); ++index) {
            same = once.bytes[index] == twice.bytes[index];
        }

        CHECK(same);
        CHECK(once.warned == AssetDiagnosticCode::UnresolvedEntityReference &&
              once.warnedDetail == 1);
    }

    auto copyPath = ParseLogicalPath(env.allocator, "/Game/Maps/MainCopy");
    auto secondPath = ParseLogicalPath(env.allocator, "/Game/Maps/MainCopy2");
    REQUIRE(copyPath && secondPath);
    Array<EditorWarning> warnings(env.allocator);
    REQUIRE(set.Duplicate(FixedId(MainId), copyPath.Value(), FixedId(CopyId), lock, &warnings));
    usize duplicateWarnings = 0;
    for (const EditorWarning& warning : warnings) {
        if (warning.kind == EditorWarningKind::DuplicateWarning) {
            ++duplicateWarnings;
            CHECK(warning.diagnostic.code == AssetDiagnosticCode::UnresolvedEntityReference);
            CHECK(warning.diagnostic.asset == FixedId(CopyId) && warning.diagnostic.detail == 1);
        }
    }
    CHECK(duplicateWarnings == 1);
    REQUIRE(set.Duplicate(FixedId(MainId), secondPath.Value(), FixedId(SecondCopyId), lock));

    // 원본 메모리 객체는 바뀌지 않는다.
    {
        auto package = set.Open(FixedId(MainId));
        REQUIRE(package);
        auto representative = registry.FindChild(access, package.Value(), StringView());
        REQUIRE(representative);
        const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
        REQUIRE(asset != nullptr);
        CHECK(asset->body == originalBody);
    }

    UniquePtr<World> world = MakeEditorWorld(env, 4);
    REQUIRE(world.Get() != nullptr);
    auto original = OpenLevel(env.allocator, set, *world, FixedId(MainId));
    auto copy = OpenLevel(env.allocator, set, *world, FixedId(CopyId), nullptr, false);
    auto secondCopy = OpenLevel(env.allocator, set, *world, FixedId(SecondCopyId), nullptr, false);
    REQUIRE(original && copy && secondCopy);
    CHECK(copy.Value().actors == 4 && !copy.Value().readOnly);
    const Guid newFirst =
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(CopyId).value, firstEntity);
    const Guid newSecond =
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(CopyId).value, secondEntity);
    const ObjectHandle copiedFirst = world->FindActorByEntityId(newFirst);
    const ObjectHandle copiedSecond = world->FindActorByEntityId(newSecond);
    const ObjectHandle copiedThird = world->FindActorByEntityId(
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(CopyId).value, thirdEntity));
    REQUIRE(!copiedFirst.IsNull() && !copiedSecond.IsNull() && !copiedThird.IsNull());
    auto copiedLevel = world->GetActorLevel(copiedFirst);
    CHECK(copiedLevel && copiedLevel.Value() == copy.Value().level);
    CHECK(world->With<SaveActor>(copiedFirst, [&](SaveActor& actor) noexcept {
        return actor.target.entity == newSecond && actor.asset.asset == FixedId(CopyId);
    }));
    CHECK(world->With<SaveActor>(copiedSecond, [&](SaveActor& actor) noexcept {
        return actor.target.entity == otherEntity;
    }));
    CHECK(world->With<SaveActor>(copiedThird, [&](SaveActor& actor) noexcept {
        return actor.target.entity == ForeignEntity;
    }));
    // 원본은 옛 값 그대로, 다른 사본은 다른 값이다.
    CHECK(!world->FindActorByEntityId(firstEntity).IsNull());
    CHECK(!world
               ->FindActorByEntityId(DeriveGuid(World::DuplicatedEntityDomain,
                                                FixedId(SecondCopyId).value, firstEntity))
               .IsNull());
    REQUIRE(world->Shutdown());

    // 저장 뒤 클래스 기본값이 바뀐 것처럼 원본 표 지문이 다시 인코딩한 본문과 어긋나면 복제는
    // Unsupported로 거부한다(사본이 열리지 않게 되므로 — 원본을 다시 저장해야 한다). 사본은 없고
    // hook 경고도 남지 않는다.
    {
        auto package = set.Open(FixedId(MainId));
        REQUIRE(package);
        auto representative = registry.FindChild(access, package.Value(), StringView());
        REQUIRE(representative);
        auto borrowed = registry.ResolveForWrite<LevelAsset>(access, representative.Value());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value && !value.Value()->bodyTypes.IsEmpty());
        value.Value()->bodyTypes[0].classDefaults.bytes[0] ^= 1;
    }

    auto stalePath = ParseLogicalPath(env.allocator, "/Game/Maps/MainStale");
    REQUIRE(stalePath);
    Array<EditorWarning> staleWarnings(env.allocator);
    CHECK(!set.Duplicate(FixedId(MainId), stalePath.Value(), FixedId(StaleCopyId), lock,
                         &staleWarnings));
    CHECK(set.Find(FixedId(StaleCopyId)) == nullptr);
    for (const EditorWarning& warning : staleWarnings) {
        CHECK(warning.kind != EditorWarningKind::DuplicateWarning);
    }
}

namespace {

constexpr uint64 TextMainId = 5406;
constexpr uint64 TextCopyId = 5407;
constexpr TextId TitleTextId{0x7e57, 1};
constexpr TextId LineTextId{0x7e57, 2};
constexpr TextId ClassOverrideTextId{0x7e57, 3};
constexpr uint64 TextRevision = 2;

Text MakeTestText(TextId id, StringView source) noexcept {
    auto made = Text::Localized(id, TextRevision, source);
    if (!made) {
        platform::Fatal("level duplicate test text creation failed");
    }

    return Move(made.Value());
}

// text의 영속 형태가 기대와 같은지다.
bool TextIs(const Text& text, TextPersistentForm form, StringView source, TextId id,
            uint64 revision) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == form && view.source == source &&
           view.id == id && view.sourceRevision == revision;
}

// 레벨 본문에서 읽은 DuplicateTextActor 하나의 Entity와 문구 id다(lines가 비면 line은 빈 id).
struct DecodedTextActor {
    Guid entity{};
    TextId title{};
    TextId line{};
    TextId classTitle{};
};

bool ReadTextId(const Text& text, TextId& out) noexcept {
    TextPersistentView view;
    if (!text.TryGetPersistentForm(view)) {
        return false;
    }

    out = view.id;
    return true;
}

// level의 DuplicateTextActor를 Actors 차례로 out에 더한다(다른 Actor는 건너뛴다).
bool CollectTextActors(ObjectRegistry& registry, ObjectHandle level,
                       Array<DecodedTextActor>& out) noexcept {
    const ObjectAccessContext access = registry.OwnerAccess();
    auto resolved = registry.Resolve<Level>(access, level);
    if (!resolved) {
        return false;
    }

    auto levelPointer = resolved.Value().Get();
    if (!levelPointer) {
        return false;
    }

    for (const ObjectHandle handle : levelPointer.Value()->Actors()) {
        auto actor = registry.Resolve<world_fixture::DuplicateTextActor>(access, handle);
        if (!actor) {
            if (actor.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return false;
        }

        auto pointer = actor.Value().Get();
        if (!pointer) {
            return false;
        }

        const world_fixture::DuplicateTextActor& value = *pointer.Value();
        DecodedTextActor row;
        row.entity = value.GetEntityGuid();
        if (!ReadTextId(value.title, row.title) || !ReadTextId(value.classTitle, row.classTitle)) {
            return false;
        }

        if (!value.lines.IsEmpty() && !ReadTextId(value.lines[0], row.line)) {
            return false;
        }

        if (!out.TryPushBack(row)) {
            return false;
        }
    }

    return true;
}

// 레벨 본문 bytes를 새 Registry로 해석해 DuplicateTextActor를 모은다(재발급 결과 확인).
bool DecodeTextActors(AssetEnv& env, const LevelAsset& asset, Span<const uint8> bytes,
                      Array<DecodedTextActor>& out) noexcept {
    ObjectRegistry target(env.allocator, env.types, {0x4c4146ull, 9});
    bool decoded = false;
    {
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        auto stage = BeginLevelBody(
            env.allocator, target, env.types, target.OwnerAccess(), bytes,
            WorldBodyTables{asset.bodyTypes.View(), asset.bodySubobjects.View()}, options);
        if (stage && ValidateWorldBody(*stage.Value())) {
            ConstructionContext transaction(target, target.OwnerAccess());
            auto level = CommitLevelBody(*stage.Value(), transaction, {});
            decoded = level && CollectTextActors(target, level.Value().Handle(), out);
        }
    }

    const bool closed = target.Shutdown(target.OwnerAccess()).IsOk();
    return decoded && closed;
}

} // namespace

// 레벨 복제의 본문 에셋 문구 재발급(4.2절 LZ5c2a2): 사본 본문 Actor의 에셋 문구는
// DeriveDuplicatedTextId(사본 id, 옛 id)이고(두 Actor가 나눠 쓰던 같은 옛 id는 같은 새 id), 원문·
// revision은 그대로, Invariant는 그대로다. 클래스 기본값 그대로인 문구(classTitle)는 클래스 id로
// 남고, 기본값과 다른 값은 새 id다. 같은 사본 id로 hook을 두 번 부르면 byte가 같다. 원본 레벨은
// 옛 id 그대로다.
TEST(LevelEditing_DuplicateReissuesTextIds) {
    using world_fixture::DuplicateTextActor;
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-duplicate-text");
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
    auto mainPath = ParseLogicalPath(env.allocator, "/Game/Maps/TextMain");
    REQUIRE(mainPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, mainPath.Value(), FixedId(TextMainId)));

    Guid firstEntity{};
    Guid secondEntity{};
    {
        UniquePtr<World> world = MakeEditorWorld(env, 5);
        REQUIRE(world.Get() != nullptr);
        auto main = OpenLevel(env.allocator, set, *world, FixedId(TextMainId));
        REQUIRE(main);
        SpawnParams inMain;
        inMain.level = main.Value().level;
        auto first = world->SpawnActor<DuplicateTextActor>(inMain);
        auto second = world->SpawnActor<DuplicateTextActor>(inMain);
        REQUIRE(first && second);
        firstEntity = world->GetEntityId(first.Value());
        secondEntity = world->GetEntityId(second.Value());
        REQUIRE(
            world->With<DuplicateTextActor>(first.Value(), [&](DuplicateTextActor& actor) noexcept {
                actor.title = MakeTestText(TitleTextId, "Title");
                return actor.lines.TryPushBack(MakeTestText(LineTextId, "Line")).IsOk() &&
                       actor.lines.TryPushBack(Text::FromValue("fixed")).IsOk();
            }));
        REQUIRE(world->With<DuplicateTextActor>(
            second.Value(), [&](DuplicateTextActor& actor) noexcept {
                actor.title = MakeTestText(TitleTextId, "Title");
                actor.classTitle = MakeTestText(ClassOverrideTextId, "Changed");
                return true;
            }));
        REQUIRE(
            SaveLevel(env.allocator, set, lock, *world, main.Value().level, FixedId(TextMainId)));
        REQUIRE(world->Shutdown());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    BulkDataRef originalBody{};
    {
        auto package = set.Open(FixedId(TextMainId));
        REQUIRE(package);
        auto representative = registry.FindChild(access, package.Value(), StringView());
        REQUIRE(representative);
        const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
        REQUIRE(asset != nullptr);
        originalBody = asset->body;

        const EditorPackageInfo* info = set.Find(FixedId(TextMainId));
        REQUIRE(info != nullptr && info->store != nullptr);
        auto type = registry.AcquireType(access, representative.Value());
        REQUIRE(type);
        CaptureDuplicate once(env.allocator, *info->store);
        CaptureDuplicate twice(env.allocator, *info->store);
        REQUIRE(hooks.PrepareDuplicate(registry, access, representative.Value(), type.Value().Id(),
                                       FixedId(TextCopyId), once));
        REQUIRE(hooks.PrepareDuplicate(registry, access, representative.Value(), type.Value().Id(),
                                       FixedId(TextCopyId), twice));
        bool same = !once.bytes.IsEmpty() && once.bytes.Size() == twice.bytes.Size();
        for (usize index = 0; same && index < once.bytes.Size(); ++index) {
            same = once.bytes[index] == twice.bytes[index];
        }

        CHECK(same);
    }

    auto copyPath = ParseLogicalPath(env.allocator, "/Game/Maps/TextMainCopy");
    REQUIRE(copyPath);
    REQUIRE(set.Duplicate(FixedId(TextMainId), copyPath.Value(), FixedId(TextCopyId), lock));
    {
        auto package = set.Open(FixedId(TextMainId));
        REQUIRE(package);
        auto representative = registry.FindChild(access, package.Value(), StringView());
        REQUIRE(representative);
        const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
        REQUIRE(asset != nullptr);
        CHECK(asset->body == originalBody);
    }

    const TextId newTitle = DeriveDuplicatedTextId(FixedId(TextCopyId), TitleTextId);
    const TextId newLine = DeriveDuplicatedTextId(FixedId(TextCopyId), LineTextId);
    const TextId newClass = DeriveDuplicatedTextId(FixedId(TextCopyId), ClassOverrideTextId);
    CHECK(newTitle != TitleTextId && newTitle != newLine && newLine != newClass);
    UniquePtr<World> world = MakeEditorWorld(env, 6);
    REQUIRE(world.Get() != nullptr);
    auto original = OpenLevel(env.allocator, set, *world, FixedId(TextMainId));
    auto copy = OpenLevel(env.allocator, set, *world, FixedId(TextCopyId), nullptr, false);
    REQUIRE(original && copy);
    const ObjectHandle copiedFirst = world->FindActorByEntityId(
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(TextCopyId).value, firstEntity));
    const ObjectHandle copiedSecond = world->FindActorByEntityId(
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(TextCopyId).value, secondEntity));
    REQUIRE(!copiedFirst.IsNull() && !copiedSecond.IsNull());
    CHECK(world->With<DuplicateTextActor>(copiedFirst, [&](DuplicateTextActor& actor) noexcept {
        return TextIs(actor.title, TextPersistentForm::Localized, "Title", newTitle,
                      TextRevision) &&
               actor.lines.Size() == 2 &&
               TextIs(actor.lines[0], TextPersistentForm::Localized, "Line", newLine,
                      TextRevision) &&
               TextIs(actor.lines[1], TextPersistentForm::Invariant, "fixed", TextId{}, 0) &&
               TextIs(actor.classTitle, TextPersistentForm::Localized, "Class title",
                      world_fixture::DuplicateTextClassId,
                      world_fixture::DuplicateTextClassRevision);
    }));
    CHECK(world->With<DuplicateTextActor>(copiedSecond, [&](DuplicateTextActor& actor) noexcept {
        return TextIs(actor.title, TextPersistentForm::Localized, "Title", newTitle,
                      TextRevision) &&
               TextIs(actor.classTitle, TextPersistentForm::Localized, "Changed", newClass,
                      TextRevision);
    }));
    // 원본은 옛 id 그대로다.
    CHECK(world->With<DuplicateTextActor>(
        world->FindActorByEntityId(firstEntity), [&](DuplicateTextActor& actor) noexcept {
            return TextIs(actor.title, TextPersistentForm::Localized, "Title", TitleTextId,
                          TextRevision);
        }));
    CHECK(world->With<DuplicateTextActor>(
        world->FindActorByEntityId(secondEntity), [&](DuplicateTextActor& actor) noexcept {
            return TextIs(actor.classTitle, TextPersistentForm::Localized, "Changed",
                          ClassOverrideTextId, TextRevision);
        }));
    REQUIRE(world->Shutdown());
}

// 레벨 제자리 문구 재발급 hook(Docs/Design/Localization 7.3절 LZ5c3e2b1): 본문에 든 고른 id가
// 있으면 다시 인코딩한 본문 byte를 준다(원본 bulk와 다르고, 두 번 불러도 같다). 해석하면 고른 id의
// 모든 자리(두 Actor의 title)가 같은 새 id이고, 고르지 않은 id(lines·클래스 기본 문구)와 Entity는
// 그대로다. 고른 id가 본문에 없으면 바꾸지 않는다. 빈 목록·목록 꼴이 아닌 목록은
// InvalidArgument다. 원본 대표 칸은 그대로다.
TEST(LevelEditing_ReissueChosenTextIds) {
    using world_fixture::DuplicateTextActor;
    constexpr uint64 ReissueMainId = 5408;
    constexpr TextId MissingTextId{0x7e57, 9};
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-reissue-text");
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
    auto mainPath = ParseLogicalPath(env.allocator, "/Game/Maps/ReissueMain");
    REQUIRE(mainPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, mainPath.Value(), FixedId(ReissueMainId)));
    {
        UniquePtr<World> world = MakeEditorWorld(env, 7);
        REQUIRE(world.Get() != nullptr);
        auto main = OpenLevel(env.allocator, set, *world, FixedId(ReissueMainId));
        REQUIRE(main);
        SpawnParams inMain;
        inMain.level = main.Value().level;
        auto actor = world->SpawnActor<DuplicateTextActor>(inMain);
        auto other = world->SpawnActor<DuplicateTextActor>(inMain);
        REQUIRE(actor && other);
        REQUIRE(
            world->With<DuplicateTextActor>(actor.Value(), [&](DuplicateTextActor& value) noexcept {
                value.title = MakeTestText(TitleTextId, "Title");
                return value.lines.TryPushBack(MakeTestText(LineTextId, "Line")).IsOk();
            }));
        // 같은 옛 id를 둔 두 번째 자리다.
        REQUIRE(
            world->With<DuplicateTextActor>(other.Value(), [&](DuplicateTextActor& value) noexcept {
                value.title = MakeTestText(TitleTextId, "Title");
                return true;
            }));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, main.Value().level,
                          FixedId(ReissueMainId)));
        REQUIRE(world->Shutdown());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto package = set.Open(FixedId(ReissueMainId));
    REQUIRE(package);
    auto representative = registry.FindChild(access, package.Value(), StringView());
    REQUIRE(representative);
    const LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
    REQUIRE(asset != nullptr);
    const BulkDataRef originalBody = asset->body;
    const EditorPackageInfo* info = set.Find(FixedId(ReissueMainId));
    REQUIRE(info != nullptr && info->store != nullptr);
    auto original = info->store->ReadBulk(originalBody);
    REQUIRE(original);
    // 뒤 읽기가 span을 무효로 할 수 있어 바로 옮긴다.
    Array<uint8> originalBytes(env.allocator);
    REQUIRE(originalBytes.TryAppend(original.Value()));
    auto type = registry.AcquireType(access, representative.Value());
    REQUIRE(type);
    const TypeId levelType = type.Value().Id();

    const Guid chosen[] = {TitleTextId};
    CaptureDuplicate once(env.allocator, *info->store);
    CaptureDuplicate twice(env.allocator, *info->store);
    REQUIRE(hooks.PrepareTextReissue(registry, access, representative.Value(), levelType,
                                     FixedId(ReissueMainId), Span<const Guid>(chosen), once));
    REQUIRE(hooks.PrepareTextReissue(registry, access, representative.Value(), levelType,
                                     FixedId(ReissueMainId), Span<const Guid>(chosen), twice));
    CHECK(!once.bytes.IsEmpty());
    bool same = once.bytes.Size() == twice.bytes.Size();
    for (usize index = 0; same && index < once.bytes.Size(); ++index) {
        same = once.bytes[index] == twice.bytes[index];
    }

    CHECK(same);
    bool unchanged = once.bytes.Size() == originalBytes.Size();
    for (usize index = 0; unchanged && index < once.bytes.Size(); ++index) {
        unchanged = once.bytes[index] == originalBytes[index];
    }

    CHECK(!unchanged);
    CHECK(once.fields.Get() == nullptr);

    // 해석한 결과: 고른 id만 바뀌고 Entity·다른 문구는 그대로다.
    Array<DecodedTextActor> before(env.allocator);
    Array<DecodedTextActor> after(env.allocator);
    REQUIRE(DecodeTextActors(env, *asset, originalBytes.View(), before));
    REQUIRE(DecodeTextActors(env, *asset, once.bytes.View(), after));
    REQUIRE(before.Size() == 2 && after.Size() == 2);
    const TextId newTitle = DeriveDuplicatedTextId(FixedId(ReissueMainId), TitleTextId);
    CHECK(newTitle != TitleTextId);
    usize withLine = 0;
    for (usize index = 0; index < after.Size(); ++index) {
        CHECK(before[index].title == TitleTextId);
        CHECK(after[index].title == newTitle);
        CHECK(after[index].entity == before[index].entity);
        CHECK(after[index].line == before[index].line);
        CHECK(after[index].classTitle == world_fixture::DuplicateTextClassId);
        if (after[index].line == LineTextId) {
            ++withLine;
        }
    }

    CHECK(withLine == 1);

    // 본문에 없는 id만 고르면 바꾸지 않는다.
    const Guid missing[] = {MissingTextId};
    CaptureDuplicate none(env.allocator, *info->store);
    REQUIRE(hooks.PrepareTextReissue(registry, access, representative.Value(), levelType,
                                     FixedId(ReissueMainId), Span<const Guid>(missing), none));
    CHECK(none.bytes.IsEmpty());

    // 빈 목록·정렬 안 된 목록은 InvalidArgument다.
    CaptureDuplicate rejected(env.allocator, *info->store);
    CHECK(hooks
              .PrepareTextReissue(registry, access, representative.Value(), levelType,
                                  FixedId(ReissueMainId), Span<const Guid>(), rejected)
              .Error() == ErrorCode::InvalidArgument);
    const Guid unsorted[] = {LineTextId, TitleTextId};
    CHECK(hooks
              .PrepareTextReissue(registry, access, representative.Value(), levelType,
                                  FixedId(ReissueMainId), Span<const Guid>(unsorted), rejected)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(rejected.bytes.IsEmpty());
    // 원본 대표 칸은 그대로다.
    CHECK(asset->body == originalBody);
}

// 묶음 전에 저장한 본문(숫자 struct 배열이 태그형 — Docs/Design/PackedStructArray.ko.md 6.2절)의
// 재발급은 태그형을 지킨다. 고른 id가 본문에 없으면 형식이 옛것이라는 까닭만으로 다시 쓰지 않는다.
TEST(LevelEditing_ReissueKeepsTheArrayFormOfOldBodies) {
    using world_fixture::DuplicateTextActor;
    using world_fixture::PrefabOverrideActor;
    using world_fixture::PrefabOverridePoint;
    constexpr uint64 OldBodyId = 5409;
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-reissue-old-body");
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
    auto path = ParseLogicalPath(env.allocator, "/Game/Maps/ReissueOldBody");
    REQUIRE(path);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(OldBodyId)));
    LevelBodyEncodeResult tagged(env.allocator);
    {
        UniquePtr<World> world = MakeEditorWorld(env, 8);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(env.allocator, set, *world, FixedId(OldBodyId));
        REQUIRE(opened);
        SpawnParams params;
        params.level = opened.Value().level;
        auto text = world->SpawnActor<DuplicateTextActor>(params);
        auto points = world->SpawnActor<PrefabOverrideActor>(params);
        REQUIRE(text && points);
        REQUIRE(
            world->With<DuplicateTextActor>(text.Value(), [&](DuplicateTextActor& value) noexcept {
                value.title = MakeTestText(TitleTextId, "Title");
            }));
        auto filled = world->With<PrefabOverrideActor>(
            points.Value(), [](PrefabOverrideActor& value) noexcept {
                return value.points.TryPushBack(PrefabOverridePoint{1, 2}).IsOk() &&
                       value.points.TryPushBack(PrefabOverridePoint{3, 4}).IsOk();
            });
        REQUIRE(filled && filled.Value());
        REQUIRE(
            SaveLevel(env.allocator, set, lock, *world, opened.Value().level, FixedId(OldBodyId)));
        REQUIRE(EncodeLevelBody(env.allocator, world->Objects(), env.types, world->Access(),
                                opened.Value().level, LevelSaveConfig::Editor, tagged, {}, nullptr,
                                {}, false));
        REQUIRE(world->Shutdown());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto package = set.Open(FixedId(OldBodyId));
    REQUIRE(package);
    auto representative = registry.FindChild(access, package.Value(), StringView());
    REQUIRE(representative);
    LevelAsset* asset = Pointer<LevelAsset>(registry, representative.Value());
    REQUIRE(asset != nullptr);
    const EditorPackageInfo* info = set.Find(FixedId(OldBodyId));
    REQUIRE(info != nullptr && info->store != nullptr);
    {
        auto saved = info->store->ReadBulk(asset->body);
        REQUIRE(saved);
        auto version = ReadGraphFormatVersion(saved.Value());
        REQUIRE(version);
        CHECK(version.Value() == PackedObjectGraphFormatVersion);
    }

    auto old = ReadGraphFormatVersion(tagged.bytes.View());
    REQUIRE(old);
    CHECK(old.Value() == ObjectGraphFormatVersion);
    auto staged = set.StageBulk(FixedId(OldBodyId), Move(tagged.bytes));
    REQUIRE(staged);
    asset->body = staged.Value();
    auto type = registry.AcquireType(access, representative.Value());
    REQUIRE(type);
    const TypeId levelType = type.Value().Id();

    const Guid missing[] = {TextId{0x7e57, 9}};
    CaptureDuplicate none(env.allocator, *info->store);
    REQUIRE(hooks.PrepareTextReissue(registry, access, representative.Value(), levelType,
                                     FixedId(OldBodyId), Span<const Guid>(missing), none));
    CHECK(none.bytes.IsEmpty());

    const Guid chosen[] = {TitleTextId};
    CaptureDuplicate changed(env.allocator, *info->store);
    REQUIRE(hooks.PrepareTextReissue(registry, access, representative.Value(), levelType,
                                     FixedId(OldBodyId), Span<const Guid>(chosen), changed));
    REQUIRE(!changed.bytes.IsEmpty());
    auto version = ReadGraphFormatVersion(changed.bytes.View());
    REQUIRE(version);
    CHECK(version.Value() == ObjectGraphFormatVersion);
}

namespace {

// 묶음 원본 찾기다(세션과 같은 꼴 — 열린 패키지의 대표 객체).
Result<ObjectHandle> FindGroupLevelSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

// 묶음 원본 bulk 읽기다(세션과 같은 꼴 — 열린 패키지의 저장소).
Result<Span<const uint8>> ReadGroupLevelBulk(void* user, AssetId original,
                                             const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

// 열린 id 레벨 패키지의 LevelAsset이다(열지 못하면 null).
const LevelAsset* GroupLevelAsset(EditorPackageSet& set, uint64 id) noexcept {
    auto package = set.Open(FixedId(id));
    if (!package) {
        return nullptr;
    }

    auto representative = set.Registry().FindChild(set.Access(), package.Value(), StringView());
    return representative ? Pointer<LevelAsset>(set.Registry(), representative.Value()) : nullptr;
}

// id 레벨 색인 항목에서 target 의존 종류다(없으면 0).
PackageDependencyKind GroupDependencyOf(Project& project, uint64 id, uint64 target) noexcept {
    auto entry = project.index.FindById(FixedId(id));
    if (!entry) {
        return static_cast<PackageDependencyKind>(0);
    }

    for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
        if (dependency.asset == FixedId(target)) {
            return dependency.kind;
        }
    }

    return static_cast<PackageDependencyKind>(0);
}

} // namespace

// 레벨 묶음 복제(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.3절 PA1f3a·PA1f3c2): Other와 레벨
// 셋을 한 묶음으로 복제한다. LazyLoad·Required Soft 값으로 Other를 가리키는 레벨과 보통 Soft 값으로
// Other를 가리키는 레벨은 사본 값이 Other 사본이다(레벨 대상은 쓰임과 관계없이 Soft 의존 — 대표
// 규칙이라 집합이 받는다, 의존 표도 Other 사본). 다른 레벨 Entity 값으로 Other 행을 가진 레벨은
// 사본 값과 행 entity가 Other 사본 Actor의 Entity이고 행 레벨이 Other 사본이다. Other 없이 그
// 레벨만 묶음으로 복제하면 값·행이 그대로다.
TEST(LevelEditing_GroupDuplicateSoftAndRows) {
    constexpr uint64 LazyId = 5410;
    constexpr uint64 HardId = 5411;
    constexpr uint64 RowId = 5412;
    constexpr uint64 OtherCopyId = 5413;
    constexpr uint64 LazyCopyId = 5414;
    constexpr uint64 HardCopyId = 5415;
    constexpr uint64 RowCopyId = 5416;
    constexpr uint64 RowAloneId = 5417;
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-group-duplicate");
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
    const Made levels[] = {{OtherId, "/Game/Maps/Other"},
                           {LazyId, "/Game/Maps/Lazy"},
                           {HardId, "/Game/Maps/Hard"},
                           {RowId, "/Game/Maps/Row"}};
    for (const Made& made : levels) {
        auto logical = ParseLogicalPath(env.allocator, made.path);
        REQUIRE(logical);
        REQUIRE(NewLevelAsset(env.allocator, set, env.types, logical.Value(), FixedId(made.id)));
    }

    Guid otherEntity{};
    {
        UniquePtr<World> world = MakeEditorWorld(env, 5);
        REQUIRE(world.Get() != nullptr);
        auto other = OpenLevel(env.allocator, set, *world, FixedId(OtherId));
        REQUIRE(other);
        SpawnParams inOther;
        inOther.level = other.Value().level;
        auto otherActor = world->SpawnActor<SaveActor>(inOther);
        REQUIRE(otherActor);
        otherEntity = world->GetEntityId(otherActor.Value());
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, other.Value().level, FixedId(OtherId)));

        auto lazy = OpenLevel(env.allocator, set, *world, FixedId(LazyId), nullptr, false);
        REQUIRE(lazy);
        SpawnParams inLazy;
        inLazy.level = lazy.Value().level;
        auto soft = world->SpawnActor<PrefabSoftActor>(inLazy);
        REQUIRE(soft);
        REQUIRE(world->With<PrefabSoftActor>(soft.Value(), [&](PrefabSoftActor& actor) noexcept {
            return actor.lazy.TryAssign(FixedId(OtherId), "").IsOk() &&
                   actor.required.TryAssign(FixedId(OtherId), "").IsOk();
        }));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, lazy.Value().level, FixedId(LazyId)));

        auto hard = OpenLevel(env.allocator, set, *world, FixedId(HardId), nullptr, false);
        REQUIRE(hard);
        SpawnParams inHard;
        inHard.level = hard.Value().level;
        auto holder = world->SpawnActor<SaveActor>(inHard);
        REQUIRE(holder);
        REQUIRE(world->With<SaveActor>(holder.Value(), [&](SaveActor& actor) noexcept {
            return actor.asset.TryAssign(FixedId(OtherId), "").IsOk();
        }));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, hard.Value().level, FixedId(HardId)));

        auto row = OpenLevel(env.allocator, set, *world, FixedId(RowId), nullptr, false);
        REQUIRE(row);
        SpawnParams inRow;
        inRow.level = row.Value().level;
        auto pointer = world->SpawnActor<SaveActor>(inRow);
        REQUIRE(pointer);
        REQUIRE(world->With<SaveActor>(pointer.Value(), [&](SaveActor& actor) noexcept {
            actor.target.entity = otherEntity;
            return true;
        }));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, row.Value().level, FixedId(RowId)));
        REQUIRE(world->Shutdown());
    }

    CHECK(GroupDependencyOf(project, LazyId, OtherId) == PackageDependencyKind::Soft);
    CHECK(GroupDependencyOf(project, HardId, OtherId) == PackageDependencyKind::Soft);

    Array<PackageAssetRemap> table(env.allocator);
    const PackageAssetRemap rows[] = {{FixedId(OtherId), FixedId(OtherCopyId)},
                                      {FixedId(LazyId), FixedId(LazyCopyId)},
                                      {FixedId(HardId), FixedId(HardCopyId)},
                                      {FixedId(RowId), FixedId(RowCopyId)}};
    for (const PackageAssetRemap& entry : rows) {
        REQUIRE(table.TryPushBack(entry));
        REQUIRE(set.Open(entry.from));
    }

    table.Sort([](const PackageAssetRemap& left, const PackageAssetRemap& right) noexcept {
        return GuidLess(left.from.value, right.from.value);
    });
    const ObjectAccessContext setAccess = set.Access();
    AssetDuplicateGroup group(env.allocator, set.Registry(), setAccess, hooks, table.View(),
                              &FindGroupLevelSource, &set, &ReadGroupLevelBulk);
    auto otherCopy = ParseLogicalPath(env.allocator, "/Game/Kit/Other");
    auto lazyCopy = ParseLogicalPath(env.allocator, "/Game/Kit/Lazy");
    auto hardCopy = ParseLogicalPath(env.allocator, "/Game/Kit/Hard");
    auto rowCopy = ParseLogicalPath(env.allocator, "/Game/Kit/Row");
    REQUIRE(otherCopy && lazyCopy && hardCopy && rowCopy);
    REQUIRE(set.Duplicate(FixedId(OtherId), otherCopy.Value(), FixedId(OtherCopyId), table.View(),
                          lock, nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(LazyId), lazyCopy.Value(), FixedId(LazyCopyId), table.View(),
                          lock, nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(HardId), hardCopy.Value(), FixedId(HardCopyId), table.View(),
                          lock, nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(RowId), rowCopy.Value(), FixedId(RowCopyId), table.View(), lock,
                          nullptr, nullptr, &group));
    const Guid mappedOther =
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(OtherCopyId).value, otherEntity);
    {
        const LevelAsset* copied = GroupLevelAsset(set, RowCopyId);
        REQUIRE(copied != nullptr);
        REQUIRE(copied->entityLevels.Size() == 1);
        CHECK(copied->entityLevels[0].entity == mappedOther &&
              copied->entityLevels[0].level.asset == FixedId(OtherCopyId));
        CHECK(GroupDependencyOf(project, RowCopyId, OtherCopyId) == PackageDependencyKind::Soft);
    }

    // Other 없는 묶음: 행 레벨이 묶음 밖이라 값·행이 그대로다.
    {
        const PackageAssetRemap alone[] = {{FixedId(RowId), FixedId(RowAloneId)}};
        AssetDuplicateGroup single(env.allocator, set.Registry(), setAccess, hooks, alone,
                                   &FindGroupLevelSource, &set, &ReadGroupLevelBulk);
        auto rowAlone = ParseLogicalPath(env.allocator, "/Game/Kit/RowAlone");
        REQUIRE(rowAlone);
        REQUIRE(set.Duplicate(FixedId(RowId), rowAlone.Value(), FixedId(RowAloneId),
                              Span<const PackageAssetRemap>(alone), lock, nullptr, nullptr,
                              &single));
        const LevelAsset* copied = GroupLevelAsset(set, RowAloneId);
        REQUIRE(copied != nullptr);
        REQUIRE(copied->entityLevels.Size() == 1);
        CHECK(copied->entityLevels[0].entity == otherEntity &&
              copied->entityLevels[0].level.asset == FixedId(OtherId));
    }
    CHECK(GroupDependencyOf(project, LazyCopyId, OtherCopyId) == PackageDependencyKind::Soft);
    CHECK(GroupDependencyOf(project, LazyCopyId, OtherId) == static_cast<PackageDependencyKind>(0));
    CHECK(GroupDependencyOf(project, HardCopyId, OtherCopyId) == PackageDependencyKind::Soft);

    UniquePtr<World> world = MakeEditorWorld(env, 6);
    REQUIRE(world.Get() != nullptr);
    auto opened = OpenLevel(env.allocator, set, *world, FixedId(LazyCopyId));
    REQUIRE(opened);
    CHECK(opened.Value().actors == 2);
    auto level = world->With<Level>(opened.Value().level, [&](Level& value) noexcept {
        return value.Actors().Size() == 2 ? value.Actors()[1] : ObjectHandle{};
    });
    REQUIRE(level && !level.Value().IsNull());
    CHECK(world->With<PrefabSoftActor>(level.Value(), [&](PrefabSoftActor& actor) noexcept {
        return actor.lazy.asset == FixedId(OtherCopyId) &&
               actor.required.asset == FixedId(OtherCopyId);
    }));
    auto hardOpened = OpenLevel(env.allocator, set, *world, FixedId(HardCopyId), nullptr, false);
    REQUIRE(hardOpened);
    auto hardActor = world->With<Level>(hardOpened.Value().level, [&](Level& value) noexcept {
        return value.Actors().Size() == 2 ? value.Actors()[1] : ObjectHandle{};
    });
    REQUIRE(hardActor && !hardActor.Value().IsNull());
    CHECK(world->With<SaveActor>(hardActor.Value(), [&](SaveActor& actor) noexcept {
        return actor.asset.asset == FixedId(OtherCopyId);
    }));
    // Row 사본 값은 Other 사본 Actor에 닿는다.
    auto otherOpened = OpenLevel(env.allocator, set, *world, FixedId(OtherCopyId), nullptr, false);
    REQUIRE(otherOpened);
    auto rowOpened = OpenLevel(env.allocator, set, *world, FixedId(RowCopyId), nullptr, false);
    REQUIRE(rowOpened);
    auto rowActor = world->With<Level>(rowOpened.Value().level, [&](Level& value) noexcept {
        return value.Actors().Size() == 2 ? value.Actors()[1] : ObjectHandle{};
    });
    REQUIRE(rowActor && !rowActor.Value().IsNull());
    CHECK(world->With<SaveActor>(rowActor.Value(), [&](SaveActor& actor) noexcept {
        return actor.target.entity == mappedOther;
    }));
    const ObjectHandle target = world->FindActorByEntityId(mappedOther);
    REQUIRE(!target.IsNull());
    auto targetLevel = world->GetActorLevel(target);
    CHECK(targetLevel && targetLevel.Value() == otherOpened.Value().level);
    // Other 없이 복사한 Row 사본 본문 값은 원본 Other Actor 값 그대로다.
    auto aloneOpened = OpenLevel(env.allocator, set, *world, FixedId(RowAloneId), nullptr, false);
    REQUIRE(aloneOpened);
    auto aloneActor = world->With<Level>(aloneOpened.Value().level, [&](Level& value) noexcept {
        return value.Actors().Size() == 2 ? value.Actors()[1] : ObjectHandle{};
    });
    REQUIRE(aloneActor && !aloneActor.Value().IsNull());
    CHECK(world->With<SaveActor>(aloneActor.Value(), [&](SaveActor& actor) noexcept {
        return actor.target.entity == otherEntity;
    }));
    REQUIRE(world->Shutdown());
}

// 레벨 사본 저장(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.5절 ST4e5b): 저장한 레벨에
// Actor를 더하고 SaveLevelCopy로 사본을 쓰면 집합 정보(dirty·세대·저장 수·지문)와 LevelAsset 저장
// 필드(Actor 수)는 그대로이고 본문 bulk가 저장소에 남지 않는다. 사본을 다른 집합이 OpenFromCopy로
// 열어 편입하면 새 Actor까지 있다. 열리지 않은 레벨은 NotFound, 안전 지점 밖은 Busy다.
TEST(LevelEditing_SaveLevelCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-save-copy");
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
    auto mainPath = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
    REQUIRE(mainPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, mainPath.Value(), FixedId(MainId)));
    String copyPath(env.allocator);
    REQUIRE(copyPath.TryAssign(project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Main.rasset"));

    {
        UniquePtr<World> world = MakeEditorWorld(env, 7);
        REQUIRE(world.Get() != nullptr);
        auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId));
        REQUIRE(main);
        const ObjectHandle mainLevel = main.Value().level;
        SpawnParams inMain;
        inMain.level = mainLevel;
        REQUIRE(world->SpawnActor<SaveActor>(inMain));
        // 저장하지 않는 Actor(엔진 런타임 17.3절 ERD236)와 그 Component는 저장과 사본 어디에도 들지
        // 않는다. 아래의 Actor 수가 그것을 센다.
        SpawnParams generated = inMain;
        generated.transient = true;
        auto transient = world->SpawnActor<Actor>(generated);
        REQUIRE(transient && world->AddComponent<SceneComponent>(transient.Value()));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId)));
        auto doomed = world->SpawnActor<SaveActor>(inMain);
        REQUIRE(doomed);
        REQUIRE(world->SpawnActor<SaveActor>(inMain));
        REQUIRE(set.SetDirty(FixedId(MainId), true));

        const EditorPackageInfo* info = set.Find(FixedId(MainId));
        REQUIRE(info != nullptr);
        const uint64 generation = info->generation;
        const uint64 saves = info->saves;
        const PackageFingerprint fingerprint = info->fingerprint;
        REQUIRE(info->store != nullptr);
        const usize bulkCount = info->store->Count();

        CHECK(
            SaveLevelCopy(env.allocator, set, *world, mainLevel, FixedId(OtherId), copyPath.View())
                .Error() == ErrorCode::NotFound);
        // 안전 지점 밖(파괴 대기)은 Busy다.
        REQUIRE(world->DestroyActor(doomed.Value()));
        CHECK(SaveLevelCopy(env.allocator, set, *world, mainLevel, FixedId(MainId), copyPath.View())
                  .Error() == ErrorCode::Busy);
        REQUIRE(world->Settle());

        AssetDiagnostic failure;
        auto copied = SaveLevelCopy(env.allocator, set, *world, mainLevel, FixedId(MainId),
                                    copyPath.View(), &failure);
        REQUIRE(copied);
        CHECK(copied.Value().actors == 3);
        info = set.Find(FixedId(MainId));
        REQUIRE(info != nullptr);
        CHECK(info->dirty && info->generation == generation && info->saves == saves &&
              info->fingerprint.digest == fingerprint.digest);
        CHECK(info->store->Count() == bulkCount);
        uint32 actorCount = 0;
        (void)WithBorrow<LevelAsset>(set.Registry(), RepresentativeOf(set, MainId),
                                     [&](LevelAsset& asset) noexcept {
                                         actorCount = asset.actorCount;
                                         return true;
                                     });
        CHECK(actorCount == 2);
        CHECK(project.files.Has(copyPath.View()));
    }

    // 사본을 다른 집합이 열어 편입하면 새 Actor까지 있다.
    EditorPackageSet other(env.allocator, config);
    REQUIRE(other.Initialize());
    const PackageFingerprint original = set.Find(FixedId(MainId))->fingerprint;
    REQUIRE(other.OpenFromCopy(FixedId(MainId), copyPath.View(), mainPath.Value(), &original));
    UniquePtr<World> second = MakeEditorWorld(env, 8);
    REQUIRE(second.Get() != nullptr);
    auto reopened = OpenLevel(env.allocator, other, *second, FixedId(MainId));
    REQUIRE(reopened);
    CHECK(reopened.Value().actors == 3);
}

namespace {

// 레벨 에셋의 navigation 필드다.
struct NavigationField {
    BulkDataRef ref{};
    WorldBodyCodec codec = WorldBodyCodec::None;
    uint64 rawBytes = 0;
};

NavigationField ReadNavigationField(EditorPackageSet& set, uint64 id) noexcept {
    NavigationField field;
    (void)WithBorrow<LevelAsset>(set.Registry(), RepresentativeOf(set, id),
                                 [&](LevelAsset& asset) noexcept {
                                     field.ref = asset.navigationData;
                                     field.codec = asset.navigationCodec;
                                     field.rawBytes = asset.navigationRawBytes;
                                     return true;
                                 });
    return field;
}

// id 패키지 navigation bulk가 expected와 같은지다.
bool StoredNavigationIs(EditorPackageSet& set, uint64 id, Span<const uint8> expected) noexcept {
    const NavigationField field = ReadNavigationField(set, id);
    const EditorPackageInfo* info = set.Find(FixedId(id));
    if (info == nullptr || info->store == nullptr || field.ref.IsEmpty() ||
        field.codec != WorldBodyCodec::None) {
        return false;
    }

    auto bytes = info->store->ReadBulk(field.ref);
    return bytes && bytes.Value().Size() == expected.Size() &&
           memcmp(bytes.Value().Data(), expected.Data(), expected.Size()) == 0;
}

} // namespace

#if ROCKS_WITH_EDITOR_DATA
// Actor 폴더(Docs/Design/RocksStrata 46.3절)는 레벨 패키지에 저장된다: 두 겹 폴더와 Actor의 폴더
// id가 다시 연 레벨에서 같다. 폴더가 없는 레벨은 빈 목록이다.
TEST(LevelEditing_ActorFoldersRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-folders");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.files.Ready());
    REQUIRE(project.Rebuild());
    AssetTypeHookTable hooks(env.allocator, env.types);
    auto registration = RegisterLevelAssetHooks(hooks);
    REQUIRE(registration);
    EditorPackageSetConfig config = Config(env, project);
    config.hooks = &hooks;
    EditorPackageSet set(env.allocator, config);
    REQUIRE(set.Initialize());
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(project.layout, 0));
    auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Folders");
    REQUIRE(path);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(MainId)));

    constexpr Guid Outer{0x0f01de0000000001ull, 0x21};
    constexpr Guid Inner{0x0f01de0000000001ull, 0x22};
    Guid entity;
    {
        UniquePtr<World> world = MakeEditorWorld(env, 1);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(env.allocator, set, *world, FixedId(MainId));
        REQUIRE(opened);
        const ObjectHandle level = opened.Value().level;
        auto empty = world->With<Level>(
            level, [](Level& value) noexcept { return value.Folders().IsEmpty(); });
        CHECK(empty && empty.Value());
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<SaveActor>(params);
        REQUIRE(actor);
        entity = world->GetEntityId(actor.Value());
        REQUIRE(world->With<Level>(level, [&](Level& value) noexcept {
            if (auto added = value.AddFolder(Outer, "Lights", Guid{}); !added) {
                return added;
            }

            return value.AddFolder(Inner, "Indoor", Outer);
        }));
        REQUIRE(world->With<Actor>(actor.Value(),
                                   [&](Actor& value) noexcept { value.SetFolderId(Inner); }));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, level, FixedId(MainId)));
    }

    UniquePtr<World> world = MakeEditorWorld(env, 2);
    REQUIRE(world.Get() != nullptr);
    auto opened = OpenLevel(env.allocator, set, *world, FixedId(MainId));
    REQUIRE(opened);
    CHECK(!opened.Value().readOnly);
    auto kept = world->With<Level>(opened.Value().level, [&](Level& value) noexcept {
        const LevelFolder* outer = value.FindFolder(Outer);
        const LevelFolder* inner = value.FindFolder(Inner);
        return value.Folders().Size() == 2u && outer != nullptr && inner != nullptr &&
               outer->label.View() == "Lights" && outer->parent == Guid{} &&
               inner->label.View() == "Indoor" && inner->parent == Outer;
    });
    CHECK(kept && kept.Value());
    bool found = false;
    world->ForEachActor([&](ObjectHandle actor) noexcept {
        auto folder =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.FolderId(); });
        if (world->GetEntityId(actor) == entity) {
            found = folder && folder.Value() == Inner;
        }
    });
    CHECK(found);
}
#endif

// 저장이 navigation system에서 레벨 데이터를 받아 bulk로 둔다(Docs/Design/Navigation 5.6절):
// 성공이면 새 byte, 짓지 않은 세션(NotReady)·다른 오류·navigation system 없음이면 옛 byte를 옮긴다,
// 사본 저장은 사본에만 쓰고 필드·저장소를 되돌린다.
TEST(LevelEditing_SavesNavigationData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-save-navigation");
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
    auto mainPath = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
    REQUIRE(mainPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, mainPath.Value(), FixedId(MainId)));
    String copyPath(env.allocator);
    REQUIRE(copyPath.TryAssign(project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Main.rasset"));

    level_navigation_test::RecordingNavigation navigation;
    const uint8 first[] = {1, 2, 3, 4, 5};
    const uint8 second[] = {9, 8, 7};
    const uint8 copied[] = {6, 6};
    UniquePtr<World> world = MakeEditorWorld(env, 9);
    REQUIRE(world.Get() != nullptr);
    REQUIRE(world->SetNavigationSystem(&navigation));
    auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId));
    REQUIRE(main);
    const ObjectHandle mainLevel = main.Value().level;
    CHECK(ReadNavigationField(set, MainId).ref.IsEmpty());

    // 성공이면 새 byte다(대기 tile이 있어도 지금 tile을 저장한다).
    REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(first)));
    navigation.exportPending = 2;
    REQUIRE(SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId)));
    CHECK(navigation.exports == 1u);
    CHECK(StoredNavigationIs(set, MainId, Span<const uint8>(first)));

    // 짓지 않은 세션·다른 오류·navigation system 없음은 옛 byte를 옮긴다.
    navigation.exportBytes.Clear();
    REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(second)));
    const ErrorCode kept[] = {ErrorCode::NotReady, ErrorCode::OutOfMemory};
    for (const ErrorCode error : kept) {
        navigation.exportError = error;
        REQUIRE(set.SetDirty(FixedId(MainId), true));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId)));
        CHECK(StoredNavigationIs(set, MainId, Span<const uint8>(first)));
    }

    REQUIRE(world->SetNavigationSystem(nullptr));
    REQUIRE(set.SetDirty(FixedId(MainId), true));
    REQUIRE(SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId)));
    CHECK(StoredNavigationIs(set, MainId, Span<const uint8>(first)));
    REQUIRE(world->SetNavigationSystem(&navigation));
    navigation.exportError = ErrorCode::None;
    navigation.exportPending = 0;
    REQUIRE(set.SetDirty(FixedId(MainId), true));
    REQUIRE(SaveLevel(env.allocator, set, lock, *world, mainLevel, FixedId(MainId)));
    CHECK(StoredNavigationIs(set, MainId, Span<const uint8>(second)));

    // 사본 저장은 사본에만 새 byte를 쓰고 필드·저장소를 되돌린다.
    const NavigationField before = ReadNavigationField(set, MainId);
    const EditorPackageInfo* info = set.Find(FixedId(MainId));
    REQUIRE(info != nullptr && info->store != nullptr);
    const usize bulkCount = info->store->Count();
    navigation.exportBytes.Clear();
    REQUIRE(navigation.exportBytes.TryAppend(Span<const uint8>(copied)));
    REQUIRE(SaveLevelCopy(env.allocator, set, *world, mainLevel, FixedId(MainId), copyPath.View()));
    CHECK(info->store->Count() == bulkCount);
    const NavigationField after = ReadNavigationField(set, MainId);
    CHECK(after.ref.SameContent(before.ref));
    CHECK(StoredNavigationIs(set, MainId, Span<const uint8>(second)));
    REQUIRE(world->SetNavigationSystem(nullptr));

    // 사본을 다른 집합이 열면 사본 byte다.
    EditorPackageSet other(env.allocator, config);
    REQUIRE(other.Initialize());
    const PackageFingerprint original = set.Find(FixedId(MainId))->fingerprint;
    REQUIRE(other.OpenFromCopy(FixedId(MainId), copyPath.View(), mainPath.Value(), &original));
    CHECK(StoredNavigationIs(other, MainId, Span<const uint8>(copied)));
}

namespace {

constexpr uint64 LitMainId = 5418;
constexpr uint64 LitCopyId = 5419;
// 조명 자료 id다(색인에 없다 — 편집 경로는 id만 옮기고 읽지 않는다).
constexpr uint64 LitDataId = 5498;

// id 레벨 대표 에셋의 lightingData 대상이다(열 수 없으면 빈 값).
AssetId LightingIdOf(EditorPackageSet& set, uint64 id) noexcept {
    const LevelAsset* level = GroupLevelAsset(set, id);
    return level != nullptr ? level->lightingData.asset : AssetId{};
}

// id 레벨 대표 에셋의 hlodData 대상이다(열 수 없으면 빈 값).
AssetId HlodDataIdOf(EditorPackageSet& set, uint64 id) noexcept {
    const LevelAsset* level = GroupLevelAsset(set, id);
    return level != nullptr ? level->hlodData.asset : AssetId{};
}

} // namespace

// Docs/Design/Ignis 14.6.7절: 편집 열기는 LevelAsset.lightingData id를 Level 레코드에 넘기고(Tryout
// 복제 본문도 같은 id), 편집 저장·사본 저장은 값을 그대로 쓰며, 복제는 사본의 값을 비운다(원본은
// 그대로). HLOD 자료도 저장과 복제에서 같다(Docs/Design/Hlod 2.4절).
TEST(LevelEditing_LightingDataPaths) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-lighting");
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
    auto mainPath = ParseLogicalPath(env.allocator, "/Game/Maps/Lit");
    REQUIRE(mainPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, mainPath.Value(), FixedId(LitMainId)));
    // 굽기 게시(IG7) 대신 대표 에셋 칸에 직접 둔다.
    {
        ObjectRegistry& registry = set.Registry();
        auto package = set.Open(FixedId(LitMainId));
        REQUIRE(package);
        auto representative = registry.FindChild(set.Access(), package.Value(), StringView());
        REQUIRE(representative);
        auto borrowed = registry.ResolveForWrite<LevelAsset>(set.Access(), representative.Value());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        REQUIRE(value.Value()->lightingData.TryAssign(FixedId(LitDataId), ""));
        REQUIRE(value.Value()->hlodData.TryAssign(LevelHlodDataId(FixedId(LitMainId)), ""));
    }

    String copyPath(env.allocator);
    REQUIRE(copyPath.TryAssign(project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Lit.rasset"));
    {
        UniquePtr<World> world = MakeEditorWorld(env, 9);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(env.allocator, set, *world, FixedId(LitMainId));
        REQUIRE(opened);
        const ObjectHandle level = opened.Value().level;
        auto lighting = world->GetLevelLightingData(level);
        CHECK(lighting && lighting.Value() == FixedId(LitDataId));
        TryoutLevelBody body(env.allocator);
        REQUIRE(EncodeLevelForTryout(env.allocator, *world, level, body));
        CHECK(body.lightingData == FixedId(LitDataId));

        // 편집 저장은 lightingData를 쓰지 않는다(이전 값 그대로).
        SpawnParams params;
        params.level = level;
        REQUIRE(world->SpawnActor<SaveActor>(params));
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, level, FixedId(LitMainId)));
        CHECK(LightingIdOf(set, LitMainId) == FixedId(LitDataId));

        // 사본 저장도 같은 값을 쓰고 원본 칸은 그대로다.
        REQUIRE(
            SaveLevelCopy(env.allocator, set, *world, level, FixedId(LitMainId), copyPath.View()));
        CHECK(LightingIdOf(set, LitMainId) == FixedId(LitDataId));
        REQUIRE(world->Shutdown());
    }

    EditorPackageSet other(env.allocator, config);
    REQUIRE(other.Initialize());
    const PackageFingerprint original = set.Find(FixedId(LitMainId))->fingerprint;
    REQUIRE(other.OpenFromCopy(FixedId(LitMainId), copyPath.View(), mainPath.Value(), &original));
    CHECK(LightingIdOf(other, LitMainId) == FixedId(LitDataId));
    CHECK(HlodDataIdOf(other, LitMainId) == LevelHlodDataId(FixedId(LitMainId)));
    // 편집 저장한 파일을 새 집합으로 다시 열어도 같은 값이다(메모리 값만 보지 않는다).
    EditorPackageSet reopened(env.allocator, config);
    REQUIRE(reopened.Initialize());
    CHECK(LightingIdOf(reopened, LitMainId) == FixedId(LitDataId));
    CHECK(HlodDataIdOf(reopened, LitMainId) == LevelHlodDataId(FixedId(LitMainId)));

    // 복제는 사본의 조명 자료를 비운다(다른 레벨 자료를 공유하지 않는다).
    auto copyLogical = ParseLogicalPath(env.allocator, "/Game/Maps/LitCopy");
    REQUIRE(copyLogical);
    Array<EditorWarning> warnings(env.allocator);
    REQUIRE(set.Duplicate(FixedId(LitMainId), copyLogical.Value(), FixedId(LitCopyId), lock,
                          &warnings));
    CHECK(LightingIdOf(set, LitCopyId).IsNull());
    CHECK(LightingIdOf(set, LitMainId) == FixedId(LitDataId));
    CHECK(HlodDataIdOf(set, LitCopyId).IsNull());
    CHECK(HlodDataIdOf(set, LitMainId) == LevelHlodDataId(FixedId(LitMainId)));
}

} // namespace level_editing_tests_file
