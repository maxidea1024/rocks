#include <Core/Math/MathUtility.h>
#include <ToolElements/Distributions/DistributionValueSource.h>

namespace rocks::ui {

namespace {

Text NameOfChannel(Span<const DistributionChannel> channels, usize index) noexcept {
    return index < channels.Size() ? channels[index].name.Clone() : Text();
}

LinearColor ColorOfChannel(Span<const DistributionChannel> channels, usize index) noexcept {
    return index < channels.Size() ? channels[index].color : LinearColor::White();
}

} // namespace

DistributionValueSource::DistributionValueSource(Allocator& allocator, DistributionValue& value,
                                                 Span<const DistributionChannel> channels,
                                                 Span<const DistributionMode> modes) noexcept
    : value_(value), channels_(channels), modes_(modes),
      curves_{
          {allocator, value.curves[0], NameOfChannel(channels, 0), ColorOfChannel(channels, 0)},
          {allocator, value.curves[1], NameOfChannel(channels, 1), ColorOfChannel(channels, 1)},
          {allocator, value.curves[2], NameOfChannel(channels, 2), ColorOfChannel(channels, 2)},
          {allocator, value.curves[3], NameOfChannel(channels, 3), ColorOfChannel(channels, 3)}} {
    static_assert(MaxDistributionChannels == 4);
}

void DistributionValueSource::SetReadOnly(bool readOnly) noexcept {
    readOnly_ = readOnly;
    for (TangentCurveSource& curve : curves_) {
        curve.SetReadOnly(readOnly);
    }
}

uint32 DistributionValueSource::ChannelCount() const noexcept {
    return static_cast<uint32>(
        math::Clamp(channels_.Size(), usize{1}, usize{MaxDistributionChannels}));
}

const Text& DistributionValueSource::ChannelName(uint32 channel) const noexcept {
    return channel < channels_.Size() ? channels_[channel].name : noName_;
}

LinearColor DistributionValueSource::ChannelColor(uint32 channel) const noexcept {
    return ColorOfChannel(channels_, channel);
}

bool DistributionValueSource::IsReadOnly() const noexcept {
    return readOnly_;
}

Span<const DistributionMode> DistributionValueSource::Modes() const noexcept {
    return modes_;
}

uint64 DistributionValueSource::Revision() noexcept {
    bool same = knownMode_ == value_.mode;
    for (uint32 end = 0; end < DistributionEndCount; ++end) {
        for (uint32 channel = 0; channel < MaxDistributionChannels; ++channel) {
            same = same && knownConstants_[end][channel] == value_.constants[end][channel];
            knownConstants_[end][channel] = value_.constants[end][channel];
        }
    }

    knownMode_ = value_.mode;
    if (!same) {
        ++revision_;
    }

    uint64 total = revision_;
    for (TangentCurveSource& curve : curves_) {
        total += curve.Revision();
    }

    return total;
}

DistributionMode DistributionValueSource::Mode() const noexcept {
    return value_.mode;
}

Result<void> DistributionValueSource::SetMode(const DistributionMode& mode) noexcept {
    if (readOnly_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    value_.mode = mode;
    return Result<void>::Success();
}

double DistributionValueSource::Value(uint32 channel, DistributionEnd end) const noexcept {
    const bool constant = value_.mode.form == DistributionForm::Constant;
    const bool stored = value_.mode.form == DistributionForm::Range ||
                        (constant && end == DistributionEnd::Minimum);
    return stored && channel < MaxDistributionChannels
               ? value_.constants[static_cast<uint32>(end)][channel]
               : 0;
}

Result<void> DistributionValueSource::SetValues(DistributionEnd end, Span<const double> values,
                                                CurveChange) noexcept {
    if (readOnly_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    bool usable = values.Size() == StoredDistributionChannels(value_.mode, ChannelCount());
    for (const double value : values) {
        usable = usable && math::IsFinite(value);
    }

    if (!usable) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize channel = 0; channel < values.Size(); ++channel) {
        value_.constants[static_cast<uint32>(end)][channel] = values[channel];
    }

    return Result<void>::Success();
}

CurveSource& DistributionValueSource::Curve(uint32 channel) noexcept {
    return curves_[math::Min(channel, MaxDistributionChannels - 1)];
}

} // namespace rocks::ui
