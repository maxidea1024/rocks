#include "AnimationCompositionInstance.h"
#include "AnimationCompositionReader.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationSlotClipData.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

// 클립 하나를 슬롯에 재생하는 자료다(Docs/Design/AnimationComposition 6.10절).
namespace rocks {
namespace animation_slot_clip_data {

using namespace animation_composition_detail;
using Issue = AnimationCompositionIssue;

// AnimationSlotClipData::clips에서 재생할 클립의 번호다.
constexpr uint32 PlayedClip = 0;

// 어긴 규칙을 진단에 옮긴다.
Result<void> FailRule(AnimationCompositionDiagnostic* failure, AssetDiagnosticCode code,
                      ErrorCode error, Issue issue) noexcept {
    if (failure != nullptr) {
        *failure = AnimationCompositionDiagnostic{};
        failure->code = code;
        failure->error = error;
        failure->issue = issue;
        failure->index = PlayedClip;
    }

    return Result<void>::Failure(error);
}

Result<void> FailMissing(AnimationCompositionDiagnostic* failure, ErrorCode error,
                         Issue issue) noexcept {
    return FailRule(failure, AssetDiagnosticCode::MissingDependency, error, issue);
}

Result<void> FailInvalid(AnimationCompositionDiagnostic* failure, Issue issue) noexcept {
    return FailRule(failure, AssetDiagnosticCode::InvalidAnimationComposition,
                    ErrorCode::InvalidArgument, issue);
}

// 클립의 배율과 길이, 가산 기준 클립의 스켈레톤을 본다.
Result<void> CheckClip(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const AnimationClip& clip,
                       AnimationCompositionDiagnostic* failure) noexcept {
    if (!math::IsFinite(clip.rateScale) || clip.rateScale == 0.0f) {
        return FailInvalid(failure, Issue::SegmentRate);
    }

    if (!(static_cast<float>(AnimationClipLength(clip)) > 0.0f)) {
        return FailInvalid(failure, Issue::Length);
    }

    const ObjectHandle base = AnimationClipBaseClip(clip);
    if (base.IsNull()) {
        return Result<void>::Success();
    }

    ObjectHandle baseSkeleton;
    if (auto read = WithObject<AnimationClip>(registry, access, base,
                                              [&](const AnimationClip& value) noexcept {
                                                  baseSkeleton = value.skeleton.Handle();
                                                  return Result<void>::Success();
                                              });
        !read) {
        return FailMissing(failure, read.Error(), Issue::BaseClip);
    }

    return baseSkeleton == clip.skeleton.Handle() ? Result<void>::Success()
                                                  : FailInvalid(failure, Issue::BaseClip);
}

// slots에서 slot이 속한 그룹이다. 없으면 null이다.
const Name* FindGroup(const Array<AnimationSlotGroupMember>& slots, Name slot) noexcept {
    for (const AnimationSlotGroupMember& member : slots) {
        if (member.slot == slot) {
            return &member.group;
        }
    }

    return nullptr;
}

// 스켈레톤의 모든 슬롯과 그룹을 옮기고, 적혀 있지 않은 DefaultSlot을 더한다.
Result<void> ReadSlots(const Skeleton& skeleton, NamePool& names,
                       Array<AnimationSlotGroupMember>& out) noexcept {
    for (const AnimationSlotGroup& group : skeleton.slotGroups) {
        for (const Name slot : group.slots) {
            if (auto pushed = out.TryPushBack({slot, group.name}); !pushed) {
                return pushed;
            }
        }
    }

    auto slot = names.TryIntern(DefaultAnimationSlotName);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    if (FindGroup(out, slot.Value()) != nullptr) {
        return Result<void>::Success();
    }

    auto group = names.TryIntern(DefaultAnimationSlotGroupName);
    return group ? out.TryPushBack({slot.Value(), group.Value()})
                 : Result<void>::Failure(group.Error());
}

// 스켈레톤과 클립을 읽는다. 오류는 진단에 옮겨 둔다.
Result<void> ReadParts(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle clip, const Skeleton& skeleton, AnimationSlotClipData& out,
                       AnimationCompositionDiagnostic* failure) noexcept {
    if (auto read = ReadAnimationCompositionClips(
            registry, access, skeleton, Span<const ObjectHandle>(&clip, 1), out.clips, failure);
        !read) {
        return read;
    }

    NamePool& names = *registry.Names();
    auto section = names.TryIntern(DefaultAnimationCompositionSectionName);
    if (!section) {
        return FailAnimationCompositionRead(failure, section.Error());
    }

    if (auto read = ReadSlots(skeleton, names, out.slots); !read) {
        return FailAnimationCompositionRead(failure, read.Error());
    }

    out.skeleton = skeleton.Id();
    out.section = section.Value();
    return Result<void>::Success();
}

// 반복을 정수 부분과 나머지로 나눈 세그먼트다.
struct LoopSegments {
    AnimationCompositionSegment segments[2];
    usize count = 0;
};

LoopSegments MakeLoops(const AnimationClipData& clip, float loopCount) noexcept {
    LoopSegments loops;
    const double whole = math::Floor(static_cast<double>(loopCount));
    if (whole > 0.0) {
        AnimationCompositionSegment& segment = loops.segments[loops.count++];
        segment.clip = PlayedClip;
        segment.clipEndTime = clip.playLength;
        segment.loopCount = static_cast<uint32>(whole);
    }

    const double part =
        static_cast<double>(clip.playLength) * (static_cast<double>(loopCount) - whole);
    AnimationCompositionSegment rest;
    rest.clip = PlayedClip;
    if (clip.rateScale > 0.0f) {
        rest.clipEndTime = static_cast<float>(part);
    } else {
        // 거꾸로 움직이는 클립은 끝에서 시작하므로 반복에 이어지는 것은 뒤쪽이다.
        rest.clipStartTime = static_cast<float>(static_cast<double>(clip.playLength) - part);
        rest.clipEndTime = clip.playLength;
    }

    // 나머지가 없거나 float로 나타낼 수 없을 만큼 짧으면 만들지 않는다.
    if (rest.clipStartTime < rest.clipEndTime) {
        loops.segments[loops.count++] = rest;
    }

    return loops;
}

Result<void> CopyBlend(const AnimationCompositionPlayBlend& blend,
                       AnimationCompositionBlendData& out) noexcept {
    out.time = blend.time;
    out.easing = blend.easing;
    out.mode = blend.mode;
    out.boneProfile = blend.boneProfile;
    return blend.easing == BlendEasing::Custom ? out.customCurve.TryCopyFrom(*blend.customCurve)
                                               : Result<void>::Success();
}

} // namespace animation_slot_clip_data

Result<void> ReadAnimationSlotClipData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle clip, AnimationSlotClipData& out,
                                       AnimationCompositionDiagnostic* failure) noexcept {
    using namespace animation_slot_clip_data;
    if (registry.Names() == nullptr) {
        return FailAnimationCompositionRead(failure, ErrorCode::InvalidArgument);
    }

    // 읽는 동안 클립과 스켈레톤을 빌려 둔다.
    auto borrowedClip = registry.Resolve<AnimationClip>(access, clip);
    if (!borrowedClip) {
        return FailMissing(failure, borrowedClip.Error(), Issue::MissingClip);
    }

    auto source = borrowedClip.Value().Get();
    if (!source) {
        return FailMissing(failure, source.Error(), Issue::MissingClip);
    }

    const ObjectHandle skeletonHandle = source.Value()->skeleton.Handle();
    if (skeletonHandle.IsNull()) {
        return FailMissing(failure, ErrorCode::InvalidArgument, Issue::MissingSkeleton);
    }

    auto borrowedSkeleton = registry.Resolve<Skeleton>(access, skeletonHandle);
    if (!borrowedSkeleton) {
        return FailMissing(failure, borrowedSkeleton.Error(), Issue::MissingSkeleton);
    }

    auto skeleton = borrowedSkeleton.Value().Get();
    if (!skeleton) {
        return FailMissing(failure, skeleton.Error(), Issue::MissingSkeleton);
    }

    if (auto checked = CheckClip(registry, access, *source.Value(), failure); !checked) {
        return checked;
    }

    AnimationSlotClipData read(out.clips.GetAllocator());
    if (auto parts = ReadParts(registry, access, clip, *skeleton.Value(), read, failure); !parts) {
        return parts;
    }

    out = Move(read);
    return Result<void>::Success();
}

