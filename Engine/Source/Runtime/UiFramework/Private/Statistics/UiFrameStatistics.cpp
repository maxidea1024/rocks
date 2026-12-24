#include <UiFramework/Statistics/UiFrameStatistics.h>

namespace rocks::ui {

bool IsPerFrame(UiStatistic statistic) noexcept {
    switch (statistic) {
    case UiStatistic::RetainedTargets:
    case UiStatistic::ListRows:
    case UiStatistic::BatchCommands:
    case UiStatistic::BatchVertices:
    case UiStatistic::ClipCommands:
    case UiStatistic::ClipZones:
        return false;
    default:
        return true;
    }
}

} // namespace rocks::ui
