#include "MotionWarpNoticeRecorder.h"
#include "MotionWarpingLog.h"

namespace rocks::detail {

void MotionWarpNoticeRecorder::OnWindowBegan(uint32 step) noexcept {
    playback_.records[step].isReached = false;
    MotionWarpNotice notice;
    notice.isBegin = true;
    Add(step, notice);
}

void MotionWarpNoticeRecorder::OnWindowEnded(uint32 step, MotionWarpWindowEnd reason) noexcept {
    playback_.records[step].isReached = reason == MotionWarpWindowEnd::Reached;
    MotionWarpNotice notice;
    notice.reason = reason;
    Add(step, notice);
}

void MotionWarpNoticeRecorder::OnPointBoneMissing(uint32 step) noexcept {
    MotionWarpWindowRecord& record = playback_.records[step];
    if (record.warnedMissingBone) {
        return;
    }

    record.warnedMissingBone = true;
    const MotionWarpWindow& window = playback_.steps[step].window;
    Log::Warning(LogMotionWarping,
                 "The warp window {Start}s-{End}s on skeletal mesh component #{Mesh} places the "
                 "root on its target because the mesh does not have the warp point bone",
                 window.start, window.end, playback_.mesh.slot);
}

void MotionWarpNoticeRecorder::Add(uint32 step, const MotionWarpNotice& notice) noexcept {
    MotionWarpNotice added = notice;
    added.window = DescribeMotionWarpWindow(playback_, step);
    if (auto pushed = notices_.TryPushBack(added); !pushed) {
        Log::Warning(LogMotionWarping,
                     "A warp window event on skeletal mesh component #{Mesh} was lost: {Error}",
                     playback_.mesh.slot, ErrorCodeName(pushed.Error()));
    }
}

MotionWarpWindowInfo DescribeMotionWarpWindow(const MotionWarpPlayback& playback,
                                              usize step) noexcept {
    const MotionWarpStep& source = playback.steps[step];
    MotionWarpWindowInfo info;
    info.handle = playback.handle;
    info.target = source.window.warp != nullptr ? source.window.warp->target : Name{};
    info.start = source.window.start;
    info.end = source.window.end;
    info.phase = source.state.phase;
    info.isStarting = playback.records[step].isStarting;
    return info;
}

} // namespace rocks::detail
