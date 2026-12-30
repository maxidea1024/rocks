#include <UiWindowHost/Services/SystemLinkService.h>

#include <Core/App/OpenUrl.h>

namespace rocks::ui {

SystemLinkService::SystemLinkService(Allocator& allocator) noexcept : policy_(allocator) {
}

Result<void> SystemLinkService::OpenLink(StringView url) noexcept {
    return OpenUrl(policy_, url);
}

} // namespace rocks::ui
