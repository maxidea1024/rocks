#include <SourceCodeAccess/SourceCodeLauncher.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 원천 편집기 실행기 시험이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D2): 레지스트리
// 열기 명령 읽기(따옴표 안 첫 값), 실행·기본 앱 열기의 인자 오류, 이 기계의 VS Code 찾기 결과가
// 있는 파일이거나 NotFound인지.

namespace source_code_launcher_tests_file {

using namespace rocks;
using namespace rocks::source_code;

namespace {

// 없는 실행 파일·원천 경로다.
constexpr StringView MissingLauncherExecutable = "Z:/rocks-missing-folder/MissingCode.exe";
constexpr StringView MissingLauncherSource = "Z:/rocks-missing-folder/Missing.spark";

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

    bool exists = false;
    CHECK(platform::PhysicalFileSystem().FileExists(executable.View().Data(),
                                                    executable.View().ByteCount(), exists));
    CHECK(exists);
}

} // namespace source_code_launcher_tests_file
