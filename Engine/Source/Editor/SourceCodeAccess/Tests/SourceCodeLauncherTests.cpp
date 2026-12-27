#include <SourceCodeAccess/SourceCodeLauncher.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 원천 편집기 실행기 시험이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2·32.125절
// d2-D1): 레지스트리 열기 명령·vswhere 출력 읽기, 솔루션 폴더 판정, 원천 파일 확인, 실행·기본 앱
// 열기·실행 중 Visual Studio 열기의 인자 오류(COM 전에 거른다), 이 기계의 VS Code·Visual Studio
// 찾기 결과가 있는 파일이거나 NotFound인지.

namespace source_code_launcher_tests_file {

using namespace rocks;
using namespace rocks::source_code;

namespace {

// 없는 실행 파일·원천 경로다.
constexpr StringView MissingLauncherExecutable = "Z:/rocks-missing-folder/MissingCode.exe";
constexpr StringView MissingLauncherSource = "Z:/rocks-missing-folder/Missing.spark";
// 늘 있는 폴더다(현재 작업 폴더).
constexpr StringView LauncherFolderPath = ".";
// 원천 확인 시험이 만들고 지우는 파일이다(현재 작업 폴더).
constexpr const char* LauncherProbeSource = "rocks-source-check-probe.spark";

template <class T>
ErrorCode LauncherErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// command를 읽어 executable과 같은지 본다(빈 expected는 거부를 뜻한다).
bool ReadsCommandAs(StringView command, StringView expected) noexcept {
    StringView executable;
    const bool read = source_code::detail::ReadVisualStudioCodeCommand(command, executable);
    return expected.IsEmpty() ? !read : read && executable == expected;
}

// vswhere 출력을 읽어 첫 줄이 expected와 같은지 본다(빈 expected는 거부를 뜻한다).
bool ReadsVswhereAs(StringView output, StringView expected) noexcept {
    StringView path;
    const bool read = source_code::detail::ReadVswhereFirstLine(output, path);
    return expected.IsEmpty() ? !read : read && path == expected;
}

// path가 있는 파일인지다.
bool LauncherFileExists(StringView path) noexcept {
    bool exists = false;
    return platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists) &&
           exists;
}

} // namespace

