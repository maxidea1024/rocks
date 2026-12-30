#include <TestSupport/Test.h>
#include <Core/AtomicFileReplacement.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>

using namespace rocks;
namespace atomic_file_replacement_tests_file {

constexpr uint64 MaxReplacementBytes = 1024;

// 작업 폴더 아래 테스트 전용 폴더다. 소멸 때 지운다.
struct ReplacementFolder {
    ReplacementFolder() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-replacement-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        created = static_cast<bool>(Files().MakeDirectory(root, length));
    }

    ~ReplacementFolder() noexcept {
        (void)platform::DeleteDirectoryTree(Files(), root, length);
    }

    static platform::FileSystem& Files() noexcept {
        return platform::PhysicalFileSystem();
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    static Span<const uint8> Bytes(StringView text) noexcept {
        return {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()};
    }

    // 파일이 없으면 expected가 비어 있어야 참이다.
    bool Holds(StringView name, StringView expected) noexcept {
        StringBuilder<256> path(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        if (!path.TryAppendFormat("{}/{}", View(), name) ||
            !ReadWholeFile(Files(), path.View(), MaxReplacementBytes, bytes, existed)) {
            return false;
        }

        return existed ? StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()) ==
                             expected
                       : expected.IsEmpty();
    }

    // 폴더에 든 파일의 수다. 읽지 못하면 -1이다.
    int32 FileCount() noexcept {
        Array<String> paths(allocator);
        bool exists = false;
        if (!ListDirectoryFiles(Files(), View(), StringView(), paths, exists) || !exists) {
            return -1;
        }

        return static_cast<int32>(paths.Size());
    }

    SystemAllocator allocator;
    char root[160]{};
    usize length = 0;
    bool created = false;
};

// 쓴 것은 Commit한 뒤에 보인다.
TEST(AtomicFileReplacement_ShowsAfterCommit) {
    ReplacementFolder folder;
    REQUIRE(folder.created);
    REQUIRE(WriteFileAtomically(folder.Files(), folder.allocator, folder.View(), "Peak.json",
                                folder.Bytes("old")));
    AtomicFileReplacement replacement(folder.Files(), folder.allocator);
    REQUIRE(replacement.Write(folder.View(), "Peak.json", folder.Bytes("new")));
    CHECK(folder.Holds("Peak.json", "old"));
    CHECK(folder.FileCount() == 2);
    REQUIRE(replacement.Commit());
    CHECK(folder.Holds("Peak.json", "new"));
    CHECK(folder.FileCount() == 1);
}

// Commit하지 않으면 임시 파일을 지우고 원래 파일을 둔다.
TEST(AtomicFileReplacement_DiscardsWithoutCommit) {
    ReplacementFolder folder;
    REQUIRE(folder.created);
    {
        AtomicFileReplacement replacement(folder.Files(), folder.allocator);
        REQUIRE(replacement.Write(folder.View(), "Peak.raw", folder.Bytes("new")));
        CHECK(folder.FileCount() == 1);
    }

    CHECK(folder.FileCount() == 0);
    CHECK(folder.Holds("Peak.raw", ""));
}

// 한 번 쓰고 한 번 바꾼다.
TEST(AtomicFileReplacement_ChecksOrder) {
    ReplacementFolder folder;
    REQUIRE(folder.created);
    AtomicFileReplacement replacement(folder.Files(), folder.allocator);
    auto early = replacement.Commit();
    CHECK(!early && early.Error() == ErrorCode::InvalidArgument);
    REQUIRE(replacement.Write(folder.View(), "Peak.raw", folder.Bytes("first")));
    auto again = replacement.Write(folder.View(), "Peak.raw", folder.Bytes("second"));
    CHECK(!again && again.Error() == ErrorCode::InvalidArgument);
    REQUIRE(replacement.Commit());
    CHECK(folder.Holds("Peak.raw", "first"));
    auto late = replacement.Commit();
    CHECK(!late && late.Error() == ErrorCode::InvalidArgument);
}

// 바꾸지 못하면 오류이고 임시 파일이 남지 않는다.
TEST(AtomicFileReplacement_CleansAfterFailure) {
    ReplacementFolder folder;
    REQUIRE(folder.created);
    StringBuilder<256> taken(folder.allocator);
    REQUIRE(taken.TryAppendFormat("{}/Taken.raw", folder.View()));
    // 대상의 자리에 비어 있지 않은 폴더가 있다.
    REQUIRE(WriteFileAtomically(folder.Files(), folder.allocator, taken.View(), "Inside.txt",
                                folder.Bytes("kept")));
    AtomicFileReplacement replacement(folder.Files(), folder.allocator);
    REQUIRE(replacement.Write(folder.View(), "Taken.raw", folder.Bytes("new")));
    CHECK(!replacement.Commit());
    CHECK(folder.FileCount() == 0);
    CHECK(folder.Holds("Taken.raw/Inside.txt", "kept"));
}

} // namespace atomic_file_replacement_tests_file
