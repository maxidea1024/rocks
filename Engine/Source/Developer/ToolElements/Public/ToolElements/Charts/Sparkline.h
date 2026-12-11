#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <ToolElements/Charts/ChartPoint.h>
#include <ToolElements/Charts/ChartPolyline.h>

namespace rocks::ui {

// sparkline 기본 크기다(Docs/Design/UiToolkit 30.4절).
inline constexpr Vec2 SparklineDefaultSize{80, 20};

// 축·범례 없는 작은 선이다(Docs/Design/UiToolkit 30.4절): 자료 범위에 맞춘 비AA 1 px 선, 마지막 값
// 점(선택), 최소·최대 띠(선택). 입력은 받지 않는다. 점은 빌린다(ChartSeries와 같은 규칙).
//
// 사용 예:
//   auto spark = SharedPtr<Sparkline>::TryMake(allocator, allocator);
//   (void)spark.Value()->SetPoints(history.View(), ++revision);
class ROCKS_TOOLELEMENTS_API Sparkline final : public Element {
    ROCKS_UI_ELEMENT(Sparkline, Element)

public:
    explicit Sparkline(Allocator& allocator) noexcept;

    // 점을 빌린다(ChartSeries::SetPoints 규칙 — 거부하면 원인 로그와 InvalidArgument).
    Result<void> SetPoints(Span<const ChartPoint> points, uint64 revision) noexcept;
    void SetColor(LinearColor color) noexcept;
    void SetShowLast(bool show) noexcept;
    void SetShowRange(bool show) noexcept;
    usize ReducedPointCount() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

private:
    void Rebuild() noexcept;

    Allocator& allocator_;
    Span<const ChartPoint> points_{};
    uint64 revision_ = 0;
    ChartPolyline line_;
    LinearColor color_{1, 1, 1, 1};
    bool showLast_ = true;
    bool showRange_ = false;
    bool dirty_ = true;
    float minY_ = 0;
    float maxY_ = 0;
    Vec2 last_{};
    bool hasLast_ = false;
    // 접근성 요약에 넣을 마지막·최소·최대 값 글자다(자료가 없으면 비어 있다).
    String lastText_;
    String minText_;
    String maxText_;
    mutable uint64 warnedRevision_ = 0;
};

} // namespace rocks::ui
