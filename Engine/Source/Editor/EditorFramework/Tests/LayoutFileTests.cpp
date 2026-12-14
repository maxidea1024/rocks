#include <EditorFramework/Layouts/LayoutFile.h>

#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Layout/Frame.h>
#include <Base/InitializerList.h>
#include <stdio.h>

// 배치 파일 시험이다(Docs/Design/RocksStrata 20.5절): 왕복, 없음·판 차이·거부·읽기 실패, 이름 규칙.

namespace layout_file_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr StringView TestLayoutName = "TestLayout";
constexpr uint32 TestVersion = 3;
constexpr Vec2 TabHeaderSize{80, 16};

// 시험 배치 폴더다(현재 폴더 아래 `rocks-layout-file-<tag>-<pid>` — 끝나면 지운다).
struct TempLayouts {
    explicit TempLayouts(const char* tag) noexcept {
        const int count = snprintf(root, sizeof(root), "rocks-layout-file-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
    }

    ~TempLayouts() noexcept {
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

// ids 탭을 등록하고 모두 한 묶음에 연다(마지막이 활성).
bool OpenTabs(Allocator& allocator, ui::DockManager& area,
              std::initializer_list<StringView> ids) noexcept {
    for (StringView id : ids) {
        auto header = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
        auto body = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
        if (!header || !body) {
            return false;
        }

        header.Value()->SetDesiredSize(TabHeaderSize);
        if (!area.RegisterTab({id, header.Value(), body.Value()}) || !area.OpenTab(id)) {
            return false;
        }
    }

    return true;
}

// 폴더 안 file을 읽는다(없으면 existed 거짓).
bool ReadLayout(Allocator& allocator, const TempLayouts& dir, StringView file, Array<uint8>& out,
                bool& existed) noexcept {
    StringBuilder<> path(allocator);
    return path.TryAppend(dir.Root()) && path.TryAppend("/") && path.TryAppend(file) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxLayoutFileBytes, out,
                         existed);
}

bool WriteLayout(Allocator& allocator, const TempLayouts& dir, StringView file,
                 StringView text) noexcept {
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    return WriteFileAtomically(platform::PhysicalFileSystem(), allocator, dir.Root(), file, bytes)
        .IsOk();
}

} // namespace

TEST(LayoutFile_SaveRestoreRoundTrip) {
    SystemAllocator allocator;
    TempLayouts dir("roundtrip");
    REQUIRE(dir.made);
    {
        ui::DockManager area(allocator);
        REQUIRE(OpenTabs(allocator, area, {"Log", "Parts", "Details"}));
        REQUIRE(area.CloseTab("Details"));
        REQUIRE(area.ActivateTab("Log"));
        LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
        REQUIRE(file.Save(area));
    }

    // 기본 배치(셋 다 열림, Details 활성)에 저장 배치를 적용한다.
    ui::DockManager area(allocator);
    REQUIRE(OpenTabs(allocator, area, {"Log", "Parts", "Details"}));
    LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
    auto restored = file.Restore(area);
    REQUIRE(restored);
    CHECK(restored.Value() == LayoutRestoreState::Restored);
    CHECK(area.IsOpen("Log") && area.IsOpen("Parts") && !area.IsOpen("Details"));
    CHECK(area.IsActive("Log"));
    // 거부 원본 파일은 생기지 않는다.
    Array<uint8> bytes(allocator);
    bool existed = true;
    REQUIRE(ReadLayout(allocator, dir, "TestLayout.rejected.json", bytes, existed));
    CHECK(!existed);
}

TEST(LayoutFile_MissingKeepsDefault) {
    SystemAllocator allocator;
    TempLayouts dir("missing");
    REQUIRE(dir.made);
    ui::DockManager area(allocator);
    REQUIRE(OpenTabs(allocator, area, {"Log", "Parts"}));
    LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
    auto restored = file.Restore(area);
    REQUIRE(restored);
    CHECK(restored.Value() == LayoutRestoreState::Missing);
    CHECK(area.IsOpen("Log") && area.IsOpen("Parts"));
}

// 판이 다르면 기본 배치로 시작하고 다음 저장이 덮어쓴다(STD32 — 거부 원본은 남기지 않는다).
TEST(LayoutFile_VersionChangedIsOverwritten) {
    SystemAllocator allocator;
    TempLayouts dir("version");
    REQUIRE(dir.made);
    {
        ui::DockManager area(allocator);
        REQUIRE(OpenTabs(allocator, area, {"Log", "Parts"}));
        REQUIRE(area.CloseTab("Parts"));
        LayoutFile old(allocator, dir.Root(), TestLayoutName, TestVersion);
        REQUIRE(old.Save(area));
    }

    ui::DockManager area(allocator);
    REQUIRE(OpenTabs(allocator, area, {"Log", "Parts"}));
    LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion + 1);
    auto restored = file.Restore(area);
    REQUIRE(restored);
    CHECK(restored.Value() == LayoutRestoreState::VersionChanged);
    CHECK(area.IsOpen("Log") && area.IsOpen("Parts"));
    REQUIRE(file.Save(area));
    Array<uint8> bytes(allocator);
    bool existed = true;
    REQUIRE(ReadLayout(allocator, dir, "TestLayout.rejected.json", bytes, existed));
    CHECK(!existed);
    // 새 판으로 덮어썼다.
    ui::DockManager again(allocator);
    REQUIRE(OpenTabs(allocator, again, {"Log", "Parts"}));
    REQUIRE(again.CloseTab("Log"));
    LayoutFile reread(allocator, dir.Root(), TestLayoutName, TestVersion + 1);
    auto reopened = reread.Restore(again);
    REQUIRE(reopened);
    CHECK(reopened.Value() == LayoutRestoreState::Restored);
    CHECK(again.IsOpen("Log") && again.IsOpen("Parts"));
}

