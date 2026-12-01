#include "DemoLinkService.h"

#include <Core/App/OpenUrl.h>

namespace rocks::ui {

DemoLinkService::DemoLinkService(Allocator& allocator) noexcept : policy_(allocator) {
}

Result<void> DemoLinkService::OpenLink(StringView url) noexcept {
    return OpenUrl(policy_, url);
}

} // namespace rocks::ui
