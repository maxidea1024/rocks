#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Element;
class Splitter;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class SoundAnalyzers;
class SoundMeterView;
class SoundOscilloscopeView;
class SoundSpectrumView;
struct SoundGraphEditorUserSettings;

// SoundGraph 창 Analyzers 탭의 내용이다(Docs/Design/AudioSystem 3.60c.6절). 고른 분석기를 세로로
// 쌓고 사이를 끌어 크기를 나눈다. UI 스레드 전용이다.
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

    // 오류: 재료가 없음 InvalidArgument, 두 번 AlreadyExists, 요소 만들기의 오류.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper,
                            const SharedPtr<SoundAnalyzers>& analyzers) noexcept;

    // 설정에 맞춰 분석기를 보이거나 숨기고, 바뀐 값을 다시 그리게 한다.
    void Update(const SoundGraphEditorUserSettings& settings) noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<ui::Element>& Root() const noexcept {
        return root_;
    }

    const SharedPtr<SoundMeterView>& Meter() const noexcept {
        return meter_;
    }

    const SharedPtr<SoundOscilloscopeView>& Oscilloscope() const noexcept {
        return oscilloscope_;
    }

    const SharedPtr<SoundSpectrumView>& Spectrum() const noexcept {
        return spectrum_;
    }

private:
    // 이름과 그림을 묶어 칸 하나로 더한다.
    Result<SharedPtr<ui::Element>> AddSection(TextLiteral name, float share,
                                              const SharedPtr<ui::Element>& view) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<SoundAnalyzers> analyzers_;
    SharedPtr<ui::Element> root_;
    SharedPtr<ui::Splitter> sections_;
    SharedPtr<ui::TextLabel> none_;
    SharedPtr<SoundMeterView> meter_;
    SharedPtr<SoundOscilloscopeView> oscilloscope_;
    SharedPtr<SoundSpectrumView> spectrum_;
    SharedPtr<ui::Element> meterSection_;
    SharedPtr<ui::Element> oscilloscopeSection_;
    SharedPtr<ui::Element> spectrumSection_;
};

} // namespace rocks::editor
