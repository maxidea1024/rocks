#include <TestSupport/Test.h>

#include <Base/Compiler.h>
#include <Platform/OpenFileWithDefaultApp.h>

// 기본 앱 열기 시험이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.122절 d1-D3). 실제 앱을 띄우지
// 않도록 거부 경로만 본다: 빈 경로·null·큰따옴표·제어 문자는 InvalidArgument, 없는 파일은
// NotFound, 폴더는 WrongType(Win64·macOS — 그 밖은 Unsupported).
using namespace rocks;

namespace open_file_with_default_app_tests_file {

namespace {

constexpr char DefaultAppMissingPath[] = "rocks-default-app-probe-missing/none.spark";
// 늘 있는 폴더다(현재 작업 폴더).
constexpr char DefaultAppFolderPath[] = ".";

} // namespace

TEST(OpenFileWithDefaultApp_RejectsBadPaths) {
    CHECK(platform::OpenFileWithDefaultApp(nullptr, 0).code == platform::FileCode::InvalidArgument);
    CHECK(platform::OpenFileWithDefaultApp("", 0).code == platform::FileCode::InvalidArgument);
    constexpr char quoted[] = {'C', ':', '/', 'a', '"', 'b'};
    CHECK(platform::OpenFileWithDefaultApp(quoted, sizeof(quoted)).code ==
          platform::FileCode::InvalidArgument);
    constexpr char control[] = {'C', ':', '/', '\t', 'x'};
    CHECK(platform::OpenFileWithDefaultApp(control, sizeof(control)).code ==
          platform::FileCode::InvalidArgument);
}

TEST(OpenFileWithDefaultApp_MissingFileAndFolder) {
    const platform::FileStatus missing =
        platform::OpenFileWithDefaultApp(DefaultAppMissingPath, sizeof(DefaultAppMissingPath) - 1);
    const platform::FileStatus folder =
        platform::OpenFileWithDefaultApp(DefaultAppFolderPath, sizeof(DefaultAppFolderPath) - 1);
    CHECK(!missing);
    CHECK(!folder);
    if (ROCKS_PLATFORM_WINDOWS || ROCKS_PLATFORM_MAC) {
        CHECK(missing.code == platform::FileCode::NotFound);
        CHECK(folder.code == platform::FileCode::WrongType);
    } else {
        CHECK(missing.code == platform::FileCode::Unsupported);
        CHECK(folder.code == platform::FileCode::Unsupported);
    }
}

} // namespace open_file_with_default_app_tests_file
