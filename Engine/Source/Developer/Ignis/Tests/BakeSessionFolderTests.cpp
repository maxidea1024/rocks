// 굽기의 중간 폴더와 Level 잠금의 시험이다(Docs/Design/Ignis 14.16.4·14.20.9절): 더 잠그기, 남길
// 장면 폴더, 읽고 있을 수 있는 장면 파일.
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/Session/BakeSessionFolder.h"

#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <LevelAssetsEditor/LevelBakeLock.h>
#include <TestSupport/Test.h>

namespace rocks::bake_session_folder_tests_file {

namespace {

using bake_session::BakeRevisionFolder;
using bake_session::BakeSessionFolder;
using namespace rocks::asset_database_test;

constexpr AssetId Owner{Guid{0x464f4c44u, 1}};
constexpr AssetId Other{Guid{0x464f4c44u, 2}};
constexpr AssetId Third{Guid{0x464f4c44u, 3}};
constexpr uint8 FirstScene[] = {1, 2, 3};
constexpr uint8 SecondScene[] = {4, 5};
constexpr usize MaximumSceneBytes = 1024;

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

ContentHash Revision(uint8 value) noexcept {
    ContentHash hash;
    hash.bytes[0] = value;
    return hash;
}

bool Exists(const String& directory) noexcept {
    bool exists = false;
    CHECK(platform::PhysicalFileSystem().DirectoryExists(directory.Data(), directory.ByteCount(),
                                                         exists));
    return exists;
}

bool SceneIs(const BakeRevisionFolder& folder, Span<const uint8> expected) noexcept {
    Array<uint8> bytes(TestAllocator());
    bool exists = false;
    if (!ReadWholeFile(platform::PhysicalFileSystem(), folder.scenePath.View(), MaximumSceneBytes,
                       bytes, exists) ||
        bytes.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < bytes.Size(); ++index) {
        if (bytes[index] != expected[index]) {
            return false;
        }
    }

    return exists;
}

} // namespace

// 새로 든 Level만 더 잠근다. 하나라도 잡지 못하면 이번에 잡은 것만 놓는다.
TEST(BakeSessionFolder_LocksMoreLevels) {
    TempProject project("BakeSessionFolderLock");
    AssetId busy;
    BakeSessionFolder first;
    CHECK(!first.IsLocked());
    REQUIRE(first.Lock(project.Root(), Span<const AssetId>(&Owner, 1), Owner, busy));
    CHECK((first.IsLocked() && busy.IsNull()));
    BakeSessionFolder second;
    REQUIRE(second.Lock(project.Root(), Span<const AssetId>(&Owner, 1), Owner, busy));
    CHECK((!second.IsLocked() && busy == Owner));

    busy = AssetId{};
    REQUIRE(second.Lock(project.Root(), Span<const AssetId>(&Third, 1), Third, busy));
    REQUIRE((second.IsLocked() && busy.IsNull()));
    const AssetId all[] = {Third, Owner, Other};
    REQUIRE(first.LockMore(Span<const AssetId>(all), busy));
    CHECK((first.IsLocked() && busy == Third));
    // Other는 놓았고 Owner는 쥐고 있다.
    busy = AssetId{};
    REQUIRE(second.LockMore(Span<const AssetId>(&Other, 1), busy));
    CHECK(busy.IsNull());
    REQUIRE(second.LockMore(Span<const AssetId>(&Owner, 1), busy));
    CHECK(busy == Owner);
}

// 다른 굽기(HLOD)가 LevelBakeLock으로 쥔 Level은 굽지 못하고, 거꾸로도 그렇다.
TEST(BakeSessionFolder_SharesTheLevelLock) {
    TempProject project("BakeSessionFolderShared");
    LevelBakeLock hlod;
    auto taken = hlod.TryAcquire(project.Root(), Other);
    REQUIRE((taken && taken.Value()));
    AssetId busy;
    BakeSessionFolder folder;
    const AssetId levels[] = {Owner, Other};
    REQUIRE(folder.Lock(project.Root(), Span<const AssetId>(levels), Owner, busy));
    CHECK((!folder.IsLocked() && busy == Other));

    hlod.Release();
    busy = AssetId{};
    REQUIRE(folder.Lock(project.Root(), Span<const AssetId>(levels), Owner, busy));
    CHECK((folder.IsLocked() && busy.IsNull()));
    taken = hlod.TryAcquire(project.Root(), Other);
    REQUIRE(taken);
    CHECK(!taken.Value());
}

// 남기라고 한 폴더와 이번 폴더만 남는다. 남긴 폴더의 장면 파일은 다시 쓰지 않는다.
TEST(BakeSessionFolder_KeepsRunningRevision) {
    TempProject project("BakeSessionFolderKeep");
    AssetId busy;
    BakeSessionFolder folder;
    REQUIRE(folder.Lock(project.Root(), Span<const AssetId>(&Owner, 1), Owner, busy));
    REQUIRE(folder.IsLocked());
    const ContentHash kept[] = {Revision(1)};
    BakeRevisionFolder first;
    BakeRevisionFolder second;
    BakeRevisionFolder third;
    REQUIRE(folder.Open(Revision(1), Span<const uint8>(FirstScene), {}, first));
    REQUIRE(folder.Open(Revision(2), Span<const uint8>(FirstScene), Span<const ContentHash>(kept),
                        second));
    CHECK((Exists(first.outDirectory) && Exists(second.outDirectory)));
    REQUIRE(folder.Open(Revision(3), Span<const uint8>(FirstScene), Span<const ContentHash>(kept),
                        third));
    CHECK((Exists(first.outDirectory) && !Exists(second.directory) && Exists(third.outDirectory)));

    // worker가 읽고 있을 수 있는 폴더로 되돌아왔다.
    BakeRevisionFolder again;
    REQUIRE(folder.Open(Revision(1), Span<const uint8>(SecondScene), Span<const ContentHash>(kept),
                        again));
    CHECK((again.directory.View() == first.directory.View() && !Exists(third.directory)));
    CHECK(SceneIs(again, Span<const uint8>(FirstScene)));
    // 남기라고 하지 않은 폴더는 다시 쓴다.
    REQUIRE(folder.Open(Revision(1), Span<const uint8>(SecondScene), {}, again));
    CHECK(SceneIs(again, Span<const uint8>(SecondScene)));

    // 미리보기만 지운다.
    auto preview = TryFormat(TestAllocator(), "{}/{}", again.outDirectory.View(),
                             ignis::BakePreviewFolderName);
    REQUIRE(preview);
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), preview.Value().Data(),
                                        preview.Value().ByteCount()));
    BakeSessionFolder::DeletePreview(again);
    CHECK((!Exists(preview.Value()) && Exists(again.outDirectory)));
    BakeSessionFolder::DeletePreview(BakeRevisionFolder());
    folder.DeleteRevisions();
    CHECK(!Exists(again.directory));
}

} // namespace rocks::bake_session_folder_tests_file
