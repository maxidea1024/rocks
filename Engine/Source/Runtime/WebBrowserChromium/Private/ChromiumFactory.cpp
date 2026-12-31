#include "ChromiumFactory.h"

#include "ChromiumEngine.h"

namespace rocks::web {

Result<UniquePtr<BrowserEngine>> MakeChromiumEngine(Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<BrowserEngine>>;
    auto engine = UniquePtr<ChromiumEngine>::TryMake(allocator, allocator, ChromiumEngineDesc{});
    return engine ? Made::Success(UniquePtr<BrowserEngine>(Move(engine.Value())))
                  : Made::Failure(engine.Error());
}

} // namespace rocks::web
