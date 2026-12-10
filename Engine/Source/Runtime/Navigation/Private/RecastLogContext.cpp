// Recast 로그를 Rocks 로그로 넘긴다(Docs/Design/Navigation 2.3절).
#include "RecastLogContext.h"

#include "NavigationLog.h"

namespace rocks::navigation {

void RecastLogContext::doLog(const rcLogCategory category, const char* message, const int length) {
    if (message == nullptr || length <= 0) {
        return;
    }

    const StringView text(message, static_cast<usize>(length));
    if (category == RC_LOG_ERROR) {
        Log::Error(LogNavigationRecast, "{Message}", text);
    } else if (category == RC_LOG_WARNING) {
        Log::Warning(LogNavigationRecast, "{Message}", text);
    }
}

} // namespace rocks::navigation
