#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 연결이 쓰는 길의 종류다(Docs/Design/GameNetworking 4.1절). 캡처 파일에 적는 값이므로 바꾸지 않고
// 끝에 덧붙인다.
enum class NetPathKind : uint8 {
    Direct = 0,
    Punched = 1,
    Relayed = 2,
    Platform = 3,
    InProcess = 4,
};

inline constexpr uint8 NetPathKindCount = 5;

// 로그와 보고에 쓰는 이름이다. 모르는 값은 "unknown"이다.
ROCKS_NETTRANSPORT_API const char* NetPathKindName(NetPathKind kind) noexcept;

} // namespace rocks::net
