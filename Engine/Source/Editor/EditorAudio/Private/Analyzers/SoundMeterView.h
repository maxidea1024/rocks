#pragma once

#include "SoundAnalyzerView.h"

namespace rocks::editor {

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

private:
    Result<void> PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                           int32 layer) const noexcept override;
};

} // namespace rocks::editor
