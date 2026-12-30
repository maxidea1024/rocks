#include <TestSupport/Test.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>

using namespace rocks;
namespace file_read_tests_file {

// 폴더 목록 시험이다(ListDirectoryFiles·ListDirectoryFolders — Core/FileRead.h).

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다). 이름은 실행·시험마다 다르다.
struct ListingScratch {
    ListingScratch() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-fileread-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        created = static_cast<bool>(platform::PhysicalFileSystem().MakeDirectory(root, length));
    }

    ~ListingScratch() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    bool MakeFolder(StringView relative) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        return builder.TryAppendFormat("{}/{}", View(), relative) &&
               static_cast<bool>(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path,
                                                             builder.ByteCount()));
    }

    bool WriteFile(StringView relative) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        if (!builder.TryAppendFormat("{}/{}", View(), relative)) {
            return false;
        }

        platform::File file;
        return static_cast<bool>(file.Open(platform::PhysicalFileSystem(), path,
                                           builder.ByteCount(),
                                           platform::FileOpenMode::CreateAlways)) &&
               static_cast<bool>(file.Close());
    }

    char root[160]{};
    usize length = 0;
    bool created = false;
};

TEST(FileRead_ListsFoldersByName) {
    SystemAllocator allocator;
    ListingScratch scratch;
    REQUIRE(scratch.created);
    REQUIRE(scratch.MakeFolder("ko"));
    REQUIRE(scratch.MakeFolder("en"));
    REQUIRE(scratch.MakeFolder("ko-KR/Meta"));
    REQUIRE(scratch.WriteFile("notes.json5"));
    REQUIRE(scratch.WriteFile("ko.json5"));

    Array<String> names(allocator);
    bool exists = false;
    REQUIRE(ListDirectoryFolders(platform::PhysicalFileSystem(), scratch.View(), names, exists));
    CHECK(exists);
    // 이름 byte 순이고 파일과 손자 폴더는 넣지 않는다.
    REQUIRE(names.Size() == 3);
    CHECK(names[0].View() == "en");
    CHECK(names[1].View() == "ko");
    CHECK(names[2].View() == "ko-KR");

    Array<String> paths(allocator);
    REQUIRE(ListDirectoryFiles(platform::PhysicalFileSystem(), scratch.View(), ".json5", paths,
                               exists));
    CHECK(exists);
    REQUIRE(paths.Size() == 2);
    CHECK(paths[0].View().EndsWith("/ko.json5", StringComparison::CaseSensitive));
    CHECK(paths[1].View().EndsWith("/notes.json5", StringComparison::CaseSensitive));
}

TEST(FileRead_MissingFolderIsEmpty) {
    SystemAllocator allocator;
    ListingScratch scratch;
    REQUIRE(scratch.created);
    StringBuilder<256> missing(allocator);
    missing.Append(scratch.View()).Append("/Missing");

    Array<String> names(allocator);
    String stale(allocator);
    REQUIRE(stale.TryAssign("stale"));
    REQUIRE(names.TryPushBack(Move(stale)));
    bool exists = true;
    REQUIRE(ListDirectoryFolders(platform::PhysicalFileSystem(), missing.View(), names, exists));
    CHECK(!exists);
    CHECK(names.IsEmpty());

    // 빈 폴더는 있고 비었다.
    REQUIRE(ListDirectoryFolders(platform::PhysicalFileSystem(), scratch.View(), names, exists));
    CHECK(exists);
    CHECK(names.IsEmpty());
}

} // namespace file_read_tests_file
