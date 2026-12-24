#pragma once

#include "SoundAnalyzerView.h"

namespace rocks::editor {

// 채널마다 다른 색으로 겹쳐 그린 파형이다(Docs/Design/AudioSystem 3.60c.6절 — UE
// SAudioOscilloscopePanelWidget). 세로는 -1에서 1이고 오른쪽 아래에 보이는 시간을 적는다.
//
// 사용 예:
//   auto scope = SharedPtr<SoundOscilloscopeView>::TryMake(allocator, allocator, shaper,
//   analyzers); (void)scope.Value()->Initialize(); (void)scope.Value()->ShowWindowLength();    //
//   설정을 바꾼 뒤
class SoundOscilloscopeView final : public SoundAnalyzerView {
    ROCKS_UI_ELEMENT(SoundOscilloscopeView, SoundAnalyzerView)

public:
    SoundOscilloscopeView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                          const SharedPtr<const SoundAnalyzers>& analyzers) noexcept;

    // 눈금을 둔다. 한 번 부른다.
    Result<void> Initialize() noexcept;
    // 보이는 시간의 글자를 지금 설정에 맞춘다.
    Result<void> ShowWindowLength() noexcept;

private:
    Result<void> PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                           int32 layer) const noexcept override;
};

} // namespace rocks::editor
