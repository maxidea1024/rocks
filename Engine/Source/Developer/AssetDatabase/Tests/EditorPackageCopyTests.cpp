#include "AssetDatabaseTestSupport.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorCopyFields.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/FileError.h>

// 열린 패키지의 같은 id 사본 쓰기(WriteCopy)와 사본으로 열기(OpenFromCopy) 시험이다
// (Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.9절 6·7 — ST4e4a).
using namespace rocks;
namespace editor_package_copy_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;

namespace {

constexpr uint64 FreshId = 2861;
constexpr uint64 OtherId = 2862;
constexpr uint64 ThirdId = 2863;
constexpr int32 EditedValue = 41;
constexpr int32 FieldValue = 93;
constexpr int32 FreshValue = 17;
constexpr StringView HeroFile = "Hero.rasset";

// 자동 저장 자리의 사본 경로다("<Saved>/Autosaves/Game/<name>.rasset").
// 만들지 못하면 빈 경로다(쓰기가 InvalidPath로 실패한다).
String CopyPath(AssetEnv& env, SaveScene& scene, StringView name) noexcept {
    String path(env.allocator);
    const bool made = path.TryAssign(scene.project.layout.SavedDirectory()) &&
                      path.TryAppend("/Autosaves/Game/") && path.TryAppend(name) &&
                      path.TryAppend(".rasset");
    if (!made) {
        path.Clear();
    }

    return path;
}

// 절대 경로 파일이 있는지다.
bool Exists(MemoryFileSystem& files, const String& path) noexcept {
    platform::FileInfo info;
    return static_cast<bool>(files.Stat(path.View().Data(), path.View().ByteCount(), info));
}

TestAsset* AssetOfId(EditorPackageSet& set, uint64 id) noexcept {
    const EditorPackageInfo* info = set.Find(FixedId(id));
    return info != nullptr ? AssetOf(set, info->package) : nullptr;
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

// 대표 에셋 value를 사본에만 넣는 저장 필드다(이전 값을 쥐었다가 되돌린다).
class ValueFields final : public EditorCopyFields {
public:
    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext&,
                       ObjectHandle asset) noexcept override {
        ++writes;
        TestAsset* value = Pointer<TestAsset>(registry, asset);
        if (value == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        previous = value->value;
        value->value = FieldValue;
        return failWrite ? Result<void>::Failure(ErrorCode::InvalidArgument)
                         : Result<void>::Success();
    }

    void Restore(ObjectRegistry& registry, const ObjectAccessContext&,
                 ObjectHandle asset) noexcept override {
        ++restores;
        if (TestAsset* value = Pointer<TestAsset>(registry, asset)) {
            value->value = previous;
        }
    }

    int32 previous = 0;
    uint32 writes = 0;
    uint32 restores = 0;
    bool failWrite = false;
};

} // namespace

// 사본 쓰기: 집합(세대·dirty·saves·지문·파일 이름)과 원래 파일이 그대로이고 사본은 메모리 상태다
// (다른 집합에서 열어 본다). 필드 콜백은 사본에만 들어가고 값은 되돌린다(실패한 Write도 Restore).
TEST(EditorPackageSet_WriteCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    EditorPackageSet& set = scene.set;
    REQUIRE(set.Open(FixedId(HeroId)));
    const EditorPackageInfo* info = set.Find(FixedId(HeroId));
    REQUIRE(info != nullptr);
    TestAsset* hero = AssetOf(set, info->package);
    REQUIRE(hero != nullptr);
    hero->value = EditedValue;
    REQUIRE(set.MarkDirty(FixedId(HeroId)));
    const uint64 generation = info->generation;
    const PackageFingerprint fingerprint = info->fingerprint;
    const String copy = CopyPath(env, scene, "Hero");
    Array<EditorWarning> warnings(env.allocator);
    REQUIRE(set.WriteCopy(FixedId(HeroId), copy.View(), nullptr, &warnings));
    CHECK(info->generation == generation && info->dirty && info->saves == 0 && !info->unsaved);
    CHECK(info->fingerprint == fingerprint && info->fileName.View() == HeroFile);
    CHECK(SameBytes(files.Bytes(HeroFile), sources.hero.View()));
    CHECK(Exists(files, copy) && !HasTemporary(files) && warnings.IsEmpty());

    // 필드 콜백: 사본에만 FieldValue, 집합 값은 EditedValue 그대로.
    ValueFields fields;
    const String fieldCopy = CopyPath(env, scene, "HeroFields");
    REQUIRE(set.WriteCopy(FixedId(HeroId), fieldCopy.View(), &fields));
    CHECK(fields.writes == 1 && fields.restores == 1 && hero->value == EditedValue);
    CHECK(info->generation == generation);

    // 다른 집합에서 사본을 연다(같은 원래 파일 지문).
    {
        EditorPackageSet other(env.allocator, scene.Config(env));
        REQUIRE(other.Initialize());
        auto heroPath = ParseLogicalPath(env.allocator, "/Game/Hero");
        REQUIRE(heroPath);
        REQUIRE(other.OpenFromCopy(FixedId(HeroId), copy.View(), heroPath.Value(), &fingerprint));
        TestAsset* opened = AssetOfId(other, HeroId);
        REQUIRE(opened != nullptr);
        CHECK(opened->value == EditedValue);
        REQUIRE(other.Close(FixedId(HeroId)));
        REQUIRE(
            other.OpenFromCopy(FixedId(HeroId), fieldCopy.View(), heroPath.Value(), &fingerprint));
        opened = AssetOfId(other, HeroId);
        REQUIRE(opened != nullptr);
        CHECK(opened->value == FieldValue);
    }

    // 실패한 Write도 되돌리고 아무것도 쓰지 않는다.
    ValueFields failing;
    failing.failWrite = true;
    const String failedCopy = CopyPath(env, scene, "HeroFailed");
    auto failed = set.WriteCopy(FixedId(HeroId), failedCopy.View(), &failing);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    CHECK(failing.restores == 1 && hero->value == EditedValue && !Exists(files, failedCopy));
}

// 사본 쓰기 거부: 열리지 않음, Content 아래·부모 없는 경로, 읽기 전용, 원래 파일이 사라졌는데
// 읽지 않은 bulk(LostBulk). 아무것도 쓰지 않는다.
TEST(EditorPackageSet_WriteCopyRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    EditorPackageSet& set = scene.set;
    const String copy = CopyPath(env, scene, "Rejected");
    CHECK(set.WriteCopy(FixedId(HeroId), copy.View()).Error() == ErrorCode::NotFound);
    REQUIRE(set.Open(FixedId(HeroId)));
    REQUIRE(set.Open(FixedId(LeafId)));

    String inContent(env.allocator);
    REQUIRE(inContent.TryAssign(scene.project.layout.ContentDirectory(AssetMount::Game)));
    REQUIRE(inContent.TryAppend("/Copies/Hero.rasset"));
    const StringView paths[] = {inContent.View(), "Hero.rasset", ""};
    for (StringView path : paths) {
        AssetDiagnostic failure;
        auto refused = set.WriteCopy(FixedId(HeroId), path, nullptr, nullptr, &failure);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::InvalidPath);
    }

