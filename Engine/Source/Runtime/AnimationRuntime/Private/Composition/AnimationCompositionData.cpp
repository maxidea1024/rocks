#include "AnimationCompositionReader.h"

#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionStretch.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Object/ObjectRegistry.h>

// 컴포지션 재생 자료 만들기다(Docs/Design/AnimationComposition 4.5절).
namespace rocks {
namespace animation_composition_data {

using namespace animation_composition_detail;

Result<void> ReadTracks(const AnimationComposition& composition,
                        AnimationCompositionData& out) noexcept {
    double length = 0.0;
    for (const AnimationCompositionSlotTrack& source : composition.slotTracks) {
        AnimationCompositionTrack track(out.tracks.GetAllocator());
        track.slot = source.slot;
        if (auto placed =
                PlaceAnimationCompositionSegments(source.segments.View(), out.clips.View(), track);
            !placed) {
            return placed;
        }

        length = math::Max(length, track.length);
        if (auto pushed = out.tracks.TryPushBack(Move(track)); !pushed) {
            return pushed;
        }
    }

    out.length = static_cast<float>(length);
    for (const AnimationCompositionTrack& track : out.tracks) {
        for (const AnimationCompositionPlacedSegment& segment : track.segments) {
            out.hasRootMotion =
                out.hasRootMotion || out.clips[segment.clip].data->rootMotion.enable;
        }
    }

    return Result<void>::Success();
}

// 이벤트를 복사하고 허용 오차만큼 길이를 넘은 시간과 끝을 길이로 맞춘다. 재생 위치는 길이에서
// 멈춘다.
Result<void> ReadEvents(Span<const ClipEvent> events, float length,
                        Array<ClipEvent>& out) noexcept {
    if (auto copied = out.TryAppend(events); !copied) {
        return copied;
    }

    for (ClipEvent& event : out) {
        event.time = math::Min(event.time, length);
        event.duration = math::Min(event.duration, length - event.time);
        // 뺄셈의 반올림 때문에 끝이 다시 길이를 넘을 수 있다. 오차는 구간의 마지막 자리 안이다.
        if (static_cast<double>(event.time) + static_cast<double>(event.duration) >
            static_cast<double>(length)) {
            event.duration = math::NextDown(event.duration);
        }
    }

    return Result<void>::Success();
}

Result<void> ReadBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const AnimationCompositionBlend& blend,
                       AnimationCompositionBlendData& out) noexcept {
    out.time = blend.time;
    out.easing = blend.easing;
    out.mode = blend.mode;
    out.boneProfile = blend.boneProfile;
    if (blend.easing != BlendEasing::Custom) {
        return Result<void>::Success();
    }

    return WithObject<FloatCurveAsset>(registry, access, blend.customCurve.Handle(),
                                       [&](const FloatCurveAsset& curve) noexcept {
                                           return out.customCurve.TryCopyFrom(curve.curve);
                                       });
}

// 이름이 name인 자체 커브를 표식으로 굽는다(5.5절). 검증이 그 커브가 있는지 봤다.
Result<void> ReadStretch(const Array<ClipCurve>& curves, Name name, float length,
                         Array<AnimationCompositionStretchMarker>& out) noexcept {
    if (name.IsNone()) {
        return Result<void>::Success();
    }

    for (const ClipCurve& curve : curves) {
        if (curve.name == name) {
            return BakeAnimationCompositionStretch(curve.curve, length, out);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

// 첫 트랙의 슬롯이 속한 그룹 이름이다(검증이 모든 트랙이 같은 그룹인지 봤다).
Result<Name> ReadSlotGroup(const Skeleton& skeleton, NamePool& names, Name slot) noexcept {
    auto group = FindAnimationSlotGroup(skeleton, names, slot);
    if (!group) {
        return Result<Name>::Failure(group.Error());
    }

    return group.Value() == ImplicitAnimationSlotGroup
               ? names.TryIntern(DefaultAnimationSlotGroupName)
               : Result<Name>::Success(skeleton.slotGroups[group.Value()].name);
}

// 클립을 뺀 나머지를 채운다. 오류는 모두 할당이나 참조의 오류다.
Result<void> ReadRest(ObjectRegistry& registry, const ObjectAccessContext& access,
                      const AnimationComposition& composition, const Skeleton& skeleton,
                      AnimationCompositionData& out) noexcept {
    if (auto read = ReadTracks(composition, out); !read) {
        return read;
    }

    auto group = ReadSlotGroup(skeleton, *registry.Names(), out.tracks[0].slot);
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    if (auto copied = out.sections.TryAppend(composition.sections.View()); !copied) {
        return copied;
    }

    if (auto read = ReadEvents(composition.events.View(), out.length, out.events); !read) {
        return read;
    }

    if (auto copied = CopyClipCurves(composition.curves.View(), out.curves); !copied) {
        return copied;
    }

    if (auto read =
            ReadStretch(out.curves, composition.timeStretchCurve, out.length, out.stretchMarkers);
        !read) {
        return read;
    }

    if (auto read = ReadBlend(registry, access, composition.blendIn, out.blendIn); !read) {
        return read;
    }

    if (auto read = ReadBlend(registry, access, composition.blendOut, out.blendOut); !read) {
        return read;
    }

    out.skeleton = skeleton.Id();
    out.slotGroup = group.Value();
    out.blendOutTriggerTime = composition.blendOutTriggerTime;
    out.autoBlendOut = composition.autoBlendOut;
    out.rateScale = composition.rateScale;
    return Result<void>::Success();
}

} // namespace animation_composition_data

Result<void> ReadAnimationCompositionData(ObjectRegistry& registry,
                                          const ObjectAccessContext& access,
                                          const AnimationComposition& composition,
                                          AnimationCompositionData& out,
                                          AnimationCompositionDiagnostic* failure) noexcept {
    using namespace animation_composition_data;
    if (auto valid = ValidateAnimationComposition(registry, access, composition, failure); !valid) {
        return valid;
    }

    Allocator& allocator = out.clips.GetAllocator();
    AnimationCompositionData read(allocator);
    // 스켈레톤을 읽는 동안 빌려 둔다.
    auto borrowed = registry.Resolve<Skeleton>(access, composition.skeleton.Handle());
    if (!borrowed) {
        return FailAnimationCompositionRead(failure, borrowed.Error());
    }

    auto skeleton = borrowed.Value().Get();
    if (!skeleton) {
        return FailAnimationCompositionRead(failure, skeleton.Error());
    }

    if (auto clips = ReadAnimationCompositionClips(registry, access, *skeleton.Value(),
                                                   composition.clips.View(), read.clips, failure);
        !clips) {
        return clips;
    }

    if (auto rest = ReadRest(registry, access, composition, *skeleton.Value(), read); !rest) {
        return FailAnimationCompositionRead(failure, rest.Error());
    }

    out = Move(read);
    return Result<void>::Success();
}

} // namespace rocks
