#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Core/Text/FixedStringBuilder.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <PrefabEditor/PrefabEditSession.h>

#include "PrefabSaveTestScene.h"

// prefab이 레벨을 가리키는 값의 의존과 원본 레벨 태그 시험이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.2절 MB1·16.43.4절): LevelInstanceActor::level은 Hard 의존이고,
// LevelMeshBatchActor::sourceLevel은 의존이 아니라 태그와 PrefabAsset::meshBatchSource다. 그래서
// 묶음 prefab을 열어도 원본 레벨이 열리지 않는다. 태그는 다시 저장·복제·묶음 복제 뒤에도 맞는다.
namespace rocks::prefab_placement_test::mesh_batch_source_file {

namespace {

using namespace save_test;

// 원본 레벨과 그 사본, prefab 사본이다.
constexpr uint64 SourceId = 5951;
constexpr const char* SourcePath = "/Game/Maps/BatchSource";
constexpr uint64 SourceCopyId = 5952;
constexpr const char* SourceCopyPath = "/Game/Maps/BatchSourceCopy";
constexpr uint64 PlainCopyId = 5953;
constexpr const char* PlainCopyPath = "/Game/Prefabs/BatchPlainCopy";
constexpr uint64 GroupCopyId = 5954;
constexpr const char* GroupCopyPath = "/Game/Prefabs/BatchGroupCopy";
constexpr uint64 SourceWorldSalt = 40;
constexpr auto NoDependency = static_cast<PackageDependencyKind>(0);

// 새 레벨을 만들어 저장한다(첫 저장이 색인 항목을 만든다).
bool SaveSourceLevel(SaveScene& save) noexcept {
    PlacementScene& scene = save.scene;
    auto logical = ParseLogicalPath(scene.env.allocator, SourcePath);
    if (!logical || !NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types,
                                   logical.Value(), FixedId(SourceId))) {
        return false;
    }

    UniquePtr<World> world = scene.MakeWorld("BatchSourceEditor", SourceWorldSalt);
    if (world.Get() == nullptr) {
        return false;
    }

