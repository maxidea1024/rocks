#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// World 문서의 레벨 패키지 추적·저장 시험이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.5절
// "ST4e5 구현 세부" ST4e5a): TrackLevels 규칙, 편입한 Level 안 Spawn이 그 레벨 패키지를 dirty로
// 두고 SaveLevel이 지우며, 저장 뒤 undo는 fence로 다시 dirty다. 앞검사 NotReady·NotFound·Busy.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace world_document_level_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using editor::SpawnActorRecorded;
using editor::TransactionScope;
using editor::WorldDocument;
using world_fixture::SaveActor;

namespace {

constexpr uint64 MainLevelId = 5601;
constexpr uint64 UnknownLevelId = 5699;

// 레벨 패키지 장면이다: 디스크 임시 루트(잠금), 메모리 파일 시스템, LevelAsset hook을 건 편집 집합,
// 새 레벨 Main을 편입한 편집 World와 그 문서(TrackLevels 전 — 시험이 건다). 소멸: 문서 → World →
// 집합.
struct Scene {
    explicit Scene(AssetEnv& env) noexcept
        : allocator(env.allocator), root("world-document-level"),
          project(env.allocator, root.Root()), hooks(env.allocator, env.types) {
    }

    ~Scene() {
        document.Reset();
        world.Reset();
    }

    bool Start(AssetEnv& env) noexcept {
        if (!RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(env.modules) || !root.made ||
            !project.ready || !project.files.Ready() || !project.Rebuild() ||
            !RegisterLevelAssetHooks(hooks)) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(made.Value());
        auto path = ParseLogicalPath(allocator, "/Game/Maps/Main");
        if (!path ||
            !NewLevelAsset(allocator, *set, env.types, path.Value(), FixedId(MainLevelId))) {
            return false;
        }

        WorldDesc desc;
        desc.name = "WorldDocumentLevel";
        desc.kind = WorldKind::Editor;
        desc.context = {0x57444c56ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, env.types, desc);
        if (!created || !created.Value()->Initialize()) {
            return false;
        }

        world = Move(created.Value());
        auto opened = OpenLevel(allocator, *set, *world, FixedId(MainLevelId));
        if (!opened) {
            return false;
        }

        level = opened.Value().level;
        auto documentMade = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (!documentMade) {
            return false;
        }

        document = Move(documentMade.Value());
        return true;
    }

    const EditorPackageInfo* Main() const noexcept {
        return set->Find(FixedId(MainLevelId));
    }

    Allocator& allocator;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    ObjectHandle level{};
};

} // namespace

// TrackLevels는 Start 전 한 번만, 그 전 SaveLevel은 NotReady다. 새 레벨을 저장하면 깨끗해지고,
// Level 안 Spawn(기록)이 dirty로 두고 저장이 지운다. 저장 뒤 undo는 저장 수가 바뀌어
// dirty다(fence). 열린 Transaction 안은 Busy, 편입하지 않은 id는 NotFound다.
TEST(WorldDocument_TrackAndSaveLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    WorldDocument& document = *scene.document;
    CHECK(document.SaveLevel(FixedId(MainLevelId), scene.lock).Error() == ErrorCode::NotReady);
    REQUIRE(document.TrackLevels(*scene.set));
    CHECK(document.TrackLevels(*scene.set).Error() == ErrorCode::InvalidArgument);
    REQUIRE(document.Start());

    // 새 레벨(unsaved)을 저장한다.
    AssetDiagnostic failure;
    auto first = document.SaveLevel(FixedId(MainLevelId), scene.lock, &failure);
    REQUIRE(first);
    CHECK(first.Value().actors == 0);
    REQUIRE(scene.Main() != nullptr);
    CHECK(!scene.Main()->dirty && !scene.Main()->unsaved);
    const uint64 savesAfterFirst = scene.Main()->saves;
    CHECK(document.SaveLevel(FixedId(UnknownLevelId), scene.lock).Error() == ErrorCode::NotFound);

    // Level 안 Spawn은 그 레벨 패키지를 dirty로 둔다.
    SpawnParams params;
    params.level = scene.level;
    {
        TransactionScope scope(document.History(), "Add Actor");
        auto spawned = SpawnActorRecorded<SaveActor>(document.History(), *scene.world, params);
        REQUIRE(spawned);
        CHECK(scene.Main()->dirty);
        // 열린 Transaction 안은 Busy다.
        CHECK(document.SaveLevel(FixedId(MainLevelId), scene.lock).Error() == ErrorCode::Busy);
    }

    auto second = document.SaveLevel(FixedId(MainLevelId), scene.lock, &failure);
    REQUIRE(second);
    CHECK(second.Value().actors == 1);
    CHECK(!scene.Main()->dirty && scene.Main()->saves == savesAfterFirst + 1);

    // 저장 뒤 undo: 기록부는 그대로라 되돌리고, 저장 수가 바뀌었으므로 dirty다.
    REQUIRE(document.History().Undo());
    CHECK(scene.Main()->dirty);
    // 안전 지점 밖(미룬 효과·파괴 대기)이면 Busy, 정리 뒤 저장하면 다시 깨끗하다.
    if (!scene.world->IsSettled()) {
        CHECK(document.SaveLevel(FixedId(MainLevelId), scene.lock).Error() == ErrorCode::Busy);
        REQUIRE(scene.world->Settle());
    }

    auto third = document.SaveLevel(FixedId(MainLevelId), scene.lock, &failure);
    REQUIRE(third);
    CHECK(third.Value().actors == 0 && !scene.Main()->dirty);
}

} // namespace world_document_level_tests_file

#endif
