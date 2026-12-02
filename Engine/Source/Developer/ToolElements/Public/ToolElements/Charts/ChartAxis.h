#pragma once

#include <Core/Result.h>
#include <ToolElements/Charts/ChartAxisKind.h>

namespace rocks::ui {

// 시간 축 배율 한도(px/초)다(UE TimingTrackViewport.h 82–83 — 큰 눈금 100 px당 1시간 ~ 1e10).
inline constexpr double ChartTimeMinScale = 100.0 / 3600.0;
inline constexpr double ChartTimeMaxScale = 1.0e10;
// 값 축 배율 한도(px/값)다.
inline constexpr double ChartValueMinScale = 1.0e-12;
inline constexpr double ChartValueMaxScale = 1.0e12;
// 휠 한 칸 확대 비율이다(UE ZoomStep 0.25).
inline constexpr double ChartZoomStep = 0.25;
// 이동 한도 당김 보간이다(UE InterpolationFactor 0.5).
inline constexpr double ChartLimitPull = 0.5;
// 프레임 타이머 없이(부모 없는 루트 차트) 바로 당길 때의 최대 단계 수다(0.5 보간이라 64번이면
// double 정밀도 안에서 한도에 붙는다).
inline constexpr int32 ChartImmediatePullSteps = 64;

// 차트 축 하나의 보이는 범위다(Docs/Design/UiToolkit 30.3절 — UE FAxisViewportDouble·
// FTimingTrackViewport). 시작 값(Start)과 배율(Scale — px/값), 크기(Size — px)로 보이는 범위를
// 정하고, 자료 범위로 맞춤·이동 한도를 정한다. 좌표는 double이다(시간 축은 큰 값).
//
// 사용 예:
//   ChartAxis x(ChartAxisKind::Time);
//   x.SetSize(800);
//   (void)x.SetDataRange(0, 12.5);
//   x.Fit();
//   x.ZoomAt(1, cursorX);   // 커서 아래 값은 그대로
class ROCKS_TOOLELEMENTS_API ChartAxis {
public:
    explicit ChartAxis(ChartAxisKind kind = ChartAxisKind::Value) noexcept;

    ChartAxisKind Kind() const noexcept;
    // 축 크기(px)다. 음수·비유한은 0으로 둔다.
    void SetSize(float pixels) noexcept;
    float Size() const noexcept;
    // 자료 범위다. 비유한이거나 min > max면 InvalidArgument이고 바꾸지 않는다.
    Result<void> SetDataRange(double min, double max) noexcept;
    double DataMin() const noexcept;
    double DataMax() const noexcept;

    double Start() const noexcept;
    double Scale() const noexcept;
    // 보이는 끝 값(Start + Size / Scale)이다.
    double End() const noexcept;
    // 보이는 범위를 정한다(배율은 한도로 자른다). 비유한이거나 배율이 0 이하면 InvalidArgument다.
    Result<void> SetView(double start, double scale) noexcept;

    double ToPixel(double value) const noexcept;
    double FromPixel(double pixel) const noexcept;

    // 커서(pixel) 아래 값을 고정하고 휠 steps칸만큼 확대(양수)·축소한다(25%/칸 — UE
    // RelativeZoomWithFixedOffset). 바뀌면 참이다.
    bool ZoomAt(float steps, double pixel) noexcept;
    // 커서 고정으로 배율을 정한다(UE ZoomWithFixedOffset).
    bool ZoomTo(double scale, double pixel) noexcept;
    // 가운데 고정으로 factor배 확대한다(키보드 +·− — ×1.25).
    bool ZoomBy(double factor) noexcept;
    // pixels만큼 보이는 범위를 옮긴다(양수면 큰 값 쪽).
    void Pan(double pixels) noexcept;
    // 자료 범위 전체를 보인다(범위가 0이면 그 값을 가운데에 둔다).
    void Fit() noexcept;

    // 시작 값의 이동 한도다(30.1절 — 값 축은 뷰 크기 15%, 시간 축은 뷰 기간 25%·75%).
    void ScrollLimits(double& minStart, double& maxStart) const noexcept;
    // 한도 밖이면 0.5 보간으로 한 번 당긴다(끌기 중이 아닐 때 프레임마다 — 30.3절). 붙임 허용치는
    // 값 축 0.5 px, 시간 축 1/Scale이다. 바뀌면 참이다.
    bool PullTowardLimits() noexcept;
    double MinScale() const noexcept;
    double MaxScale() const noexcept;

private:
    ChartAxisKind kind_;
    float size_ = 0;
    double dataMin_ = 0;
    double dataMax_ = 1;
    double start_ = 0;
    double scale_ = 1;
};

} // namespace rocks::ui