// 손상 배치는 거부하고 다음 저장 전에 원본을 남긴다(STD34).
TEST(LayoutFile_CorruptIsKeptBeforeSave) {
    SystemAllocator allocator;
    TempLayouts dir("corrupt");
    REQUIRE(dir.made);
    constexpr StringView Corrupt = "{\"formatVersion\": 1, \"layoutVersion\": 3, \"root\": {";
    REQUIRE(WriteLayout(allocator, dir, "TestLayout.json", Corrupt));
    ui::DockManager area(allocator);
    REQUIRE(OpenTabs(allocator, area, {"Log", "Parts"}));
    LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
    auto restored = file.Restore(area);
    REQUIRE(restored);
    CHECK(restored.Value() == LayoutRestoreState::Rejected);
    CHECK(area.IsOpen("Log") && area.IsOpen("Parts"));
    REQUIRE(file.Save(area));
    Array<uint8> kept(allocator);
    bool existed = false;
    REQUIRE(ReadLayout(allocator, dir, "TestLayout.rejected.json", kept, existed));
    CHECK(existed &&
          StringView(reinterpret_cast<const char*>(kept.Data()), kept.Size()) == Corrupt);
    // 저장 파일은 이제 읽힌다.
    ui::DockManager again(allocator);
    REQUIRE(OpenTabs(allocator, again, {"Log", "Parts"}));
    LayoutFile reread(allocator, dir.Root(), TestLayoutName, TestVersion);
    auto reopened = reread.Restore(again);
    REQUIRE(reopened);
    CHECK(reopened.Value() == LayoutRestoreState::Restored);
}

// 모르는 패널 ID는 독 영역이 빼고 나머지 배치를 복원한다(UiToolkit 6.2절 — UE FTabManager와
// 같다). 거부가 아니므로 원본을 따로 남기지 않는다.
TEST(LayoutFile_UnknownPanelIsSkipped) {
    SystemAllocator allocator;
    TempLayouts dir("unknown");
    REQUIRE(dir.made);
    {
        ui::DockManager area(allocator);
        REQUIRE(OpenTabs(allocator, area, {"Log", "Plugin"}));
        LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
        REQUIRE(file.Save(area));
    }

    ui::DockManager area(allocator);
    REQUIRE(OpenTabs(allocator, area, {"Log", "Parts"}));
    LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
    auto restored = file.Restore(area);
    REQUIRE(restored);
    CHECK(restored.Value() == LayoutRestoreState::Restored);
    // 저장 배치의 Plugin(활성)이 빠져 남은 Log가 활성이고, 저장 배치에 없던 Parts는 닫힌다.
    CHECK(area.IsActive("Log"));
    CHECK(!area.IsOpen("Parts"));
    REQUIRE(file.Save(area));
    Array<uint8> kept(allocator);
    bool existed = true;
    REQUIRE(ReadLayout(allocator, dir, "TestLayout.rejected.json", kept, existed));
    CHECK(!existed);
}

// 저장 배치의 패널을 하나도 모르면(모듈 이름이 바뀌어 ID가 모두 바뀜) 독 영역이 NotFound로 기존
// 배치를 두고, 배치 파일은 거부로 다뤄 기본 배치로 시작하며 원본을 남긴다(UiToolkit 6.2절).
TEST(LayoutFile_AllUnknownPanelsAreRejected) {
    SystemAllocator allocator;
    TempLayouts dir("allunknown");
    REQUIRE(dir.made);
    {
        ui::DockManager area(allocator);
        REQUIRE(OpenTabs(allocator, area, {"Old.Log", "Old.Parts"}));
        LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
        REQUIRE(file.Save(area));
    }

    ui::DockManager area(allocator);
    REQUIRE(OpenTabs(allocator, area, {"Log", "Parts"}));
    LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
    auto restored = file.Restore(area);
    REQUIRE(restored);
    CHECK(restored.Value() == LayoutRestoreState::Rejected);
    CHECK(area.IsOpen("Log") && area.IsOpen("Parts"));
    REQUIRE(file.Save(area));
    Array<uint8> kept(allocator);
    bool existed = false;
    REQUIRE(ReadLayout(allocator, dir, "TestLayout.rejected.json", kept, existed));
    CHECK(existed && !kept.IsEmpty());
}

