#include "ClipFields.h"

#include <Animation/ClipAttributes.h>
#include <Animation/ClipSource.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetCurveOutput.h>

namespace rocks::clip_retarget {

namespace {

template <class T>
void ExchangeValue(T& left, T& right) noexcept {
    T kept = Move(left);
    left = Move(right);
    right = Move(kept);
}

const ClipCurve* FindClipCurve(Span<const ClipCurve> curves, Name name) noexcept {
    for (const ClipCurve& curve : curves) {
        if (curve.name == name) {
            return &curve;
        }
    }

    return nullptr;
}

// 이름을 바꿔 넘기는 커브를 먼저 넣고, 그 이름과 겹치지 않는 원본의 커브를 모두 넣는다.
Result<void> CopyRetargetedCurves(Span<const ClipCurve> source, const RetargetCurveOutput& output,
                                  Array<ClipCurve>& out) noexcept {
    const Span<const RetargetCurveMap> maps = output.maps.View();
    for (usize index = 0; index < maps.Size(); ++index) {
        const ClipCurve* const from = IsUsedRetargetCurveMap(maps, index)
                                          ? FindClipCurve(source, maps[index].source)
                                          : nullptr;
        if (from == nullptr) {
            continue;
        }

        if (auto copied = CopyClipCurves(Span<const ClipCurve>(from, 1), out); !copied) {
            return copied;
        }

        out[out.Size() - 1].name = maps[index].target;
    }

    const usize mappedCount = out.Size();
    for (const ClipCurve& curve : source) {
        if (FindClipCurve(out.View().Left(mappedCount), curve.name) != nullptr) {
            continue;
        }

        if (auto copied = CopyClipCurves(Span<const ClipCurve>(&curve, 1), out); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

// 맵은 복사 생성이 없다.
Result<void> CopyFrameRates(const PlatformFrameRate& source, PlatformFrameRate& out) noexcept {
    out.defaultRate = source.defaultRate;
    for (const auto& item : source.overrides) {
        if (auto inserted = out.overrides.Insert(item.key, item.value); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

ClipFields::ClipFields(Allocator& allocator) noexcept
    : source(allocator), eventTracks(allocator), events(allocator), syncMarkers(allocator),
      targetFrameRate(allocator) {
}

Result<void> ClipFields::Copy(const AnimationClip& clip,
                              const RetargetCurveOutput& output) noexcept {
    auto step = CopyRetargetedCurves(clip.source.curves.View(), output, source.curves);
    if (step) {
        step = CopyClipAttributes(clip.source.attributes.View(), source.attributes);
    }

    if (step) {
        step = eventTracks.TryAppend(clip.eventTracks.View());
    }

    if (step) {
        step = CopyClipEvents(clip.events.View(), events);
    }

    if (step) {
        step = syncMarkers.TryAppend(clip.syncMarkers.View());
    }

    if (step) {
        step = CopyFrameRates(clip.targetFrameRate, targetFrameRate);
    }

    source.frameRate = clip.source.frameRate;
    source.frameCount = clip.source.frameCount;
    interpolation = clip.interpolation;
    rateScale = clip.rateScale;
    loop = clip.loop;
    rootMotion = clip.rootMotion;
    additiveType = clip.additive.type;
    additiveBasePose = clip.additive.basePose;
    additiveBasePoseFrame = clip.additive.basePoseFrame;
    return step;
}

void ClipFields::Exchange(AnimationClip& clip) noexcept {
    ExchangeValue(source, clip.source);
    ExchangeValue(eventTracks, clip.eventTracks);
    ExchangeValue(events, clip.events);
    ExchangeValue(syncMarkers, clip.syncMarkers);
    ExchangeValue(interpolation, clip.interpolation);
    ExchangeValue(rateScale, clip.rateScale);
    ExchangeValue(loop, clip.loop);
    ExchangeValue(rootMotion, clip.rootMotion);
    ExchangeValue(additiveType, clip.additive.type);
    ExchangeValue(additiveBasePose, clip.additive.basePose);
    ExchangeValue(additiveBasePoseFrame, clip.additive.basePoseFrame);
    ExchangeValue(targetFrameRate, clip.targetFrameRate);
    ExchangeValue(retargetSource, clip.retargetSource);
}

} // namespace rocks::clip_retarget
