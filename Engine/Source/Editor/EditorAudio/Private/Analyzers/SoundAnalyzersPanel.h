#pragma once

#include "SoundAnalyzerKind.h"
#include "SoundLoudnessPanel.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Element;
class Splitter;
class TextLabel;
class TextShaper;
class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

class SoundAnalyzers;
class SoundMeterView;
class SoundOscilloscopeView;
class SoundSpectrogramView;
class SoundSpectrumView;
class SoundVectorscopeView;
struct SoundGraphEditorUserSettings;

// SoundGraph 창의 Analyzers 탭과 Audio Inspector의 Output 탭
// 내용이다(Docs/Design/AudioSystem 3.60c.6, 3.61.5절). 고른 분석기를 세로로 쌓고 사이를 끌어 크기를
// 나눈다. UI 스레드 전용이다.
//
// 사용 예:
//   SoundAnalyzersPanel panel(allocator);
//   (void)panel.Initialize(shaper, analyzers);
//   panel.Update(preferences.Values());      // 프레임마다
class SoundAnalyzersPanel final {
public:
    explicit SoundAnalyzersPanel(Allocator& allocator) noexcept;
    ~SoundAnalyzersPanel() noexcept;

    SoundAnalyzersPanel(const SoundAnalyzersPanel&) = delete;
    SoundAnalyzersPanel& operator=(const SoundAnalyzersPanel&) = delete;

    // renderer는 Spectrogram의 텍스처를 만든다. null이면(시험) 그 그림만 빈다. Release까지 산다.
    // 오류: 다른 재료가 없음 InvalidArgument, 두 번 AlreadyExists, 요소 만들기의 오류.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper,
                            const SharedPtr<SoundAnalyzers>& analyzers,
                            ui::UiRenderer* renderer) noexcept;
    // 렌더러의 텍스처를 놓는다. 그 뒤의 Update는 할 일이 없다.
    void Release() noexcept;

    // 설정에 맞춰 분석기를 보이거나 숨기고, 바뀐 값을 다시 그리게 한다.
    void Update(const SoundGraphEditorUserSettings& settings) noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<ui::Element>& Root() const noexcept {
        return root_;
    }

    // 이 분석기의 칸이 보이는지다.
    bool IsShown(SoundAnalyzerKind kind) const noexcept;

    const SharedPtr<SoundMeterView>& Meter() const noexcept {
        return meter_;
    }

    const SoundLoudnessPanel& Loudness() const noexcept {
        return loudness_;
    }

    const SharedPtr<SoundOscilloscopeView>& Oscilloscope() const noexcept {
        return oscilloscope_;
    }

    const SharedPtr<SoundVectorscopeView>& Vectorscope() const noexcept {
        return vectorscope_;
    }

    const SharedPtr<SoundSpectrumView>& Spectrum() const noexcept {
        return spectrum_;
    }

    const SharedPtr<SoundSpectrogramView>& Spectrogram() const noexcept {
        return spectrogram_;
    }

private:
    // 이름과 그림을 묶어 칸 하나로 더한다.
    Result<void> AddSection(SoundAnalyzerKind kind, TextLiteral name, float share,
                            const SharedPtr<ui::Element>& view) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<SoundAnalyzers> analyzers_;
    SharedPtr<ui::Element> root_;
    SharedPtr<ui::Splitter> splitter_;
    SharedPtr<ui::TextLabel> none_;
    SharedPtr<SoundMeterView> meter_;
    SoundLoudnessPanel loudness_;
    SharedPtr<SoundOscilloscopeView> oscilloscope_;
    SharedPtr<SoundVectorscopeView> vectorscope_;
    SharedPtr<SoundSpectrumView> spectrum_;
    SharedPtr<SoundSpectrogramView> spectrogram_;
    // SoundAnalyzerKind 순서의 칸이다.
    SharedPtr<ui::Element> sections_[SoundAnalyzerKindCount];
};

} // namespace rocks::editor
