#include "../Private/Projects/CreatedProjectPaths.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 만든 위치 저장소 시험이다(Docs/Design/RocksStrata 43.4.3절 5 STD389): 없음·왕복, 맨 앞 넣기와
// 상한, 경로 규칙, 거부 원본, 틀린 항목 거르기.
namespace created_project_paths_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

StringView FirstFolder() noexcept {
    return Path::HostStyle() == PathStyle::Windows ? "C:/Games" : "/games";
}

StringView SecondFolder() noexcept {
    return Path::HostStyle() == PathStyle::Windows ? "D:/Work" : "/work";
}

// 시험 폴더다(현재 폴더 아래 `rocks-created-paths-<tag>-<pid>` — 끝나면 지운다).
struct TempFolder {
    explicit TempFolder(const char* tag) noexcept {
        const int count = snprintf(root, sizeof(root), "rocks-created-paths-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
    }

    ~TempFolder() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    StringView Root() const noexcept {
        return StringView(root, rootBytes);
    }

    char root[96] = {};
    usize rootBytes = 0;
    bool made = false;
};

bool WriteList(Allocator& allocator, const TempFolder& folder, StringView text) noexcept {
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    return WriteFileAtomically(platform::PhysicalFileSystem(), allocator, folder.Root(),
                               CreatedProjectPathsFileName, bytes)
        .IsOk();
}

} // namespace

TEST(CreatedProjectPaths_MissingFileStartsEmptyAndRoundTrips) {
    SystemAllocator allocator;
    TempFolder folder("roundtrip");
    REQUIRE(folder.made);
    {
        CreatedProjectPaths created(allocator);
        CHECK(created.Save().Error() == ErrorCode::NotReady);
        auto loaded = created.Load(folder.Root());
        REQUIRE(loaded);
        CHECK(loaded.Value() == UserListState::Missing);
        CHECK(created.Count() == 0);
        REQUIRE(created.Add(FirstFolder()));
        REQUIRE(created.Add(SecondFolder()));
        // 같은 것은 하나로 맨 앞에 온다.
        REQUIRE(created.Add(FirstFolder()));
        REQUIRE(created.Save());
    }

    CreatedProjectPaths again(allocator);
    auto loaded = again.Load(folder.Root());
    REQUIRE(loaded);
    CHECK(loaded.Value() == UserListState::Loaded);
    REQUIRE(again.Count() == 2);
    CHECK(again.At(0) == FirstFolder());
    CHECK(again.At(1) == SecondFolder());
}

TEST(CreatedProjectPaths_KeepsTheCapAndRefusesRelativePaths) {
    SystemAllocator allocator;
    TempFolder folder("cap");
    REQUIRE(folder.made);
    CreatedProjectPaths created(allocator);
    REQUIRE(created.Load(folder.Root()));
    CHECK(created.Add("").Error() == ErrorCode::InvalidArgument);
    CHECK(created.Add("Games").Error() == ErrorCode::InvalidArgument);
    CHECK(created.Count() == 0);
    for (usize index = 0; index <= MaxCreatedProjectPaths; ++index) {
        StringBuilder<> path(allocator);
        REQUIRE(path.TryAppendFormat("{}/{}", FirstFolder(), index));
        REQUIRE(created.Add(path.View()));
    }

    // 가장 먼저 넣은 것(0)이 빠졌다.
    REQUIRE(created.Count() == MaxCreatedProjectPaths);
    CHECK(created.At(MaxCreatedProjectPaths - 1).EndsWith("/1"));
}

TEST(CreatedProjectPaths_DropsBadEntriesAndKeepsARejectedFile) {
    SystemAllocator allocator;
    TempFolder folder("bad");
    REQUIRE(folder.made);
    StringBuilder<> text(allocator);
    REQUIRE(text.TryAppendFormat("{{ \"version\": 1, \"paths\": [\"{}\", \"Games\", \"{}\", 3] }}",
                                 FirstFolder(), FirstFolder()));
    REQUIRE(WriteList(allocator, folder, text.View()));
    CreatedProjectPaths created(allocator);
    auto loaded = created.Load(folder.Root());
    REQUIRE(loaded);
    CHECK(loaded.Value() == UserListState::Loaded);
    REQUIRE(created.Count() == 1);
    CHECK(created.At(0) == FirstFolder());

    // 형식이 틀린 파일은 빈 목록이고, 저장할 때 원본을 남긴다.
    REQUIRE(WriteList(allocator, folder, "{ not json"));
    loaded = created.Load(folder.Root());
    REQUIRE(loaded);
    CHECK(loaded.Value() == UserListState::Rejected);
    CHECK(created.Count() == 0);
    REQUIRE(created.Add(SecondFolder()));
    REQUIRE(created.Save());
    StringBuilder<> rejected(allocator);
    REQUIRE(rejected.TryAppendFormat("{}/{}", folder.Root(), CreatedProjectPathsRejectedFileName));
    bool exists = false;
    CHECK(platform::PhysicalFileSystem().FileExists(rejected.View().Data(),
                                                    rejected.View().ByteCount(), exists));
    CHECK(exists);
}

} // namespace created_project_paths_tests_file