    REQUIRE(set.MarkReadOnly(FixedId(LeafId)));
    AssetDiagnostic readOnly;
    auto newer = set.WriteCopy(FixedId(LeafId), copy.View(), nullptr, nullptr, &readOnly);
    CHECK(!newer && newer.Error() == ErrorCode::Unsupported &&
          readOnly.code == AssetDiagnosticCode::NewerVersion);

    files.Remove(HeroFile);
    AssetDiagnostic lost;
    auto refused = set.WriteCopy(FixedId(HeroId), copy.View(), nullptr, nullptr, &lost);
    CHECK(!refused && refused.Error() == ErrorCode::StaleHandle &&
          lost.code == AssetDiagnosticCode::LostBulk && lost.detail == 1);
    CHECK(!Exists(files, copy) && !HasTemporary(files));
}

// 사본으로 열기: 내용은 사본, dirty, 파일 이름·지문은 원래 파일, 원래 파일 그대로, bulk는 사본에서
// 뗐다(사본을 지운 뒤 저장 — bulk 보존). 이미 열림 AlreadyExists, 사본 없음 MissingFile, 사본 id가
// 다르면 ExternalModification.
TEST(EditorPackageSet_OpenFromCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    EditorPackageSet& set = scene.set;
    auto heroPath = ParseLogicalPath(env.allocator, "/Game/Hero");
    REQUIRE(heroPath);
    REQUIRE(set.Open(FixedId(HeroId)));
    PackageFingerprint fingerprint = set.Find(FixedId(HeroId))->fingerprint;
    AssetOfId(set, HeroId)->value = EditedValue;
    REQUIRE(set.MarkDirty(FixedId(HeroId)));
    const String copy = CopyPath(env, scene, "Hero");
    REQUIRE(set.WriteCopy(FixedId(HeroId), copy.View()));
    CHECK(set.OpenFromCopy(FixedId(HeroId), copy.View(), heroPath.Value(), &fingerprint).Error() ==
          ErrorCode::AlreadyExists);
    REQUIRE(set.Close(FixedId(HeroId)));

    Array<EditorWarning> warnings(env.allocator);
    AssetDiagnostic failure;
    REQUIRE(set.OpenFromCopy(FixedId(HeroId), copy.View(), heroPath.Value(), &fingerprint,
                             &warnings, &failure));
    const EditorPackageInfo* info = set.Find(FixedId(HeroId));
    REQUIRE(info != nullptr);
    CHECK(info->dirty && !info->unsaved && info->fileName.View() == HeroFile);
    CHECK(info->fingerprint == fingerprint && info->saves == 0);
    CHECK(info->store != nullptr && !info->store->IsAttached());
    CHECK(SameBytes(files.Bytes(HeroFile), sources.hero.View()));
    TestAsset* hero = AssetOfId(set, HeroId);
    REQUIRE(hero != nullptr);
    CHECK(hero->value == EditedValue);

    // 사본을 지워도 저장한다(원래 파일에 — bulk는 메모리에 있다).
    REQUIRE(files.Delete(copy.View().Data(), copy.View().ByteCount()));
    REQUIRE(set.Save(FixedId(HeroId), scene.lock, EditorSaveOptions{}));
    CHECK(!info->dirty && !SameBytes(files.Bytes(HeroFile), sources.hero.View()));
    auto pixels = info->store->ReadBulk(hero->pixels);
    REQUIRE(pixels);
    CHECK(SameBytes(pixels.Value(), sources.pixels.View()));

    // 사본 없음·사본 id가 다름.
    const String gone = CopyPath(env, scene, "Gone");
    REQUIRE(set.Close(FixedId(HeroId)));
    REQUIRE(set.Open(FixedId(HeroId)));
    fingerprint = set.Find(FixedId(HeroId))->fingerprint;
    REQUIRE(set.Open(FixedId(LeafId)));
    const String leafCopy = CopyPath(env, scene, "Leaf");
    REQUIRE(set.WriteCopy(FixedId(LeafId), leafCopy.View()));
    REQUIRE(set.Close(FixedId(HeroId)));
    failure = AssetDiagnostic{};
    auto missing = set.OpenFromCopy(FixedId(HeroId), gone.View(), heroPath.Value(), &fingerprint,
                                    nullptr, &failure);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound &&
          failure.code == AssetDiagnosticCode::MissingFile);
    failure = AssetDiagnostic{};
    auto mismatched = set.OpenFromCopy(FixedId(HeroId), leafCopy.View(), heroPath.Value(),
                                       &fingerprint, nullptr, &failure);
    CHECK(!mismatched && mismatched.Error() == ErrorCode::StaleHandle &&
          failure.code == AssetDiagnosticCode::ExternalModification);
    CHECK(set.Find(FixedId(HeroId)) == nullptr);
}

