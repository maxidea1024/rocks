#include <Renderer/PathTracingHistory.h>

#include "OwnedBuffer.h"
#include "ViewHistory.h"

namespace rocks::render {

namespace {

constexpr usize PathTracingHistoryResources = 5;
constexpr char PathTracingHistoryLabel[] = "Path tracing history";

void HandBackPathTracingHistory(PathTracingHistory& history,
                                Array<RenderHandle>& retired) noexcept {
    HandBackResource(history.color, retired, PathTracingHistoryLabel);
    HandBackResource(history.background, retired, PathTracingHistoryLabel);
    HandBackResource(history.stats, retired, PathTracingHistoryLabel);
    HandBackResource(history.medium, retired, PathTracingHistoryLabel);
    HandBackResource(history.skyTable, retired, PathTracingHistoryLabel);
}

bool IsReadyPathTracingHistory(const RenderHandleTable& handles,
                               const PathTracingHistory& history) noexcept {
    return IsReadyResource(handles, history.color) &&
           IsReadyResource(handles, history.background) &&
           (history.stats.IsNull() || IsReadyResource(handles, history.stats)) &&
           (history.medium.IsNull() || IsReadyResource(handles, history.medium)) &&
           (history.skyTable.IsNull() || IsReadyResource(handles, history.skyTable));
}

} // namespace

Result<void> PathTracingHistoryList::BeginFrame(const RenderHandleTable& handles,
                                                Span<const RenderViewResult> views,
                                                Array<RenderHandle>& retired) noexcept {
    // 자리를 먼저 확보한다. 넘기다 실패하면 이미 놓은 handle을 다시 놓게 된다.
    if (auto reserved =
            retired.TryReserve(retired.Size() + entries_.Size() * PathTracingHistoryResources);
        !reserved) {
        return reserved;
    }

    for (usize index = entries_.Size(); index > 0; --index) {
        PathTracingHistory& history = entries_[index - 1];
        if (!ContinuesView(views, history.view) || !IsReadyPathTracingHistory(handles, history)) {
            HandBackPathTracingHistory(history, retired);
            (void)entries_.TryRemoveAt(index - 1);
        }
    }

    return Result<void>::Success();
}

PathTracingHistory* PathTracingHistoryList::Find(ViewId view) noexcept {
    for (PathTracingHistory& history : entries_) {
        if (history.view == view) {
            return &history;
        }
    }

    return nullptr;
}

Result<void> PathTracingHistoryList::Record(const PathTracingHistory& history,
                                            Array<RenderHandle>& retired) noexcept {
    PathTracingHistory* const previous = Find(history.view);
    if (previous == nullptr) {
        return entries_.TryPushBack(history);
    }

    if (auto reserved = retired.TryReserve(retired.Size() + PathTracingHistoryResources);
        !reserved) {
        return reserved;
    }

    if (previous->medium == history.medium) {
        previous->medium = RenderHandle{};
    }

    if (previous->skyTable == history.skyTable) {
        previous->skyTable = RenderHandle{};
    }

    HandBackPathTracingHistory(*previous, retired);
    *previous = history;
    return Result<void>::Success();
}

void PathTracingHistoryList::Release(Array<RenderHandle>& retired) noexcept {
    for (PathTracingHistory& history : entries_) {
        HandBackPathTracingHistory(history, retired);
    }

    entries_.Clear();
}

} // namespace rocks::render
