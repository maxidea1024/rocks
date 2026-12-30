#include "AssetDatabaseTestSupport.h"
#include "AssetIndexCompare.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Memory/SystemAllocator.h>

#include <Base/InitializerList.h>

// 색인 폴더 목록 시험이다(Docs/Design/AssetSystem 7.1절 25 A2j — UE AssetRegistry 경로 캐시):
// 검색은 Content 아래 디렉터리(빈 것 포함, 이름 규칙 위반 빼고)를 두 마운트에서 기록한다. 하위
// 트리·지운 이름·이름 바꾸기·한 파일 Refresh·RebuildMount·MarkRootLost가 폴더를 새 검색과 같게
// 맞춘다. AddFolder는 디스크에 만들고 조상까지 기록하며 Revision을 올리고, 규칙 위반·이미 있음을
// 거부한다. RemoveFolder는 빈 폴더 하나를 디스크·기록에서 지운다(하위 폴더·남은 파일은 거부).
using namespace rocks;

namespace asset_index_folder_tests_file {

using namespace rocks::asset_database_test;

namespace {

// 마운트의 폴더 논리 경로 목록이 expected(비교 키 순)와 같은지다.
bool FoldersAre(Allocator& allocator, const AssetIndex& index, AssetMount mount,
                std::initializer_list<StringView> expected) noexcept {
    Array<const AssetIndexFolder*> folders(allocator);
    if (!index.Folders(mount, folders) || folders.Size() != expected.size()) {
        return false;
    }

    usize at = 0;
    for (StringView path : expected) {
        if (folders[at]->path.View() != path || folders[at]->mount != mount) {
            return false;
        }

        ++at;
    }

    return true;
}

// 지금 디스크를 새로 검색한 색인과 같은지다.
bool MatchesFreshScan(Allocator& allocator, const ProjectLayout& layout,
                      const AssetIndex& index) noexcept {
    AssetIndex fresh(allocator, layout);
    return fresh.Rebuild(platform::PhysicalFileSystem(), PackageReadOptions{}) &&
           SameIndex(fresh, index) && SameFolders(fresh, index);
}

// root 아래 relative 경로(디렉터리 트리)를 지운다.
bool DeleteUnder(Allocator& allocator, StringView root, StringView relative) noexcept {
    String path(allocator);
    const StringView pieces[] = {root, "/Content/", relative};
    for (StringView piece : pieces) {
        if (!path.TryAppend(piece)) {
            return false;
        }
    }

    return static_cast<bool>(platform::DeleteDirectoryTree(
        platform::PhysicalFileSystem(), path.View().Data(), path.View().ByteCount()));
}

// root Content 아래 from을 to로 옮긴다.
bool MoveUnder(Allocator& allocator, StringView root, StringView from, StringView to) noexcept {
    String source(allocator);
    String target(allocator);
    const StringView sourcePieces[] = {root, "/Content/", from};
    const StringView targetPieces[] = {root, "/Content/", to};
    for (usize at = 0; at < 3; ++at) {
        if (!source.TryAppend(sourcePieces[at]) || !target.TryAppend(targetPieces[at])) {
            return false;
        }
    }

    return static_cast<bool>(platform::PhysicalFileSystem().Move(
        source.View().Data(), source.View().ByteCount(), target.View().Data(),
        target.View().ByteCount(), false));
}

// root Content 아래 relative 디렉터리가 있는지다.
bool DirectoryOnDisk(Allocator& allocator, StringView root, StringView relative) noexcept {
    String path(allocator);
    const StringView pieces[] = {root, "/Content/", relative};
    for (StringView piece : pieces) {
        if (!path.TryAppend(piece)) {
            return false;
        }
    }

    bool exists = false;
    return platform::PhysicalFileSystem().DirectoryExists(path.View().Data(),
                                                          path.View().ByteCount(), exists) &&
           exists;
}

// 패키지가 아닌 byte다(패키지 판정 진단이 남는 파일 — 그 파일의 조상 폴더 기록을 본다).
constexpr uint8 JunkBytes[] = {'n', 'o', 't', ' ', 'a', ' ', 'p', 'k', 'g'};

} // namespace

TEST(AssetIndex_FoldersRecordEmptyDirectories) {
    SystemAllocator allocator;
    TempProject project("index-folders");
    TempProject engine("index-folders-engine");
    REQUIRE(project.made && engine.made);
    REQUIRE(MakeContentDirectory(allocator, project, "Empty"));
    REQUIRE(MakeContentDirectory(allocator, project, "Props/Rocks"));
    // 이름 규칙 위반(공백·'.')은 폴더가 아니고 그 아래도 아니다.
    REQUIRE(MakeContentDirectory(allocator, project, "Bad Name/Inner"));
    REQUIRE(MakeContentDirectory(allocator, project, "Folder.rasset"));
    REQUIRE(MakeContentDirectory(allocator, engine, "Tools"));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), engine.Root()));
    AssetIndex index(allocator, layout);
    REQUIRE(index.Rebuild(platform::PhysicalFileSystem(), PackageReadOptions{}));
    CHECK(index.Count() == 0);
    CHECK(FoldersAre(allocator, index, AssetMount::Game,
                     {"/Game/Empty", "/Game/Props", "/Game/Props/Rocks"}));
    CHECK(FoldersAre(allocator, index, AssetMount::Engine, {"/Engine/Tools"}));
    REQUIRE(index.FolderCount() == 4);
    // 마운트 → 비교 키 순이고 Content 상대 이름을 쥔다.
    CHECK(index.FolderAt(0).mount == AssetMount::Game);
    CHECK(index.FolderAt(0).key.View() == "game/empty");
    CHECK(index.FolderAt(2).relative.View() == "Props/Rocks");
    CHECK(index.FolderAt(3).mount == AssetMount::Engine);

    // 폴더 이름도 논리 경로 규칙을 따른다(TryMakeFolderPath — 확장자만 보지 않는다).
    CHECK(layout.TryMakeFolderPath(AssetMount::Game, "Props/Rocks").IsOk());
    CHECK(layout.TryMakeFolderPath(AssetMount::Game, "").Error() == ErrorCode::InvalidArgument);
    CHECK(layout.TryMakeFolderPath(AssetMount::Game, "Bad Name").Error() ==
          ErrorCode::InvalidArgument);
}

