#pragma once

#include "SoundSpectrum.h"

namespace rocks::editor {

inline constexpr uint32 SpectrogramColumnCount = 512;
// 가장 어두운 값과 가장 밝은 값이다(UE SAudioSpectrogram 기본값).
inline constexpr float SpectrogramMinDb = -84.0f;
inline constexpr float SpectrogramMaxDb = 12.0f;

// 시간에 따른 주파수별 크기를 간직한다(Docs/Design/AudioSystem 3.60c.6절 — UE SAudioSpectrogram의
// 이력). 세로줄 하나가 SoundSpectrum의 분석 하나(512 frame)다. 한 스레드에서만 쓴다.
//
// 사용 예:
//   (void)spectrogram.Reset(48000);
//   spectrogram.Add(spectrum.LatestBands());
//   const uint8 newest = spectrogram.Level(SpectrogramColumnCount - 1, 0);
class SoundSpectrogram final {
public:
    explicit SoundSpectrogram(Allocator& allocator) noexcept;

    // 빈 이력에서 다시 시작한다. 오류: 할당 실패(이때 이력이 없다).
    Result<void> Reset(uint32 sampleRate) noexcept;
    // 이력이 없는 상태로 돌아간다.
    void Clear() noexcept;
    // 가장 오래된 줄을 버리고 새 줄을 더한다. bands는 SpectrumBandCount개다.
    void Add(Span<const float> bands) noexcept;

    bool IsEmpty() const noexcept {
        return levels_.IsEmpty();
    }

    // column번째 줄(0이 가장 오래된 줄)의 band번째 띠의 밝기다. IsEmpty면 부르지 않는다.
    uint8 Level(uint32 column, uint32 band) const noexcept;

    // 이력 전체의 시간이다(초).
    float Seconds() const noexcept {
        return seconds_;
    }

    // 이력이 바뀔 때마다 오른다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    // 줄마다 띠 값이 이어진 링이다.
    Array<uint8> levels_;
    uint32 oldest_ = 0;
    float seconds_ = 0.0f;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
