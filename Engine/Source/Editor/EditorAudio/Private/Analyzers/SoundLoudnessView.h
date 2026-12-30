#pragma once

#include "SoundAnalyzerView.h"

namespace rocks::editor {

// momentary와 short term의 막대다(Docs/Design/AudioSystem 3.60c.6절 — UE FLoudnessMeterWidgetView의
// 막대). 목표 크기에 가로선을 긋는다.
class SoundLoudnessView final : public SoundAnalyzerView {
    ROCKS_UI_ELEMENT(SoundLoudnessView, SoundAnalyzerView)

public:
    SoundLoudnessView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                      const SharedPtr<const SoundAnalyzers>& analyzers) noexcept;

    // 오류: 글자와 할당의 오류.
    Result<void> Initialize() noexcept;
    // 목표 크기다(LUFS).
    void SetTarget(float target) noexcept;

private:
    Result<void> PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                           int32 layer) const noexcept override;

    float target_ = 0.0f;
};

} // namespace rocks::editor
