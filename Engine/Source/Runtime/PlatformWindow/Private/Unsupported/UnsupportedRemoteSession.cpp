#include <PlatformWindow/RemoteSession.h>

// 원격 세션을 알 길이 없는 플랫폼이다(UE Generic IsRemoteSession과 같이 거짓).
namespace rocks::platform {

bool IsRemoteSession() noexcept {
    return false;
}

} // namespace rocks::platform
