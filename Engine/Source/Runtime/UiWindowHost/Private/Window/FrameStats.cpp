#include <UiWindowHost/Window/FrameStats.h>
#include <UiWindowHost/WindowHostLog.h>

#include <Core/Diagnostics/Log.h>
#include <Platform/Clock.h>

namespace rocks::ui {

namespace {

constexpr double MillisecondsPerNanosecond = 1.0e-6;

double NowMilliseconds() noexcept {
    return static_cast<double>(platform::MonotonicNanoseconds()) * MillisecondsPerNanosecond;
}

constexpr uint32 StageBit(FrameStage stage) noexcept {
    return 1u << static_cast<uint32>(stage);
}

} // namespace

void FrameStats::SetEnabled(bool enabled) noexcept {
    enabled_ = enabled;
    running_ = false;
}

bool FrameStats::IsEnabled() const noexcept {
    return enabled_;
}

void FrameStats::SetLogging(bool logging) noexcept {
    logging_ = logging;
}

void FrameStats::Begin() noexcept {
    if (!enabled_) {
        return;
    }

    for (double& stage : current_) {
        stage = 0;
    }

    last_ = NowMilliseconds();
    running_ = true;
}

void FrameStats::Mark(FrameStage stage) noexcept {
    if (!running_ || stage >= FrameStage::Count) {
        return;
    }

    const double now = NowMilliseconds();
    current_[static_cast<usize>(stage)] += now - last_;
    marked_ |= StageBit(stage);
    last_ = now;
}

void FrameStats::Reassign(FrameStage from, FrameStage to, double milliseconds) noexcept {
    if (!running_ || from >= FrameStage::Count || to >= FrameStage::Count || milliseconds <= 0) {
        return;
    }

    double& source = current_[static_cast<usize>(from)];
    const double moved = milliseconds < source ? milliseconds : source;
    source -= moved;
    current_[static_cast<usize>(to)] += moved;
    marked_ |= StageBit(to);
}

void FrameStats::NoteCandidates(usize count) noexcept {
    candidates_ = count > candidates_ ? count : candidates_;
}

void FrameStats::EndFrame(uint32 index) noexcept {
    if (!running_) {
        return;
    }

    running_ = false;
    for (usize stage = 0; stage < FrameStageCount; ++stage) {
        lastFrame_[stage] = current_[stage];
        stages_[stage] += current_[stage];
    }

    ++completed_;
    if (++frames_ < ReportInterval) {
        return;
    }

    const double frames = static_cast<double>(frames_);
    const auto average = [&](FrameStage stage) noexcept {
        return stages_[static_cast<usize>(stage)] / frames;
    };
    const uint32 submitOnly = StageBit(FrameStage::Submit) | StageBit(FrameStage::SlotWait);
    if (!logging_) {
        // 값만 모은다(아래에서 구간을 비운다).
    } else if ((marked_ & ~submitOnly) == 0) {
        Log::Info(LogUiWindowHost,
                  "Frame stats Submit ({Frames} frames, ms/frame): submit {Submit}, slot wait "
                  "{SlotWait}",
                  frames_, average(FrameStage::Submit), average(FrameStage::SlotWait));
    } else {
        Log::Info(LogUiWindowHost,
                  "Frame stats Window {Index} ({Frames} frames, ms/frame): input {Input}, layout "
                  "{Layout}, record {Record}, paint cache {PaintCache}, regions {Regions}, batch "
                  "{Batch}; hit candidates {Candidates}",
                  index, frames_, average(FrameStage::Input), average(FrameStage::Layout),
                  average(FrameStage::Record), average(FrameStage::PaintCache),
                  average(FrameStage::Regions), average(FrameStage::Batch), candidates_);
    }

    for (double& stage : stages_) {
        stage = 0;
    }

    frames_ = 0;
    candidates_ = 0;
    marked_ = 0;
}

double FrameStats::LastFrame(FrameStage stage) const noexcept {
    return stage < FrameStage::Count ? lastFrame_[static_cast<usize>(stage)] : 0.0;
}

uint64 FrameStats::CompletedFrames() const noexcept {
    return completed_;
}

} // namespace rocks::ui
