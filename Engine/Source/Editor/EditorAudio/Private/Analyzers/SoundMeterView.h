#pragma once

#include "SoundAnalyzerView.h"

#include <Audio/AudioFormat.h>

namespace rocks::editor {

struct SoundMeterLevel;

// 채널마다의 세로 막대다(Docs/Design/AudioSystem 3.60c.6절 — UE SAudioMeter). 채운 막대가 RMS, 그
// 위 옅은 막대가 최대, 가로줄이 머무는 최대다. 0 dB에 닿은 줄은 오류 색이다.
//
// 사용 예:
//   auto meter = SharedPtr<SoundMeterView>::TryMake(allocator, allocator, shaper, analyzers);
//   (void)meter.Value()->Initialize();
//   meter.Value()->Refresh();      // 프레임마다
class SoundMeterView final : public SoundAnalyzerView {
    ROCKS_UI_ELEMENT(SoundMeterView, SoundAnalyzerView)

public:
    SoundMeterView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                   const SharedPtr<const SoundAnalyzers>& analyzers) noexcept;

    // 눈금을 둔다. 한 번 부른다.
    Result<void> Initialize() noexcept;

    // 마지막에 그린 채널마다의 크기다(Docs/Design/AudioSystem 3.65.5절). 화면 판독기가 "L -12 dB,
    // R Silent"처럼 읽는다. 정수 dB라 들리지 않는 흔들림은 바뀐 값이 아니다. 그린 것이 없으면
    // 값이 없다.
    Result<void> GetAccessibleValue(ui::AccessibleValue& value) const noexcept override;

private:
    // 화면에 그린 채널 하나의 값이다.
    struct Shown {
        int32 decibels = 0;
        bool silent = true;
        // 0 dB를 넘었다는 줄이 보인다.
        bool clipped = false;
    };

    Result<void> PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                           int32 layer) const noexcept override;
    void Remember(Span<const SoundMeterLevel> levels) const noexcept;

    // 그리기가 적는다. 화면과 판독기가 같은 값을 말한다.
    mutable Shown shown_[audio::MaxOutputChannels]{};
    mutable uint32 shownCount_ = 0;
};

} // namespace rocks::editor
