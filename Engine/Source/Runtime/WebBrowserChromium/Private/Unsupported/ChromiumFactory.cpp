#include "../ChromiumFactory.h"

namespace rocks::web {

Result<UniquePtr<BrowserEngine>> MakeChromiumEngine(Allocator& allocator) noexcept {
    (void)allocator;
    return Result<UniquePtr<BrowserEngine>>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::web
