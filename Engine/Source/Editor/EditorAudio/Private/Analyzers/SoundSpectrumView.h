#pragma once

#include "SoundAnalyzerView.h"

namespace rocks::editor {

// 주파수별 크기의 곡선이다(Docs/Design/AudioSystem 3.60c.6절 — UE SAudioSpectrumPlot). 가로는
// 로그 간격의 20 Hz에서 20 kHz, 세로는 dB다.
//
// 사용 예:
//   auto plot = SharedPtr<SoundSpectrumView>::TryMake(allocator, allocator, shaper, analyzers);
//   (void)plot.Value()->Initialize();
class SoundSpectrumView final : public SoundAnalyzerView {
    ROCKS_UI_ELEMENT(SoundSpectrumView, SoundAnalyzerView)

public:
    SoundSpectrumView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                      const SharedPtr<const SoundAnalyzers>& analyzers) noexcept;

    // 눈금을 둔다. 한 번 부른다.
    Result<void> Initialize() noexcept;

private:
    Result<void> PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                           int32 layer) const noexcept override;
};

} // namespace rocks::editor
