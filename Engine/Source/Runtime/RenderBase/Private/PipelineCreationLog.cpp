#include <RenderBase/PipelineCreationLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>

namespace rocks::render {

namespace pipeline_creation_log_detail {

constexpr LogCategory LogPipelineCreation{"Pipeline"};
constexpr uint64 NanosecondsPerMs = 1'000'000;
constexpr uint64 NanosecondsPerUs = 1'000;
// 느린 프레임 진단과 같은 규칙이다(RenderBase 5.7절).
constexpr uint64 HitchReports = 8;
constexpr uint64 HitchEvery = 60;

uint64 Us(uint64 nanoseconds) noexcept {
    return nanoseconds / NanosecondsPerUs;
}

} // namespace pipeline_creation_log_detail

void PipelineCreationLog::ApplySettings(const PipelineCreationSettings& settings) noexcept {
    bool report = false;
    {
        platform::LockGuard lock(gate_);
        report = settings.report && !settings_.report;
        settings_ = settings;
    }

    if (report) {
        Report();
    }
}

void PipelineCreationLog::Add(const PipelineCreationRecord& added) noexcept {
    namespace detail = pipeline_creation_log_detail;
    PipelineCreationRecord record = added;
    uint64 hitch = 0;
    {
        platform::LockGuard lock(gate_);
        const bool inFrame = depth_ != 0 && record.cause != PipelineCreationCause::Prewarm;
        record.frame = inFrame ? frame_ : 0;
        if (record.created) {
            ++stats_.created[static_cast<usize>(record.cause)];
        } else {
            ++stats_.failed;
        }

        stats_.driverNanoseconds += record.driverNanoseconds;
        if (record.driverNanoseconds > stats_.driverNanosecondsMax) {
            stats_.driverNanosecondsMax = record.driverNanoseconds;
        }

        stats_.blockedNanoseconds += record.blockedNanoseconds;
        if (record.blockedNanoseconds > stats_.blockedNanosecondsMax) {
            stats_.blockedNanosecondsMax = record.blockedNanoseconds;
        }

        if (inFrame) {
            ++frameRecords_;
            frameBlocked_ += record.blockedNanoseconds;
        }

        KeepSlowestLocked(record);
        const uint64 threshold = settings_.hitchThresholdMs * detail::NanosecondsPerMs;
        if (threshold != 0 && record.blockedNanoseconds >= threshold) {
            hitch = ++stats_.hitches;
        }
    }

    if (hitch == 0 || (hitch > detail::HitchReports && hitch % detail::HitchEvery != 0)) {
        return;
    }

    Log::Warning(detail::LogPipelineCreation,
                 "Creating a pipeline blocked the render lane for {Blocked} ms in frame {Frame} "
                 "({Count} so far, {Cause}): {First} {Second} (permutations {FirstPermutation} and "
                 "{SecondPermutation}, material bundle {Bundle}, vertex input {VertexInput})",
                 record.blockedNanoseconds / detail::NanosecondsPerMs, record.frame, hitch,
                 PipelineCreationCauseName(record.cause), StringView(record.shaders[0]),
                 StringView(record.shaders[1]), record.permutations[0], record.permutations[1],
                 record.bundleId, record.vertexInputType);
}

void PipelineCreationLog::KeepSlowestLocked(const PipelineCreationRecord& record) noexcept {
    // 같은 시간이면 먼저 온 것이 앞이다.
    usize place = slowestCount_;
    while (place > 0 && slowest_[place - 1].driverNanoseconds < record.driverNanoseconds) {
        --place;
    }

    if (place == SlowestCount) {
        return;
    }

    if (slowestCount_ < SlowestCount) {
        ++slowestCount_;
    }

    for (usize index = slowestCount_ - 1; index > place; --index) {
        slowest_[index] = slowest_[index - 1];
    }

    slowest_[place] = record;
}

void PipelineCreationLog::NoteFirstUse() noexcept {
    platform::LockGuard lock(gate_);
    ++stats_.firstUses;
    frameFirstUses_ += depth_ != 0 ? 1 : 0;
}

void PipelineCreationLog::BeginFrame(uint64 frame) noexcept {
    platform::LockGuard lock(gate_);
    if (depth_++ != 0) {
        return;
    }

    if (hasFrame_ && frame_ != frame) {
        CloseFrameLocked();
    }

    frame_ = frame;
    hasFrame_ = true;
}

void PipelineCreationLog::EndFrame(uint64 laneNanoseconds) noexcept {
    platform::LockGuard lock(gate_);
    if (depth_ == 0 || --depth_ != 0) {
        return;
    }

    frameNanoseconds_ += laneNanoseconds;
}

void PipelineCreationLog::CloseFrameLocked() noexcept {
    if (frameRecords_ != 0) {
        ++stats_.creatingFrames;
        stats_.creatingFrameNanoseconds += frameNanoseconds_;
        stats_.creatingBlockedNanoseconds += frameBlocked_;
    } else if (frameFirstUses_ != 0) {
        ++stats_.firstUseFrames;
        stats_.firstUseFrameNanoseconds += frameNanoseconds_;
    } else {
        ++stats_.quietFrames;
        stats_.quietFrameNanoseconds += frameNanoseconds_;
    }

    frameNanoseconds_ = 0;
    frameBlocked_ = 0;
    frameRecords_ = 0;
    frameFirstUses_ = 0;
    hasFrame_ = false;
}

PipelineCreationStats PipelineCreationLog::Stats() const noexcept {
    platform::LockGuard lock(gate_);
    return stats_;
}

usize PipelineCreationLog::Slowest(Span<PipelineCreationRecord> out) const noexcept {
    platform::LockGuard lock(gate_);
    const usize count = out.Size() < slowestCount_ ? out.Size() : slowestCount_;
    for (usize index = 0; index < count; ++index) {
        out[index] = slowest_[index];
    }

    return count;
}

void PipelineCreationLog::ReportTotals() const noexcept {
    namespace detail = pipeline_creation_log_detail;
    const PipelineCreationStats stats = Stats();
    if (stats.Created() == 0 && stats.failed == 0) {
        return;
    }

    Log::Info(detail::LogPipelineCreation,
              "Created {Count} pipelines (missed {Missed}, late {Late}, prewarmed {Prewarmed}, "
              "failed {Failed}): driver {Driver} us (longest {DriverMax} us), render lane blocked "
              "{Blocked} us (longest {BlockedMax} us, {Hitches} over the limit)",
              stats.Created(), stats.created[static_cast<usize>(PipelineCreationCause::Missed)],
              stats.created[static_cast<usize>(PipelineCreationCause::Late)],
              stats.created[static_cast<usize>(PipelineCreationCause::Prewarm)], stats.failed,
              detail::Us(stats.driverNanoseconds), detail::Us(stats.driverNanosecondsMax),
              detail::Us(stats.blockedNanoseconds), detail::Us(stats.blockedNanosecondsMax),
              stats.hitches);
}

void PipelineCreationLog::Report() const noexcept {
    namespace detail = pipeline_creation_log_detail;
    const PipelineCreationStats stats = Stats();
    ReportTotals();
    Log::Info(detail::LogPipelineCreation,
              "Frames that created pipelines: {Creating}, {Rest} us each without the blocked time; "
              "frames that first used prewarmed ones: {FirstUse}, {FirstUseAverage} us each "
              "({FirstUses} pipelines); other frames: {Quiet}, {QuietAverage} us each",
              stats.creatingFrames, detail::Us(stats.CreatingFrameRest()), stats.firstUseFrames,
              detail::Us(stats.FirstUseFrameAverage()), stats.firstUses, stats.quietFrames,
              detail::Us(stats.QuietFrameAverage()));
    for (usize index = 0; index < SlowestCount; ++index) {
        // 한 줄씩 베껴 로그를 쓰는 동안 잠금을 쥐지 않는다.
        PipelineCreationRecord record;
        {
            platform::LockGuard lock(gate_);
            if (index >= slowestCount_) {
                return;
            }

            record = slowest_[index];
        }

        Log::Info(detail::LogPipelineCreation,
                  "Slowest pipeline {Index}: driver {Driver} us, blocked {Blocked} us, frame "
                  "{Frame}, {Cause}{Failed}: {First} {Second} (permutations {FirstPermutation} and "
                  "{SecondPermutation}, material bundle {Bundle}, vertex input {VertexInput})",
                  static_cast<uint64>(index + 1), detail::Us(record.driverNanoseconds),
                  detail::Us(record.blockedNanoseconds), record.frame,
                  PipelineCreationCauseName(record.cause), record.created ? "" : ", failed",
                  StringView(record.shaders[0]), StringView(record.shaders[1]),
                  record.permutations[0], record.permutations[1], record.bundleId,
                  record.vertexInputType);
    }
}

void PipelineCreationLog::Clear() noexcept {
    platform::LockGuard lock(gate_);
    stats_ = {};
    slowestCount_ = 0;
    frameNanoseconds_ = 0;
    frameBlocked_ = 0;
    frameRecords_ = 0;
    frameFirstUses_ = 0;
    // 열려 있는 프레임은 지금부터 잰 것만 남는다.
    hasFrame_ = depth_ != 0;
}

} // namespace rocks::render
