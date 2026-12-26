#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <DesktopDialogs/OpenDirectoryDialog.h>
#include <DesktopDialogs/OpenFileDialog.h>
#include <DesktopDialogs/SaveFileDialog.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 저장 대화상자 인자 시험이다(Docs/Design/RocksStrata/27-NotificationsDialogs.ko.md 27.6절 ST5e3):
// 잘못된 필터·폴더가 든 기본 파일 이름은 대화상자를 열지 않고 InvalidArgument이고 path를 비운다.
// 대화상자 자체(저장·덮어쓰기 물음·폴더 고르기)는 사람 확인이다.
using namespace rocks;

namespace file_dialog_args_tests_file {

namespace {

constexpr StringView LevelExtensions[] = {"rlevel"};
constexpr StringView BadExtensions[] = {"r level"};
constexpr StringView StaleText = "stale";

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

TEST(SaveFileDialog_RejectsFolderInFileName) {
    SystemAllocator allocator;
    const desktop_dialogs::FileDialogFilter filters[] = {{"Level", LevelExtensions}};
    const StringView names[] = {"Maps/Untitled.rlevel", "Maps\\Untitled.rlevel"};
    for (const StringView name : names) {
        desktop_dialogs::SaveFileDialogArgs args;
        args.defaultFileName = name;
        args.filters = filters;
        String path(allocator);
        REQUIRE(path.TryAssign(StaleText).IsOk());
        CHECK(ErrorOf(desktop_dialogs::ShowSaveFileDialog(allocator, args, path)) ==
              ErrorCode::InvalidArgument);
        CHECK(path.IsEmpty());
    }
}

TEST(SaveFileDialog_RejectsBadFilter) {
    SystemAllocator allocator;
    const desktop_dialogs::FileDialogFilter badExtension[] = {{"Level", BadExtensions}};
    const desktop_dialogs::FileDialogFilter emptyName[] = {{"", LevelExtensions}};
    const Span<const desktop_dialogs::FileDialogFilter> cases[] = {badExtension, emptyName};
    for (const Span<const desktop_dialogs::FileDialogFilter> filters : cases) {
        desktop_dialogs::SaveFileDialogArgs args;
        args.defaultFileName = "Untitled.rlevel";
        args.filters = filters;
        String path(allocator);
        CHECK(ErrorOf(desktop_dialogs::ShowSaveFileDialog(allocator, args, path)) ==
              ErrorCode::InvalidArgument);
        CHECK(path.IsEmpty());
    }
}

// 대화상자가 없는 플랫폼(27.6절): 올바른 인자여도 세 대화상자 모두 Unsupported이고 출력을 비운다.
// Windows는 진짜 대화상자가 열려 사람 확인이다.
TEST(FileDialogs_UnsupportedPlatformReportsUnsupported) {
    if (IsWindows) {
        printf("[SKIP] FileDialogs_UnsupportedPlatformReportsUnsupported: Windows opens real "
               "dialogs\n");
        return;
    }

    SystemAllocator allocator;
    const desktop_dialogs::FileDialogFilter filters[] = {{"Level", LevelExtensions}};
    desktop_dialogs::SaveFileDialogArgs save;
    save.defaultFileName = "Untitled.rlevel";
    save.filters = filters;
    String path(allocator);
    REQUIRE(path.TryAssign(StaleText).IsOk());
    CHECK(ErrorOf(desktop_dialogs::ShowSaveFileDialog(allocator, save, path)) ==
          ErrorCode::Unsupported);
    CHECK(path.IsEmpty());

    desktop_dialogs::OpenFileDialogArgs open;
    open.filters = filters;
    Array<String> paths(allocator);
    CHECK(ErrorOf(desktop_dialogs::ShowOpenFileDialog(allocator, open, paths)) ==
          ErrorCode::Unsupported);
    CHECK(paths.IsEmpty());

    desktop_dialogs::OpenDirectoryDialogArgs folder;
    String directory(allocator);
    REQUIRE(directory.TryAssign(StaleText).IsOk());
    CHECK(ErrorOf(desktop_dialogs::ShowOpenDirectoryDialog(allocator, folder, directory)) ==
          ErrorCode::Unsupported);
    CHECK(directory.IsEmpty());
}

} // namespace file_dialog_args_tests_file
