#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundAnalyzerReader.h"

#include "SoundAnalyzers.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

constexpr uint32 ChunkFrames = 1024;

} // namespace

Result<void> SoundAnalyzerReader::Start(SignalBusListener&& listener,
                                        SoundAnalyzers& analyzers) noexcept {
    Stop();
    if (listener.Channels() > MaxChannels) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto ready = samples_.TryResize(static_cast<usize>(MaxChannels) * ChunkFrames);
    if (ready) {
        ready = analyzers.Reset(listener.Channels(), listener.SampleRate());
    }

    if (ready) {
        listener_ = Move(listener);
        dropped_ = 0;
    }

    return ready;
}

void SoundAnalyzerReader::Stop() noexcept {
    listener_ = SignalBusListener{};
}

bool SoundAnalyzerReader::Drain(SoundAnalyzers& analyzers) noexcept {
    const uint32 channels = listener_.Channels();
    float* targets[MaxChannels] = {};
    for (uint32 channel = 0; channel < channels; ++channel) {
        targets[channel] = samples_.Data() + static_cast<usize>(channel) * ChunkFrames;
    }

    // 조용해서 화면을 그리지 않는 동안에는 읽지 않으므로 무음 블록을 버린다.
    const bool wasSilent = analyzers.IsSilent();
    // 링에 남은 소리는 버린 블록보다 앞의 것이다.
    const uint64 dropped = listener_.DroppedBlocks();
    // 읽는 동안에도 소리가 온다. 시작할 때 있던 만큼만 읽는다.
    uint32 left = listener_.AvailableFrames();
    const bool heard = left != 0;
    while (left != 0) {
        const uint32 read =
            listener_.Read(targets, channels, left < ChunkFrames ? left : ChunkFrames);
        if (read == 0) {
            break;
        }

        analyzers.Process(targets, read);
        left -= read;
    }

    if (dropped != dropped_) {
        // 끊긴 소리로 잰 Loudness는 틀리다. 다 재고 남긴 값은 건드리지 않는다. 무음은 Loudness에
        // 들어가지 않으므로 버려도 맞다.
        dropped_ = dropped;
        if (!wasSilent && analyzers.Loudness().IsMeasuring()) {
            analyzers.RestartLoudness();
        }
    }

    return heard;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
