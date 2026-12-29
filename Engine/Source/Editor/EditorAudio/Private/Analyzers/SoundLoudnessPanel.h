#pragma once

#include "SoundLoudness.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Button;
class Element;
class ScrollView;
class TextLabel;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class SoundAnalyzers;
class SoundLoudnessView;

// Loudness 칸의 내용이다(Docs/Design/AudioSystem 3.60c.6절 — UE FLoudnessMeterWidgetView): 왼쪽에
// 막대, 오른쪽에 값과 잰 시간, 처음부터 다시 재는 단추다. UI 스레드 전용이다.
//
// 사용 예:
//   SoundLoudnessPanel loudness(allocator);
//   (void)loudness.Initialize(shaper, analyzers);
//   loudness.Update(target, truePeakLimit);      // 프레임마다
class SoundLoudnessPanel final {
public:
    explicit SoundLoudnessPanel(Allocator& allocator) noexcept;
    ~SoundLoudnessPanel() noexcept;

    SoundLoudnessPanel(const SoundLoudnessPanel&) = delete;
    SoundLoudnessPanel& operator=(const SoundLoudnessPanel&) = delete;

    // 오류: 재료가 없음 InvalidArgument, 두 번 AlreadyExists, 요소 만들기의 오류.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper,
                            const SharedPtr<SoundAnalyzers>& analyzers) noexcept;
    // 바뀐 값을 적는다. target(LUFS)에 선을 긋고, 표본 사이 최대가 truePeakLimit(dBTP)를 넘으면
    // 오류 색으로 적는다.
    void Update(float target, float truePeakLimit) noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<ui::Element>& Root() const noexcept {
        return root_;
    }

    const SharedPtr<SoundLoudnessView>& Bars() const noexcept {
        return bars_;
    }

    // 값과 단추의 스크롤 영역이다. 칸이 낮을 때만 막대가 보인다.
    const SharedPtr<ui::ScrollView>& ValuesScroll() const noexcept {
        return valuesScroll_;
    }

    const SharedPtr<ui::Button>& ResetButton() const noexcept {
        return reset_;
    }

    const ui::TextLabel* IntegratedLabel() const noexcept {
        return integrated_.label.Get();
    }

private:
    // 값 한 줄이다. shown은 적은 값의 10배다(없으면 비었다).
    struct Row {
        SharedPtr<ui::TextLabel> label;
        Optional<int32> shown;
    };

    // 이름과 값을 한 줄로 더한다.
    Result<void> AddRow(ui::VerticalStack& values, TextLiteral name, Row& row) noexcept;
    Result<void> AddResetButton(ui::VerticalStack& values) noexcept;
    // 소수 한 자리로 적는다. 값이 없으면 "-"다.
    Result<void> Show(Row& row, TextLiteral pattern, const Optional<float>& value) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<SoundAnalyzers> analyzers_;
    SharedPtr<ui::Element> root_;
    SharedPtr<SoundLoudnessView> bars_;
    SharedPtr<ui::ScrollView> valuesScroll_;
    SharedPtr<ui::Button> reset_;
    Row integrated_;
    Row range_;
    Row truePeak_;
    Row time_;
    uint64 shownRevision_ = 0;
    bool failureNoted_ = false;
};

} // namespace rocks::editor
