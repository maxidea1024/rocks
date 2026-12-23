#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <ToolElements/Curves/CurveChange.h>
#include <ToolElements/Distributions/DistributionEnd.h>
#include <ToolElements/Distributions/DistributionMode.h>

namespace rocks::ui {

class CurveSource;

inline constexpr uint32 MaxDistributionChannels = 4;

// 그 방식이 저장하는 채널 수다(count는 ChannelCount).
constexpr uint32 StoredDistributionChannels(const DistributionMode& mode, uint32 count) noexcept {
    return mode.layout == DistributionLayout::Uniform ? 1 : count;
}

// DistributionValueBox가 읽고 고치는 값이다(Docs/Design/UiToolkit 53.12.7절 — UE
// INiagaraDistributionAdapter). 값을 가진 쪽(에셋)이 구현한다. DistributionValue 하나를 고칠 때는
// DistributionValueSource를 쓴다.
//
// - 저장하는 채널 수는 StoredDistributionChannels다(Uniform이면 1, 아니면 ChannelCount). 아래의
// channel과 values는 이 수를
//   따른다.
// - 되돌리기 기록은 CurveEditListener가 묶는다. 소스는 값만 바꾼다.
//
// 스레드: UI 스레드 전용이다.
class DistributionSource {
public:
    virtual ~DistributionSource() = default;

    // 1–MaxDistributionChannels다. 소스가 사는 동안 바뀌지 않는다.
    virtual uint32 ChannelCount() const noexcept = 0;
    // 툴팁과 접근성에 쓰는 이름이다(예: X, Red).
    virtual const Text& ChannelName(uint32 channel) const noexcept = 0;
    // 숫자 칸의 색 막대에 쓴다.
    virtual LinearColor ChannelColor(uint32 channel) const noexcept = 0;
    virtual bool IsReadOnly() const noexcept = 0;
    // 메뉴에 보이는 순서의 방식 목록이다. 소스가 사는 동안 유효하다.
    virtual Span<const DistributionMode> Modes() const noexcept = 0;

    // 방식·값·곡선이 바뀔 때마다 커진다. 되돌리기처럼 이 interface 밖에서 바뀐 것도 알아채야 한다.
    // 화면이 프레임마다 부른다.
    virtual uint64 Revision() noexcept = 0;
    virtual DistributionMode Mode() const noexcept = 0;
    // 방식만 바꾼다. 값은 상자가 이어서 쓴다(Custom으로 바꿀 때는 소스가 정한다). 오류:
    // Unsupported, 할당 실패.
    virtual Result<void> SetMode(const DistributionMode& mode) noexcept = 0;

    // 상수나 범위의 값이다. 다른 형태이거나 상수의 Maximum이면 0이다.
    virtual double Value(uint32 channel, DistributionEnd end) const noexcept = 0;
    // 한쪽 끝의 모든 채널을 쓴다. 전부 되거나 하나도 되지 않는다. 오류: 비유한·수가 다르면
    // InvalidArgument, Unsupported, 할당 실패.
    virtual Result<void> SetValues(DistributionEnd end, Span<const double> values,
                                   CurveChange change) noexcept = 0;

    // 채널의 곡선이다. 곡선 방식이 아니면 비어 있어도 된다. 방식이 바뀌어도 소스가 사는 동안
    // 유효하다. channel은 ChannelCount보다 작다.
    virtual CurveSource& Curve(uint32 channel) noexcept = 0;
};

} // namespace rocks::ui
