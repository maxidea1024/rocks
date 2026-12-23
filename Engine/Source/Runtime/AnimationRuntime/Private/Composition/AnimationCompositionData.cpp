#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Object/ObjectRegistry.h>

// 컴포지션 재생 자료 만들기다(Docs/Design/AnimationComposition 4.5절).
namespace rocks {
namespace animation_composition_data {

// 읽을 클립 하나다.
struct PendingClip {
    ObjectHandle clip;
    // 진단이 가리킬 에셋 클립 번호다. 기준 클립이면 그것을 쓰는 가산 클립이다.
    uint32 owner = 0;
};

// 읽는 동안 함께 다니는 값이다.
struct ReadContext {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    const Skeleton& skeleton;
    Array<PendingClip> pending;
    AnimationCompositionDiagnostic* failure = nullptr;
};

// handle이 가리키는 T를 빌려 fn(값)을 부른다.
template <class T, class Fn>
Result<void> WithObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle handle, Fn&& fn) noexcept {
    auto borrowed = registry.Resolve<T>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return fn(static_cast<const T&>(*value.Value()));
}

// 검증 뒤에 생긴 오류를 진단에 옮긴다. 클립 규칙이 없으면 할당이나 참조의 오류다.
Result<void> FailRead(AnimationCompositionDiagnostic* failure, ErrorCode error) noexcept {
    if (failure != nullptr) {
        *failure = AnimationCompositionDiagnostic{};
        failure->error = error;
    }

    return Result<void>::Failure(error);
}

Result<void> FailClip(AnimationCompositionDiagnostic* failure, const ClipDiagnostic& clip,
                      uint32 index, ErrorCode error) noexcept {
    if (clip.issue == ClipIssue::None) {
        return FailRead(failure, error);
    }

    if (failure != nullptr) {
        *failure = AnimationCompositionDiagnostic{};
        failure->code = clip.code;
        failure->error = error;
        failure->issue = AnimationCompositionIssue::ClipPlayback;
        failure->clipIssue = clip.issue;
        failure->index = index;
    }

    return Result<void>::Failure(error);
}

// base의 번호다. 목록에 없으면 뒤에 더한다.
Result<uint32> FindOrAddBaseClip(Array<PendingClip>& pending, ObjectHandle base,
                                 uint32 owner) noexcept {
    for (uint32 index = 0; index < pending.Size(); ++index) {
        if (pending[index].clip == base) {
            return Result<uint32>::Success(index);
        }
    }

    const uint32 added = static_cast<uint32>(pending.Size());
    if (auto pushed = pending.TryPushBack({base, owner}); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(added);
}

// pending의 클립 하나를 읽어 clips 뒤에 붙인다. readBase가 참이면 기준 클립을 pending에 더한다.
// 기준 클립은 그대로의 pose만 쓰므로 그 클립의 기준 클립은 읽지 않는다.
Result<void> ReadClip(ReadContext& context, const PendingClip& source, bool readBase,
                      Array<AnimationCompositionClip>& clips) noexcept {
    ClipDiagnostic clipFailure;
    AnimationCompositionClip read(clips.GetAllocator());
    ObjectHandle base;
    auto package = context.registry.GetOutermost(context.access, source.clip);
    if (!package) {
        return FailRead(context.failure, package.Error());
    }

    const auto readData = [&](const AnimationClip& clip) noexcept {
        base = readBase ? AnimationClipBaseClip(clip) : ObjectHandle{};
        return WithObject<Package>(context.registry, context.access, package.Value(),
                                   [&](const Package& value) noexcept {
                                       return ReadAnimationClipData(clip, context.skeleton, value,
                                                                    read.data, &clipFailure);
                                   });
    };
    if (auto done =
            WithObject<AnimationClip>(context.registry, context.access, source.clip, readData);
        !done) {
        return FailClip(context.failure, clipFailure, source.owner, done.Error());
    }

    if (!base.IsNull()) {
        auto index = FindOrAddBaseClip(context.pending, base, source.owner);
        if (!index) {
            return FailRead(context.failure, index.Error());
        }

        read.baseClip = index.Value();
    }

    if (auto pushed = clips.TryPushBack(Move(read)); !pushed) {
        return FailRead(context.failure, pushed.Error());
    }

    return Result<void>::Success();
}

Result<void> ReadClips(ReadContext& context, const AnimationComposition& composition,
                       Array<AnimationCompositionClip>& clips) noexcept {
    const Span<const ObjectHandle> handles = composition.clips.View();
    for (uint32 index = 0; index < handles.Size(); ++index) {
        if (auto pushed = context.pending.TryPushBack({handles[index], index}); !pushed) {
            return FailRead(context.failure, pushed.Error());
        }
    }

    // 읽는 동안 기준 클립이 뒤에 붙는다.
    for (uint32 index = 0; index < context.pending.Size(); ++index) {
        const PendingClip source = context.pending[index];
        if (auto read = ReadClip(context, source, index < handles.Size(), clips); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

// 세그먼트를 앞에서부터 놓는다. 길이는 검증과 같은 순서로 더해 같은 값이 나온다.
Result<void> ReadTrack(const AnimationCompositionSlotTrack& source,
                       const Array<AnimationCompositionClip>& clips,
                       AnimationCompositionTrack& out) noexcept {
    out.slot = source.slot;
    if (auto reserved = out.segments.TryReserve(source.segments.Size()); !reserved) {
        return reserved;
    }

    for (const AnimationCompositionSegment& segment : source.segments) {
        const AnimationClipData& clip = clips[segment.clip].data;
        AnimationCompositionPlacedSegment placed;
        placed.clip = segment.clip;
        placed.loopCount = segment.loopCount;
        placed.clipStartTime = segment.clipStartTime;
        placed.clipEndTime = segment.clipEndTime;
        placed.rate = static_cast<double>(clip.rateScale) * static_cast<double>(segment.playRate);
        placed.start = out.length;
        placed.length = AnimationCompositionSegmentLength(segment, clip.rateScale);
        out.length += placed.length;
        out.additiveType = clip.additiveType;
        // 자리를 이미 잡아 실패하지 않는다.
        (void)out.segments.TryPushBack(placed);
    }

    return Result<void>::Success();
}

Result<void> ReadTracks(const AnimationComposition& composition,
                        AnimationCompositionData& out) noexcept {
    double length = 0.0;
    for (const AnimationCompositionSlotTrack& source : composition.slotTracks) {
        AnimationCompositionTrack track(out.tracks.GetAllocator());
        if (auto read = ReadTrack(source, out.clips, track); !read) {
            return read;
        }

        length = math::Max(length, track.length);
        if (auto pushed = out.tracks.TryPushBack(Move(track)); !pushed) {
            return pushed;
        }
    }

    out.length = static_cast<float>(length);
    for (const AnimationCompositionTrack& track : out.tracks) {
        for (const AnimationCompositionPlacedSegment& segment : track.segments) {
            out.hasRootMotion = out.hasRootMotion || out.clips[segment.clip].data.rootMotion.enable;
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
    if (blend.easing != BlendEasing::Custom) {
        return Result<void>::Success();
    }

    return WithObject<FloatCurveAsset>(registry, access, blend.customCurve.Handle(),
                                       [&](const FloatCurveAsset& curve) noexcept {
                                           return out.customCurve.TryCopyFrom(curve.curve);
                                       });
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
        return FailRead(failure, borrowed.Error());
    }

    auto skeleton = borrowed.Value().Get();
    if (!skeleton) {
        return FailRead(failure, skeleton.Error());
    }

    ReadContext context{registry, access, *skeleton.Value(), Array<PendingClip>(allocator),
                        failure};
    if (auto clips = ReadClips(context, composition, read.clips); !clips) {
        return clips;
    }

    if (auto rest = ReadRest(registry, access, composition, *skeleton.Value(), read); !rest) {
        return FailRead(failure, rest.Error());
    }

    out = Move(read);
    return Result<void>::Success();
}

} // namespace rocks
