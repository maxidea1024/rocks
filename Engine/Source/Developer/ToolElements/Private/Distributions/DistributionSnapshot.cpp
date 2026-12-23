#include "DistributionSnapshot.h"

#include <ToolElements/Curves/CurveSource.h>

namespace rocks::ui {

namespace {

constexpr uint32 DistributionAlphaChannel = 3;

Result<void> CopyCurve(const DistributionSnapshot::Curve& from,
                       DistributionSnapshot::Curve& to) noexcept {
    to.before = from.before;
    to.after = from.after;
    to.keys.Clear();
    return to.keys.TryAppend(from.keys.View());
}

Result<void> AddLinearKey(DistributionSnapshot::Curve& curve, double time, double value) noexcept {
    CurveKeyView key;
    key.time = time;
    key.value = value;
    key.shape.interp = CurveInterp::Linear;
    return curve.keys.TryPushBack(key);
}

Result<void> WriteCurve(CurveSource& source, const DistributionSnapshot::Curve& curve,
                        Allocator& allocator) noexcept {
    Array<CurveKeyView> old(allocator);
    if (auto read = source.ReadKeys(old); !read) {
        return read;
    }

    Array<CurveKeyHandle> handles(allocator);
    if (auto reserved = handles.TryReserve(old.Size()); !reserved) {
        return reserved;
    }

    for (const CurveKeyView& key : old) {
        if (auto added = handles.TryPushBack(key.handle); !added) {
            return added;
        }
    }

    if (!handles.IsEmpty()) {
        if (auto removed = source.RemoveKeys(handles.View()); !removed) {
            return removed;
        }
    }

    for (const CurveKeyView& key : curve.keys) {
        if (auto added = source.AddKey(key.time, key.value, key.shape); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return source.SetExtrapolation(curve.before, curve.after);
}

} // namespace

Result<void> DistributionSnapshot::Read(DistributionSource& source) noexcept {
    mode = source.Mode();
    stored = mode.form == DistributionForm::Custom
                 ? 0
                 : StoredDistributionChannels(mode, source.ChannelCount());
    for (uint32 channel = 0; channel < stored; ++channel) {
        if (mode.form == DistributionForm::Curve) {
            CurveSource& from = source.Curve(channel);
            curves[channel].before = from.ExtrapolationBefore();
            curves[channel].after = from.ExtrapolationAfter();
            if (auto read = from.ReadKeys(curves[channel].keys); !read) {
                return read;
            }

            continue;
        }

        values[0][channel] = source.Value(channel, DistributionEnd::Minimum);
        values[1][channel] = source.Value(channel, DistributionEnd::Maximum);
    }

    return Result<void>::Success();
}

Result<void> DistributionSnapshot::ConvertFrom(const DistributionSnapshot& from,
                                               const DistributionMode& target,
                                               uint32 channelCount) noexcept {
    mode = target;
    stored = target.form == DistributionForm::Custom
                 ? 0
                 : StoredDistributionChannels(target, channelCount);
    // 채널이 하나뿐이던 값은 불투명도로 쓸 수 없다.
    const bool opaque = target.layout == DistributionLayout::Color &&
                        (from.mode.layout == DistributionLayout::Uniform || from.stored == 0);
    for (uint32 channel = 0; channel < stored; ++channel) {
        const uint32 source = channel < from.stored ? channel : 0;
        Curve& curve = curves[channel];
        double first = 0;
        double last = 0;
        if (opaque && channel == DistributionAlphaChannel) {
            first = last = 1;
        } else if (from.stored != 0 && from.mode.form == DistributionForm::Curve) {
            const Array<CurveKeyView>& keys = from.curves[source].keys;
            if (target.form == DistributionForm::Curve) {
                if (auto copied = CopyCurve(from.curves[source], curve); !copied) {
                    return copied;
                }

                continue;
            }

            if (!keys.IsEmpty()) {
                first = keys[0].value;
                last = keys[keys.Size() - 1].value;
            }
        } else if (from.stored != 0) {
            first = from.values[0][source];
            last = from.mode.form == DistributionForm::Range ? from.values[1][source] : first;
        }

        values[0][channel] = first;
        values[1][channel] = target.form == DistributionForm::Range ? last : 0;
        if (target.form != DistributionForm::Curve) {
            continue;
        }

        curve.keys.Clear();
        auto added = AddLinearKey(curve, 0, first);
        if (added && from.mode.form == DistributionForm::Range) {
            added = AddLinearKey(curve, 1, last);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> DistributionSnapshot::Write(DistributionSource& source) const noexcept {
    if (auto set = source.SetMode(mode); !set) {
        return set;
    }

    if (mode.form == DistributionForm::Curve) {
        for (uint32 channel = 0; channel < stored; ++channel) {
            if (auto written = WriteCurve(source.Curve(channel), curves[channel],
                                          curves[channel].keys.GetAllocator());
                !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

    if (stored == 0) {
        return Result<void>::Success();
    }

    auto written =
        source.SetValues(DistributionEnd::Minimum, {values[0], stored}, CurveChange::Final);
    if (written && mode.form == DistributionForm::Range) {
        written =
            source.SetValues(DistributionEnd::Maximum, {values[1], stored}, CurveChange::Final);
    }

    return written;
}

} // namespace rocks::ui
