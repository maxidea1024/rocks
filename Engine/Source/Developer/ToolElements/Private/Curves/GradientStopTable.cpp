#include "../Editing/OverlappedKeys.h"
#include "GradientStopTable.h"

#include "CurveKeyDrag.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogGradientStops{"ToolElements.Curves"};

} // namespace

GradientStopTable::GradientStopTable(Allocator& allocator) noexcept
    : allocator_(allocator),
      channels_{Channel(allocator), Channel(allocator), Channel(allocator), Channel(allocator)},
      color_(allocator), opacity_(allocator) {
}

Result<void> GradientStopTable::Read(Channel& channel) noexcept {
    const uint64 revision = channel.source->Revision();
    if (auto read = channel.source->ReadKeys(channel.keys); !read) {
        channel.read = false;
        return read;
    }

    channel.revision = revision;
    channel.read = true;
    return Result<void>::Success();
}

Result<void> GradientStopTable::SetSources(const GradientSources& sources) noexcept {
    CurveSource* const next[GradientChannelCount] = {sources.red, sources.green, sources.blue,
                                                     sources.alpha};
    const bool any = next[0] || next[1] || next[2] || next[3];
    if (any && (!next[0] || !next[1] || !next[2])) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 새 표를 다 읽은 뒤에 바꾼다.
    GradientStopTable made(allocator_);
    for (usize i = 0; i < GradientChannelCount; ++i) {
        made.channels_[i].source = next[i];
        if (next[i] == nullptr) {
            continue;
        }

        if (auto read = Read(made.channels_[i]); !read) {
            return read;
        }
    }

    if (auto built = made.BuildStops(); !built) {
        return built;
    }

    for (usize i = 0; i < GradientChannelCount; ++i) {
        channels_[i] = Move(made.channels_[i]);
    }

    color_ = Move(made.color_);
    opacity_ = Move(made.opacity_);
    unpaired_ = made.unpaired_;
    return Result<void>::Success();
}

bool GradientStopTable::HasSources() const noexcept {
    return channels_[0].source != nullptr;
}

bool GradientStopTable::HasAlpha() const noexcept {
    return channels_[GradientAlphaChannel].source != nullptr;
}

CurveSource* GradientStopTable::Source(usize channel) const noexcept {
    return channels_[channel].source;
}

Span<const CurveKeyView> GradientStopTable::Keys(usize channel) const noexcept {
    return channels_[channel].keys.View();
}

bool GradientStopTable::IsEditable(GradientStopKind kind) const noexcept {
    const auto editable = [this](usize channel) noexcept {
        const CurveSource* source = channels_[channel].source;
        return source != nullptr && !source->IsReadOnly();
    };
    return kind == GradientStopKind::Opacity ? editable(GradientAlphaChannel)
                                             : editable(0) && editable(1) && editable(2);
}

bool GradientStopTable::Sync() noexcept {
    bool changed = false;
    Result<void> synced = Result<void>::Success();
    for (Channel& channel : channels_) {
        if (channel.source == nullptr ||
            (channel.read && channel.source->Revision() == channel.revision)) {
            continue;
        }

        changed = true;
        if (synced) {
            synced = Read(channel);
        }
    }

    if (!changed) {
        return false;
    }

    if (synced) {
        synced = BuildStops();
    }

    if (!synced) {
        channels_[0].read = false;
        Log::Warning(LogGradientStops, "The stops of a gradient could not be read: {Error}",
                     ErrorCodeName(synced.Error()));
        return false;
    }

    return true;
}

Result<void> GradientStopTable::BuildStops() noexcept {
    color_.Clear();
    opacity_.Clear();
    unpaired_ = false;
    // 세 채널을 시간 순서로 함께 훑는다. 가장 늦은 키보다 이른 키는 짝이 없다.
    usize at[3]{};
    const auto more = [&](usize channel) noexcept {
        return at[channel] < channels_[channel].keys.Size();
    };
    while (more(0) && more(1) && more(2)) {
        const CurveKeyView* const keys[] = {&channels_[0].keys[at[0]], &channels_[1].keys[at[1]],
                                            &channels_[2].keys[at[2]]};
        const double last = math::Max(keys[0]->time, math::Max(keys[1]->time, keys[2]->time));
        bool paired = true;
        for (usize i = 0; i < 3; ++i) {
            if (last - keys[i]->time > KeyOverlapTime) {
                paired = false;
                ++at[i];
            }
        }

        if (!paired) {
            unpaired_ = true;
            continue;
        }

        if (auto added = color_.TryPushBack({GradientStopKind::Color,
                                             keys[0]->time,
                                             {keys[0]->handle, keys[1]->handle, keys[2]->handle}});
            !added) {
            return added;
        }

        for (usize& next : at) {
            ++next;
        }
    }

    unpaired_ = unpaired_ || more(0) || more(1) || more(2);
    for (const CurveKeyView& key : channels_[GradientAlphaChannel].keys) {
        if (auto added =
                opacity_.TryPushBack({GradientStopKind::Opacity, key.time, {key.handle, {}, {}}});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Span<const GradientStopMark> GradientStopTable::Stops(GradientStopKind kind) const noexcept {
    return kind == GradientStopKind::Color ? color_.View() : opacity_.View();
}

bool GradientStopTable::HasUnpairedKeys() const noexcept {
    return unpaired_;
}

LinearColor GradientStopTable::ColorAt(double time) const noexcept {
    if (!HasSources()) {
        return {0, 0, 0, 1};
    }

    const auto value = [this, time](usize channel) noexcept {
        return static_cast<float>(channels_[channel].source->Evaluate(time));
    };
    const Channel& alpha = channels_[GradientAlphaChannel];
    return {value(0), value(1), value(2),
            alpha.source == nullptr || alpha.keys.IsEmpty() ? 1.0f : value(GradientAlphaChannel)};
}

} // namespace rocks::ui
