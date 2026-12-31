#include "AssetDatabaseTestSupport.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorCopyFields.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Base/InitializerList.h>
#include <Platform/File.h>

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
constexpr uint64 AliasId = 2864;
constexpr int32 EditedValue = 41;
constexpr int32 FieldValue = 93;
constexpr int32 FreshValue = 17;
constexpr StringView HeroFile = "Hero.rasset";
constexpr uint64 MaxCopyBytes = 1024 * 1024;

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

// WriteDerivedCopy의 채우기에 넘기는 값이다. 만든 에셋이 target을 Hard로 가리킨다.
struct DerivedFill {
    ObjectHandle target;
    uint32 calls = 0;
    bool fails = false;
};

Result<void> FillDerived(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle made, void* user) noexcept {
    DerivedFill& fill = *static_cast<DerivedFill*>(user);
    ++fill.calls;
    if (fill.fails) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    TestRequiredAsset* value = Pointer<TestRequiredAsset>(registry, made);
    if (value == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto linked = registry.SetReference(access, made, value->target, fill.target);
    return linked ? Result<void>::Success() : Result<void>::Failure(linked.Error());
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

// Content 상대 이름 relative 파일을 제자리에서 bytes로 다시 쓴다(CreateAlways — 이미 연 핸들도 새
// 내용을 본다, 바깥 도구가 같은 파일을 덮어쓰는 경우).
bool RewriteInPlace(Allocator& allocator, SaveScene& scene, StringView relative,
                    Span<const uint8> bytes) noexcept {
    String path(allocator);
    if (!path.TryAssign(scene.project.layout.ContentDirectory(AssetMount::Game)) ||
        !path.TryAppend("/") || !path.TryAppend(relative)) {
        return false;
    }

    platform::File file;
    return file.Open(scene.project.files, path.View().Data(), path.View().ByteCount(),
                     platform::FileOpenMode::CreateAlways) &&
           file.WriteAll(bytes.Data(), bytes.Size()).status && file.Close();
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

// 다른 id로 쓴 사본: 그 id의 패키지로 읽히고 내용은 메모리 상태다. 집합·원래 파일은 그대로고, 같은
// 내용은 같은 byte다. null id와 자기 id는 거부하고 아무것도 쓰지 않는다.
TEST(EditorPackageSet_WriteAliasCopy) {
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
    const String copy = CopyPath(env, scene, "Alias");
    REQUIRE(set.WriteAliasCopy(FixedId(HeroId), FixedId(AliasId), copy.View()));
    CHECK(info->id == FixedId(HeroId) && info->generation == generation && info->dirty);
    CHECK(SameBytes(files.Bytes(HeroFile), sources.hero.View()));
    CHECK(set.Find(FixedId(AliasId)) == nullptr);
    const String again = CopyPath(env, scene, "AliasAgain");
    REQUIRE(set.WriteAliasCopy(FixedId(HeroId), FixedId(AliasId), again.View()));
    Array<uint8> first(env.allocator);
    Array<uint8> second(env.allocator);
    bool existed = false;
    REQUIRE(ReadWholeFile(files, copy.View(), MaxCopyBytes, first, existed) && existed);
    REQUIRE(ReadWholeFile(files, again.View(), MaxCopyBytes, second, existed) && existed);
    CHECK(!first.IsEmpty() && SameBytes(first.View(), second.View()));

    {
        EditorPackageSet other(env.allocator, scene.Config(env));
        REQUIRE(other.Initialize());
        auto aliasPath = ParseLogicalPath(env.allocator, "/Game/Alias");
        REQUIRE(aliasPath);
        REQUIRE(other.OpenFromCopy(FixedId(AliasId), copy.View(), aliasPath.Value(), nullptr));
        TestAsset* opened = AssetOfId(other, AliasId);
        REQUIRE(opened != nullptr);
        CHECK(opened->value == EditedValue);
        // 원래 id로는 열리지 않는다(헤더의 id가 다르다).
        auto heroPath = ParseLogicalPath(env.allocator, "/Game/Hero");
        REQUIRE(heroPath);
        const PackageFingerprint fingerprint = info->fingerprint;
        CHECK(other.OpenFromCopy(FixedId(HeroId), copy.View(), heroPath.Value(), &fingerprint)
                  .Error() == ErrorCode::StaleHandle);
    }

    const String refused = CopyPath(env, scene, "AliasRefused");
    CHECK(set.WriteAliasCopy(FixedId(HeroId), AssetId{}, refused.View()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(set.WriteAliasCopy(FixedId(HeroId), FixedId(HeroId), refused.View()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(set.WriteAliasCopy(FixedId(AliasId), FixedId(HeroId), refused.View()).Error() ==
          ErrorCode::NotFound);
    CHECK(!Exists(files, refused) && !HasTemporary(files));
}

// 열린 에셋에서 만든 다른 타입의 에셋을 쓴다: 파일은 새 id와 타입, 채운 참조를 갖는다. 집합에는
// 아무것도 남지 않아 같은 id로 다시 쓸 수 있고 같은 내용은 같은 byte다. 채우기가 실패하면 쓰지
// 않는다.
TEST(EditorPackageSet_WriteDerivedCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    EditorPackageSet& set = scene.set;
    DerivedFill fill;
    const TypeId type = IdOf<TestRequiredAsset>();
    const String copy = CopyPath(env, scene, "Derived");
    CHECK(set.WriteDerivedCopy(FixedId(HeroId), FixedId(AliasId), type, &FillDerived, &fill,
                               copy.View())
              .Error() == ErrorCode::NotFound);
    CHECK(fill.calls == 0);

    REQUIRE(set.Open(FixedId(HeroId)));
    const EditorPackageInfo* info = set.Find(FixedId(HeroId));
    REQUIRE(info != nullptr);
    const uint64 generation = info->generation;
    const usize opened = set.Count();
    fill.target = RepresentativeOf(set, HeroId);
    REQUIRE(!fill.target.IsNull());
    REQUIRE(set.WriteDerivedCopy(FixedId(HeroId), FixedId(AliasId), type, &FillDerived, &fill,
                                 copy.View()));
    CHECK(fill.calls == 1);
    CHECK(set.Count() == opened && set.Find(FixedId(AliasId)) == nullptr);
    info = set.Find(FixedId(HeroId));
    REQUIRE(info != nullptr);
    CHECK(info->generation == generation && !info->dirty);

    AssetIndexEntry entry(env.allocator);
    REQUIRE(scene.project.index.ReadFileEntry(files, AssetMount::Game, "Derived.rasset",
                                              copy.View(), PackageReadOptions{}, entry));
    CHECK(entry.id == FixedId(AliasId) && entry.type == type);
    CHECK(entry.path.View() == "/Game/Derived");
    REQUIRE(entry.dependencies.Size() == 1);
    CHECK(entry.dependencies[0].asset == FixedId(HeroId));
    CHECK(entry.dependencies[0].kind == PackageDependencyKind::Hard);

    // 채우기가 실패해도 남는 것이 없다.
    const String refused = CopyPath(env, scene, "DerivedRefused");
    fill.fails = true;
    CHECK(set.WriteDerivedCopy(FixedId(HeroId), FixedId(AliasId), type, &FillDerived, &fill,
                               refused.View())
              .Error() == ErrorCode::NotReady);
    CHECK(set.Count() == opened && !Exists(files, refused));
    fill.fails = false;

    const String again = CopyPath(env, scene, "DerivedAgain");
    REQUIRE(set.WriteDerivedCopy(FixedId(HeroId), FixedId(AliasId), type, &FillDerived, &fill,
                                 again.View()));
    Array<uint8> first(env.allocator);
    Array<uint8> second(env.allocator);
    bool existed = false;
    REQUIRE(ReadWholeFile(files, copy.View(), MaxCopyBytes, first, existed) && existed);
    REQUIRE(ReadWholeFile(files, again.View(), MaxCopyBytes, second, existed) && existed);
    CHECK(!first.IsEmpty() && SameBytes(first.View(), second.View()));

    // 거부: 채우기·타입·id가 없음, 자기 id, 이미 열린 id.
    REQUIRE(set.Open(FixedId(LeafId)));
    const uint32 calls = fill.calls;
    const auto refuses = [&](AssetId alias, TypeId made, bool hasFill) noexcept {
        return set.WriteDerivedCopy(FixedId(HeroId), alias, made, hasFill ? &FillDerived : nullptr,
                                    &fill, refused.View())
                   .Error() == ErrorCode::InvalidArgument;
    };
    CHECK(refuses(FixedId(AliasId), type, false));
    CHECK(refuses(FixedId(AliasId), TypeId{}, true));
    CHECK(refuses(AssetId{}, type, true));
    CHECK(refuses(FixedId(HeroId), type, true));
    CHECK(refuses(FixedId(LeafId), type, true));
    CHECK(fill.calls == calls && !Exists(files, refused) && !HasTemporary(files));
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

// 제자리에서 다시 쓴 원래 파일: bulk를 모두 읽은 패키지의 캐시된 핸들이 새 내용을 보아 저장 byte
// 재사용의 CRC가 틀려도 사본 쓰기·덮어쓰기 저장은 메모리 raw로 다시 부호화해 성공한다(캐시 상태에
// 기대지 않는다 — 19.7절 한계와 전제, AssetSystem 5.5절 3). 먼저 저장해 파일 entry를 편집 codec
// (Zstd)으로 만들고, 캐시된 핸들이 열린 채로 그 entry의 저장 byte만 뒤집는다(지문 그대로).
TEST(EditorPackageSet_CopyAfterInPlaceRewrite) {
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
    REQUIRE(info != nullptr && info->store != nullptr);
    TestAsset* hero = AssetOf(set, info->package);
    REQUIRE(hero != nullptr);
    REQUIRE(set.MarkDirty(FixedId(HeroId)));
    REQUIRE(set.Save(FixedId(HeroId), scene.lock, EditorSaveOptions{}));
    auto pixels = info->store->ReadBulk(hero->pixels);
    REQUIRE(pixels);
    Array<uint8> expected(env.allocator);
    REQUIRE(expected.TryAppend(pixels.Value()));
    CHECK(info->store->UnloadedCount() == 0);
    const PackageFingerprint fingerprint = info->fingerprint;

    // 저장 byte 읽기가 핸들을 캐시에 둔다. 파일에서 그 byte 자리를 찾아 뒤집은 내용을 만든다.
    auto stored = info->store->ReadStoredBulk(hero->pixels);
    REQUIRE(stored && stored.Value().codec == BulkCodec::Zstd);
    Array<uint8> storedBytes(env.allocator);
    REQUIRE(storedBytes.TryAppend(stored.Value().stored));
    Array<uint8> saved(env.allocator);
    REQUIRE(saved.TryAppend(files.Bytes(HeroFile)));
    REQUIRE(!storedBytes.IsEmpty() && storedBytes.Size() <= saved.Size());
    usize found = saved.Size();
    for (usize at = 0; at + storedBytes.Size() <= saved.Size() && found == saved.Size(); ++at) {
        if (SameBytes(Span<const uint8>(saved.Data() + at, storedBytes.Size()),
                      storedBytes.View())) {
            found = at;
        }
    }

    REQUIRE(found != saved.Size());
    Array<uint8> damaged(env.allocator);
    REQUIRE(damaged.TryAppend(saved.View()));
    for (usize at = 0; at < storedBytes.Size(); ++at) {
        damaged[found + at] = static_cast<uint8>(damaged[found + at] ^ 0x5a);
    }

    REQUIRE(RewriteInPlace(env.allocator, scene, HeroFile, damaged.View()));
    hero->value = EditedValue;
    REQUIRE(set.MarkDirty(FixedId(HeroId)));
    const String copy = CopyPath(env, scene, "Hero");
    REQUIRE(set.WriteCopy(FixedId(HeroId), copy.View()));

    // 저장한 내용으로 되돌리고 다른 집합에서 사본을 열어 bulk를 대조한다.
    REQUIRE(RewriteInPlace(env.allocator, scene, HeroFile, saved.View()));
    {
        EditorPackageSet other(env.allocator, scene.Config(env));
        REQUIRE(other.Initialize());
        auto heroPath = ParseLogicalPath(env.allocator, "/Game/Hero");
        REQUIRE(heroPath);
        REQUIRE(other.OpenFromCopy(FixedId(HeroId), copy.View(), heroPath.Value(), &fingerprint));
        const EditorPackageInfo* opened = other.Find(FixedId(HeroId));
        TestAsset* openedHero = AssetOfId(other, HeroId);
        REQUIRE(opened != nullptr && openedHero != nullptr);
        CHECK(openedHero->value == EditedValue);
        auto copied = opened->store->ReadBulk(openedHero->pixels);
        REQUIRE(copied);
        CHECK(SameBytes(copied.Value(), expected.View()));
    }

    // 덮어쓰기 저장도 같다(핸들을 다시 캐시에 두고 뒤집는다).
    REQUIRE(info->store->ReadStoredBulk(hero->pixels));
    REQUIRE(RewriteInPlace(env.allocator, scene, HeroFile, damaged.View()));
    EditorSaveOptions options;
    options.overwriteExternal = true;
    REQUIRE(set.Save(FixedId(HeroId), scene.lock, options));
    CHECK(!info->dirty && !HasTemporary(files));
    auto resaved = info->store->ReadBulk(hero->pixels);
    REQUIRE(resaved);
    CHECK(SameBytes(resaved.Value(), expected.View()));
}

// 복제 원본에 읽지 않은 bulk가 있고 원본 파일이 사라졌거나 바뀌었으면 LostBulk다(WriteCopy·저장과
// 같은 결정적 규칙 — 19.7절 한계와 전제).
TEST(EditorPackageSet_DuplicateLostBulk) {
    for (bool removed : {true, false}) {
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
        REQUIRE(info != nullptr && info->store != nullptr);
        REQUIRE(info->store->UnloadedCount() == 1);
        files.Remove(HeroFile);
        if (removed) {
            REQUIRE(set.MarkMissing(FixedId(HeroId)));
        } else {
            REQUIRE(files.AddFile(HeroFile, sources.villain.View()));
        }

        auto target = ParseLogicalPath(env.allocator, "/Game/Copied");
        REQUIRE(target);
        AssetDiagnostic failure;
        auto duplicated = set.Duplicate(FixedId(HeroId), target.Value(), FixedId(OtherId),
                                        scene.lock, nullptr, &failure);
        CHECK(!duplicated && duplicated.Error() == ErrorCode::StaleHandle);
        CHECK(failure.code == AssetDiagnosticCode::LostBulk && failure.detail == 1 &&
              failure.section == static_cast<uint32>(PackageSectionKind::Bulk));
        CHECK(set.Find(FixedId(OtherId)) == nullptr && !files.Has("Copied.rasset") &&
              !HasTemporary(files));
    }
}

// 새 패키지 사본: 첫 저장이 만들 파일 경로가 OS 상한을 넘으면 InvalidPath / CapacityExceeded다
// (Create와 같다 — 루트가 긴 메모리 프로젝트).
TEST(EditorPackageSet_OpenFromCopyPathLimit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    String root(env.allocator);
    REQUIRE(root.TryAppend(MemoryRoot) && root.TryAppend("/"));
    // "/Content/" + "Big" + 확장자 + 임시 접미사가 상한을 막 넘는 루트 길이다.
    constexpr usize ContentPrefixBytes = 9;
    constexpr usize NameBytes = 3;
    const usize fixed = ContentPrefixBytes + NameBytes + EditorPackageExtension.ByteCount() +
                        TemporaryFileSuffixBytes;
    while (root.View().ByteCount() + fixed <= MaxNativePathBytes()) {
        REQUIRE(root.TryAppend("r"));
    }

    ProjectLayout longLayout(env.allocator);
    REQUIRE(longLayout.Initialize(root.View(), StringView()));
    MemoryFileSystem longFiles(env.allocator, longLayout.ContentDirectory(AssetMount::Game));
    REQUIRE(longFiles.Ready());
    AssetIndex longIndex(env.allocator, longLayout);
    REQUIRE(longIndex.Rebuild(longFiles, PackageReadOptions{}));
    EditorPackageSetConfig config = scene.Config(env);
    config.files = &longFiles;
    config.layout = &longLayout;
    config.index = &longIndex;
    EditorPackageSet longSet(env.allocator, config);
    REQUIRE(longSet.Initialize());
    auto big = ParseLogicalPath(env.allocator, "/Game/Big");
    REQUIRE(big);
    AssetDiagnostic failure;
    auto opened = longSet.OpenFromCopy(FixedId(FreshId), "C:/Saved/Big.rasset", big.Value(),
                                       nullptr, nullptr, &failure);
    CHECK(!opened && opened.Error() == ErrorCode::CapacityExceeded &&
          failure.code == AssetDiagnosticCode::InvalidPath);
    CHECK(longSet.Count() == 0);
}

} // namespace editor_package_copy_tests_file
