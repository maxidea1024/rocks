#include <NetSocket/NetMachineName.h>

#include "SocketApi.h"

namespace rocks::net {

Result<void> AppendNetMachineName(StringBuilderBase& out) noexcept {
    const SocketApiScope api;
    // 끝의 NUL까지 256 byte면 넉넉하다. 이름이 길면 OS가 NUL 없이 채울 수 있다.
    char name[257] = {};
    if (!api.IsReady() || gethostname(name, 256) != 0 || name[0] == '\0') {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // Windows는 UTF-8이 아닌 이름을 줄 수 있다.
    for (char* letter = name; *letter != '\0'; ++letter) {
        *letter = *letter > ' ' && *letter <= '~' ? *letter : '_';
    }

    return out.TryAppend(StringView(name));
}

} // namespace rocks::net
