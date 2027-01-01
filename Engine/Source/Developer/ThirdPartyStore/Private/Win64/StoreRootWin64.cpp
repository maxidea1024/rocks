#include <Platform/Path.h>
#include <ThirdPartyStore/ThirdPartyStore.h>
#include <string.h>

namespace rocks::third_party {

namespace {

// 저장소 루트의 하위 경로다(Rocks.Tooling.Common ThirdPartyStore.DefaultRoot와 같다).
constexpr char StoreSuffix[] = "\\Rocks\\ThirdParty";

} // namespace

// Windows 저장소는 %LOCALAPPDATA%(FOLDERID_LocalAppData) 아래다. PlatformBase의 UserCache가 이
// 폴더다(이름과 달리 OS가 지우는 캐시 폴더가 아니며 roaming도 아니다). .NET의
// Environment.SpecialFolder.LocalApplicationData와 같은 위치다.
platform::FileStatus GetStoreRoot(char* buffer, usize capacity, usize& bytes) noexcept {
    bytes = 0;
    usize base = 0;
    if (const platform::FileStatus found = platform::GetStandardDirectory(
            platform::StandardDirectory::UserCache, buffer, capacity, base);
        !found) {
        if (found.code == platform::FileCode::Overflow) {
            bytes = base + sizeof(StoreSuffix) - 1;
        }

        return found;
    }

    const usize total = base + sizeof(StoreSuffix) - 1;
    if (total + 1 > capacity) {
        bytes = total;
        return {platform::FileCode::Overflow, 0};
    }

    memcpy(buffer + base, StoreSuffix, sizeof(StoreSuffix));
    bytes = total;
    return {};
}

} // namespace rocks::third_party
