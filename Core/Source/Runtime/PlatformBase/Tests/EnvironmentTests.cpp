#include <Platform/Environment.h>
#include <TestSupport/Test.h>
#include <string.h>

using namespace rocks;
namespace environment_tests_file {

// 환경 변수 읽기 시험이다(Platform/Environment.h). 값은 모든 플랫폼의 프로세스가 갖는 PATH로
// 본다.
TEST(Environment_ReadsAndReportsLength) {
    static char value[128 * 1024];
    usize bytes = 0;
    REQUIRE(platform::ReadEnvironmentVariable("PATH", value, sizeof(value), bytes));
    REQUIRE(bytes != 0 && strlen(value) == bytes);

    // NUL 자리까지 있어야 하고, 모자라면 필요한 길이를 준다.
    static char small[128 * 1024];
    usize needed = 0;
    CHECK(platform::ReadEnvironmentVariable("PATH", small, bytes, needed).code ==
          platform::FileCode::Overflow);
    CHECK(needed == bytes);
    CHECK(platform::ReadEnvironmentVariable("PATH", nullptr, 0, needed).code ==
          platform::FileCode::Overflow);
    CHECK(needed == bytes);
    REQUIRE(platform::ReadEnvironmentVariable("PATH", small, bytes + 1, needed));
    CHECK(needed == bytes && memcmp(small, value, bytes + 1) == 0);
}

TEST(Environment_RejectsMissingAndBadArguments) {
    char value[16];
    usize bytes = 7;
    CHECK(platform::ReadEnvironmentVariable("ROCKS_TEST_NO_SUCH_VARIABLE", value, sizeof(value),
                                            bytes)
              .code == platform::FileCode::NotFound);
    CHECK(bytes == 0);
    CHECK(platform::ReadEnvironmentVariable(nullptr, value, sizeof(value), bytes).code ==
          platform::FileCode::InvalidArgument);
    CHECK(platform::ReadEnvironmentVariable("", value, sizeof(value), bytes).code ==
          platform::FileCode::InvalidArgument);
    CHECK(platform::ReadEnvironmentVariable("PATH", nullptr, 1, bytes).code ==
          platform::FileCode::InvalidArgument);
}

} // namespace environment_tests_file