TEST(AssetIndex_FoldersFollowRefreshPaths) {
    SystemAllocator allocator;
    TempProject project("index-folder-refresh");
    TempProject engine("index-folder-refresh-engine");
    REQUIRE(project.made && engine.made);
    REQUIRE(MakeContentDirectory(allocator, project, "Empty"));
    REQUIRE(MakeContentDirectory(allocator, project, "Props/Rocks"));
    REQUIRE(MakeContentDirectory(allocator, engine, "Tools"));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), engine.Root()));
    AssetIndex index(allocator, layout);
    platform::FileSystem& files = platform::PhysicalFileSystem();
    REQUIRE(index.Rebuild(files, PackageReadOptions{}));

    // 하위 트리: 새 폴더와 그 아래가 생긴다.
    REQUIRE(MakeContentDirectory(allocator, project, "New/Deep"));
    AssetIndexRefreshPaths paths;
    const StringView created[] = {"New"};
    paths.subtrees = created;
    REQUIRE(index.RefreshPaths(files, paths, PackageReadOptions{}));
    CHECK(FoldersAre(
        allocator, index, AssetMount::Game,
        {"/Game/Empty", "/Game/New", "/Game/New/Deep", "/Game/Props", "/Game/Props/Rocks"}));
    CHECK(MatchesFreshScan(allocator, layout, index));

    // 지운 이름: 그 폴더와 그 아래가 빠진다(지운 뒤 확정).
    REQUIRE(DeleteUnder(allocator, project.Root(), "New"));
    paths = {};
    paths.removed = created;
    REQUIRE(index.RefreshPaths(files, paths, PackageReadOptions{}));
    CHECK(FoldersAre(allocator, index, AssetMount::Game,
                     {"/Game/Empty", "/Game/Props", "/Game/Props/Rocks"}));
    CHECK(MatchesFreshScan(allocator, layout, index));

    // 이름 바꾸기: 옮기기 전에 준비하면 바뀐 이름으로 기록하고 옮긴 디스크와 같다.
    const AssetIndexMove move{.from = "Props", .to = "Stuff"};
    paths = {};
    paths.moves = Span<const AssetIndexMove>(&move, 1);
    REQUIRE(index.RefreshPaths(files, paths, PackageReadOptions{}));
    CHECK(FoldersAre(allocator, index, AssetMount::Game,
                     {"/Game/Empty", "/Game/Stuff", "/Game/Stuff/Rocks"}));
    REQUIRE(MoveUnder(allocator, project.Root(), "Props", "Stuff"));
    CHECK(MatchesFreshScan(allocator, layout, index));

    // 한 파일 Refresh: 있는 파일(판정 진단이어도)의 조상 디렉터리가 생긴다.
    REQUIRE(WriteContentFile(allocator, project, "Saved/Here/Junk.rasset",
                             Span<const uint8>(JunkBytes, sizeof(JunkBytes))));
    REQUIRE(index.Refresh(files, AssetMount::Game, "Saved/Here/Junk.rasset", PackageReadOptions{}));
    CHECK(FoldersAre(
        allocator, index, AssetMount::Game,
        {"/Game/Empty", "/Game/Saved", "/Game/Saved/Here", "/Game/Stuff", "/Game/Stuff/Rocks"}));
    CHECK(MatchesFreshScan(allocator, layout, index));
    // RefreshPaths의 파일도 같다.
    REQUIRE(WriteContentFile(allocator, project, "Other/Junk.rasset",
                             Span<const uint8>(JunkBytes, sizeof(JunkBytes))));
    const StringView changed[] = {"Other/Junk.rasset"};
    paths = {};
    paths.files = changed;
    REQUIRE(index.RefreshPaths(files, paths, PackageReadOptions{}));
    CHECK(MatchesFreshScan(allocator, layout, index));

    // 새 디렉터리로의 이동(옮기기 전 준비): 파일은 대상의 조상까지, 디렉터리는 대상과 그 조상까지
    // 폴더가 된다(감시 갱신을 기다리지 않는다). 옮긴 디스크와 같다.
    const AssetIndexMove fileMove{.from = "Saved/Here/Junk.rasset",
                                  .to = "Fresh/Place/Junk.rasset"};
    paths = {};
    paths.moves = Span<const AssetIndexMove>(&fileMove, 1);
    REQUIRE(index.RefreshPaths(files, paths, PackageReadOptions{}));
    CHECK(FoldersAre(allocator, index, AssetMount::Game,
                     {"/Game/Empty", "/Game/Fresh", "/Game/Fresh/Place", "/Game/Other",
                      "/Game/Saved", "/Game/Saved/Here", "/Game/Stuff", "/Game/Stuff/Rocks"}));
    REQUIRE(MakeContentDirectory(allocator, project, "Fresh/Place"));
    REQUIRE(
        MoveUnder(allocator, project.Root(), "Saved/Here/Junk.rasset", "Fresh/Place/Junk.rasset"));
    CHECK(MatchesFreshScan(allocator, layout, index));
    const AssetIndexMove treeMove{.from = "Other", .to = "Nest/Other"};
    paths = {};
    paths.moves = Span<const AssetIndexMove>(&treeMove, 1);
    REQUIRE(index.RefreshPaths(files, paths, PackageReadOptions{}));
    CHECK(FoldersAre(allocator, index, AssetMount::Game,
                     {"/Game/Empty", "/Game/Fresh", "/Game/Fresh/Place", "/Game/Nest",
                      "/Game/Nest/Other", "/Game/Saved", "/Game/Saved/Here", "/Game/Stuff",
                      "/Game/Stuff/Rocks"}));
    REQUIRE(MakeContentDirectory(allocator, project, "Nest"));
    REQUIRE(MoveUnder(allocator, project.Root(), "Other", "Nest/Other"));
    CHECK(MatchesFreshScan(allocator, layout, index));

    // RebuildMount는 그 마운트 폴더만 다시 모은다.
    REQUIRE(MakeContentDirectory(allocator, engine, "Tools/More"));
    REQUIRE(MakeContentDirectory(allocator, project, "Unseen"));
    REQUIRE(index.RebuildMount(files, PackageReadOptions{}, AssetMount::Engine));
    CHECK(
        FoldersAre(allocator, index, AssetMount::Engine, {"/Engine/Tools", "/Engine/Tools/More"}));
    CHECK(!MatchesFreshScan(allocator, layout, index));
    REQUIRE(index.RebuildMount(files, PackageReadOptions{}, AssetMount::Game));
    CHECK(MatchesFreshScan(allocator, layout, index));

    // MarkRootLost는 그 마운트 폴더를 비운다.
    REQUIRE(index.MarkRootLost(AssetMount::Game));
    CHECK(FoldersAre(allocator, index, AssetMount::Game, {}));
    CHECK(
        FoldersAre(allocator, index, AssetMount::Engine, {"/Engine/Tools", "/Engine/Tools/More"}));
}

