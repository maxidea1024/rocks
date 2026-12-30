#include <Projects/EngineDirectory.h>
#include <TestSupport/Test.h>

// 엔진 폴더 찾기 시험이다(Docs/Design/RocksStrata 30.4절 5 — HostConfig에서 옮김).
using namespace rocks;

namespace engine_directory_tests_file {

// 엔진 디렉터리 재정의(Docs/Design/AssetSystem 4.7절 1 — `--engine-dir`): 걸면
// FindEngineDirectory가 그 경로를 NUL로 끝내 준다(검사하지 않는다). out이 작으면 CapacityExceeded,
// 상한을 넘는 경로는 CapacityExceeded이고 재정의는 그대로다. 빈 경로는 지운다(다시 실행 파일 기준).
TEST(EngineDirectory_Override) {
    char original[MaxEngineDirectoryOverrideBytes + 1] = {};
    auto found = FindEngineDirectory(Span<char>(original, sizeof(original)));
    REQUIRE(found);
    const StringView before(original, found.Value());
    // 중간 REQUIRE가 실패해도 전역 재정의를 지운다(같은 프로세스의 뒤 시험).
    struct ClearOverride {
        ~ClearOverride() noexcept {
            (void)SetEngineDirectoryOverride(StringView());
        }
    } clear;

    constexpr StringView Elsewhere = "D:/Elsewhere/Engine";
    REQUIRE(SetEngineDirectoryOverride(Elsewhere));
    char out[MaxEngineDirectoryOverrideBytes + 1] = {};
    auto overridden = FindEngineDirectory(Span<char>(out, sizeof(out)));
    REQUIRE(overridden);
    CHECK(StringView(out, overridden.Value()) == Elsewhere && out[overridden.Value()] == '\0');
    char small[8] = {};
    auto tooSmall = FindEngineDirectory(Span<char>(small, sizeof(small)));
    CHECK(!tooSmall && tooSmall.Error() == ErrorCode::CapacityExceeded);

    // 상한 그대로는 받고, 넘으면 거부하며 앞의 재정의를 둔다.
    static char longest[MaxEngineDirectoryOverrideBytes + 1];
    for (usize index = 0; index <= MaxEngineDirectoryOverrideBytes; ++index) {
        longest[index] = 'e';
    }

    auto rejected =
        SetEngineDirectoryOverride(StringView(longest, MaxEngineDirectoryOverrideBytes + 1));
    CHECK(!rejected && rejected.Error() == ErrorCode::CapacityExceeded);
    overridden = FindEngineDirectory(Span<char>(out, sizeof(out)));
    CHECK(overridden && StringView(out, overridden.Value()) == Elsewhere);
    REQUIRE(SetEngineDirectoryOverride(StringView(longest, MaxEngineDirectoryOverrideBytes)));
    overridden = FindEngineDirectory(Span<char>(out, sizeof(out)));
    CHECK(overridden && overridden.Value() == MaxEngineDirectoryOverrideBytes);

    // 빈 경로는 지운다.
    REQUIRE(SetEngineDirectoryOverride(StringView()));
    auto restored = FindEngineDirectory(Span<char>(out, sizeof(out)));
    CHECK(restored && StringView(out, restored.Value()) == before);
}

} // namespace engine_directory_tests_file
