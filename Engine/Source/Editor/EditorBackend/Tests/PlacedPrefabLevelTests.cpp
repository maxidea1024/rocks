#include "PlacedLevelTestSupport.h"

#include <Base/Compiler.h>
#include <Core/FileRead.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldSubsystemCatalog.h>

// 편집 레벨 세션이 레벨의 prefab 배치를 펼치는 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.16절 PF10a): 펼친 Actor와 자리, 고치지 않고 저장하면 같은 byte, 다시 열기,
// subsystem 목록이 없는 세션.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_level_tests_file {

using namespace rocks::editor_session_test;
using namespace rocks::placed_level_test;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::IsPlacedPrefabObject;

namespace {

constexpr uint64 MaxLevelFileBytes = uint64{1} << 24;
constexpr StringView GroupLevelFile = "Maps/Placed.rasset";

// prefab subsystem이 있는 catalog와 그것으로 여는 레벨 세션이다.
struct ExpandedScene {
    explicit ExpandedScene(AssetEnv& env) noexcept
        : group(env), types{PrefabSubsystem::Type()}, catalog(env.allocator) {
    }

    ~ExpandedScene() {
        levels.Reset();
        if (hasToken) {
            catalog.Remove(token);
        }
    }

    bool Start(AssetEnv& env, bool withCatalog = true) noexcept {
        auto added = catalog.Add("PlacedPrefabLevelTests", types);
        if (!added || !group.Start(env)) {
            return false;
        }

        token = added.Value();
        hasToken = true;
        EditorLevelSessionConfig config;
        config.assets = &group.base.session;
        config.types = &env.types;
        config.names = &env.names;
        config.subsystemCatalog = withCatalog ? &catalog : nullptr;
        auto made = UniquePtr<EditorLevelSession>::TryMake(env.allocator, env.allocator, config);
        if (!made) {
            return false;
        }

        levels = Move(made.Value());
        return true;
    }

    // 배치가 펼친 Actor다(하나가 아니면 null).
    ObjectHandle Expanded() noexcept {
        World& world = *levels->GetWorld();
        ObjectHandle found;
        uint32 count = 0;
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (world.GetActorLedgerEntry(actor) != 0) {
                found = actor;
                ++count;
            }
        });
        return count == 1 ? found : ObjectHandle{};
    }

    bool ReadLevelFile(Array<uint8>& out) noexcept {
        const String path = group.base.ContentPath(GroupLevelFile);
        bool existed = false;
        return ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxLevelFileBytes, out,
                             existed) &&
               existed;
    }

    bool SaveSettled() noexcept {
        World& world = *levels->GetWorld();
        return (world.IsSettled() || world.Settle()) && levels->Save();
    }

    GroupScene group;
    WorldSubsystemType types[1];
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken token{};
    UniquePtr<EditorLevelSession> levels;
    bool hasToken = false;
};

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

} // namespace

TEST(PlacedPrefabLevel_OpenExpandsPlacements) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExpandedScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(levels.Open(FixedId(GroupLevelId)));
    CHECK(levels.OpenResult().failedPlacements == 0);
    CHECK(!levels.IsReadOnly() && !levels.IsDirty());

    World& world = *levels.GetWorld();
    const auto* prefabs = world.GetSubsystem<PrefabSubsystem>();
    REQUIRE(prefabs != nullptr);
    CHECK(prefabs->Supply() != nullptr && prefabs->Manager() == nullptr);
    CHECK(prefabs->Prefabs()->InstanceCount() == 1);
    const ObjectHandle actor = scene.Expanded();
    REQUIRE(!actor.IsNull());
    CHECK(IsPlacedPrefabObject(world, actor));

    // 다시 열어도 같다. 앞 World의 공급과 원형은 그 World와 함께 사라졌다.
    REQUIRE(levels.Close());
    REQUIRE(levels.Open(FixedId(GroupLevelId)));
    CHECK(!scene.Expanded().IsNull());
}

TEST(PlacedPrefabLevel_UnchangedSaveKeepsBytes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExpandedScene scene(env);
    REQUIRE(scene.Start(env));
    Array<uint8> before(env.allocator);
    REQUIRE(scene.ReadLevelFile(before));
    REQUIRE(!before.IsEmpty());

    REQUIRE(scene.levels->Open(FixedId(GroupLevelId)));
    REQUIRE(!scene.Expanded().IsNull());
    REQUIRE(scene.SaveSettled());
    Array<uint8> after(env.allocator);
    REQUIRE(scene.ReadLevelFile(after));
    CHECK(SameBytes(before.View(), after.View()));

    // 펼친 것이 본문으로 저장되지 않았다: 다시 열면 여전히 하나다.
    REQUIRE(scene.levels->Close(true));
    REQUIRE(scene.levels->Open(FixedId(GroupLevelId)));
    CHECK(!scene.Expanded().IsNull());
}

// subsystem 목록이 없는 세션은 전처럼 펼치지 않고, 배치는 저장해도 남는다.
TEST(PlacedPrefabLevel_WithoutSubsystemStaysFolded) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ExpandedScene scene(env);
    REQUIRE(scene.Start(env, false));
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(levels.Open(FixedId(GroupLevelId)));
    World& world = *levels.GetWorld();
    CHECK(world.GetSubsystem<PrefabSubsystem>() == nullptr);
    CHECK(scene.Expanded().IsNull());
    CHECK(FirstGroupPlacement(world, levels.Level()).prefab == FixedId(GroupPrefabId));
}

} // namespace placed_prefab_level_tests_file

#endif
