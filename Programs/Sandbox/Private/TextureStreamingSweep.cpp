#include "TextureStreamingSweep.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <WorldIntegration/Textures/TextureStreamer.h>

namespace sandbox {

using namespace rocks;

bool TextureStreamingSweep::Measure(TextureRenderCache& textures, const graphics::Device& device,
                                    uint64 updateNanoseconds) noexcept {
    if (frames_ == FrameCount) {
        return true;
    }

    const TextureStreamer& streamer = textures.Streamer();
    const TextureStreamerStats stats = streamer.Stats();
    if (frames_ == 0) {
        first_ = stats.transfers;
        last_ = stats.transfers;
    }

    // 곧 만들 텍스처(promisedBytes)는 더하지 않는다. 렌더 lane이 막 만든 것을 두 번 셀 수 있다.
    const uint64 live = device.QueryMemoryUsage().streamedTextureBytes;
    ceilingBytes_ = stats.memoryCeiling;
    peakBytes_ = math::Max(peakBytes_, live);
    framesOverCeiling_ += live > ceilingBytes_ ? 1u : 0u;
    // 내림은 상한과 상관없이 나가고, 함께 나가는 양은 임시 상한으로 묶인다(5.10.3절).
    const uint64 over = live > ceilingBytes_ ? live - ceilingBytes_ : 0;
    framesOverLimit_ += over > streamer.Settings().temporaryBytes ? 1u : 0u;

    uploads_[frames_] = stats.transfers.uploadedBytes - last_.uploadedBytes;
    last_ = stats.transfers;
    updateNanoseconds_ += updateNanoseconds;
    peakUpdateNanoseconds_ = math::Max(peakUpdateNanoseconds_, updateNanoseconds);
    ++frames_;
    return frames_ == FrameCount;
}

void TextureStreamingSweep::CopyTotals(Span<uint64> totals) const noexcept {
    if (frames_ == 0) {
        return;
    }

    uint64 sorted[FrameCount] = {};
    for (usize index = 0; index < frames_; ++index) {
        sorted[index] = uploads_[index];
    }

    algo::Sort(Span<uint64>(sorted, frames_));
    const auto set = [&totals](TextureStreamingTotal total, uint64 value) noexcept {
        totals[static_cast<usize>(total)] = value;
    };
    const uint64 grown = last_.grown - first_.grown;
    const uint64 uploaded = last_.uploadedBytes - first_.uploadedBytes;
    set(TextureStreamingTotal::SweepFrames, frames_);
    set(TextureStreamingTotal::SweepFramesOverCeiling, framesOverCeiling_);
    set(TextureStreamingTotal::SweepFramesOverLimit, framesOverLimit_);
    set(TextureStreamingTotal::SweepCeilingBytes, ceilingBytes_);
    set(TextureStreamingTotal::SweepPeakBytes, peakBytes_);
    set(TextureStreamingTotal::SweepGrown, grown);
    set(TextureStreamingTotal::SweepShrunk, last_.completed - first_.completed - grown);
    set(TextureStreamingTotal::SweepUploadedBytes, uploaded);
    set(TextureStreamingTotal::SweepAverageUploadBytes, uploaded / frames_);
    // 이보다 많이 올린 프레임이 100에 하나를 넘지 않는다.
    set(TextureStreamingTotal::SweepHighUploadBytes, sorted[frames_ - 1 - frames_ / 100]);
    set(TextureStreamingTotal::SweepPeakUploadBytes, sorted[frames_ - 1]);
    set(TextureStreamingTotal::SweepAverageUpdateNanoseconds, updateNanoseconds_ / frames_);
    set(TextureStreamingTotal::SweepPeakUpdateNanoseconds, peakUpdateNanoseconds_);
}

} // namespace sandbox
