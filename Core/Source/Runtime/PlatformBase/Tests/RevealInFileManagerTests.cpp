#include <TestSupport/Test.h>

#include <Base/Compiler.h>
#include <Platform/RevealInFileManager.h>

// 파일 관리자 보이기 시험이다(Docs/Design/RocksStrata 31장 세부 14 c2). 실제 창을 띄우지 않도록
// 거부 경로만 본다: 빈 경로·null·큰따옴표·제어 문자는 InvalidArgument, 없는 경로는
// NotFound(Win64·macOS — 그 밖은 Unsupported).
using namespace rocks;

namespace reveal_in_file_manager_tests_file {

namespace {

constexpr char RevealMissingPath[] = "rocks-reveal-probe-missing/none.json";

} // namespace

TEST(RevealInFileManager_RejectsBadPaths) {
    CHECK(platform::RevealInFileManager(nullptr, 0).code == platform::FileCode::InvalidArgument);
    CHECK(platform::RevealInFileManager("", 0).code == platform::FileCode::InvalidArgument);
    constexpr char quoted[] = {'C', ':', '/', 'a', '"', 'b'};
    CHECK(platform::RevealInFileManager(quoted, sizeof(quoted)).code ==
          platform::FileCode::InvalidArgument);
    constexpr char control[] = {'C', ':', '/', '\n', 'x'};
    CHECK(platform::RevealInFileManager(control, sizeof(control)).code ==
          platform::FileCode::InvalidArgument);
}

TEST(RevealInFileManager_MissingPath) {
    const platform::FileStatus status =
        platform::RevealInFileManager(RevealMissingPath, sizeof(RevealMissingPath) - 1);
    CHECK(!status);
    CHECK(status.code == (ROCKS_PLATFORM_WINDOWS || ROCKS_PLATFORM_MAC
                              ? platform::FileCode::NotFound
                              : platform::FileCode::Unsupported));
}

} // namespace reveal_in_file_manager_tests_file
