// 경로 찾기 결과 값 형식이다(Docs/Design/Navigation 3.2절·4.6절 NV2a).
#include <World/Navigation/NavPathResult.h>

namespace rocks {

NavPathResult::NavPathResult(Allocator& allocator) noexcept : path(allocator) {
}

} // namespace rocks
