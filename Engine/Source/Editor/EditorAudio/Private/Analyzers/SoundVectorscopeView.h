#pragma once

#include "SoundAnalyzerView.h"

namespace rocks::editor {

// 왼쪽과 오른쪽 채널의 표본을 가로와 세로로 잇는 그림이다(Docs/Design/AudioSystem 3.60c.6절 — UE
// SFixedSampledSequenceVectorViewer). 두 채널이 같으면 오른쪽 위로 기운 선이고, 위상이 반대면 왼쪽
// 위로 기운 선이다. 채널이 하나면 두 스피커에서 같게 들리므로 같은 채널로 그린다. 셋째 채널부터는
// 쓰지 않는다.
class SoundVectorscopeView final : public SoundAnalyzerView {
    ROCKS_UI_ELEMENT(SoundVectorscopeView, SoundAnalyzerView)

public:
    SoundVectorscopeView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                         const SharedPtr<const SoundAnalyzers>& analyzers) noexcept;

    // 오류: 글자와 할당의 오류.
    Result<void> Initialize() noexcept;

private:
    Result<void> PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                           int32 layer) const noexcept override;
};

} // namespace rocks::editor
