#include <Base/Compiler.h>
#include <Platform/LocalChannel.h>
#include <TestSupport/Test.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

// 로컬 채널의 접근 권한 시험이다(Platform/LocalChannel.h). OS 보안 정보를 직접 읽으므로 native
// 폴더에 둔다. 휴대 기기에는 로컬 채널이 없다.
#if ROCKS_PLATFORM_MAC
using namespace rocks;
using namespace rocks::platform;
namespace local_channel_security_tests_file {

TEST(LocalChannel_OnlyTheCurrentUserIsAllowed) {
    LocalListener listener;
    REQUIRE(listener.Open("rocks-test-secure", 17));
    char folder[64]{};
    snprintf(folder, sizeof(folder), "/tmp/rocks-%u", static_cast<unsigned>(geteuid()));
    struct stat info{};
    REQUIRE(lstat(folder, &info) == 0);
    CHECK(S_ISDIR(info.st_mode));
    CHECK(info.st_uid == geteuid());
    CHECK((info.st_mode & 0777) == 0700);
}

} // namespace local_channel_security_tests_file
#endif
