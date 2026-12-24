#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundSpectrogram.h"

#include "SoundLevelScale.h"

#include <Core/Assert.h>

namespace rocks::editor {

namespace {

constexpr SoundLevelScale LevelScale{.bottomDb = SpectrogramMinDb, .topDb = SpectrogramMaxDb};
constexpr float BrightestLevel = 255.0f;

} // namespace

SoundSpectrogram::SoundSpectrogram(Allocator& allocator) noexcept : levels_(allocator) {
}

Result<void> SoundSpectrogram::Reset(uint32 sampleRate) noexcept {
    Clear();
    if (sampleRate == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized =
            levels_.TryResize(static_cast<usize>(SpectrogramColumnCount) * SpectrumBandCount);
        !sized) {
        return sized;
    }

    seconds_ = static_cast<float>(SpectrogramColumnCount * SpectrumHopFrames) /
               static_cast<float>(sampleRate);
    return Result<void>::Success();
}

void SoundSpectrogram::Clear() noexcept {
    ++revision_;
    levels_.Clear();
    oldest_ = 0;
    seconds_ = 0.0f;
}

void SoundSpectrogram::Add(Span<const float> bands) noexcept {
    if (levels_.IsEmpty()) {
        return;
    }

    ROCKS_ASSERT(bands.Size() == SpectrumBandCount);
    uint8* column = levels_.Data() + static_cast<usize>(oldest_) * SpectrumBandCount;
    for (uint32 band = 0; band < SpectrumBandCount; ++band) {
        column[band] =
            static_cast<uint8>(LevelScale.FromLinear(bands[band]) * BrightestLevel + 0.5f);
    }

    oldest_ = (oldest_ + 1) % SpectrogramColumnCount;
    ++revision_;
}

uint8 SoundSpectrogram::Level(uint32 column, uint32 band) const noexcept {
    return levels_[static_cast<usize>((oldest_ + column) % SpectrogramColumnCount) *
                       SpectrumBandCount +
                   band];
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
