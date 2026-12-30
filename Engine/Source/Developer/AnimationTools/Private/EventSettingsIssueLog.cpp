#include "EventSettingsIssueLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::animation_tools_detail {

inline constexpr LogCategory LogEventSettings{"AnimationEventSettings"};

void LogEventSettingsIssue(AssetId asset, uint32 event, const char* rule) noexcept {
    if (rule == nullptr) {
        return;
    }

    Log::Error(LogEventSettings, "Animation asset {Asset} can't be cooked: event {Event}: {Rule}",
               asset, event, rule);
}

} // namespace rocks::animation_tools_detail