// 낡은 사본: 원래 파일이 그 뒤 바뀌거나 지워졌으면, 또는 그때 파일이 있었다는 지문 없이 색인에 id가
// 있으면 StaleAutosave이고 아무것도 열리지 않는다.
TEST(EditorPackageSet_OpenFromCopyStale) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    EditorPackageSet& set = scene.set;
    auto heroPath = ParseLogicalPath(env.allocator, "/Game/Hero");
    REQUIRE(heroPath);
    REQUIRE(set.Open(FixedId(HeroId)));
    const PackageFingerprint fingerprint = set.Find(FixedId(HeroId))->fingerprint;
    const String copy = CopyPath(env, scene, "Hero");
    REQUIRE(set.WriteCopy(FixedId(HeroId), copy.View()));
    REQUIRE(set.Close(FixedId(HeroId)));

    auto stale = [&](const PackageFingerprint* original) noexcept {
        AssetDiagnostic failure;
        auto opened = set.OpenFromCopy(FixedId(HeroId), copy.View(), heroPath.Value(), original,
                                       nullptr, &failure);
        CHECK(!opened && opened.Error() == ErrorCode::StaleHandle &&
              failure.code == AssetDiagnosticCode::StaleAutosave);
        CHECK(set.Find(FixedId(HeroId)) == nullptr);
    };
    stale(nullptr);
    files.Remove(HeroFile);
    REQUIRE(files.AddFile(HeroFile, sources.villain.View()));
    stale(&fingerprint);
    files.Remove(HeroFile);
    stale(&fingerprint);
    REQUIRE(files.AddFile(HeroFile, sources.hero.View()));
    REQUIRE(set.OpenFromCopy(FixedId(HeroId), copy.View(), heroPath.Value(), &fingerprint));
}

