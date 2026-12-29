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

    // 더한 차례로 index번째 눈금의 글자를 그리는지다. 자리가 좁으면 글자가 겹치지 않게 솎는다.
    bool IsMarkShown(usize index) const noexcept;
    // index번째 눈금 글자의 상자다(이 요소의 좌표).
    Box2<float> MarkBounds(usize index) const noexcept;
    usize MarkCount() const noexcept;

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

    // position(0에서 1)에 눈금선을 긋고 text를 적는다. 한 축의 눈금은 자리 차례로 더한다. 오류:
    // 글자와 할당의 오류.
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
        bool lineShown = true;
        bool textShown = true;
    };

    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    // 보이는 글자다. 숨긴 글자도 재야 넓어졌을 때 다시 보이므로 그리기에서만 뺀다.
    Span<const SharedPtr<ui::Element>> PaintChildren() const noexcept override;
    Vec2 MarkPosition(const Mark& mark, const Box2<float>& plot) const noexcept;
    // step개마다 하나씩 두면 이 축의 눈금이 겹치지 않는지다. text면 글자 상자를, 아니면 선 사이의
    // 최소 간격을 본다.
    bool MarksFit(bool left, bool text, usize step, const Box2<float>& plot) const noexcept;
    // 겹치지 않는 가장 촘촘한 간격으로 이 축의 선과 글자를 보인다. 글자가 있으면 선도 있다.
    void ThinMarks(bool left, const Box2<float>& plot) noexcept;
    Result<SharedPtr<ui::TextLabel>> AddLabel(const Text& text) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<const SoundAnalyzers> analyzers_;
    TextLiteral name_;
    Array<Mark> marks_;
    // 그릴 글자다. 배치가 다시 채운다.
    Array<SharedPtr<ui::Element>> shownLabels_;
    SharedPtr<ui::TextLabel> corner_;
    float labelGap_ = ui::ChartStyle{}.axisLabelGap;
    uint64 shownRevision_ = 0;
};

} // namespace rocks::editor
