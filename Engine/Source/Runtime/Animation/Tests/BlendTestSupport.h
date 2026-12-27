#pragma once

#include "CompositionTestSupport.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <Base/Compiler.h>

// 애니메이션 블렌드 시험 공용 도우미다(Docs/Design/AnimationBlend 8.2절). 컴포지션 시험의
// 스켈레톤과 클립 둘(swing 1초, recover 0.5초)에 모든 필드를 채운 정상 블렌드를 더한다.
namespace rocks::blend_test {

using namespace rocks::composition_test;

inline constexpr uint64 BlendPackageId = 0x8110;
inline constexpr uint64 PreviewMeshId = 0x8111;
inline constexpr float MaxSpeed = 600.0f;
inline constexpr float MaxAngle = 180.0f;

struct BlendScene : CompositionScene {
    explicit BlendScene(asset_test::AssetEnv& environment, ObjectRegistry& owner) noexcept
        : CompositionScene(environment, owner) {
        ready = ready && BuildBlend();
    }

    AnimationBlend* Blend() noexcept {
        return asset_test::Pointer<AnimationBlend>(registry, blend.object);
    }

    Result<void> ValidateBlend(AnimationBlendDiagnostic* failure = nullptr) noexcept {
        return ValidateAnimationBlend(registry, registry.OwnerAccess(), *Blend(), failure);
    }

    Result<void> CollectBlend(Array<AnimationBlendDiagnostic>& issues) noexcept {
        return CollectAnimationBlendIssues(registry, registry.OwnerAccess(), *Blend(), issues);
    }

    static AnimationBlendSample Sample(uint32 clip, float x, float y) noexcept {
        AnimationBlendSample sample;
        sample.clip = clip;
        sample.position = Vec2(x, y);
        return sample;
    }

    bool BuildBlend() noexcept {
        const ObjectAccessContext access = registry.OwnerAccess();
        if (!Create<AnimationBlend>(BlendPackageId, blend) ||
            !SetSkeleton(blend.object, Blend(), skeleton.object) ||
            !InitializeAnimationBlend(*Blend(), AnimationBlendMaxAxes) ||
            !AddAnimationBlendClip(registry, access, blend.object, swing.object) ||
            !AddAnimationBlendClip(registry, access, blend.object, recover.object)) {
            return false;
        }

        AnimationBlend& value = *Blend();
        AnimationBlendAxis& speed = value.axes[0];
        speed.name = N("Speed");
        speed.max = MaxSpeed;
        speed.gridDivisions = 6;
        speed.smoothing = AnimationBlendSmoothing::Exponential;
        speed.smoothingTime = 0.25f;
        speed.maxSpeed = 1200.0f;
        AnimationBlendAxis& direction = value.axes[1];
        direction.name = N("Direction");
        direction.min = -MaxAngle;
        direction.max = MaxAngle;
        direction.wrapInput = true;
        direction.smoothingTime = 0.5f;
        direction.dampingRatio = 0.75f;
        AnimationBlendSample aim = Sample(0, 0.0f, MaxAngle);
        aim.useSingleFrame = true;
        aim.singleFrameTime = 0.5f;
        AnimationBlendSample run = Sample(1, MaxSpeed, 0.0f);
        run.rateScale = -1.5f;
        const AnimationBlendBoneSpeed bones[] = {{N("head"), 4.0f}, {N("spine"), 0.0f}};
        if (!value.samples.TryPushBack(Sample(0, 0.0f, 0.0f)) || !value.samples.TryPushBack(run) ||
            !value.samples.TryPushBack(aim) ||
            !value.boneWeightSpeeds.TryAppend(Span<const AnimationBlendBoneSpeed>(bones))) {
            return false;
        }

        value.useGrid = true;
        value.diagonal = AnimationBlendDiagonal::Radial;
        value.rateAxis = AnimationBlendRateAxis::First;
        value.weightSpeed = 2.0f;
        value.weightEaseInOut = false;
        value.meshSpaceBoneBlend = true;
        value.loop = false;
        value.markerSync = false;
        value.matchMarkerPhases = true;
        value.eventMode = AnimationBlendEventMode::AllSamples;
        return true;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집기 전용 필드를 기본값이 아닌 값으로 채운다. 미리 보기 메시는 없는 에셋이어도 된다.
    bool FillEditorFields() noexcept {
        AnimationBlend& value = *Blend();
        AnimationBlendAnalysis speed;
        speed.function = AnimationBlendAnalysisFunction::Velocity;
        speed.axis = AnimationBlendAnalysisAxis::MinusX;
        speed.bone = N("head");
        speed.space = AnimationBlendAnalysisSpace::Moving;
        speed.spaceBone = N("spine");
        speed.startFraction = 0.25f;
        speed.endFraction = 0.5f;
        AnimationBlendAnalysis turn;
        turn.function = AnimationBlendAnalysisFunction::DeltaOrientation;
        turn.angle = AnimationBlendAnalysisAngle::Yaw;
        turn.socket = N("Muzzle");
        turn.spaceSocket = N("Hips");
        turn.boneForward = AnimationBlendAnalysisAxis::PlusZ;
        turn.boneRight = AnimationBlendAnalysisAxis::MinusY;
        turn.characterForward = AnimationBlendAnalysisAxis::PlusX;
        turn.characterUp = AnimationBlendAnalysisAxis::MinusZ;
        turn.yawFrom = AnimationBlendAnalysisYaw::PointDirection;
        value.axes[0].snapToGrid = true;
        value.samples[1].includeInAnalyzeAll = false;
        return value.analysis.TryPushBack(speed).IsOk() &&
               value.analysis.TryPushBack(turn).IsOk() &&
               value.previewMesh.TryAssign(asset_test::FixedId(PreviewMeshId), StringView())
                   .IsOk() &&
               value.previewBaseClip.TryAssign(asset_test::FixedId(RecoverPackageId), StringView())
                   .IsOk();
    }
#endif

    SceneAsset blend;
};

#if ROCKS_WITH_EDITOR_DATA
inline bool SameAnalysis(const AnimationBlendAnalysis& a,
                         const AnimationBlendAnalysis& b) noexcept {
    return a.function == b.function && a.axis == b.axis && a.angle == b.angle && a.bone == b.bone &&
           a.socket == b.socket && a.space == b.space && a.spaceBone == b.spaceBone &&
           a.spaceSocket == b.spaceSocket && a.startFraction == b.startFraction &&
           a.endFraction == b.endFraction && a.boneForward == b.boneForward &&
           a.boneRight == b.boneRight && a.characterForward == b.characterForward &&
           a.characterUp == b.characterUp && a.yawFrom == b.yawFrom;
}
#endif

inline bool SameAxis(const AnimationBlendAxis& a, const AnimationBlendAxis& b) noexcept {
    return a.name == b.name && a.min == b.min && a.max == b.max &&
           a.gridDivisions == b.gridDivisions && a.wrapInput == b.wrapInput &&
           a.smoothing == b.smoothing && a.smoothingTime == b.smoothingTime &&
           a.dampingRatio == b.dampingRatio && a.maxSpeed == b.maxSpeed;
}

inline bool SameSample(const AnimationBlendSample& a, const AnimationBlendSample& b) noexcept {
    return a.clip == b.clip && a.position.x == b.position.x && a.position.y == b.position.y &&
           a.rateScale == b.rateScale && a.useSingleFrame == b.useSingleFrame &&
           a.singleFrameTime == b.singleFrameTime;
}

} // namespace rocks::blend_test
