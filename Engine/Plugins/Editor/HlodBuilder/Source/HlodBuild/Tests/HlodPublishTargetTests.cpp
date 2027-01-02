#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <HlodBuild/HlodPublishRecord.h>
#include <HlodBuild/HlodPublishTarget.h>
#include <HlodBuild/HlodStaleAssets.h>
#include <LevelAssets/LevelHlodData.generated.h>
#include <LevelAssets/LevelHlodData.h>

// 굽기 결과의 자리와 지우는 규칙의 시험이다(Docs/Design/Hlod 2.4절, 3.6절).
namespace rocks::mesh_batch_test::hlod_publish_target_file {

namespace {

constexpr uint64 FirstAsset = 5941;
constexpr uint64 SecondAsset = 5942;
constexpr uint64 ThirdAsset = 5943;
constexpr uint64 CopiedAsset = 5944;
constexpr uint8 Garbage[] = {1, 2, 3, 4};

struct PublishScene : MeshBatchScene {
    explicit PublishScene(const char* name) noexcept : MeshBatchScene(name), data(DataOf(LevelId)) {
        // 자리는 파일이 있는 레벨에만 정한다.
        ready = ready && scene.set->Save(FixedId(LevelId), scene.lock, EditorSaveOptions{}).IsOk();
    }

    static AssetId DataOf(uint64 level) noexcept {
        return LevelHlodDataId(FixedId(level));
    }

    Allocator& GetAllocator() noexcept {
        return scene.env.allocator;
    }

    AssetIndex& Index() noexcept {
        return scene.project.index;
    }

    String Text(StringView left, StringView right) noexcept {
        auto text = TryFormat(GetAllocator(), "{}{}", left, right);
        CHECK(text);
        return text ? Move(text.Value()) : String(GetAllocator());
    }

    ErrorCode Resolve(HlodPublishTarget& out) noexcept {
        return BatchErrorOf(
            ResolveHlodPublishTarget(GetAllocator(), *scene.set, FixedId(LevelId), out));
    }

    // 소유 기록이 record인 자료 종류의 에셋을 저장한다. 내용은 보지 않는다.
    bool SaveAsset(AssetId id, StringView path, Result<Array<uint8>> record, AssetId owner,
                   AssetId uses = {}) noexcept {
        auto logical = ParseLogicalPath(GetAllocator(), path);
        if (!logical || !record ||
            !scene.set->Create(logical.Value(), GeneratedType<LevelHlodData>::Id(), id) ||
            !scene.set->WriteSaveFields(id, &Use, &uses)) {
            return false;
        }

        return scene.set->SetImportRecord(id, record.Value().View(), owner).IsOk() &&
               scene.set->Save(id, scene.lock, EditorSaveOptions{}).IsOk();
    }

    static Result<void> Use(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle asset, void* user) noexcept {
        auto borrowed = registry.ResolveForWrite<LevelHlodData>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value
                   ? value.Value()->hlodLevel.TryAssign(*static_cast<AssetId*>(user), StringView())
                   : Result<void>::Failure(value.Error());
    }

    bool SaveData(StringView path, std::initializer_list<uint64> outputs) noexcept {
        Array<HlodPublishedAsset> assets(GetAllocator());
        for (const uint64 output : outputs) {
            if (!assets.TryPushBack({FixedId(output), GeneratedType<LevelHlodData>::Id()})) {
                return false;
            }
        }

        return SaveAsset(data, path, WriteHlodDataRecord(GetAllocator(), data, assets.View()),
                         AssetId{});
    }

    bool SaveOwned(uint64 id, StringView path, AssetId uses = {}) noexcept {
        return SaveAsset(FixedId(id), path, WriteHlodAssetRecord(GetAllocator(), FixedId(id), data),
                         data, uses);
    }

    bool Link() noexcept {
        if (!scene.set->Open(FixedId(LevelId))) {
            return false;
        }

        return scene.set
            ->WriteSaveFields(
                FixedId(LevelId),
                [](ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle asset,
                   void* user) noexcept -> Result<void> {
                    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
                    if (!borrowed) {
                        return Result<void>::Failure(borrowed.Error());
                    }

                    auto value = borrowed.Value().Get();
                    return value ? value.Value()->hlodData.TryAssign(*static_cast<AssetId*>(user),
                                                                     StringView())
                                 : Result<void>::Failure(value.Error());
                },
                &data)
            .IsOk();
    }

