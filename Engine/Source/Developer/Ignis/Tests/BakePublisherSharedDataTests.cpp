#include "BakePublishFixture.h"

#include <AssetRuntime/PackageFormat.h>
#include <Base/InitializerList.h>

// 여러 Level이 같은 조명 자료를 가리킬 때의 게시다(Docs/Design/Ignis 14.16.1절 "함께 가리키는
// 자료").
namespace rocks::bake_publish_test {

namespace {

constexpr StringView CopyFile = "Content/Maps/Copy.rasset";
constexpr StringView CopyPath = "/Game/Maps/Copy";
constexpr StringView CopyDataPath = "/Game/Maps/Copy_LightingData";
constexpr StringView SecondDataPath = "/Game/Maps/Main_LightingData2";
constexpr StringView MainTexturePrefix = "Content/Maps/Main_LightingData_";
constexpr uint64 UntaggedLevelId = 0x5003;

// Level 하나만 고른 굽기로 바꾸고, 그 Level을 level로 바꾼다.
void BakeOnly(PublishBake& bake, AssetId level) noexcept {
    bake.KeepOnly(MainIndex);
    const AssetId main = FixedId(MainLevelId);
    const auto replace = [&](AssetId& id) noexcept { id = id == main ? level : id; };
    BakeExtractResult& extracted = bake.extracted;
    replace(extracted.mainLevel);
    for (AssetId& id : extracted.publishLevels) {
        replace(id);
    }

    for (AssetId& id : extracted.bakedLevels) {
        replace(id);
    }

    for (auto& fingerprint : extracted.levelFingerprints) {
        replace(fingerprint.level);
    }

    for (BakeTargetLevel& target : extracted.lightLevels) {
        replace(target.level);
    }

    for (BakeTargetLevel& target : extracted.instanceLevels) {
        replace(target.level);
    }
}

// level만 구워 저장하고 자료의 id를 돌려준다. 실패하면 빈 id다.
AssetId PublishOnly(AssetEnv& env, PublishScene& scene, AssetService& service, AssetId level,
                    uint32 version) noexcept {
    Array<AssetId> open(env.allocator);
    PublishBake bake(env.allocator, version);
    BakeOnly(bake, level);
    BakePublisher publisher;
    if (!service.Packages().CollectOpen(open) || !bake.Publish(service, scene.lock, publisher) ||
        publisher.Levels().Size() != 1 || !publisher.Levels()[0].isPublished) {
        return {};
    }

    const AssetId data = publisher.Levels()[0].data;
    if (publisher.Levels()[0].isLevelModified &&
        !service.Packages().Save(level, scene.lock, EditorSaveOptions{})) {
        return {};
    }

    return service.Packages().CloseTemporary(open.View()) ? data : AssetId{};
}

AssetId IdAt(AssetEnv& env, AssetService& service, StringView path) noexcept {
    auto found =
        service.Packages().Index()->FindByPath(ParseLogicalPath(env.allocator, path).Value());
    return found ? found.Value()->id : AssetId{};
}

// Main을 굽고 저장한 뒤 그 파일을 Copy로 복사한다.
bool PublishThenCopyFile(AssetEnv& env, PublishScene& scene, AssetId& data) noexcept {
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    if (!service.Initialize()) {
        return false;
    }

    data = PublishOnly(env, scene, service, FixedId(MainLevelId), 1);
    Array<uint8> level(env.allocator);
    return !data.IsNull() && level.TryAppend(scene.files.Bytes(MainFile)) &&
           scene.files.AddFile(CopyFile, level.View());
}

// Copy 파일을 읽을 수 없게 한다. keepsId면 헤더는 그대로라 에셋 id까지는 읽힌다.
bool BreakCopy(AssetEnv& env, PublishScene& scene, bool keepsId) noexcept {
    Array<uint8> bytes(env.allocator);
    if (!bytes.TryAppend(scene.files.Bytes(CopyFile)) || bytes.Size() <= PackageHeaderBytes) {
        return false;
    }

    for (usize at = keepsId ? PackageHeaderBytes : 0; at < bytes.Size(); ++at) {
        bytes[at] = static_cast<uint8>(~bytes[at]);
    }

    scene.files.Remove(CopyFile);
    return scene.files.AddFile(CopyFile, bytes.View());
}

// 탐색기로 복사한 Level의 id를 고친다.
AssetId FixCopy(AssetEnv& env, PublishScene& scene, AssetService& service) noexcept {
    AssetFixIdResult fixed(env.allocator);
    return service.FixDuplicateId(scene.lock, CopyPath, fixed) ? fixed.newId : AssetId{};
}

} // namespace

// 파일로 복사한 Level을 구우면 자기 자료를 만들고, 원본의 자료와 텍스처는 그대로다.
TEST(BakePublisher_CopiedLevelFileMakesItsOwnData) {
    AssetEnv env;
    PublishScene scene(env, "publish-copied");
    REQUIRE(scene.ready);
    AssetId data;
    REQUIRE(PublishThenCopyFile(env, scene, data));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetId copy = FixCopy(env, scene, service);
    REQUIRE(!copy.IsNull());
    const ContentSnapshot before(env.allocator, scene.files);
    const AssetId copyData = PublishOnly(env, scene, service, copy, 2);
    REQUIRE(!copyData.IsNull());
    CHECK(!(copyData == data));
    CHECK(copyData == IdAt(env, service, CopyDataPath));
    CHECK(before.IsKeptIn(scene.files, CopyFile));

    // 그 뒤로는 저마다 자기 자료를 이어 쓴다.
    CHECK(PublishOnly(env, scene, service, copy, 3) == copyData);
    CHECK(PublishOnly(env, scene, service, FixedId(MainLevelId), 4) == data);
    CHECK(!scene.files.Has("Content/Maps/Main_LightingData2.rasset"));
}

// 원본을 먼저 다시 구워도 사본이 가리키는 자료와 텍스처는 그대로다.
TEST(BakePublisher_RebakeKeepsDataOfCopiedLevel) {
    AssetEnv env;
    PublishScene scene(env, "publish-copied-first");
    REQUIRE(scene.ready);
    AssetId data;
    REQUIRE(PublishThenCopyFile(env, scene, data));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetId copy = FixCopy(env, scene, service);
    REQUIRE(!copy.IsNull());
    const ContentSnapshot before(env.allocator, scene.files);
    const AssetId mainData = PublishOnly(env, scene, service, FixedId(MainLevelId), 2);
    REQUIRE(!mainData.IsNull());
    CHECK(!(mainData == data));
    CHECK(mainData == IdAt(env, service, SecondDataPath));
    CHECK(before.IsKeptIn(scene.files, MainFile));
    CHECK(PublishOnly(env, scene, service, copy, 3) == data);
    CHECK(PublishOnly(env, scene, service, FixedId(MainLevelId), 4) == mainData);
}

// 자료 파일을 받지 못했으면 텍스처에 주인이 없어 보인다. 다른 Level도 가리키는 자료의 것이면
// 지우지 않고, 새 자료는 다른 id와 다른 이름으로 만든다.
TEST(BakePublisher_MissingDataOfTwoLevelsKeepsTextures) {
    for (const bool isCopyFirst : {false, true}) {
        AssetEnv env;
        PublishScene scene(env, "publish-copied-missing");
        REQUIRE(scene.ready);
        AssetId data;
        REQUIRE(PublishThenCopyFile(env, scene, data));
        scene.files.Remove(MainDataFile);
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        const AssetId copy = FixCopy(env, scene, service);
        REQUIRE(!copy.IsNull());
        const ContentSnapshot before(env.allocator, scene.files);
        const AssetId first = isCopyFirst ? copy : FixedId(MainLevelId);
        const AssetId made = PublishOnly(env, scene, service, first, 2);
        REQUIRE(!made.IsNull());
        CHECK(!(made == data));
        CHECK(before.IsKeptIn(scene.files, isCopyFirst ? CopyFile : MainFile));
        CHECK(!scene.files.Has(MainDataFile));
    }
}

// 새로 만든 자료를 없는 자료의 이름으로 옮겨도, 그 이름으로 남은 텍스처는 다른 Level의 것이다.
TEST(BakePublisher_MovedDataKeepsTexturesOfMissingData) {
    AssetEnv env;
    PublishScene scene(env, "publish-moved-data");
    REQUIRE(scene.ready);
    AssetId data;
    REQUIRE(PublishThenCopyFile(env, scene, data));
    scene.files.Remove(MainDataFile);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(!FixCopy(env, scene, service).IsNull());
    const ContentSnapshot before(env.allocator, scene.files);
    const AssetId made = PublishOnly(env, scene, service, FixedId(MainLevelId), 2);
    REQUIRE(!made.IsNull());
    CHECK(made == IdAt(env, service, SecondDataPath));
    AssetMoveResult moved(env.allocator);
    REQUIRE(service.Move(scene.lock, SecondDataPath, MainDataPath, moved));
    CHECK(PublishOnly(env, scene, service, FixedId(MainLevelId), 3) == made);
    CHECK(before.IsKeptIn(scene.files, {}, MainTexturePrefix));
}

// 자료 파일이 없고 읽지 못한 Level이 있으면, 남은 텍스처는 그 Level의 것일 수 있다.
TEST(BakePublisher_MissingDataOfUnreadableLevelKeepsTextures) {
    for (const bool keepsId : {false, true}) {
        AssetEnv env;
        PublishScene scene(env, "publish-unreadable-missing");
        REQUIRE(scene.ready);
        AssetId data;
        REQUIRE(PublishThenCopyFile(env, scene, data));
        {
            AssetService service(env.allocator, scene.layout, scene.Config(env));
            REQUIRE(service.Initialize());
            REQUIRE(!FixCopy(env, scene, service).IsNull());
        }

        REQUIRE(BreakCopy(env, scene, keepsId));
        scene.files.Remove(MainDataFile);
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        const ContentSnapshot before(env.allocator, scene.files);
        const AssetId made = PublishOnly(env, scene, service, FixedId(MainLevelId), 2);
        REQUIRE(!made.IsNull());
        CHECK(!(made == data));
        CHECK(made == IdAt(env, service, SecondDataPath));
        CHECK(before.IsKeptIn(scene.files, MainFile));
        CHECK(PublishOnly(env, scene, service, FixedId(MainLevelId), 3) == made);
        CHECK(before.IsKeptIn(scene.files, MainFile));
    }
}

// 읽지 못한 자료 파일의 이름에는 새 자료를 만들지 않는다.
TEST(BakePublisher_UnreadableDataKeepsItsName) {
    AssetEnv env;
    PublishScene scene(env, "publish-unreadable-data");
    REQUIRE(scene.ready);
    const uint8 broken[] = {1, 2, 3, 4};
    REQUIRE(scene.files.AddFile(MainDataFile, broken));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetId made = PublishOnly(env, scene, service, FixedId(MainLevelId), 1);
    REQUIRE(!made.IsNull());
    CHECK(made == IdAt(env, service, SecondDataPath));
    CHECK(SameBytes(scene.files.Bytes(MainDataFile), broken));
}

// 연결 태그 없이 저장된 Level은 무엇을 가리키는지 모르므로 의존만으로 쓰는 것으로 본다.
TEST(BakePublisher_LevelWithoutLinkTagCounts) {
    AssetEnv env;
    PublishScene scene(env, "publish-no-tag");
    REQUIRE(scene.ready);
    AssetId data;
    REQUIRE(PublishThenCopyFile(env, scene, data));
    {
        RootRef<Package> package;
        auto* level = Pointer<LevelAsset>(
            *env.source, MakeAsset<LevelAsset>(*env.source, UntaggedLevelId, package));
        REQUIRE(level != nullptr && level->lightingData.TryAssign(data, ""));
        const Array<uint8> bytes =
            Write(env.allocator, *env.source, package.Handle(), EditorOptions());
        scene.files.Remove(CopyFile);
        REQUIRE(!bytes.IsEmpty() && scene.files.AddFile(CopyFile, bytes.View()));
    }

    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const ContentSnapshot before(env.allocator, scene.files);
    const AssetId made = PublishOnly(env, scene, service, FixedId(MainLevelId), 2);
    REQUIRE(!made.IsNull());
    CHECK(!(made == data));
    CHECK(before.IsKeptIn(scene.files, MainFile));
}

// 에디터의 복제는 연결을 비우므로 처음 굽는 Level이다. 복제하려면 Level에 본문이 있어야 한다.
TEST(BakePublisher_DuplicatedLevelMakesItsOwnData) {
    AssetEnv env;
    PublishScene scene(env, "publish-duplicated");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetId main = FixedId(MainLevelId);
    REQUIRE(service.Packages().Open(main));
    REQUIRE(FillNewLevelAsset(env.allocator, service.Packages(), env.types, main));
    REQUIRE(service.Packages().Save(main, scene.lock, EditorSaveOptions{}));
    REQUIRE(service.Packages().CloseTemporary({}));
    const AssetId data = PublishOnly(env, scene, service, main, 1);
    REQUIRE(!data.IsNull());
    AssetDuplicateResult duplicated(env.allocator);
    REQUIRE(service.Duplicate(scene.lock, "/Game/Maps/Main", CopyPath, duplicated));
    const ContentSnapshot before(env.allocator, scene.files);
    const AssetId copyData = PublishOnly(env, scene, service, duplicated.id, 2);
    REQUIRE(!copyData.IsNull());
    CHECK(copyData == IdAt(env, service, CopyDataPath));
    CHECK(before.IsKeptIn(scene.files, CopyFile));
    CHECK(PublishOnly(env, scene, service, FixedId(MainLevelId), 3) == data);
}

// 에디터에서 이름을 바꾼 Level은 쓰던 자료를 이어 쓴다.
TEST(BakePublisher_MovedLevelKeepsData) {
    AssetEnv env;
    PublishScene scene(env, "publish-moved");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetId data = PublishOnly(env, scene, service, FixedId(MainLevelId), 1);
    REQUIRE(!data.IsNull());
    AssetMoveResult moved(env.allocator);
    REQUIRE(service.Move(scene.lock, "/Game/Maps/Main", "/Game/Maps/Moved", moved));
    CHECK(PublishOnly(env, scene, service, FixedId(MainLevelId), 2) == data);
    CHECK(!scene.files.Has("Content/Maps/Moved_LightingData.rasset"));
}

// 저장하지 않은 연결도 연결이다.
TEST(BakePublisher_UnsavedLinkOfAnotherLevelCounts) {
    AssetEnv env;
    PublishScene scene(env, "publish-unsaved-link");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetId data = PublishOnly(env, scene, service, FixedId(MainLevelId), 1);
    REQUIRE(!data.IsNull());
    LevelAsset* sub = OpenValue<LevelAsset>(service, FixedId(SubLevelId));
    REQUIRE(sub != nullptr);
    REQUIRE(sub->lightingData.TryAssign(data, ""));
    REQUIRE(service.Packages().MarkDirty(FixedId(SubLevelId)));
    PublishBake bake(env.allocator, 2);
    BakeOnly(bake, FixedId(MainLevelId));
    BakePublisher publisher;
    REQUIRE(publisher.Begin(bake.Desc(service, scene.lock)));
    REQUIRE(publisher.Levels().Size() == 1);
    CHECK(publisher.Levels()[0].error == ErrorCode::None);
    CHECK(!(publisher.Levels()[0].data == data));
}

// 읽지 못한 파일이 있으면 그것도 이 자료를 가리키는 Level일 수 있다. 이름이 이 Level의 것인
// 자료만 이어 쓰므로, 깨진 파일이 남아 있어도 구울 때마다 자료가 늘지는 않는다.
TEST(BakePublisher_UnreadableFileKeepsDataOfOtherNames) {
    AssetEnv env;
    PublishScene scene(env, "publish-unreadable");
    REQUIRE(scene.ready);
    const uint8 broken[] = {1, 2, 3, 4};
    REQUIRE(scene.files.AddFile("Content/Maps/Broken.rasset", broken));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const AssetId data = PublishOnly(env, scene, service, FixedId(MainLevelId), 1);
    REQUIRE(!data.IsNull());
    CHECK(PublishOnly(env, scene, service, FixedId(MainLevelId), 2) == data);

    AssetMoveResult moved(env.allocator);
    REQUIRE(service.Move(scene.lock, "/Game/Maps/Main", "/Game/Maps/Moved", moved));
    const ContentSnapshot before(env.allocator, scene.files);
    const AssetId made = PublishOnly(env, scene, service, FixedId(MainLevelId), 3);
    REQUIRE(!made.IsNull());
    CHECK(!(made == data));
    CHECK(made == IdAt(env, service, "/Game/Maps/Moved_LightingData"));
    CHECK(before.IsKeptIn(scene.files, "Content/Maps/Moved.rasset"));
    CHECK(PublishOnly(env, scene, service, FixedId(MainLevelId), 4) == made);
}

} // namespace rocks::bake_publish_test
