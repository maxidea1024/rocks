#include <Platform/LocalChannel.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>
#include <stdio.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <AclAPI.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// 로컬 채널의 접근 권한 시험이다(Platform/LocalChannel.h). OS 보안 정보를 직접 읽으므로 native
// 폴더에 둔다. 나머지 계약은 PlatformBase의 LocalChannelTests가 본다.
using namespace rocks;
using namespace rocks::platform;
namespace local_channel_security_tests_file {

TEST(LocalChannel_OnlyTheCurrentUserIsAllowed) {
    constexpr char Prefix[] = "rocks-test-secure";
    LocalListener listener;
    REQUIRE(listener.Open(Prefix, sizeof(Prefix) - 1));

    wchar_t path[96]{};
    swprintf_s(path, L"\\\\.\\pipe\\rocks-test-secure-%u", CurrentProcessId());
    HANDLE pipe =
        CreateFileW(path, READ_CONTROL | GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    REQUIRE(pipe != INVALID_HANDLE_VALUE);
    PSID owner = nullptr;
    PACL list = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    const DWORD error = GetSecurityInfo(pipe, SE_KERNEL_OBJECT,
                                        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                        &owner, nullptr, &list, nullptr, &descriptor);
    CloseHandle(pipe);
    REQUIRE(error == ERROR_SUCCESS);

    alignas(TOKEN_USER) uint8 storage[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    HANDLE token = nullptr;
    REQUIRE(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token));
    DWORD written = 0;
    const BOOL read = GetTokenInformation(token, TokenUser, storage, sizeof(storage), &written);
    CloseHandle(token);
    REQUIRE(read);
    PSID user = reinterpret_cast<TOKEN_USER*>(storage)->User.Sid;

    // DACL이 없으면(null) 모두 허용이라는 뜻이므로 항목 하나가 있어야 한다.
    CHECK(EqualSid(owner, user));
    REQUIRE(list != nullptr);
    CHECK(list->AceCount == 1);
    void* entry = nullptr;
    REQUIRE(GetAce(list, 0, &entry));
    const auto* allowed = static_cast<const ACCESS_ALLOWED_ACE*>(entry);
    CHECK(allowed->Header.AceType == ACCESS_ALLOWED_ACE_TYPE);
    CHECK(EqualSid(const_cast<DWORD*>(&allowed->SidStart), user));
    LocalFree(descriptor);
}

} // namespace local_channel_security_tests_file