    AssetId data;
};

} // namespace

TEST(HlodPublishTarget_NamesFollowTheLevelOnce) {
    PublishScene scene("hlod-target-names");
    REQUIRE(scene.ready);
    HlodPublishTarget target(scene.GetAllocator());
    REQUIRE(scene.Resolve(target) == ErrorCode::None);
    CHECK(target.data == scene.data && target.isNewData && !target.isLinked);
    CHECK(target.dataPath.View() == scene.Text(LevelPath, "_HlodData").View());
    CHECK(target.folder.View() == scene.Text(LevelPath, "_Hlod").View());

    // 다른 에셋이 그 이름을 쓰면 번호를 붙이고 폴더도 같은 번호다.
    REQUIRE(scene.SaveOwned(FirstAsset, target.dataPath.View()));
    REQUIRE(scene.Resolve(target) == ErrorCode::None);
    CHECK(target.dataPath.View() == scene.Text(LevelPath, "_HlodData2").View());
    CHECK(target.folder.View() == scene.Text(LevelPath, "_Hlod2").View());

    // 한번 만들면 그 이름을 쓴다.
    REQUIRE(scene.SaveData(target.dataPath.View(), {}) && scene.Link());
    REQUIRE(scene.Resolve(target) == ErrorCode::None);
    CHECK(!target.isNewData && target.isLinked);
    CHECK(target.dataPath.View() == scene.Text(LevelPath, "_HlodData2").View());
    CHECK(target.folder.View() == scene.Text(LevelPath, "_Hlod2").View());
}

TEST(HlodPublishTarget_RenamedDataKeepsItsPlace) {
    PublishScene scene("hlod-target-renamed");
    REQUIRE(scene.ready && scene.SaveData("/Game/Baked/Far7", {}));
    HlodPublishTarget target(scene.GetAllocator());
    REQUIRE(scene.Resolve(target) == ErrorCode::None);
    CHECK(!target.isNewData && target.dataPath.View() == "/Game/Baked/Far7");
    CHECK(target.folder.View() == "/Game/Baked/Far7_Hlod");
}

TEST(HlodPublishTarget_UnreadFilesMayBeTheData) {
    PublishScene scene("hlod-target-unread");
    REQUIRE(scene.ready);
    REQUIRE(scene.scene.project.files.AddFile("Broken.rasset", Span<const uint8>(Garbage)));
    REQUIRE(scene.scene.project.Rebuild());
    HlodPublishTarget target(scene.GetAllocator());
    // 자료를 만든 적이 없는 레벨은 상관없다.
    REQUIRE(scene.Resolve(target) == ErrorCode::None);
    CHECK(target.unreadFiles.IsEmpty());

    REQUIRE(scene.Link());
    CHECK(scene.Resolve(target) == ErrorCode::CorruptData);
    REQUIRE(target.unreadFiles.Size() == 1);
    CHECK(target.unreadFiles[0].View() == "Broken.rasset");

    // 자료를 읽었으면 다른 파일은 자료가 아니다.
    REQUIRE(scene.SaveData("/Game/Far_HlodData", {}));
    CHECK(scene.Resolve(target) == ErrorCode::None);
}

TEST(HlodPublishTarget_LettersSkipTakenNames) {
    PublishScene scene("hlod-target-letters");
    REQUIRE(scene.ready);
    auto first = PickHlodAssetPath(scene.GetAllocator(), *scene.scene.set, "/Game/Far", "Level");
    REQUIRE(first);
    CHECK(first.Value().View() == "/Game/Far/Level_A");
    REQUIRE(scene.SaveOwned(FirstAsset, "/Game/Far/Level_A"));
    // 읽지 못한 파일도 이름을 차지한다.
    REQUIRE(scene.scene.project.files.AddFile("Far/Level_B.rasset", Span<const uint8>(Garbage)));
    auto third = PickHlodAssetPath(scene.GetAllocator(), *scene.scene.set, "/Game/Far", "Level");
    REQUIRE(third);
    CHECK(third.Value().View() == "/Game/Far/Level_C");
}

TEST(HlodStaleAssets_OnlyWhatNothingLists) {
    PublishScene scene("hlod-stale");
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveOwned(FirstAsset, "/Game/Far/A"));
    REQUIRE(scene.SaveOwned(SecondAsset, "/Game/Far/B", FixedId(FirstAsset)));
    REQUIRE(scene.SaveOwned(ThirdAsset, "/Game/Far/C"));
    REQUIRE(scene.SaveOwned(CopiedAsset, "/Game/Far/D"));
    Array<AssetId> stale(scene.GetAllocator());
    // 자료가 없으면 무엇이 게시된 것인지 모른다.
    REQUIRE(ListHlodStaleAssets(scene.GetAllocator(), scene.Index(), scene.data, {}, stale));
    CHECK(stale.IsEmpty());

    REQUIRE(scene.SaveData("/Game/Far_HlodData", {ThirdAsset}));
    const AssetId kept[] = {FixedId(CopiedAsset), FixedId(CopiedAsset)};
    REQUIRE(ListHlodStaleAssets(scene.GetAllocator(), scene.Index(), scene.data,
                                Span<const AssetId>(kept), stale));
    REQUIRE(stale.Size() == 2);
    // 참조하는 쪽을 먼저 지운다.
    CHECK(stale[0] == FixedId(SecondAsset) && stale[1] == FixedId(FirstAsset));
}

} // namespace rocks::mesh_batch_test::hlod_publish_target_file