// 새 패키지 복구: unsaved·논리 경로·dirty로 열고 저장이 파일을 만든다. 그 뒤(저장됨) 같은 사본은
// StaleAutosave, 경로를 다른 열린 패키지가 점유하면 DuplicatePath다.
TEST(EditorPackageSet_OpenFromCopyNewPackage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    EditorPackageSet& set = scene.set;
    auto freshPath = ParseLogicalPath(env.allocator, "/Game/Fresh/New");
    auto otherPath = ParseLogicalPath(env.allocator, "/Game/Fresh/Other");
    REQUIRE(freshPath && otherPath);
    REQUIRE(set.Create(freshPath.Value(), TestAssetType(), FixedId(FreshId)));
    AssetOfId(set, FreshId)->value = FreshValue;
    const String copy = CopyPath(env, scene, "Fresh");
    REQUIRE(set.WriteCopy(FixedId(FreshId), copy.View()));
    CHECK(set.Find(FixedId(FreshId))->unsaved && !files.Has("Fresh/New.rasset"));
    REQUIRE(set.Close(FixedId(FreshId)));

    REQUIRE(set.OpenFromCopy(FixedId(FreshId), copy.View(), freshPath.Value(), nullptr));
    const EditorPackageInfo* info = set.Find(FixedId(FreshId));
    REQUIRE(info != nullptr);
    CHECK(info->unsaved && info->dirty && info->fileName.IsEmpty());
    CHECK(info->logicalPath.View() == freshPath.Value().Text());
    CHECK(AssetOfId(set, FreshId)->value == FreshValue);
    REQUIRE(set.Save(FixedId(FreshId), scene.lock, EditorSaveOptions{}));
    CHECK(files.Has("Fresh/New.rasset") && !info->unsaved);

    REQUIRE(set.Close(FixedId(FreshId)));
    AssetDiagnostic failure;
    auto saved = set.OpenFromCopy(FixedId(FreshId), copy.View(), freshPath.Value(), nullptr,
                                  nullptr, &failure);
    CHECK(!saved && failure.code == AssetDiagnosticCode::StaleAutosave);

    REQUIRE(set.Create(otherPath.Value(), TestAssetType(), FixedId(OtherId)));
    const String otherCopy = CopyPath(env, scene, "Other");
    REQUIRE(set.WriteCopy(FixedId(OtherId), otherCopy.View()));
    REQUIRE(set.Close(FixedId(OtherId)));
    REQUIRE(set.Create(otherPath.Value(), TestAssetType(), FixedId(ThirdId)));
    failure = AssetDiagnostic{};
    auto occupied = set.OpenFromCopy(FixedId(OtherId), otherCopy.View(), otherPath.Value(), nullptr,
                                     nullptr, &failure);
    CHECK(!occupied && occupied.Error() == ErrorCode::AlreadyExists &&
          failure.code == AssetDiagnosticCode::DuplicatePath);
    CHECK(set.Find(FixedId(OtherId)) == nullptr);
}

} // namespace editor_package_copy_tests_file
