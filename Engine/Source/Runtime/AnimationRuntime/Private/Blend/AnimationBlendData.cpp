#include "../SharedAnimationClipReader.h"

#include <Animation/Skeleton.generated.h>
#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 블렌드 재생 자료 만들기다(Docs/Design/AnimationBlend 3.3절).
namespace rocks {
namespace animation_blend_data {

// 규칙 위반이 아닌 오류(할당, 참조)를 진단에 옮긴다.
Result<void> FailRead(AnimationBlendDiagnostic* failure, ErrorCode error) noexcept {
    if (failure != nullptr) {
        *failure = AnimationBlendDiagnostic{};
        failure->error = error;
    }

    return Result<void>::Failure(error);
}

Result<void> ReadClips(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const Skeleton& skeleton, const AnimationBlend& blend,
                       AnimationBlendData& out, AnimationBlendDiagnostic* failure) noexcept {
    shared_animation_clip_detail::ClipReadFailure clip;
    auto read = shared_animation_clip_detail::ReadSharedAnimationClips(
        registry, access, skeleton, blend.clips.View(), out.clips, clip);
    if (read) {
        return read;
    }

    // 어긴 클립 규칙이 없으면 할당이나 참조의 오류다.
    if (clip.clip.issue == ClipIssue::None) {
        return FailRead(failure, read.Error());
    }

    if (failure != nullptr) {
        *failure = AnimationBlendDiagnostic{};
        failure->code = clip.clip.code;
        failure->error = read.Error();
        failure->issue = AnimationBlendIssue::ClipPlayback;
        failure->clipIssue = clip.clip.issue;
        failure->index = clip.index;
    }

    return read;
}

// 표본을 복사하고, 허용 오차만큼 클립을 넘은 한 장의 시간을 클립 끝으로 맞춘다. 한 장을 쓰지 않는
// 표본의 시간은 검증이 보지 않으므로 0으로 둔다.
Result<void> ReadSamples(const AnimationBlend& blend, AnimationBlendData& out) noexcept {
    if (auto copied = out.samples.TryAppend(blend.samples.View()); !copied) {
        return copied;
    }

    for (AnimationBlendSample& sample : out.samples) {
        const AnimationClipData& clip = *out.clips[sample.clip].data;
        sample.singleFrameTime =
            sample.useSingleFrame ? math::Min(sample.singleFrameTime, clip.playLength) : 0.0f;
        out.additiveType = clip.additiveType;
        out.hasRootMotion = out.hasRootMotion || clip.rootMotion.enable;
    }

    return Result<void>::Success();
}

// 자연 상수 e다(UE UE_EULERS_NUMBER).
constexpr float EulersNumber = 2.71828182845904523536f;
// 이 값 이하의 속도와 완화 시간은 0으로 본다(UE FLT_EPSILON).
constexpr float SmoothingEpsilon = 1.192092896e-7f;

// 속도와 완화 시간을 서로 바꾼다. 둘은 같은 식이고, 0은 "바로 바꾼다"라서 0으로 남는다
// (UE SmoothingTimeFromSpeed·SpeedFromSmoothingTime).
float InvertSmoothing(float value) noexcept {
    return value > SmoothingEpsilon ? 1.0f / (EulersNumber * value) : 0.0f;
}

// 프로필에 적힌 본마다 두 완화 시간을 scale로 섞어 속도로 되돌린다(UE InitializePerBoneBlend).
Result<void> ReadProfileSpeeds(const AnimationBlend& blend, const BoneBlendProfile& profile,
                               Array<AnimationBlendBoneSpeed>& out) noexcept {
    if (auto reserved = out.TryReserve(profile.bones.Size()); !reserved) {
        return reserved;
    }

    const float baseTime = InvertSmoothing(blend.weightSpeed);
    const float profileTime = InvertSmoothing(blend.boneProfileSpeed);
    for (const BoneBlendScale& bone : profile.bones) {
        const float scale = math::Clamp(bone.scale, 0.0f, 1.0f);
        AnimationBlendBoneSpeed speed;
        speed.bone = bone.boneName;
        speed.speed = InvertSmoothing(math::Lerp(baseTime, profileTime, scale));
        // 자리를 이미 잡아 실패하지 않는다.
        (void)out.TryPushBack(speed);
    }

    return Result<void>::Success();
}

Result<void> ReadBoneSpeeds(const AnimationBlend& blend, const Skeleton& skeleton,
                            Array<AnimationBlendBoneSpeed>& out) noexcept {
    if (blend.boneProfile.IsNone()) {
        return out.TryAppend(blend.boneWeightSpeeds.View());
    }

    for (const BoneBlendProfile& profile : skeleton.blendProfiles) {
        if (profile.name == blend.boneProfile) {
            return ReadProfileSpeeds(blend, profile, out);
        }
    }

    // 검증이 프로필이 있는지 봤다.
    return Result<void>::Failure(ErrorCode::NotFound);
}

// 클립을 뺀 나머지를 채운다. 오류는 모두 할당의 오류다.
Result<void> ReadRest(const AnimationBlend& blend, const Skeleton& skeleton,
                      AnimationBlendData& out) noexcept {
    if (auto copied = out.axes.TryAppend(blend.axes.View()); !copied) {
        return copied;
    }

    if (auto read = ReadSamples(blend, out); !read) {
        return read;
    }

    if (auto built = BuildAnimationBlendLayout(out.axes.View(), out.samples.View(), blend.useGrid,
                                               blend.diagonal, out.layout);
        !built) {
        return built;
    }

    if (auto read = ReadBoneSpeeds(blend, skeleton, out.boneSpeeds); !read) {
        return read;
    }

    out.skeleton = skeleton.Id();
    out.rateAxis = blend.rateAxis;
    out.eventMode = blend.eventMode;
    out.weightSpeed = blend.weightSpeed;
    out.weightEaseInOut = blend.weightEaseInOut;
    out.meshSpaceBoneBlend = blend.meshSpaceBoneBlend;
    out.loop = blend.loop;
    out.markerSync = blend.markerSync;
    out.matchMarkerPhases = blend.matchMarkerPhases;
    return Result<void>::Success();
}

} // namespace animation_blend_data

Result<void> ReadAnimationBlendData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    const AnimationBlend& blend, AnimationBlendData& out,
                                    AnimationBlendDiagnostic* failure) noexcept {
    using namespace animation_blend_data;
    if (auto valid = ValidateAnimationBlend(registry, access, blend, failure); !valid) {
        return valid;
    }

    // 스켈레톤을 읽는 동안 빌려 둔다.
    auto borrowed = registry.Resolve<Skeleton>(access, blend.skeleton.Handle());
    if (!borrowed) {
        return FailRead(failure, borrowed.Error());
    }

    auto skeleton = borrowed.Value().Get();
    if (!skeleton) {
        return FailRead(failure, skeleton.Error());
    }

    AnimationBlendData read(out.clips.GetAllocator());
    if (auto clips = ReadClips(registry, access, *skeleton.Value(), blend, read, failure); !clips) {
        return clips;
    }

    if (auto rest = ReadRest(blend, *skeleton.Value(), read); !rest) {
        return FailRead(failure, rest.Error());
    }

    out = Move(read);
    return Result<void>::Success();
}

} // namespace rocks
