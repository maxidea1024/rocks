#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Text/String.h>
#include <ToolElements/Charts/ChartPoint.h>
#include <ToolElements/Charts/ChartSeriesKind.h>
#include <ToolElements/Charts/ChartValueFormat.h>

namespace rocks::ui {

// 차트 시리즈 하나의 자료와 모양이다(Docs/Design/UiToolkit 30.3절). 점은 빌린다 — 소유자는
// revision을 바꿔 다시 SetPoints하기 전까지 그 메모리를 유지한다(배열이 자라 옮겨지면 다시
// SetPoints).
//
// 사용 예:
//   ChartSeries series(allocator);
//   (void)series.SetName("Frame time");
//   if (auto set = series.SetPoints(samples.View(), ++revision); !set) { ... }   // 로그는 안에서
class ROCKS_TOOLELEMENTS_API ChartSeries {
public:
    explicit ChartSeries(Allocator& allocator) noexcept;

    // 로그 이름이다(원문 — 점 거부 경고에 쓴다). 보이는 이름은 차트가 Text로 쥐고 창 언어로
    // 푼다(XYChart::AddSeries — Docs/Design/Localization 9.2d절 LZ2d4).
    Result<void> SetName(StringView name) noexcept;
    StringView Name() const noexcept;
    // 점을 빌린다. x가 유한하지 않거나 줄어들면(앞 점보다 작음), y가 무한이면 InvalidArgument이고
    // 원인을 경고 로그로 남기며 앞 자료를 둔다. y NaN은 끊김이다.
    Result<void> SetPoints(Span<const ChartPoint> points, uint64 revision) noexcept;
    Span<const ChartPoint> Points() const noexcept;
    uint64 Revision() const noexcept;
    // 보이는 y 범위 계산용 — 유한한 y의 최소·최대다(없으면 거짓).
    bool ValueRange(double& min, double& max) const noexcept;

    ChartSeriesKind kind = ChartSeriesKind::Line;
    LinearColor color{1, 1, 1, 1};
    // 선 두께(로컬 단위)·안티에일리어싱(기본은 UE 그래프처럼 비AA 1 px)·점선(색만으로 구분하지
    // 않게)이다. 안티에일리어싱한 Line은 점을 화소로 옮기거나 줄이지 않는다(PlaceLine).
    float thickness = 1.0f;
    bool antialias = false;
    float dashLength = 0.0f;
    // 막대 폭(x 단위 — Bars)과 기준선 값(Area·Bars)이다.
    double barWidth = 1.0;
    double baseline = 0.0;
    // 값 글자에 SI 접두어(k·M·G)를 쓴다 — 판독 값은 시리즈마다, y 축 글자는 보이는 시리즈가 모두
    // 켰을 때다.
    bool siPrefix = false;
    bool visible = true;
    // 판독 값의 글자다. 묶지 않으면 유효 숫자 3자리다(siPrefix를 따른다).
    ChartValueFormat readoutFormat{};

private:
    String name_;
    Span<const ChartPoint> points_{};
    uint64 revision_ = 0;
};

} // namespace rocks::ui