TEST(AssetIndex_AddFolder) {
    SystemAllocator allocator;
    TempProject project("index-add-folder");
    REQUIRE(project.made);
    REQUIRE(MakeContentDirectory(allocator, project, "Props"));
    REQUIRE(WriteContentFile(allocator, project, "Blocker", Span<const uint8>(JunkBytes, 1)));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));
    AssetIndex index(allocator, layout);
    platform::FileSystem& files = platform::PhysicalFileSystem();
    REQUIRE(index.Rebuild(files, PackageReadOptions{}));
    CHECK(FoldersAre(allocator, index, AssetMount::Game, {"/Game/Props"}));

    // 없는 부모까지 디스크에 만들고 조상과 함께 기록한다. Revision이 오른다.
    const uint64 before = index.Revision();
    REQUIRE(index.AddFolder(files, "/Game/Created/Inner"));
    CHECK(index.Revision() == before + 1);
    CHECK(DirectoryOnDisk(allocator, project.Root(), "Created/Inner"));
    CHECK(FoldersAre(allocator, index, AssetMount::Game,
                     {"/Game/Created", "/Game/Created/Inner", "/Game/Props"}));
    CHECK(MatchesFreshScan(allocator, layout, index));
    // 기록된 부모 아래에 더한다.
    REQUIRE(index.AddFolder(files, "/Game/Props/Rocks"));
    CHECK(MatchesFreshScan(allocator, layout, index));

    // 이미 있음: 같은 기록(대소문자만 다른 이름도), 기록 없는 디스크 디렉터리, 조상 자리의 파일.
    const auto errorOf = [&](StringView path) noexcept {
        auto added = index.AddFolder(files, path);
        return added ? ErrorCode::None : added.Error();
    };
    CHECK(errorOf("/Game/Created/Inner") == ErrorCode::AlreadyExists);
    CHECK(errorOf("/game/created/INNER") == ErrorCode::AlreadyExists);
    REQUIRE(MakeContentDirectory(allocator, project, "Ghost"));
    CHECK(errorOf("/Game/Ghost") == ErrorCode::AlreadyExists);
    CHECK(errorOf("/Game/Blocker/Sub") == ErrorCode::AlreadyExists);
    CHECK(!DirectoryOnDisk(allocator, project.Root(), "Blocker/Sub"));

    // 규칙 위반: 마운트뿐, 이름 규칙, 모르는 마운트, 배치에 없는 마운트.
    CHECK(errorOf("/Game") == ErrorCode::InvalidArgument);
    CHECK(errorOf("/Game/Bad Name") == ErrorCode::InvalidArgument);
    CHECK(errorOf("/Unknown/Dir") == ErrorCode::InvalidArgument);
    CHECK(errorOf("/Engine/Tools") == ErrorCode::InvalidArgument);
    CHECK(errorOf("") == ErrorCode::InvalidArgument);
    // 실패는 Revision을 올리지 않는다.
    const uint64 settled = index.Revision();
    CHECK(errorOf("/Game/Props") == ErrorCode::AlreadyExists);
    CHECK(index.Revision() == settled);
}

