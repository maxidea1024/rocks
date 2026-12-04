#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 편집기 레벨 저장·열기 시험이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.2절 LP3, 4.4절 LP6):
// 빈 레벨 두 개(Other·Main)를 새로 만들어 편집 World에 열고 Actor를 더해 저장한다. Main의 Actor는
// 일반 에셋 Base(Hard — assetReferences), 색인에 없는 에셋(경고·목록 밖), Other Actor의 Entity
// ID(entityLevels 행 — 대상 Level의 패키지), 패키지 없는 Level의 Actor Entity ID(대상 미정 —
// 경고)를 가리킨다. 저장한 두 레벨을 다른 편집 World에 열면 Actor 수가 같고 읽기 전용이 아니다.
// 다시 저장하면 대상이 상주하지 않는 값은 이전 행을 이어 쓴다. 읽기 전용 표시한 패키지는 저장이
// 거부한다.
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::SaveActor;
namespace level_editing_tests_file {

namespace {

constexpr uint64 OtherId = 5401;
constexpr uint64 MainId = 5402;
constexpr uint64 MissingAssetId = 5499;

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
        CHECK(other.Value().actors == 0 && !other.Value().readOnly);
        SpawnParams inOther;
        inOther.level = other.Value().level;
        auto target = world->SpawnActor<SaveActor>(inOther);
        REQUIRE(target);
        const Guid targetEntity = world->GetEntityId(target.Value());
        auto savedOther =
            SaveLevel(env.allocator, set, lock, *world, other.Value().level, FixedId(OtherId));
        REQUIRE(savedOther);
        CHECK(savedOther.Value().actors == 1);

        // 패키지 없는 Level의 Actor다(entityLevels 대상 미정).
        auto loose = world->CreateLevel("Loose");
        REQUIRE(loose);
        SpawnParams inLoose;
        inLoose.level = loose.Value();
        auto looseActor = world->SpawnActor<SaveActor>(inLoose);
        REQUIRE(looseActor);
        const Guid looseEntity = world->GetEntityId(looseActor.Value());

        // Main: Base·없는 에셋·다른 Level 값 둘.
        auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId));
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
        CHECK(savedMain.Value().actors == 2 && savedMain.Value().missingReferences == 1 &&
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
        CHECK(asset->actorCount == 2);
        auto entry = project.index.FindById(FixedId(MainId));
        REQUIRE(entry);
        CHECK(HasTag(*entry.Value(), LevelActorsTagKey, "2"));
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
        CHECK(main.Value().actors == 2 && !main.Value().readOnly &&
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

} // namespace level_editing_tests_file