bool IsValidAnimationSlotClipSettings(const AnimationSlotClipSettings& settings) noexcept {
    using namespace animation_slot_clip_data;
    // 정수 부분이 uint32에 들어가는 상한이다. 비교 방향 덕분에 NaN도 걸린다.
    constexpr double LoopLimit = static_cast<double>(NumericLimits<uint32>::Max()) + 1.0;
    const double loops = static_cast<double>(settings.loopCount);
    return !settings.slot.IsNone() && loops > 0.0 && loops < LoopLimit &&
           math::IsFinite(settings.blendOutTriggerTime) &&
           IsValidAnimationCompositionBlend(settings.blendIn) &&
           IsValidAnimationCompositionBlend(settings.blendOut);
}

Result<void> BuildAnimationSlotClipComposition(const AnimationSlotClipData& clip,
                                               const AnimationSlotClipSettings& settings,
                                               AnimationCompositionData& out) noexcept {
    using namespace animation_slot_clip_data;
    ROCKS_ASSERT(!clip.clips.IsEmpty());
    if (!IsValidAnimationSlotClipSettings(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Name* group = FindGroup(clip.slots, settings.slot);
    if (group == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Allocator& allocator = out.clips.GetAllocator();
    const AnimationClipData& played = *clip.clips[PlayedClip].data;
    const LoopSegments loops = MakeLoops(played, settings.loopCount);
    AnimationCompositionTrack track(allocator);
    track.slot = settings.slot;
    if (auto placed = PlaceAnimationCompositionSegments(
            Span<const AnimationCompositionSegment>(loops.segments, loops.count), clip.clips.View(),
            track);
        !placed) {
        return placed;
    }

    // 재생은 길이를 float로 쓴다.
    const bool fits = track.length <= static_cast<double>(NumericLimits<float>::Max()) &&
                      static_cast<float>(track.length) > 0.0f;
    if (!fits) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AnimationCompositionData built(allocator);
    built.skeleton = clip.skeleton;
    built.slotGroup = *group;
    built.blendOutTriggerTime = settings.blendOutTriggerTime;
    built.hasRootMotion = played.rootMotion.enable;
    built.length = static_cast<float>(track.length);
    AnimationCompositionSection section;
    section.name = clip.section;
    if (auto copied = built.clips.TryAppend(clip.clips.View()); !copied) {
        return copied;
    }

    if (auto pushed = built.tracks.TryPushBack(Move(track)); !pushed) {
        return pushed;
    }

    if (auto pushed = built.sections.TryPushBack(section); !pushed) {
        return pushed;
    }

    if (auto copied = CopyBlend(settings.blendIn, built.blendIn); !copied) {
        return copied;
    }

    if (auto copied = CopyBlend(settings.blendOut, built.blendOut); !copied) {
        return copied;
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
