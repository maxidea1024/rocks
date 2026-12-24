#pragma once

#include "SoundAnalyzerView.h"

#include <UiCore/Rendering/UiTexture.h>

namespace rocks::ui {

class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

// 시간에 따른 주파수별 크기의 그림이다(Docs/Design/AudioSystem 3.60c.6절 — UE SAudioSpectrogram).
// 가로가 시간(오른쪽이 지금), 세로가 주파수, 밝기가 크기다. 화소를 텍스처 하나에 써서 그린다.
//
// 사용 예:
//   (void)view->Initialize(renderer);
//   view->Upload();      // 프레임마다
//   view->Release();     // 렌더러가 사라지기 전에
class SoundSpectrogramView final : public SoundAnalyzerView {
    ROCKS_UI_ELEMENT(SoundSpectrogramView, SoundAnalyzerView)

public:
    SoundSpectrogramView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                         const SharedPtr<const SoundAnalyzers>& analyzers) noexcept;
    ~SoundSpectrogramView() noexcept override;

    // renderer가 null이면(시험) 눈금만 그린다. Release까지 산다. 오류: 글자와 할당의 오류.
    Result<void> Initialize(ui::UiRenderer* renderer) noexcept;
    // 이력이 바뀌었으면 텍스처에 옮긴다. 실패는 로그에 한 번 남기고 앞 그림을 둔다.
    void Upload() noexcept;
    // 텍스처를 놓는다. 그 뒤에는 눈금만 그린다.
    void Release() noexcept;

    // 지금 그리는 텍스처다(없으면 NoUiTexture).
    ui::UiTextureId Texture() const noexcept {
        return texture_;
    }

private:
    Result<void> PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                           int32 layer) const noexcept override;
    Result<void> WritePixels() noexcept;

    ui::UiRenderer* renderer_ = nullptr;
    ui::UiTextureId texture_ = ui::NoUiTexture;
    Array<uint8> pixels_;
    uint64 uploaded_ = 0;
    float shownSeconds_ = 0.0f;
    bool failureNoted_ = false;
};

} // namespace rocks::editor