TEST(SourceCodeLauncher_ReadsTheQuotedExecutable) {
    CHECK(ReadsCommandAs(R"("C:\Program Files\Microsoft VS Code\Code.exe" "%1")",
                         R"(C:\Program Files\Microsoft VS Code\Code.exe)"));
    // 인자가 없어도 따옴표 안 값이다.
    CHECK(ReadsCommandAs(R"("C:\Code\Code.exe")", R"(C:\Code\Code.exe)"));
    // 따옴표로 시작하지 않음·닫히지 않음·빈 값·빈 명령은 거부한다.
    CHECK(ReadsCommandAs(R"(C:\Code\Code.exe "%1")", ""));
    CHECK(ReadsCommandAs(R"("C:\Code\Code.exe %1)", ""));
    CHECK(ReadsCommandAs(R"("" "%1")", ""));
    CHECK(ReadsCommandAs("", ""));
}

// vswhere 출력의 첫 줄이다: CRLF·LF·끝 없음, 앞뒤 공백을 뗀다. 첫 줄이 비면 거부한다.
TEST(SourceCodeLauncher_ReadsTheVswhereFirstLine) {
    constexpr StringView devenv = R"(C:\VS\Common7\IDE\devenv.exe)";
    CHECK(ReadsVswhereAs("C:\\VS\\Common7\\IDE\\devenv.exe\r\n", devenv));
    CHECK(ReadsVswhereAs("C:\\VS\\Common7\\IDE\\devenv.exe\nC:\\Other\\devenv.exe\n", devenv));
    CHECK(ReadsVswhereAs("  C:\\VS\\Common7\\IDE\\devenv.exe \t", devenv));
    CHECK(ReadsVswhereAs("", ""));
    CHECK(ReadsVswhereAs("\r\n", ""));
    CHECK(ReadsVswhereAs(" \nC:\\VS\\Common7\\IDE\\devenv.exe", ""));
}

// 솔루션 폴더 판정이다: 대소문자·구분자를 같게 보고, 폴더 끝 구분자는 있어도 없어도 같다. 이름이
// 폴더 이름으로 시작하기만 하는 옆 폴더, 폴더 자체, 빈 폴더는 아니다.
TEST(SourceCodeLauncher_MatchesTheSolutionFolder) {
    CHECK(source_code::detail::IsPathInFolder(R"(C:\Game)", "C:/Game/Scripts/Main.spark"));
    CHECK(source_code::detail::IsPathInFolder(R"(c:\game\)", "C:/GAME/Main.spark"));
    CHECK(source_code::detail::IsPathInFolder("C:/Game/", R"(C:\Game\Main.spark)"));
    CHECK(!source_code::detail::IsPathInFolder(R"(C:\Game)", "C:/GameTwo/Main.spark"));
    CHECK(!source_code::detail::IsPathInFolder(R"(C:\Game)", "C:/Game"));
    CHECK(!source_code::detail::IsPathInFolder(R"(C:\Game)", "C:/Game/"));
    CHECK(!source_code::detail::IsPathInFolder("", "C:/Game/Main.spark"));
    CHECK(!source_code::detail::IsPathInFolder(R"(\)", "C:/Game/Main.spark"));
}

// 원천 확인이다: 있는 파일은 성공, 없는 파일 NotFound, 폴더·빈 경로 InvalidArgument.
TEST(SourceCodeLauncher_ChecksTheSourceFile) {
    SystemAllocator allocator;
    PlatformSourceCodeLauncher launcher(allocator);
    {
        platform::File probe;
        REQUIRE(probe.Open(LauncherProbeSource, platform::FileOpenMode::CreateAlways));
        REQUIRE(probe.Close());
    }

    CHECK(launcher.CheckSourceFile(LauncherProbeSource));
    CHECK(platform::PhysicalFileSystem().Delete(LauncherProbeSource,
                                                StringView(LauncherProbeSource).ByteCount()));
    CHECK(LauncherErrorOf(launcher.CheckSourceFile(LauncherProbeSource)) == ErrorCode::NotFound);
    CHECK(LauncherErrorOf(launcher.CheckSourceFile(MissingLauncherSource)) == ErrorCode::NotFound);
    CHECK(LauncherErrorOf(launcher.CheckSourceFile(LauncherFolderPath)) ==
          ErrorCode::InvalidArgument);
    CHECK(LauncherErrorOf(launcher.CheckSourceFile("")) == ErrorCode::InvalidArgument);
}

TEST(SourceCodeLauncher_RejectsBadLaunches) {
    SystemAllocator allocator;
    PlatformSourceCodeLauncher launcher(allocator);
    const StringView one[] = {"-g"};
    CHECK(LauncherErrorOf(launcher.Launch("", one)) == ErrorCode::InvalidArgument);

    StringView many[PlatformSourceCodeLauncher::MaxArguments + 1];
    for (StringView& argument : many) {
        argument = "-g";
    }

    CHECK(LauncherErrorOf(launcher.Launch(MissingLauncherExecutable, many)) ==
          ErrorCode::InvalidArgument);
    CHECK(LauncherErrorOf(launcher.Launch(MissingLauncherExecutable, one)) == ErrorCode::NotFound);
    CHECK(LauncherErrorOf(launcher.OpenWithDefaultApp("")) == ErrorCode::InvalidArgument);
    if (ROCKS_PLATFORM_WINDOWS) {
        CHECK(LauncherErrorOf(launcher.OpenWithDefaultApp(MissingLauncherSource)) ==
              ErrorCode::NotFound);
    } else {
        CHECK(LauncherErrorOf(launcher.OpenWithDefaultApp(MissingLauncherSource)) ==
              ErrorCode::Unsupported);
    }
}

// 실행 중 Visual Studio 열기는 원천을 COM 전에 본다(Visual Studio가 돌지 않아도 같다). Windows 밖은
// Unsupported다.
TEST(SourceCodeLauncher_RunningVisualStudioChecksTheSourceFirst) {
    SystemAllocator allocator;
    PlatformSourceCodeLauncher launcher(allocator);
    const auto missing = launcher.OpenInRunningVisualStudio(MissingLauncherSource, 1, 1);
    const auto folder = launcher.OpenInRunningVisualStudio(LauncherFolderPath, 1, 1);
    const auto empty = launcher.OpenInRunningVisualStudio("", 1, 1);
    if (!ROCKS_PLATFORM_WINDOWS) {
        CHECK(LauncherErrorOf(missing) == ErrorCode::Unsupported);
        CHECK(LauncherErrorOf(folder) == ErrorCode::Unsupported);
        CHECK(LauncherErrorOf(empty) == ErrorCode::Unsupported);
        return;
    }

    CHECK(LauncherErrorOf(missing) == ErrorCode::NotFound);
    CHECK(LauncherErrorOf(folder) == ErrorCode::InvalidArgument);
    CHECK(LauncherErrorOf(empty) == ErrorCode::InvalidArgument);
}

// 찾기는 설치 여부에 따른다: 찾으면 그 파일이 있고, 못 찾으면 NotFound다. Windows 밖은
// Unsupported다.
TEST(SourceCodeLauncher_FindsAnExistingCodeOrNothing) {
    SystemAllocator allocator;
    PlatformSourceCodeLauncher launcher(allocator);
    String executable(allocator);
    const auto found = launcher.FindVisualStudioCode(executable);
    if (!ROCKS_PLATFORM_WINDOWS) {
        CHECK(LauncherErrorOf(found) == ErrorCode::Unsupported);
        return;
    }

    if (!found) {
        CHECK(found.Error() == ErrorCode::NotFound);
        CHECK(executable.IsEmpty());
        return;
    }

    CHECK(LauncherFileExists(executable.View()));
}

// Visual Studio 찾기도 같다(vswhere — 없으면 NotFound).
TEST(SourceCodeLauncher_FindsAnExistingVisualStudioOrNothing) {
    SystemAllocator allocator;
    PlatformSourceCodeLauncher launcher(allocator);
    String devenv(allocator);
    const auto found = launcher.FindVisualStudio(devenv);
    if (!ROCKS_PLATFORM_WINDOWS) {
        CHECK(LauncherErrorOf(found) == ErrorCode::Unsupported);
        return;
    }

    // NotReady는 vswhere가 상한 안에 끝나지 않은 것이다(다른 일이 CPU를 다 쓰는 컴퓨터). 이때도
    // devenv는 비어 있어야 한다. vswhere의 실패 종료(DependencyFailed)는 시험 실패다.
    if (!found) {
        CHECK(found.Error() == ErrorCode::NotFound || found.Error() == ErrorCode::NotReady);
        CHECK(devenv.IsEmpty());
        return;
    }

    CHECK(LauncherFileExists(devenv.View()));
    CHECK(devenv.View().EndsWith("devenv.exe", StringComparison::IgnoreAsciiCase));
}

} // namespace source_code_launcher_tests_file
