#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ChartStyle.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class SoundAnalyzers;

// 분석기 그림의 공통 바탕이다(Docs/Design/AudioSystem 3.60c.6절): 어두운 그림 영역, 눈금선, 눈금
// 글자를 맡는다. 파생은 그림만 그린다. 분석기는 함께 쥐므로 창보다 오래 살아도 된다.
//
// 사용 예(파생):
//   Result<void> Initialize(...) { return AddMark(MarkSide::Left, 0.5f, Invariant("-30")); }
//   Result<void> PaintPlot(PaintList& list, const Geometry& plot, int32 layer) const noexcept
//   override;
class SoundAnalyzerView : public ui::Element {
    ROCKS_UI_ELEMENT(SoundAnalyzerView, Element)

public:
    // 분석기 값이 바뀌었으면 다시 그리게 한다.
    void Refresh() noexcept;

    // 그림 영역이다(이 요소의 좌표).
    Box2<float> PlotBounds() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

protected:
    // 눈금 글자가 서는 쪽이다.
    enum class MarkSide : uint8 {
        // 가로선과 왼쪽 글자다. 자리는 위에서 잰다.
        Left,
        // 세로선과 아래 글자다. 자리는 왼쪽에서 잰다.
        Bottom,
        // 선 없이 아래 글자다.
        BottomText
    };

    SoundAnalyzerView(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                      const SharedPtr<const SoundAnalyzers>& analyzers, TextLiteral name) noexcept;
    ~SoundAnalyzerView() noexcept override;

    // position(0에서 1)에 눈금선을 긋고 text를 적는다. 오류: 글자와 할당의 오류.
    Result<void> AddMark(MarkSide side, float position, const Text& text) noexcept;
    // 아래 칸 오른쪽 끝에 글자 하나를 둔다. 다시 부르면 바꾼다.
    Result<void> SetCornerText(const Text& text) noexcept;

    const SoundAnalyzers& Analyzers() const noexcept {
        return *analyzers_;
    }

    // plot 좌표로 그린다. 그림 영역 밖은 잘린다.
    virtual Result<void> PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                                   int32 layer) const noexcept = 0;

private:
    struct Mark {
        MarkSide side = MarkSide::Left;
        float position = 0.0f;
        SharedPtr<ui::TextLabel> label;
    };

    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    Result<SharedPtr<ui::TextLabel>> AddLabel(const Text& text) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<const SoundAnalyzers> analyzers_;
    TextLiteral name_;
    Array<Mark> marks_;
    SharedPtr<ui::TextLabel> corner_;
    float labelGap_ = ui::ChartStyle{}.axisLabelGap;
    uint64 shownRevision_ = 0;
};

} // namespace rocks::editor
