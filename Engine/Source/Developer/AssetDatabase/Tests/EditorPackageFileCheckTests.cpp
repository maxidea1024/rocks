#include "AssetDatabaseTestSupport.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/FileError.h>

#include <Base/InitializerList.h>

// 열린 패키지의 디스크 대조(CheckFile)·사라진 파일 표시(MarkMissing)·외부 변경 덮어쓰기
// (overwriteExternal) 시험이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.6절, AssetSystem
// 7.1절 23 요청 5·8 — ST4e3).
using namespace rocks;
namespace editor_package_file_check_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;

namespace {

constexpr uint64 FreshId = 2853;
constexpr uint64 OtherId = 2854;
constexpr StringView LeafFile = "Leaf.rasset";
constexpr StringView HeroFile = "Hero.rasset";

// 연 뒤 Leaf 파일에 생긴 바깥 변경이다.
enum class Change {
    Replaced,
    Removed,
    Corrupt
};

constexpr Change Changes[] = {Change::Replaced, Change::Removed, Change::Corrupt};

// Leaf 파일을 change대로 바꾼다(다른 패키지 byte·지움·첫 byte를 뒤집은 헤더).
bool ApplyChange(AssetEnv& env, MemoryFileSystem& files, const Sources& sources,
                 Change change) noexcept {
    Array<uint8> corrupt(env.allocator);
    if (!corrupt.TryAppend(sources.leaf.View())) {
        return false;
    }

    corrupt[0] = static_cast<uint8>(corrupt[0] ^ 0xff);
    files.Remove(LeafFile);
    switch (change) {
    case Change::Replaced:
        return files.AddFile(LeafFile, sources.villain.View());
    case Change::Removed:
        return true;
    case Change::Corrupt:
        return files.AddFile(LeafFile, corrupt.View());
    }

    return false;
}

// CheckFile 결과다(실패면 Same이 아닌 값으로 CHECK가 걸리도록 NotSaved).
EditorFileCheck Checked(const EditorPackageSet& set, uint64 id) noexcept {
    auto checked = set.CheckFile(FixedId(id));
    return checked ? checked.Value() : EditorFileCheck::NotSaved;
}

} // namespace

// 대조: 연 직후 Same, 다른 패키지·깨진 헤더 Modified, 지운 파일 Missing, 같은 byte로 되돌리면 Same,
// 사용 중인 파일은 IO 오류(판정하지 않는다), 새 패키지 NotSaved, 열리지 않음 NotFound. 집합·파일은
// 그대로다.
TEST(EditorPackageSet_CheckFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    EditorPackageSet& set = scene.set;
    CHECK(set.CheckFile(FixedId(LeafId)).Error() == ErrorCode::NotFound);
    REQUIRE(set.Open(FixedId(LeafId)));
    const EditorPackageInfo* info = set.Find(FixedId(LeafId));
    REQUIRE(info != nullptr);
    const uint64 generation = info->generation;
    CHECK(Checked(set, LeafId) == EditorFileCheck::Same);

    for (Change change : Changes) {
        REQUIRE(ApplyChange(env, files, sources, change));
        CHECK(Checked(set, LeafId) ==
              (change == Change::Removed ? EditorFileCheck::Missing : EditorFileCheck::Modified));
    }

    files.Remove(LeafFile);
    REQUIRE(files.AddFile(LeafFile, sources.leaf.View(), MemoryFault::OpenBusy));
    auto busy = set.CheckFile(FixedId(LeafId));
    CHECK(!busy && busy.Error() == FileErrorCode(MemoryBusy));
    files.Remove(LeafFile);
    REQUIRE(files.AddFile(LeafFile, sources.leaf.View()));
    CHECK(Checked(set, LeafId) == EditorFileCheck::Same);
    CHECK(info->generation == generation && !info->dirty && !info->missing);
    CHECK(files.replaces == 0);

    auto path = ParseLogicalPath(env.allocator, "/Game/Fresh/Checked");
    REQUIRE(path);
    REQUIRE(set.Create(path.Value(), TestAssetType(), FixedId(FreshId)));
    CHECK(Checked(set, FreshId) == EditorFileCheck::NotSaved);
}