    auto opened = OpenLevel(scene.env.allocator, *scene.set, *world, FixedId(SourceId));
    const bool saved = opened && SaveLevel(scene.env.allocator, *scene.set, scene.lock, *world,
                                           opened.Value().level, FixedId(SourceId))
                                     .IsOk();
    return world->Shutdown().IsOk() && saved;
}

// 원본이 SourceId인 묶음 Actor를 편집 레벨에 둔다(실패하면 null).
ObjectHandle SpawnBatch(SaveScene& save) noexcept {
    const ObjectHandle actor = save.Spawn<LevelMeshBatchActor>();
    const bool assigned = save.side.world
                              ->With<LevelMeshBatchActor>(actor,
                                                          [](LevelMeshBatchActor& value) noexcept {
                                                              return value.sourceLevel.TryAssign(
                                                                  FixedId(SourceId), "");
                                                          })
                              .IsOk();
    return assigned ? actor : ObjectHandle{};
}

// id prefab의 원본 레벨 태그 수와, 그 값이 모두 source인지다.
struct SourceTags {
    usize count = 0;
    bool match = true;
};

SourceTags TagsOf(SaveScene& save, uint64 id, uint64 source) noexcept {
    SourceTags out;
    char storage[64];
    FixedStringBuilder text{Span<char>(storage)};
    auto entry = save.scene.project.index.FindById(FixedId(id));
    if (!entry || !text.TryAppendFormat("{}", FixedId(source).value)) {
        return SourceTags{0, false};
    }

    for (const PackageTag& tag : entry.Value()->tags) {
        if (tag.key.View() == PrefabMeshBatchSourceTagKey) {
            ++out.count;
            out.match = out.match && tag.value.View() == text.View();
        }
    }

    return out;
}

bool HasSource(SaveScene& save, uint64 id, uint64 source) noexcept {
    const PrefabAsset* asset = save.Asset(id);
    const SourceTags tags = TagsOf(save, id, source);
    return asset != nullptr && asset->meshBatchSource == FixedId(source) && tags.count == 1 &&
           tags.match;
}

// 묶음 복제의 원본 찾기와 bulk 읽기다(열린 패키지).
Result<ObjectHandle> FindBatchSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

Result<Span<const uint8>> ReadBatchBulk(void* user, AssetId original,
                                        const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

} // namespace

// EditorOnly가 아닌 레벨 쓰임은 지금처럼 Hard다: 레벨 인스턴스가 게임에서 읽을 레벨이 쿠킹 대상에
// 든다(WorldStreaming 3.10절 3). 같은 레벨을 묶음 원본으로도 가리키면 Hard가 이긴다.
TEST(PrefabAsset_LevelInstanceTargetStaysHard) {
    SaveScene save("prefab-level-hard");
    REQUIRE(save.ready);
    REQUIRE(SaveSourceLevel(save));
    const ObjectHandle actor = save.Spawn<LevelInstanceActor>();
    REQUIRE(
        save.side.world->With<LevelInstanceActor>(actor, [](LevelInstanceActor& value) noexcept {
            return value.level.TryAssign(FixedId(SourceId), "");
        }));
    const ObjectHandle roots[] = {actor};
    REQUIRE(save.Save(save.Input({}, roots)));

    CHECK(save.DependencyOf(OuterId, SourceId) == PackageDependencyKind::Hard);
    // 묶음이 아니므로 원본 태그는 없다.
    CHECK(save.Asset(OuterId)->meshBatchSource.IsNull());
    CHECK(TagsOf(save, OuterId, SourceId).count == 0);

    const ObjectHandle both[] = {actor, SpawnBatch(save)};
    REQUIRE(!both[1].IsNull());
    REQUIRE(save.Save(save.Input({}, both)));
    CHECK(save.DependencyOf(OuterId, SourceId) == PackageDependencyKind::Hard);
}

// 묶음 prefab의 원본 레벨은 의존이 아니라 태그다. prefab만 다시 열면 원본 레벨은 열리지 않는다.
TEST(PrefabAsset_MeshBatchSourceIsTagNotDependency) {
    SaveScene save("prefab-batch-source");
    REQUIRE(save.ready);
    REQUIRE(SaveSourceLevel(save));
    const ObjectHandle roots[] = {SpawnBatch(save)};
    REQUIRE(!roots[0].IsNull());
    REQUIRE(save.Save(save.Input({}, roots)));

    CHECK(save.DependencyOf(OuterId, SourceId) == NoDependency);
    CHECK(HasSource(save, OuterId, SourceId));
    {
        const PrefabAsset* asset = save.Asset(OuterId);
        REQUIRE(asset != nullptr);
        CHECK(asset->assetReferences.IsEmpty() && asset->editorAssetReferences.IsEmpty() &&
              asset->softReferences.IsEmpty());
    }

    EditorPackageSet& set = *save.scene.set;
    REQUIRE(set.Close(FixedId(OuterId)));
    REQUIRE(set.Close(FixedId(SourceId)));
    REQUIRE(set.Open(FixedId(OuterId)));
    CHECK(set.Find(FixedId(SourceId)) == nullptr);
    // 파일에서 다시 읽은 값도 같다.
    CHECK(HasSource(save, OuterId, SourceId));

    // 다시 저장해도 원본 레벨을 열지 않는다.
    REQUIRE(save.Save(save.Input({}, roots)));
    CHECK(set.Find(FixedId(SourceId)) == nullptr);
}

// 편집 세션에서 다시 저장해도 원본이 남고, 묶음이 아닌 본문으로 바꾸면 태그가 사라진다. 묶음
// Actor가 다른 Actor와 함께 있으면 이 도구의 prefab이 아니므로 태그가 없다.
TEST(PrefabAsset_MeshBatchSourceFollowsBody) {
    SaveScene save("prefab-batch-resave");
    REQUIRE(save.ready);
    REQUIRE(SaveSourceLevel(save));
    const ObjectHandle batch = SpawnBatch(save);
    REQUIRE(!batch.IsNull());
    const ObjectHandle roots[] = {batch};
    REQUIRE(save.Save(save.Input({}, roots)));

    Allocator& allocator = save.scene.env.allocator;
    {
        EditorSide edit(save.scene);
        REQUIRE(edit.Start(SourceWorldSalt + 1));
        auto level = edit.world->CreateLevel("BatchEdit");
        REQUIRE(level);
        PrefabEditSession session(allocator);
        PrefabEditOpenInput input;
        input.set = save.scene.set.Get();
        input.placements = edit.placements.Get();
        input.asset = FixedId(OuterId);
        input.level = level.Value();
        REQUIRE(OpenPrefabAssetForEditing(input, session));
        REQUIRE(edit.world->Settle());
        REQUIRE(SavePrefab(allocator, *save.scene.set, save.scene.lock, *edit.world,
                           session.SaveInput(*edit.prefabs), FixedId(OuterId)));
    }

    CHECK(HasSource(save, OuterId, SourceId));

    const ObjectHandle both[] = {batch, save.Spawn<SaveActor>()};
    REQUIRE(save.Save(save.Input({}, both)));
    CHECK(save.Asset(OuterId)->meshBatchSource.IsNull());
    CHECK(TagsOf(save, OuterId, SourceId).count == 0);

    REQUIRE(save.Save(save.Input({}, roots)));
    CHECK(HasSource(save, OuterId, SourceId));
    const ObjectHandle other[] = {both[1]};
    REQUIRE(save.Save(save.Input({}, other)));
    CHECK(save.Asset(OuterId)->meshBatchSource.IsNull());
    CHECK(TagsOf(save, OuterId, SourceId).count == 0);
}

// 복제: prefab만 복제하면 사본도 같은 원본을 가리킨다. 원본 레벨과 함께 복제하면 사본 레벨을
// 가리키고, 본문의 sourceLevel도 같다. 원본 prefab은 그대로다.
TEST(PrefabAsset_MeshBatchSourceDuplicates) {
    SaveScene save("prefab-batch-duplicate");
    REQUIRE(save.ready);
    REQUIRE(SaveSourceLevel(save));
    const ObjectHandle roots[] = {SpawnBatch(save)};
    REQUIRE(!roots[0].IsNull());
    REQUIRE(save.Save(save.Input({}, roots)));

    Allocator& allocator = save.scene.env.allocator;
    EditorPackageSet& set = *save.scene.set;
    auto plainPath = ParseLogicalPath(allocator, PlainCopyPath);
    REQUIRE(plainPath);
    REQUIRE(
        set.Duplicate(FixedId(OuterId), plainPath.Value(), FixedId(PlainCopyId), save.scene.lock));
    CHECK(HasSource(save, PlainCopyId, SourceId));

    REQUIRE(set.Open(FixedId(SourceId)));
    // from 순이다(OuterId < SourceId).
    const PackageAssetRemap table[] = {{FixedId(OuterId), FixedId(GroupCopyId)},
                                       {FixedId(SourceId), FixedId(SourceCopyId)}};
    REQUIRE(GuidLess(table[0].from.value, table[1].from.value));
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), access, save.scene.hooks, table,
                              &FindBatchSource, &set, &ReadBatchBulk);
    auto levelPath = ParseLogicalPath(allocator, SourceCopyPath);
    auto prefabPath = ParseLogicalPath(allocator, GroupCopyPath);
    REQUIRE(levelPath && prefabPath);
    REQUIRE(set.Duplicate(FixedId(SourceId), levelPath.Value(), FixedId(SourceCopyId), table,
                          save.scene.lock, nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(OuterId), prefabPath.Value(), FixedId(GroupCopyId), table,
                          save.scene.lock, nullptr, nullptr, &group));
    CHECK(HasSource(save, GroupCopyId, SourceCopyId));
    CHECK(HasSource(save, OuterId, SourceId));

    auto placed = save.Place(FirstInstance, GroupCopyId, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    auto source = save.side.world->With<LevelMeshBatchActor>(
        save.side.ActorOf(placed.Value()),
        [](LevelMeshBatchActor& value) noexcept { return value.sourceLevel.asset; });
    REQUIRE(source);
    CHECK(source.Value() == FixedId(SourceCopyId));
}

} // namespace rocks::prefab_placement_test::mesh_batch_source_file
