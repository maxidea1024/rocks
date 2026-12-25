#include "../Private/Projects/RecentProjects.h"

#include <Base/Compiler.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 최근 프로젝트 저장소 시험이다(Docs/Design/RocksStrata 30.4절 8 ST7c1): 없음·왕복, 맨 앞
// 넣기·중복· 상한, 경로 규칙, 거부 원본, 틀린 항목 거르기, 읽지 못한 파일을 덮어쓰지 않음.
namespace recent_projects_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

// 호스트 절대 경로 접두다(저장소는 상대 경로를 받지 않는다).
StringView AbsoluteRoot() noexcept {
    return Path::HostStyle() == PathStyle::Windows ? "C:/Games/" : "/games/";
}

constexpr StringView FirstTime = "2026-12-11T09:30:00Z";
constexpr StringView SecondTime = "2026-12-11T10:00:00Z";

// 시험 폴더다(현재 폴더 아래 `rocks-recent-projects-<tag>-<pid>` — 끝나면 지운다).
struct TempFolder {
    explicit TempFolder(const char* tag) noexcept {
        const int count = snprintf(root, sizeof(root), "rocks-recent-projects-%s-%u", tag,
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

// AbsoluteRoot() + name + "/" + name + ".rocksproject"다.
String ProjectPath(Allocator& allocator, StringView name) noexcept {
    String path(allocator);
    if (!path.TryAppend(AbsoluteRoot()) || !path.TryAppend(name) || !path.TryAppend("/") ||
        !path.TryAppend(name) || !path.TryAppend(".rocksproject")) {
        path.Clear();
    }

    return path;
}

DateTime Time(StringView text) noexcept {
    auto parsed = TryParseIso8601(text);
    CHECK(parsed);
    return parsed ? parsed.Value() : DateTime();
}

bool WriteText(Allocator& allocator, const TempFolder& folder, StringView file,
               StringView text) noexcept {
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    return WriteFileAtomically(platform::PhysicalFileSystem(), allocator, folder.Root(), file,
                               bytes)
        .IsOk();
}

bool ReadText(Allocator& allocator, const TempFolder& folder, StringView file, Array<uint8>& out,
              bool& existed) noexcept {
    StringBuilder<> path(allocator);
    return path.TryAppend(folder.Root()) && path.TryAppend("/") && path.TryAppend(file) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(),
                         MaxRecentProjectsFileBytes * 2, out, existed);
}

StringView AsText(const Array<uint8>& bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

} // namespace

TEST(RecentProjects_MissingFileStartsEmptyAndRoundTrips) {
    SystemAllocator allocator;
    TempFolder folder("roundtrip");
    REQUIRE(folder.made);
    const String scene = ProjectPath(allocator, "Scene");
    const String water = ProjectPath(allocator, "Water");
    {
        RecentProjects recent(allocator);
        auto loaded = recent.Load(folder.Root());
        REQUIRE(loaded);
        CHECK(loaded.Value() == RecentProjectsLoadState::Missing);
        CHECK(recent.Count() == 0);
        REQUIRE(recent.Add(scene.View(), Time(FirstTime)));
        REQUIRE(recent.Add(water.View(), Time(SecondTime)));
        REQUIRE(recent.Save());
    }

    RecentProjects again(allocator);
    auto loaded = again.Load(folder.Root());
    REQUIRE(loaded);
    CHECK(loaded.Value() == RecentProjectsLoadState::Loaded);
    REQUIRE(again.Count() == 2);
    // 최근 순이다(나중에 넣은 Water가 앞).
    CHECK(again.At(0).path.View() == water.View());
    CHECK(again.At(0).openedUtc == Time(SecondTime));
    CHECK(again.At(1).path.View() == scene.View());
    CHECK(again.At(1).openedUtc == Time(FirstTime));
}

TEST(RecentProjects_AddMovesToFrontAndKeepsTheCap) {
    SystemAllocator allocator;
    TempFolder folder("cap");
    REQUIRE(folder.made);
    RecentProjects recent(allocator);
    REQUIRE(recent.Load(folder.Root()));
    const uint64 start = recent.Generation();
    const String scene = ProjectPath(allocator, "Scene");
    const String water = ProjectPath(allocator, "Water");
    REQUIRE(recent.Add(scene.View(), Time(FirstTime)));
    REQUIRE(recent.Add(water.View(), Time(FirstTime)));
    CHECK(recent.Generation() > start);
    // 같은 경로를 다시 넣으면 하나로 맨 앞에 온다(시각도 바뀐다).
    REQUIRE(recent.Add(scene.View(), Time(SecondTime)));
    REQUIRE(recent.Count() == 2);
    CHECK(recent.At(0).path.View() == scene.View());
    CHECK(recent.At(0).openedUtc == Time(SecondTime));
    CHECK(recent.Find(water.View()) == 1);

    // 상한을 넘으면 가장 오래된 것(맨 뒤)이 빠진다.
    char name[16] = {};
    for (usize index = 0; index < MaxRecentProjects; ++index) {
        const int count = snprintf(name, sizeof(name), "P%u", static_cast<unsigned>(index));
        REQUIRE(count > 0);
        const String path = ProjectPath(allocator, StringView(name, static_cast<usize>(count)));
        REQUIRE(recent.Add(path.View(), Time(FirstTime)));
    }

    CHECK(recent.Count() == MaxRecentProjects);
    CHECK(recent.Find(scene.View()) == recent.Count());
    CHECK(recent.Find(water.View()) == recent.Count());
    CHECK(recent.At(0).path.View().EndsWith("P19.rocksproject"));
}

TEST(RecentProjects_RejectsRelativeAndEmptyPaths) {
    SystemAllocator allocator;
    TempFolder folder("paths");
    REQUIRE(folder.made);
    RecentProjects recent(allocator);
    REQUIRE(recent.Load(folder.Root()));
    CHECK(recent.Add("", Time(FirstTime)).Error() == ErrorCode::InvalidArgument);
    CHECK(recent.Add("Games/Scene/Scene.rocksproject", Time(FirstTime)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(recent.Add("./Scene.rocksproject", Time(FirstTime)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(recent.Count() == 0);
    CHECK(!RecentProjects::IsStorablePath(StringView("C\0x", 3)));
    CHECK(RecentProjects::IsStorablePath(ProjectPath(allocator, "Scene").View()));
}

TEST(RecentProjects_RemoveAndPathComparison) {
    SystemAllocator allocator;
    TempFolder folder("remove");
    REQUIRE(folder.made);
    RecentProjects recent(allocator);
    REQUIRE(recent.Load(folder.Root()));
    const String scene = ProjectPath(allocator, "Scene");
    REQUIRE(recent.Add(scene.View(), Time(FirstTime)));
    const uint64 before = recent.Generation();
    CHECK(!recent.Remove(ProjectPath(allocator, "Other").View()));
    CHECK(recent.Generation() == before);
    CHECK(recent.Remove(scene.View()));
    CHECK(recent.Count() == 0);
    CHECK(recent.Generation() > before);

    // 드라이브 문자만 대소문자를 무시한다.
    CHECK(RecentProjects::IsSamePath("C:/Games/A.rocksproject", "c:/Games/A.rocksproject"));
    CHECK(!RecentProjects::IsSamePath("C:/Games/A.rocksproject", "C:/games/A.rocksproject"));
    CHECK(!RecentProjects::IsSamePath("/games/a", "/Games/a"));
    CHECK(!RecentProjects::IsSamePath("/games/a", "/games/ab"));
}

TEST(RecentProjects_SaveBeforeLoadIsNotReady) {
    SystemAllocator allocator;
    RecentProjects recent(allocator);
    CHECK(recent.Save().Error() == ErrorCode::NotReady);
    CHECK(recent.Load("").Error() == ErrorCode::InvalidArgument);
}

TEST(RecentProjects_InvalidJsonIsRejectedAndKeptOnSave) {
    SystemAllocator allocator;
    TempFolder folder("rejected");
    REQUIRE(folder.made);
    constexpr StringView broken = "{ \"version\": 1, \"projects\": [ ";
    REQUIRE(WriteText(allocator, folder, RecentProjectsFileName, broken));
    RecentProjects recent(allocator);
    auto loaded = recent.Load(folder.Root());
    REQUIRE(loaded);
    CHECK(loaded.Value() == RecentProjectsLoadState::Rejected);
    CHECK(recent.Count() == 0);

    // 거부 원본은 Save 전까지 남기지 않는다.
    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(ReadText(allocator, folder, RecentProjectsRejectedFileName, bytes, existed));
    CHECK(!existed);

    const String scene = ProjectPath(allocator, "Scene");
    REQUIRE(recent.Add(scene.View(), Time(FirstTime)));
    REQUIRE(recent.Save());
    REQUIRE(ReadText(allocator, folder, RecentProjectsRejectedFileName, bytes, existed));
    CHECK(existed);
    CHECK(AsText(bytes) == broken);

    RecentProjects again(allocator);
    auto reloaded = again.Load(folder.Root());
    REQUIRE(reloaded);
    CHECK(reloaded.Value() == RecentProjectsLoadState::Loaded);
    REQUIRE(again.Count() == 1);
    CHECK(again.At(0).path.View() == scene.View());
}

TEST(RecentProjects_WrongShapeOrVersionIsRejected) {
    SystemAllocator allocator;
    const StringView cases[] = {
        "[]",
        "{ \"projects\": [] }",
        "{ \"version\": 2, \"projects\": [] }",
        "{ \"version\": \"1\", \"projects\": [] }",
        "{ \"version\": 1, \"projects\": {} }",
        "{ \"version\": 1 }",
    };
    for (const StringView text : cases) {
        TempFolder folder("shape");
        REQUIRE(folder.made);
        REQUIRE(WriteText(allocator, folder, RecentProjectsFileName, text));
        RecentProjects recent(allocator);
        auto loaded = recent.Load(folder.Root());
        REQUIRE(loaded);
        CHECK(loaded.Value() == RecentProjectsLoadState::Rejected);
    }
}

TEST(RecentProjects_SkipsBadEntriesAndUnknownKeys) {
    SystemAllocator allocator;
    TempFolder folder("entries");
    REQUIRE(folder.made);
    const String scene = ProjectPath(allocator, "Scene");
    const String water = ProjectPath(allocator, "Water");
    StringBuilder<> text(allocator);
    REQUIRE(text.TryAppendFormat(
        "{{ \"version\": 1, \"extra\": true, \"projects\": ["
        "{{ \"path\": \"{}\", \"openedUtc\": \"{}\", \"pinned\": true }},"
        "{{ \"path\": \"Relative/Scene.rocksproject\", \"openedUtc\": \"{}\" }},"
        "{{ \"path\": \"{}\", \"openedUtc\": \"yesterday\" }},"
        "{{ \"path\": \"{}\" }},"
        "7,"
        "{{ \"path\": \"{}\", \"openedUtc\": \"{}\" }},"
        "{{ \"path\": \"{}\", \"openedUtc\": \"{}\" }}"
        "] }}",
        scene.View(), FirstTime, FirstTime, water.View(), water.View(), scene.View(), SecondTime,
        water.View(), SecondTime));
    REQUIRE(WriteText(allocator, folder, RecentProjectsFileName, text.View()));
    RecentProjects recent(allocator);
    auto loaded = recent.Load(folder.Root());
    REQUIRE(loaded);
    CHECK(loaded.Value() == RecentProjectsLoadState::Loaded);
    // 첫 Scene(모르는 키는 버림)과 마지막 Water만 남는다. 뒤의 Scene은 중복이다.
    REQUIRE(recent.Count() == 2);
    CHECK(recent.At(0).path.View() == scene.View());
    CHECK(recent.At(0).openedUtc == Time(FirstTime));
    CHECK(recent.At(1).path.View() == water.View());
}

TEST(RecentProjects_TruncatesEntriesBeyondTheCap) {
    SystemAllocator allocator;
    TempFolder folder("truncate");
    REQUIRE(folder.made);
    StringBuilder<> text(allocator);
    REQUIRE(text.TryAppend("{ \"version\": 1, \"projects\": ["));
    for (usize index = 0; index < MaxRecentProjects + 3; ++index) {
        REQUIRE(text.TryAppendFormat("{}{{ \"path\": \"{}P{}/P.rocksproject\", \"openedUtc\": "
                                     "\"{}\" }}",
                                     index == 0 ? "" : ",", AbsoluteRoot(), index, FirstTime));
    }

    REQUIRE(text.TryAppend("] }"));
    REQUIRE(WriteText(allocator, folder, RecentProjectsFileName, text.View()));
    RecentProjects recent(allocator);
    auto loaded = recent.Load(folder.Root());
    REQUIRE(loaded);
    CHECK(loaded.Value() == RecentProjectsLoadState::Loaded);
    CHECK(recent.Count() == MaxRecentProjects);
    CHECK(recent.At(0).path.View().EndsWith("P0/P.rocksproject"));
}

TEST(RecentProjects_UnreadableFileIsNotSavedOver) {
    SystemAllocator allocator;
    TempFolder folder("unreadable");
    REQUIRE(folder.made);
    // 크기 상한을 넘는 파일은 읽지 못한 파일이다.
    String big(allocator);
    REQUIRE(big.TryReserve(static_cast<usize>(MaxRecentProjectsFileBytes) + 1));
    while (big.ByteCount() <= MaxRecentProjectsFileBytes) {
        REQUIRE(big.TryAppend(" "));
    }

    REQUIRE(WriteText(allocator, folder, RecentProjectsFileName, big.View()));
    RecentProjects recent(allocator);
    auto loaded = recent.Load(folder.Root());
    REQUIRE(loaded);
    CHECK(loaded.Value() == RecentProjectsLoadState::Unreadable);
    REQUIRE(recent.Add(ProjectPath(allocator, "Scene").View(), Time(FirstTime)));
    CHECK(recent.Save().Error() == ErrorCode::Unsupported);
    CHECK(recent.Save().Error() == ErrorCode::Unsupported);

    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(ReadText(allocator, folder, RecentProjectsFileName, bytes, existed));
    CHECK(existed);
    CHECK(bytes.Size() == big.ByteCount());
}

TEST(RecentProjects_NameOfTakesTheDescriptorName) {
    CHECK(RecentProjects::NameOf("D:/Games/Scene/Scene.rocksproject") == "Scene");
    CHECK(RecentProjects::NameOf("/games/Water/Water.rocksproject") == "Water");
    CHECK(RecentProjects::NameOf("Scene.rocksproject") == "Scene");
    // 확장자가 다르면(대소문자 포함) 그대로다.
    CHECK(RecentProjects::NameOf("D:/Games/Scene/Scene.ROCKSPROJECT") == "Scene.ROCKSPROJECT");
    CHECK(RecentProjects::NameOf("D:/Games/Scene/") == "");
}

} // namespace recent_projects_tests_file