// 빈 폴더 지우기(RocksStrata 36장 36.3절 11): 디스크와 기록에서 지우고 Revision이 오른다. 하위 폴더
// 기록·에셋이 아닌 파일은 AlreadyExists(기록은 남는다), 기록 없음 NotFound, 마운트 뿌리·규칙 위반
// InvalidArgument, 디스크에 이미 없으면 기록만 뺀다.
TEST(AssetIndex_RemoveFolder) {
    SystemAllocator allocator;
    TempProject project("index-remove-folder");
    REQUIRE(project.made);
    REQUIRE(MakeContentDirectory(allocator, project, "Props/Rocks"));
    REQUIRE(MakeContentDirectory(allocator, project, "Prop"));
    REQUIRE(MakeContentDirectory(allocator, project, "Gone"));
    REQUIRE(WriteContentFile(allocator, project, "Junk/notes.txt", Span<const uint8>(JunkBytes)));
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(project.Root(), StringView()));
    AssetIndex index(allocator, layout);
    platform::FileSystem& files = platform::PhysicalFileSystem();
    REQUIRE(index.Rebuild(files, PackageReadOptions{}));
    REQUIRE(
        FoldersAre(allocator, index, AssetMount::Game,
                   {"/Game/Gone", "/Game/Junk", "/Game/Prop", "/Game/Props", "/Game/Props/Rocks"}));
    const auto errorOf = [&](StringView path) noexcept {
        auto removed = index.RemoveFolder(files, path);
        return removed ? ErrorCode::None : removed.Error();
    };

    // 이름 접두만 같은 형제(Prop — Props가 하위 폴더를 가졌다)는 아래가 아니다.
    REQUIRE(index.RemoveFolder(files, "/Game/Prop"));
    CHECK(!DirectoryOnDisk(allocator, project.Root(), "Prop") &&
          DirectoryOnDisk(allocator, project.Root(), "Props/Rocks"));

    // 하위 폴더 기록이 있으면 지우지 않는다. 깊은 것부터 지우면 된다(대소문자만 다른 이름도 같은
    // 키이고, removedPath는 기록의 이름이다).
    uint64 settled = index.Revision();
    CHECK(errorOf("/Game/Props") == ErrorCode::AlreadyExists);
    CHECK(index.Revision() == settled && DirectoryOnDisk(allocator, project.Root(), "Props"));
    String removedPath(allocator);
    REQUIRE(index.RemoveFolder(files, "/game/props/ROCKS", &removedPath));
    CHECK(removedPath.View() == "/Game/Props/Rocks");
    CHECK(index.Revision() == settled + 1);
    CHECK(!DirectoryOnDisk(allocator, project.Root(), "Props/Rocks"));
    REQUIRE(index.RemoveFolder(files, "/Game/Props"));
    CHECK(!DirectoryOnDisk(allocator, project.Root(), "Props"));
    CHECK(FoldersAre(allocator, index, AssetMount::Game, {"/Game/Gone", "/Game/Junk"}));
    CHECK(MatchesFreshScan(allocator, layout, index));

    // 에셋이 아닌 파일이 남은 폴더는 디스크·기록 모두 남는다.
    settled = index.Revision();
    CHECK(errorOf("/Game/Junk") == ErrorCode::AlreadyExists);
    CHECK(index.Revision() == settled && DirectoryOnDisk(allocator, project.Root(), "Junk"));
    CHECK(FoldersAre(allocator, index, AssetMount::Game, {"/Game/Gone", "/Game/Junk"}));

    // 디스크에서 먼저 사라진 폴더는 기록만 뺀다.
    REQUIRE(DeleteUnder(allocator, project.Root(), "Gone"));
    REQUIRE(index.RemoveFolder(files, "/Game/Gone"));
    CHECK(FoldersAre(allocator, index, AssetMount::Game, {"/Game/Junk"}));
    CHECK(MatchesFreshScan(allocator, layout, index));

    // 기록 없음, 마운트 뿌리, 규칙 위반, 배치에 없는 마운트. 실패는 Revision을 올리지 않는다.
    settled = index.Revision();
    CHECK(errorOf("/Game/Gone") == ErrorCode::NotFound);
    CHECK(errorOf("/Game/Never") == ErrorCode::NotFound);
    CHECK(errorOf("/Game") == ErrorCode::InvalidArgument);
    CHECK(errorOf("/Game/Bad Name") == ErrorCode::InvalidArgument);
    CHECK(errorOf("/Engine/Tools") == ErrorCode::InvalidArgument);
    CHECK(errorOf("") == ErrorCode::InvalidArgument);
    CHECK(index.Revision() == settled);
}

} // namespace asset_index_folder_tests_file