// 덮어쓰기: 바뀌거나 사라진 대상은 기본 저장이 ExternalModification이고, overwriteExternal이면
// 쓴다(지문·dirty가 새 파일로, 대조 Same). 사용 중인 대상은 덮어쓰기에서도 IO 오류다.
TEST(EditorPackageSave_OverwriteExternal) {
    for (Change change : Changes) {
        AssetEnv env;
        REQUIRE(env.Ready());
        Sources sources(env.allocator);
        REQUIRE(MakeSources(env, sources));
        SaveScene scene(env, sources);
        REQUIRE(scene.ready);
        MemoryFileSystem& files = scene.project.files;
        EditorPackageSet& set = scene.set;
        REQUIRE(set.Open(FixedId(LeafId)));
        REQUIRE(set.MarkDirty(FixedId(LeafId)));
        REQUIRE(ApplyChange(env, files, sources, change));
        AssetDiagnostic failure;
        auto refused =
            set.Save(FixedId(LeafId), scene.lock, EditorSaveOptions{}, nullptr, &failure);
        CHECK(!refused && refused.Error() == ErrorCode::StaleHandle &&
              failure.code == AssetDiagnosticCode::ExternalModification);
        EditorSaveOptions overwrite;
        overwrite.overwriteExternal = true;
        REQUIRE(set.Save(FixedId(LeafId), scene.lock, overwrite));
        const EditorPackageInfo* info = set.Find(FixedId(LeafId));
        REQUIRE(info != nullptr);
        CHECK(!info->dirty && info->saves == 1 && files.replaces == 1 && !HasTemporary(files));
        CHECK(Checked(set, LeafId) == EditorFileCheck::Same);
    }

    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    REQUIRE(scene.set.Open(FixedId(LeafId)));
    REQUIRE(scene.set.MarkDirty(FixedId(LeafId)));
    files.Remove(LeafFile);
    REQUIRE(files.AddFile(LeafFile, sources.villain.View(), MemoryFault::OpenBusy));
    EditorSaveOptions overwrite;
    overwrite.overwriteExternal = true;
    auto busy = scene.set.Save(FixedId(LeafId), scene.lock, overwrite);
    CHECK(!busy && busy.Error() == FileErrorCode(MemoryBusy));
    CHECK(files.replaces == 0 && scene.set.Find(FixedId(LeafId))->dirty);
}

// 사라진 파일 표시: missing·dirty(세대가 오른다), SetDirty 거짓 무시, 저장이 같은 이름으로 새로
// 쓰고 표지를 끈다. 표시 뒤 파일이 다시 생겼으면 대조 Modified·저장 ExternalModification(표지
// 그대로), 덮어쓰기는 쓴다. 새 패키지 InvalidArgument, 열리지 않음 NotFound.
TEST(EditorPackageSet_MarkMissing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    EditorPackageSet& set = scene.set;
    CHECK(set.MarkMissing(FixedId(LeafId)).Error() == ErrorCode::NotFound);
    REQUIRE(set.Open(FixedId(LeafId)));
    const EditorPackageInfo* info = set.Find(FixedId(LeafId));
    REQUIRE(info != nullptr);

    files.Remove(LeafFile);
    CHECK(Checked(set, LeafId) == EditorFileCheck::Missing);
    const uint64 generation = info->generation;
    REQUIRE(set.MarkMissing(FixedId(LeafId)));
    CHECK(info->missing && info->dirty && info->generation == generation + 1);
    REQUIRE(set.SetDirty(FixedId(LeafId), false));
    CHECK(info->dirty);
    CHECK(Checked(set, LeafId) == EditorFileCheck::Missing);
    REQUIRE(set.Save(FixedId(LeafId), scene.lock, EditorSaveOptions{}));
    CHECK(!info->missing && !info->dirty && files.Has(LeafFile));
    CHECK(Checked(set, LeafId) == EditorFileCheck::Same);

    // 표시 뒤 다른 쪽이 다시 만들었다.
    files.Remove(LeafFile);
    REQUIRE(set.MarkMissing(FixedId(LeafId)));
    REQUIRE(files.AddFile(LeafFile, sources.leaf.View()));
    CHECK(Checked(set, LeafId) == EditorFileCheck::Modified);
    AssetDiagnostic failure;
    auto refused = set.Save(FixedId(LeafId), scene.lock, EditorSaveOptions{}, nullptr, &failure);
    CHECK(!refused && failure.code == AssetDiagnosticCode::ExternalModification);
    CHECK(info->missing && info->dirty);
    EditorSaveOptions overwrite;
    overwrite.overwriteExternal = true;
    REQUIRE(set.Save(FixedId(LeafId), scene.lock, overwrite));
    CHECK(!info->missing && Checked(set, LeafId) == EditorFileCheck::Same);

    auto path = ParseLogicalPath(env.allocator, "/Game/Fresh/Missing");
    REQUIRE(path);
    REQUIRE(set.Create(path.Value(), TestAssetType(), FixedId(FreshId)));
    CHECK(set.MarkMissing(FixedId(FreshId)).Error() == ErrorCode::InvalidArgument);
}

