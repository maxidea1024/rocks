#include "../Private/Console/ConsoleHistory.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 콘솔 입력 이력 시험이다(Docs/Design/RocksStrata 44.4.3 2): 순서·중복·상한, 왕복, 틀린 파일,
// 읽지 못한 파일을 덮어쓰지 않음.
namespace console_history_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

// 시험 폴더다(현재 폴더 아래 `rocks-console-history-<tag>-<pid>` — 끝나면 지운다).
struct TempFolder {
    explicit TempFolder(const char* tag) noexcept {
        const int count = snprintf(root, sizeof(root), "rocks-console-history-%s-%u", tag,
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

bool WriteText(Allocator& allocator, const TempFolder& folder, StringView text) noexcept {
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    return WriteFileAtomically(platform::PhysicalFileSystem(), allocator, folder.Root(),
                               ConsoleHistoryFileName, bytes)
        .IsOk();
}

} // namespace

TEST(ConsoleHistory_KeepsNewestLastWithoutDuplicates) {
    SystemAllocator allocator;
    ConsoleHistory history(allocator);
    CHECK(!history.CanSave());
    CHECK(history.Save().Error() == ErrorCode::NotReady);
    CHECK(history.Add("   ").Error() == ErrorCode::InvalidArgument);
    REQUIRE(history.Add("first"));
    REQUIRE(history.Add("  second 1 "));
    REQUIRE(history.Add("third"));
    REQUIRE(history.Lines().Size() == 3);
    CHECK(history.Lines()[1].View() == "second 1");

    // 이력 안의 글자를 그대로 다시 넣어도 된다(끝으로 옮긴다).
    REQUIRE(history.Add(history.Lines()[0].View()));
    REQUIRE(history.Lines().Size() == 3);
    CHECK(history.Lines()[0].View() == "second 1" && history.Lines()[2].View() == "first");

    StringBuilder<> line(allocator);
    for (usize index = 0; index < MaxConsoleHistoryLines; ++index) {
        line.Clear();
        REQUIRE(line.TryAppendFormat("line {}", index));
        REQUIRE(history.Add(line.View()));
    }

    CHECK(history.Lines().Size() == MaxConsoleHistoryLines);
    CHECK(history.Lines()[0].View() == "line 0");
    CHECK(history.Lines()[MaxConsoleHistoryLines - 1].View() == line.View());
}

TEST(ConsoleHistory_RoundTripsThroughItsFile) {
    SystemAllocator allocator;
    TempFolder folder("roundtrip");
    REQUIRE(folder.made);
    {
        ConsoleHistory history(allocator);
        REQUIRE(history.Load(folder.Root()));
        CHECK(history.Lines().IsEmpty() && history.CanSave());
        REQUIRE(history.Add("render.local_fog_volume 0"));
        REQUIRE(history.Add("echo \"quoted\""));
        REQUIRE(history.Save());
    }

    ConsoleHistory history(allocator);
    REQUIRE(history.Load(folder.Root()));
    REQUIRE(history.Lines().Size() == 2);
    CHECK(history.Lines()[0].View() == "render.local_fog_volume 0");
    CHECK(history.Lines()[1].View() == "echo \"quoted\"");
    CHECK(history.Load("").Error() == ErrorCode::InvalidArgument);
}

TEST(ConsoleHistory_RejectsBadFilesAndSkipsBadLines) {
    SystemAllocator allocator;
    TempFolder folder("bad");
    REQUIRE(folder.made);
    const StringView broken[] = {"not json", "[]", "{\"version\": 2, \"lines\": [\"a\"]}",
                                 "{\"version\": 1, \"lines\": 3}"};
    for (StringView text : broken) {
        REQUIRE(WriteText(allocator, folder, text));
        ConsoleHistory history(allocator);
        REQUIRE(history.Load(folder.Root()));
        CHECK(history.Lines().IsEmpty() && history.CanSave());
        // 다음 저장이 거부한 원본을 따로 남긴다.
        REQUIRE(history.Add("new line") && history.Save());
        StringBuilder<> path(allocator);
        REQUIRE(path.TryAppend(folder.Root()) && path.TryAppend("/") &&
                path.TryAppend(ConsoleHistoryRejectedFileName));
        Array<uint8> kept(allocator);
        bool existed = false;
        REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), path.View(),
                              MaxConsoleHistoryFileBytes, kept, existed));
        CHECK(existed &&
              StringView(reinterpret_cast<const char*>(kept.Data()), kept.Size()) == text);
    }

    REQUIRE(WriteText(allocator, folder,
                      "{\"version\": 1, \"lines\": [\"a\", 4, \"  \", \"b\", \"a\"]}"));
    ConsoleHistory history(allocator);
    REQUIRE(history.Load(folder.Root()));
    REQUIRE(history.Lines().Size() == 2);
    CHECK(history.Lines()[0].View() == "b" && history.Lines()[1].View() == "a");
}

TEST(ConsoleHistory_DoesNotSaveOverAnUnreadableFile) {
    SystemAllocator allocator;
    TempFolder folder("unreadable");
    REQUIRE(folder.made);
    // 최대 크기를 넘는 파일은 읽지 못한 파일이다.
    Array<uint8> large(allocator);
    REQUIRE(large.TryResize(static_cast<usize>(MaxConsoleHistoryFileBytes) + 1));
    REQUIRE(WriteFileAtomically(platform::PhysicalFileSystem(), allocator, folder.Root(),
                                ConsoleHistoryFileName, large.View()));
    ConsoleHistory history(allocator);
    REQUIRE(history.Load(folder.Root()));
    REQUIRE(history.Add("kept for this run"));
    CHECK(!history.CanSave());
    CHECK(history.Save().Error() == ErrorCode::Unsupported);

    StringBuilder<> path(allocator);
    REQUIRE(path.TryAppend(folder.Root()) && path.TryAppend("/") &&
            path.TryAppend(ConsoleHistoryFileName));
    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), path.View(),
                          MaxConsoleHistoryFileBytes * 2, bytes, existed));
    CHECK(existed && bytes.Size() == large.Size());
}

} // namespace console_history_tests_file
