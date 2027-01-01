#include <Base/Compiler.h>
#include <Core/Text/StringView.h>
#include <Platform/MachineInfo.h>
#include <TestSupport/Test.h>

using namespace rocks;

TEST(MachineInfo_NamesTheMachine) {
    char text[128] = {};
    const StringView os(text, platform::ReadOsName(text, sizeof(text)));
    CHECK(os.ByteCount() > 8 && os.Contains(" ") && os.Contains("."));

    char cpu[64] = {};
    const usize bytes = platform::ReadCpuName(cpu, sizeof(cpu));
#if ROCKS_ARCH_X64
    REQUIRE(bytes != 0);
    CHECK(cpu[0] != ' ' && cpu[bytes - 1] != ' ' && cpu[bytes - 1] != '\0');
#else
    CHECK(bytes == 0);
#endif
}

TEST(MachineInfo_CutsALongName) {
    char text[5] = {'?', '?', '?', '?', '?'};
    CHECK(platform::ReadOsName(text, 4) <= 4 && text[4] == '?');
    CHECK(platform::ReadCpuName(text, 4) <= 4 && text[4] == '?');
    CHECK(platform::ReadOsName(text, 0) == 0 && platform::ReadCpuName(text, 0) == 0);
}
