#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace atomic_file_write_tests_file {

namespace {

Span<const uint8> BytesOf(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

// 작업 폴더 아래의 시험 폴더다. 만들지는 않고, 끝날 때 지운다.
struct Scratch {
    Scratch() noexcept {
        REQUIRE(root.TryAppendFormat("rocks-atomic-{}", platform::MonotonicNanoseconds()));
    }

    ~Scratch() noexcept {
        (void)platform::DeleteDirectoryTree(files, root.View().Data(), root.ByteCount());
    }

    bool Holds(StringView path, StringView text) noexcept {
        Array<uint8> bytes(allocator);
        bool existed = false;
        return ReadWholeFile(files, path, 1'024, bytes, existed) && existed &&
               StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()) == text;
    }

    uint32 CountIn(StringView folder) noexcept {
        uint32 count = 0;
        (void)files.EnumerateDirectory(
            folder.Data(), folder.ByteCount(),
            [](const platform::DirectoryEntry&, void* context) noexcept {
                ++*static_cast<uint32*>(context);
                return true;
            },
            &count);
        return count;
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    SystemAllocator allocator;
    StringBuilder<> root{allocator};
};

// 열고 바꾸려는 경로를 적기만 한다.
class RecordingFiles final : public platform::FileSystem {
public:
    explicit RecordingFiles(Allocator& allocator) noexcept : opened(allocator) {
    }

    platform::FileStatus Open(const char* path, usize bytes, platform::FileOpenMode,
                              platform::FileHandle*&) noexcept override {
        opened.Clear();
        (void)opened.TryAppend(StringView(path, bytes));
        return {platform::FileCode::AccessDenied, 5};
    }

    platform::FileStatus FileExists(const char*, usize, bool& exists) noexcept override {
        exists = false;
        return {};
    }

    platform::FileStatus Delete(const char*, usize) noexcept override {
        return {};
    }

    platform::FileStatus Stat(const char*, usize, platform::FileInfo&) noexcept override {
        return {platform::FileCode::NotFound, 2};
    }

    platform::FileStatus Replace(const char*, usize, const char*, usize) noexcept override {
        return {};
    }

    platform::FileStatus MakeDirectory(const char*, usize) noexcept override {
        ++folders;
        return {};
    }

    StringBuilder<> opened;
    uint32 folders = 0;
};

} // namespace

TEST(AtomicFileWrite_ReplacesTheFileAtThePath) {
    Scratch scratch;
    StringBuilder<> folder(scratch.allocator);
    StringBuilder<> path(scratch.allocator);
    REQUIRE(folder.TryAppendFormat("{}/deep/er", scratch.root.View()));
    REQUIRE(path.TryAppendFormat("{}/list.json", folder.View()));
    // 없는 폴더를 만든다.
    for (const StringView text : {"first", "the second one", ""}) {
        REQUIRE(WriteFileAtomically(scratch.files, scratch.allocator, path.View(), BytesOf(text)));
        CHECK(scratch.Holds(path.View(), text) && scratch.CountIn(folder.View()) == 1);
    }

    // 폴더와 이름을 따로 주어도 같다.
    REQUIRE(WriteFileAtomically(scratch.files, scratch.allocator, folder.View(), "list.json",
                                BytesOf("third")));
    CHECK(scratch.Holds(path.View(), "third") && scratch.CountIn(folder.View()) == 1);
}

// 나눴다가 다시 붙이지 않는다. 루트 바로 아래의 것이 작업 폴더로 가지 않는다.
TEST(AtomicFileWrite_KeepsThePathWhole) {
    SystemAllocator allocator;
    for (const StringView path : {"/list.json", "list.json", "./list.json", "C:/list.json"}) {
        RecordingFiles files(allocator);
        auto written = WriteFileAtomically(files, allocator, path, BytesOf("x"));
        CHECK(!written && written.Error() == ErrorCode::DependencyFailed);
        CHECK(files.opened.View().StartsWith(path) && files.opened.View().EndsWith(".tmp"));
        CHECK(files.folders == 0);
    }
}

TEST(AtomicFileWrite_RejectsPathsWithoutAName) {
    SystemAllocator allocator;
    for (const StringView path : {"", "/", "folder/"}) {
        RecordingFiles files(allocator);
        auto written = WriteFileAtomically(files, allocator, path, BytesOf("x"));
        CHECK(!written && written.Error() == ErrorCode::InvalidArgument);
        CHECK(files.opened.View().IsEmpty());
    }
}

// 바꾸지 못하면 임시 파일을 남기지 않고 앞의 것을 둔다.
TEST(AtomicFileWrite_LeavesNothingBehind) {
    Scratch scratch;
    StringBuilder<> taken(scratch.allocator);
    REQUIRE(taken.TryAppendFormat("{}/taken", scratch.root.View()));
    REQUIRE(platform::MakeDirectoryTree(scratch.files, taken.View().Data(), taken.ByteCount()));
    auto written =
        WriteFileAtomically(scratch.files, scratch.allocator, taken.View(), BytesOf("x"));
    CHECK(!written && written.Error() == ErrorCode::InvalidArgument);
    CHECK(scratch.CountIn(scratch.root.View()) == 1 && scratch.CountIn(taken.View()) == 0);
}

} // namespace atomic_file_write_tests_file