// 저장 배치가 여는 패널을 만들지 못하면(기본 배치에서는 닫혀 있던 패널) 거부하고 기본 배치로
// 시작한다(시작을 막지 않는다 — 리뷰 권장).
TEST(LayoutFile_PanelCreationFailureIsRejected) {
    SystemAllocator allocator;
    TempLayouts dir("spawn");
    REQUIRE(dir.made);
    {
        ui::DockManager area(allocator);
        REQUIRE(OpenTabs(allocator, area, {"Log", "Broken"}));
        LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
        REQUIRE(file.Save(area));
    }

    ui::DockManager area(allocator);
    REQUIRE(OpenTabs(allocator, area, {"Log"}));
    REQUIRE(area.RegisterSpawner(
        "Broken", Text::FromValue("Broken"), {}, ui::DockRole::Panel, true, true,
        ui::DockTabSpawner::CreateLambda([](Allocator&) noexcept -> Result<ui::DockTabViews> {
            return Result<ui::DockTabViews>::Failure(ErrorCode::NotReady);
        })));
    LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
    auto restored = file.Restore(area);
    REQUIRE(restored);
    CHECK(restored.Value() == LayoutRestoreState::Rejected);
    CHECK(area.IsOpen("Log") && !area.IsOpen("Broken"));
    CHECK(!file.IsSaveBlocked());
}

// 있던 파일을 읽지 못하면 그 파일을 덮어쓰지 않는다(STD34). 같은 이름의 디렉터리로 만든다.
TEST(LayoutFile_UnreadableIsNotOverwritten) {
    SystemAllocator allocator;
    TempLayouts dir("unreadable");
    REQUIRE(dir.made);
    char blocker[160] = {};
    const int count = snprintf(blocker, sizeof(blocker), "%s/TestLayout.json", dir.root);
    REQUIRE(count > 0 && static_cast<usize>(count) < sizeof(blocker));
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), blocker,
                                        static_cast<usize>(count)));
    ui::DockManager area(allocator);
    REQUIRE(OpenTabs(allocator, area, {"Log", "Parts"}));
    LayoutFile file(allocator, dir.Root(), TestLayoutName, TestVersion);
    auto restored = file.Restore(area);
    REQUIRE(restored);
    CHECK(restored.Value() == LayoutRestoreState::Unreadable);
    CHECK(file.IsSaveBlocked());
    CHECK(area.IsOpen("Log") && area.IsOpen("Parts"));
    auto saved = file.Save(area);
    CHECK(!saved && saved.Error() == ErrorCode::Unsupported);
    // 두 번째 저장도 막힌다(로그는 처음 한 번).
    auto again = file.Save(area);
    CHECK(!again && again.Error() == ErrorCode::Unsupported);
    // 디렉터리가 그대로다(파일로 바뀌지 않았다).
    Array<uint8> bytes(allocator);
    bool existed = false;
    CHECK(!ReadLayout(allocator, dir, "TestLayout.json", bytes, existed));
}

TEST(LayoutFile_NameRules) {
    CHECK(LayoutFile::IsValidName("StrataShell"));
    CHECK(LayoutFile::IsValidName("Level_Editor-2"));
    CHECK(!LayoutFile::IsValidName(""));
    CHECK(!LayoutFile::IsValidName("a/b"));
    CHECK(!LayoutFile::IsValidName(".."));
    CHECK(!LayoutFile::IsValidName("has space"));
    char longName[MaxLayoutNameBytes + 2] = {};
    for (usize index = 0; index < MaxLayoutNameBytes + 1; ++index) {
        longName[index] = 'a';
    }

    CHECK(LayoutFile::IsValidName(StringView(longName, MaxLayoutNameBytes)));
    CHECK(!LayoutFile::IsValidName(StringView(longName, MaxLayoutNameBytes + 1)));
}

// 빈 폴더·규칙 밖 이름은 계약 위반이라 InvalidArgument다(파일을 건드리지 않는다).
TEST(LayoutFile_InvalidArguments) {
    SystemAllocator allocator;
    TempLayouts dir("invalid");
    REQUIRE(dir.made);
    ui::DockManager area(allocator);
    REQUIRE(OpenTabs(allocator, area, {"Log"}));
    LayoutFile noDirectory(allocator, {}, TestLayoutName, TestVersion);
    auto restored = noDirectory.Restore(area);
    CHECK(!restored && restored.Error() == ErrorCode::InvalidArgument);
    auto saved = noDirectory.Save(area);
    CHECK(!saved && saved.Error() == ErrorCode::InvalidArgument);
    LayoutFile badName(allocator, dir.Root(), "../Escape", TestVersion);
    auto badRestore = badName.Restore(area);
    CHECK(!badRestore && badRestore.Error() == ErrorCode::InvalidArgument);
    auto badSave = badName.Save(area);
    CHECK(!badSave && badSave.Error() == ErrorCode::InvalidArgument);
}

} // namespace layout_file_tests_file
