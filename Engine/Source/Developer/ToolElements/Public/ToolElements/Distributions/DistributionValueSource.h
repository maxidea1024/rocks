#pragma once

#include <ToolElements/Curves/TangentCurveSource.h>
#include <ToolElements/Distributions/DistributionChannel.h>
#include <ToolElements/Distributions/DistributionSource.h>
#include <ToolElements/Distributions/DistributionValue.h>

namespace rocks::ui {

// DistributionValue 하나를 고치는 소스다(Docs/Design/UiToolkit 53.12.7절). 값과 두 목록은 빌리고,
// 이 소스보다 오래 살아야 한다. 밖에서 값을 바꿔도 다음 Revision에서 알아챈다.
//
// 사용 예:
//   const DistributionChannel channels[] = {{Invariant("X"), AxisColorX}, {Invariant("Y"),
//                                            AxisColorY}};
//   constexpr DistributionMode modes[] = {{DistributionForm::Constant},
//                                         {DistributionForm::Range}, {DistributionForm::Curve}};
//   DistributionValue value(allocator);
//   DistributionValueSource source(allocator, value, channels, modes);
//   (void)box->SetSource(&source);
class ROCKS_TOOLELEMENTS_API DistributionValueSource : public DistributionSource {
public:
    // channels는 1–MaxDistributionChannels개다(넘는 것은 쓰지 않는다).
    DistributionValueSource(Allocator& allocator, DistributionValue& value,
                            Span<const DistributionChannel> channels,
                            Span<const DistributionMode> modes) noexcept;
    DistributionValueSource(const DistributionValueSource&) = delete;
    DistributionValueSource& operator=(const DistributionValueSource&) = delete;

    void SetReadOnly(bool readOnly) noexcept;

    uint32 ChannelCount() const noexcept override;
    const Text& ChannelName(uint32 channel) const noexcept override;
    LinearColor ChannelColor(uint32 channel) const noexcept override;
    bool IsReadOnly() const noexcept override;
    Span<const DistributionMode> Modes() const noexcept override;
    uint64 Revision() noexcept override;
    DistributionMode Mode() const noexcept override;
    Result<void> SetMode(const DistributionMode& mode) noexcept override;
    double Value(uint32 channel, DistributionEnd end) const noexcept override;
    Result<void> SetValues(DistributionEnd end, Span<const double> values,
                           CurveChange change) noexcept override;
    CurveSource& Curve(uint32 channel) noexcept override;

private:
    DistributionValue& value_;
    Span<const DistributionChannel> channels_;
    Span<const DistributionMode> modes_;
    Text noName_;
    TangentCurveSource curves_[MaxDistributionChannels];
    uint64 revision_ = 0;
    // 마지막 Revision 때의 값이다. 밖에서 바뀐 것을 알아챈다.
    DistributionMode knownMode_;
    double knownConstants_[DistributionEndCount][MaxDistributionChannels] = {};
    bool readOnly_ = false;
};

} // namespace rocks::ui