// 읽지 않은 bulk: 대상이 열 때의 파일이 아니면(지움 + MarkMissing·바꿈 + 덮어쓰기) 캐시에 옛
// 핸들이 남아 있어도 LostBulk로 거부하고 아무것도 쓰지 않는다. missing 패키지는 떼기에서
// 건너뛴다. bulk를 먼저 읽었으면 저장된다.
TEST(EditorPackageSave_LostBulk) {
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
        CHECK(info->store->UnloadedCount() == 1);
        files.Remove(HeroFile);
        EditorSaveOptions options;
        if (removed) {
            REQUIRE(set.MarkMissing(FixedId(HeroId)));
        } else {
            REQUIRE(files.AddFile(HeroFile, sources.villain.View()));
            REQUIRE(set.MarkDirty(FixedId(HeroId)));
            options.overwriteExternal = true;
        }

        AssetDiagnostic failure;
        auto lost = set.Save(FixedId(HeroId), scene.lock, options, nullptr, &failure);
        CHECK(!lost && lost.Error() == ErrorCode::StaleHandle);
        CHECK(failure.code == AssetDiagnosticCode::LostBulk && failure.detail == 1 &&
              failure.section == static_cast<uint32>(PackageSectionKind::Bulk));
        CHECK(files.replaces == 0 && !HasTemporary(files) && info->dirty);
        if (removed) {
            CHECK(set.DetachUnder(AssetMount::Game, HeroFile));
            CHECK(info->store->UnloadedCount() == 1);
        }
    }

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
    REQUIRE(info->store->ReadBulk(hero->pixels));
    CHECK(info->store->UnloadedCount() == 0);
    files.Remove(HeroFile);
    REQUIRE(set.MarkMissing(FixedId(HeroId)));
    REQUIRE(set.Save(FixedId(HeroId), scene.lock, EditorSaveOptions{}));
    CHECK(files.Has(HeroFile) && !info->missing && !info->dirty);
    CHECK(Checked(set, HeroId) == EditorFileCheck::Same);
}

// missing 경로: 폴더째 지운 패키지의 대조는 Missing이고, 색인이 행을 뺀 뒤에도 그 경로는 점유다
// (Create·Duplicate DuplicatePath). 저장이 지워진 부모 디렉터리를 다시 만들어 같은 이름으로 쓴다.
TEST(EditorPackageSet_MissingPathOccupied) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    MemoryFileSystem& files = scene.project.files;
    EditorPackageSet& set = scene.set;
    auto path = ParseLogicalPath(env.allocator, "/Game/Sub/Fresh");
    REQUIRE(path);
    REQUIRE(set.Create(path.Value(), TestAssetType(), FixedId(FreshId)));
    REQUIRE(set.Save(FixedId(FreshId), scene.lock, EditorSaveOptions{}));
    REQUIRE(files.Has("Sub/Fresh.rasset"));

    files.Remove("Sub/Fresh.rasset");
    files.Remove("Sub");
    CHECK(Checked(set, FreshId) == EditorFileCheck::Missing);
    REQUIRE(set.MarkMissing(FixedId(FreshId)));
    REQUIRE(scene.project.Rebuild());
    REQUIRE(!scene.project.index.FindById(FixedId(FreshId)));

    AssetDiagnostic failure;
    auto created = set.Create(path.Value(), TestAssetType(), FixedId(OtherId), &failure);
    CHECK(!created && created.Error() == ErrorCode::AlreadyExists &&
          failure.code == AssetDiagnosticCode::DuplicatePath);
    REQUIRE(set.Open(FixedId(LeafId)));
    failure = AssetDiagnostic{};
    auto duplicated = set.Duplicate(FixedId(LeafId), path.Value(), FixedId(OtherId), scene.lock,
                                    nullptr, &failure);
    CHECK(!duplicated && duplicated.Error() == ErrorCode::AlreadyExists &&
          failure.code == AssetDiagnosticCode::DuplicatePath);
    CHECK(set.Find(FixedId(OtherId)) == nullptr);

    REQUIRE(set.Save(FixedId(FreshId), scene.lock, EditorSaveOptions{}));
    const EditorPackageInfo* info = set.Find(FixedId(FreshId));
    REQUIRE(info != nullptr);
    CHECK(files.Has("Sub/Fresh.rasset") && !info->missing && !info->dirty);
    CHECK(Checked(set, FreshId) == EditorFileCheck::Same);
    CHECK(scene.project.index.FindById(FixedId(FreshId)));
}

} // namespace editor_package_file_check_tests_file
