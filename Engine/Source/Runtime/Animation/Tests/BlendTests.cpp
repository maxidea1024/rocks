#include "BlendTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <TestSupport/NFailAllocator.h>

// 애니메이션 블렌드 에셋 시험이다(Docs/Design/AnimationBlend 3장, 8.2절): 기본값, 클립 목록, 검증
// 규칙마다 통과와 실패, 할당 실패, 패키지 왕복, 진단 이름.
using namespace rocks;
namespace animation_blend_tests_file {

using namespace rocks::blend_test;
using Issue = AnimationBlendIssue;

namespace {

// 규칙 하나를 어기는 변경과 기대하는 진단이다.
struct BrokenRule {
    bool (*apply)(BlendScene& scene) noexcept;
    Issue issue;
    uint32 index = AnimationBlendNoIndex;
    uint32 related = AnimationBlendNoIndex;
    AssetDiagnosticCode code = AssetDiagnosticCode::InvalidAnimationBlend;
};

// 필드에 값 하나를 넣는 규칙이다.
#define ROCKS_BLEND_RULE(statement)                                                                \
    [](BlendScene& s) noexcept {                                                                   \
        AnimationBlend& blend = *s.Blend();                                                        \
        statement;                                                                                 \
        return true;                                                                               \
    }

constexpr BrokenRule BrokenRules[] = {
    {[](BlendScene& s) noexcept {
         return s.SetSkeleton(s.blend.object, s.Blend(), ObjectHandle{});
     },
     Issue::MissingSkeleton, AnimationBlendNoIndex, AnimationBlendNoIndex,
     AssetDiagnosticCode::MissingDependency},
    {ROCKS_BLEND_RULE(blend.axes.Clear()), Issue::AxisCount},
    {[](BlendScene& s) noexcept {
         return s.Blend()->axes.TryPushBack(AnimationBlendAxis{}).IsOk();
     },
     Issue::AxisCount},
    {ROCKS_BLEND_RULE(blend.axes[1].min = blend.axes[1].max), Issue::AxisRange, 1},
    {ROCKS_BLEND_RULE(blend.axes[0].max = -1.0f), Issue::AxisRange, 0},
    {ROCKS_BLEND_RULE(blend.axes[0].min = ClipNaN()), Issue::AxisRange, 0},
    {ROCKS_BLEND_RULE(blend.axes[0].max = ClipInfinity()), Issue::AxisRange, 0},
    // 두 끝은 유한하지만 폭이 float를 넘는다.
    {ROCKS_BLEND_RULE(blend.axes[0].min = -3.0e38f; blend.axes[0].max = 3.0e38f), Issue::AxisRange,
     0},
    {ROCKS_BLEND_RULE(blend.axes[1].gridDivisions = 0), Issue::AxisGrid, 1},
    {ROCKS_BLEND_RULE(blend.axes[0].gridDivisions = AnimationBlendMaxGridDivisions + 1),
     Issue::AxisGrid, 0},
    {ROCKS_BLEND_RULE(blend.axes[0].smoothing =
                          static_cast<AnimationBlendSmoothing>(AnimationBlendSmoothingCount)),
     Issue::AxisSmoothing, 0},
    {ROCKS_BLEND_RULE(blend.axes[1].smoothingTime = -0.1f), Issue::AxisSmoothing, 1},
    {ROCKS_BLEND_RULE(blend.axes[1].dampingRatio = ClipNaN()), Issue::AxisSmoothing, 1},
    {ROCKS_BLEND_RULE(blend.axes[0].maxSpeed = ClipInfinity()), Issue::AxisSmoothing, 0},
    {[](BlendScene& s) noexcept {
         return asset_test::WithBorrow<AnimationBlend>(
             s.registry, s.blend.object, [&](AnimationBlend& value) noexcept {
                 return s.registry
                     .SetReferenceAt(s.registry.OwnerAccess(), s.blend.object, value.clips, 1,
                                     ObjectHandle{})
                     .IsOk();
             });
     },
     Issue::MissingClip, 1, AnimationBlendNoIndex, AssetDiagnosticCode::MissingDependency},
    {[](BlendScene& s) noexcept {
         return asset_test::WithBorrow<AnimationBlend>(
             s.registry, s.blend.object, [&](AnimationBlend& value) noexcept {
                 return s.registry
                     .AddReference(s.registry.OwnerAccess(), s.blend.object, value.clips,
                                   s.swing.object)
                     .IsOk();
             });
     },
     Issue::DuplicateClip, 2, 0},
    {[](BlendScene& s) noexcept {
         SceneAsset other;
         return s.Create<Skeleton>(0x81f0, other) &&
                s.SetSkeleton(s.recover.object, s.Clip(s.recover), other.object);
     },
     Issue::ClipSkeleton, 1},
    {[](BlendScene& s) noexcept {
         SceneAsset other;
         SceneAsset base;
         return s.Create<Skeleton>(0x81f2, other) && s.CreateClip(BasePackageId, 30, 1.0f, base) &&
                s.SetSkeleton(base.object, s.Clip(base), other.object) &&
                s.MakeAdditive(s.swing, AdditiveBasePose::RefPose, ObjectHandle{}) &&
                s.MakeAdditive(s.recover, AdditiveBasePose::Frame, base.object);
     },
     Issue::BaseClip, 1},
    {ROCKS_BLEND_RULE((void)blend; s.Clip(s.recover)->rateScale = 0.0f), Issue::ClipRate, 1},
    {ROCKS_BLEND_RULE((void)blend; s.Clip(s.swing)->rateScale = ClipNaN()), Issue::ClipRate, 0},
    {ROCKS_BLEND_RULE((void)blend; s.Clip(s.recover)->additive.type = AdditiveType::LocalSpace),
     Issue::ClipAdditiveType, 1},
    {ROCKS_BLEND_RULE(blend.samples.Clear()), Issue::NoSamples},
    {[](BlendScene& s) noexcept {
         return s.Blend()->samples.TryResize(AnimationBlendMaxSamples + 1).IsOk();
     },
     Issue::TooManySamples},
    {ROCKS_BLEND_RULE(blend.samples[2].clip = 2), Issue::SampleClip, 2},
    {ROCKS_BLEND_RULE(blend.samples[1].position.x = MaxSpeed + 1.0f), Issue::SamplePosition, 1},
    {ROCKS_BLEND_RULE(blend.samples[2].position.y = ClipNaN()), Issue::SamplePosition, 2},
    // 축이 하나면 y는 0이다.
    {[](BlendScene& s) noexcept { return s.Blend()->axes.TryRemoveAt(1).IsOk(); },
     Issue::SamplePosition, 2},
    {ROCKS_BLEND_RULE(blend.samples[2].position = Vec2(0.00005f, -0.00005f)),
     Issue::DuplicatePosition, 2, 0},
    // 값으로는 허용 오차를 넘지만 범위로 나누면 같은 자리다(0.001 ÷ 600, 0.001 ÷ 360).
    {ROCKS_BLEND_RULE(blend.samples[2].position = Vec2(0.001f, 0.001f)), Issue::DuplicatePosition,
     2, 0},
    {ROCKS_BLEND_RULE(blend.samples[1].rateScale = 0.0f), Issue::SampleRate, 1},
    {ROCKS_BLEND_RULE(blend.samples[0].rateScale = ClipInfinity()), Issue::SampleRate, 0},
    {ROCKS_BLEND_RULE(blend.samples[2].singleFrameTime = -0.01f), Issue::SampleFrameTime, 2},
    {ROCKS_BLEND_RULE(blend.samples[2].singleFrameTime = 1.001f), Issue::SampleFrameTime, 2},
    {ROCKS_BLEND_RULE(blend.samples[2].singleFrameTime = ClipNaN()), Issue::SampleFrameTime, 2},
    {ROCKS_BLEND_RULE(blend.samples[1].clip = 0), Issue::UnusedClip, 1},
    {ROCKS_BLEND_RULE(blend.diagonal =
                          static_cast<AnimationBlendDiagonal>(AnimationBlendDiagonalCount)),
     Issue::Diagonal},
    {ROCKS_BLEND_RULE(blend.rateAxis =
                          static_cast<AnimationBlendRateAxis>(AnimationBlendRateAxisCount)),
     Issue::RateAxis},
    {ROCKS_BLEND_RULE(blend.axes[0].wrapInput = true), Issue::RateAxis},
    // 둘째 축은 감싸는 축이다.
    {ROCKS_BLEND_RULE(blend.rateAxis = AnimationBlendRateAxis::Second), Issue::RateAxis},
    // 없는 축이다.
    {[](BlendScene& s) noexcept {
         s.Blend()->samples[2].position = Vec2(1.0f, 0.0f);
         s.Blend()->rateAxis = AnimationBlendRateAxis::Second;
         return s.Blend()->axes.TryRemoveAt(1).IsOk();
     },
     Issue::RateAxis},
    {ROCKS_BLEND_RULE(blend.weightSpeed = -1.0f), Issue::WeightSpeed},
    {ROCKS_BLEND_RULE(blend.weightSpeed = ClipNaN()), Issue::WeightSpeed},
    {ROCKS_BLEND_RULE(blend.boneWeightSpeeds[1].bone = Name{}), Issue::BoneWeightSpeed, 1},
    {ROCKS_BLEND_RULE(blend.boneWeightSpeeds[1].bone = s.N("HEAD")), Issue::BoneWeightSpeed, 1, 0},
    {ROCKS_BLEND_RULE(blend.boneWeightSpeeds[0].speed = -1.0f), Issue::BoneWeightSpeed, 0},
    // 두 가지 본별 속도를 함께 쓴다.
    {ROCKS_BLEND_RULE(blend.boneProfile = s.N("FastHead")), Issue::BoneProfile},
    {ROCKS_BLEND_RULE(blend.boneWeightSpeeds.Clear(); blend.boneProfile = s.N("Nowhere")),
     Issue::BoneProfile},
    {ROCKS_BLEND_RULE(blend.boneProfileSpeed = 1.0f), Issue::BoneProfileSpeed},
    {ROCKS_BLEND_RULE(blend.boneWeightSpeeds.Clear(); blend.boneProfile = s.N("FastHead");
                      blend.boneProfileSpeed = -1.0f),
     Issue::BoneProfileSpeed},
    {ROCKS_BLEND_RULE(blend.eventMode =
                          static_cast<AnimationBlendEventMode>(AnimationBlendEventModeCount)),
     Issue::EventMode},
};

#undef ROCKS_BLEND_RULE

} // namespace

// 새 블렌드: 축이 없고, InitializeAnimationBlend가 축을 한 번만 채운다.
TEST(AnimationBlend_Initialize) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    AnimationBlend blend(failing);
    CHECK(blend.axes.IsEmpty() && blend.samples.IsEmpty() && blend.clips.IsEmpty());
    CHECK(!blend.useGrid && blend.diagonal == AnimationBlendDiagonal::Tangential &&
          blend.rateAxis == AnimationBlendRateAxis::None && blend.weightSpeed == 0.0f &&
          blend.weightEaseInOut && !blend.meshSpaceBoneBlend && blend.loop && blend.markerSync &&
          !blend.matchMarkerPhases && blend.eventMode == AnimationBlendEventMode::HighestWeight);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(blend.previewMesh.IsNull() && blend.previewBaseClip.IsNull() && blend.analysis.IsEmpty());
    const AnimationBlendAnalysis analysis;
    CHECK(analysis.function == AnimationBlendAnalysisFunction::None &&
          analysis.axis == AnimationBlendAnalysisAxis::PlusX &&
          analysis.angle == AnimationBlendAnalysisAngle::Pitch && analysis.bone.IsNone() &&
          analysis.socket.IsNone() && analysis.space == AnimationBlendAnalysisSpace::Component &&
          analysis.startFraction == 0.0f && analysis.endFraction == 1.0f &&
          analysis.boneForward == AnimationBlendAnalysisAxis::PlusX &&
          analysis.boneRight == AnimationBlendAnalysisAxis::PlusY &&
          analysis.characterForward == AnimationBlendAnalysisAxis::PlusY &&
          analysis.characterUp == AnimationBlendAnalysisAxis::PlusZ &&
          analysis.yawFrom == AnimationBlendAnalysisYaw::AimDirection);
    CHECK(AnimationBlendSample().includeInAnalyzeAll);
#endif
    CHECK(InitializeAnimationBlend(blend, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(InitializeAnimationBlend(blend, AnimationBlendMaxAxes + 1).Error() ==
          ErrorCode::InvalidArgument);
    failing.FailOnAttempt(1);
    CHECK(InitializeAnimationBlend(blend, 1).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(blend.axes.IsEmpty());
    REQUIRE(InitializeAnimationBlend(blend, 1));
    REQUIRE(blend.axes.Size() == 1);
    const AnimationBlendAxis& axis = blend.axes[0];
    CHECK(axis.name.IsNone() && axis.min == 0.0f && axis.max == 100.0f && axis.gridDivisions == 4 &&
          !axis.wrapInput && axis.smoothing == AnimationBlendSmoothing::Spring &&
          axis.smoothingTime == 0.0f && axis.dampingRatio == 1.0f && axis.maxSpeed == 0.0f);
    CHECK(InitializeAnimationBlend(blend, 2).Error() == ErrorCode::AlreadyExists);
    CHECK(blend.axes.Size() == 1);
}

// 클립 목록: 같은 클립은 앞 번호를 돌려주고 늘지 않는다. null과 클립이 아닌 객체는 거부한다.
TEST(AnimationBlend_AddClip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    BlendScene scene(env, *env.source);
    REQUIRE(scene.ready);
    const ObjectAccessContext access = env.source->OwnerAccess();
    const ObjectHandle target = scene.blend.object;
    auto again = AddAnimationBlendClip(*env.source, access, target, scene.recover.object);
    REQUIRE(again);
    CHECK(again.Value() == 1 && scene.Blend()->clips.Size() == 2);
    CHECK(AddAnimationBlendClip(*env.source, access, target, ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(AddAnimationBlendClip(*env.source, access, target, scene.skeleton.object).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(AddAnimationBlendClip(*env.source, access, scene.composition.object, scene.swing.object)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(scene.Blend()->clips.Size() == 2);
}

// 클립 목록의 할당 실패: 목록은 그대로이고, 다시 부르면 더한다.
TEST(AnimationBlend_AddClipAllocationFailures) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    test::NFailAllocator failing(env.allocator);
    auto registry = MakeRegistry(env, failing, &env.names);
    REQUIRE(registry);
    ObjectRegistry& objects = *registry.Value();
    BlendScene scene(env, objects);
    REQUIRE(scene.ready);
    SceneAsset fresh;
    REQUIRE(scene.Create<AnimationBlend>(0x81f1, fresh));
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto added =
            AddAnimationBlendClip(objects, objects.OwnerAccess(), fresh.object, scene.swing.object);
        failing.DisableFailure();
        const AnimationBlend* value = asset_test::Pointer<AnimationBlend>(objects, fresh.object);
        REQUIRE(value != nullptr);
        if (added) {
            CHECK(added.Value() == 0 && value->clips.Size() == 1);
            break;
        }

        REQUIRE(added.Error() == ErrorCode::OutOfMemory && value->clips.IsEmpty());
        ++failures;
    }

    CHECK(failures >= 1);
}

// 검증: 정상 블렌드와 경계값은 통과한다.
TEST(AnimationBlend_ValidateAccepts) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    BlendScene scene(env, *env.source);
    REQUIRE(scene.ready);
    REQUIRE(scene.ValidateBlend());
    AnimationBlend& value = *scene.Blend();
    // 저장한 시간은 float라서 클립 끝을 조금 넘을 수 있다. 쓰지 않는 시간은 보지 않는다.
    value.samples[2].singleFrameTime = 1.00005f;
    CHECK(scene.ValidateBlend());
    value.samples[2].useSingleFrame = false;
    value.samples[2].singleFrameTime = 100.0f;
    CHECK(scene.ValidateBlend());
    // 눈금 상한은 격자로 보간할 때만이다.
    value.axes[0].gridDivisions = AnimationBlendMaxGridDivisions;
    CHECK(scene.ValidateBlend());
    value.useGrid = false;
    value.axes[0].gridDivisions = AnimationBlendMaxGridDivisions + 1;
    CHECK(scene.ValidateBlend());
    // 한 축에서만 가까운 두 표본은 다른 자리다. 감싸는 축의 두 끝에 표본을 하나씩 둘 수 있다.
    REQUIRE(value.samples.TryPushBack(BlendScene::Sample(1, 0.0f, -MaxAngle)));
    CHECK(scene.ValidateBlend());
    // 감싸지 않으면 둘째 축에도 속도를 맞출 수 있다.
    value.axes[1].wrapInput = false;
    value.rateAxis = AnimationBlendRateAxis::Second;
    CHECK(scene.ValidateBlend());
    value.rateAxis = AnimationBlendRateAxis::None;
    // 음수 배율이다.
    scene.Clip(scene.swing)->rateScale = -1.0f;
    CHECK(scene.ValidateBlend());
    // 프로필의 이름은 대소문자를 가리지 않고, 프로필에는 스켈레톤에 없는 본도 있을 수 있다.
    value.boneWeightSpeeds.Clear();
    value.boneProfile = scene.N("softspine");
    value.boneProfileSpeed = 8.0f;
    CHECK(scene.ValidateBlend());
    // 방식은 보지 않는다. UE 편집기는 BlendMask만 고르게 한다.
    for (BoneBlendProfile& profile : scene.SkeletonValue()->blendProfiles) {
        profile.mode = BoneBlendProfileMode::BlendMask;
    }

    CHECK(scene.ValidateBlend());
    // 가산 종류가 모두 같으면 조준 블렌드다. 기준 클립은 비어 있어도 된다.
    SceneAsset base;
    REQUIRE(scene.CreateClip(BasePackageId, 30, 1.0f, base) &&
            scene.MakeAdditive(scene.swing, AdditiveBasePose::Scaled, ObjectHandle{}) &&
            scene.MakeAdditive(scene.recover, AdditiveBasePose::Frame, base.object));
    CHECK(scene.ValidateBlend());
    // 축 하나다.
    REQUIRE(value.axes.TryRemoveAt(1) && value.clips.Size() == 2);
    value.samples.Clear();
    REQUIRE(value.samples.TryPushBack(BlendScene::Sample(0, 0.0f, 0.0f)) &&
            value.samples.TryPushBack(BlendScene::Sample(1, MaxSpeed, 0.0f)));
    CHECK(scene.ValidateBlend());
}

// 표본 수의 상한까지는 통과한다.
TEST(AnimationBlend_ValidateMaxSamples) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    BlendScene scene(env, *env.source);
    REQUIRE(scene.ready);
    AnimationBlend& value = *scene.Blend();
    value.samples.Clear();
    for (uint32 index = 0; index < AnimationBlendMaxSamples; ++index) {
        REQUIRE(value.samples.TryPushBack(
            BlendScene::Sample(index % 2, static_cast<float>(index), 0.0f)));
    }

    CHECK(scene.ValidateBlend());
}

// 검증: 규칙을 하나씩 어기면 그 규칙과 위치를 알린다.
TEST(AnimationBlend_ValidateRejects) {
    for (const BrokenRule& rule : BrokenRules) {
        asset_test::AssetEnv env;
        REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
        BlendScene scene(env, *env.source);
        REQUIRE(scene.ready && rule.apply(scene));
        AnimationBlendDiagnostic failure;
        auto valid = scene.ValidateBlend(&failure);
        CHECK(!valid && valid.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.error == ErrorCode::InvalidArgument && failure.code == rule.code);
        CHECK(StringView(AnimationBlendIssueName(failure.issue)) ==
              StringView(AnimationBlendIssueName(rule.issue)));
        CHECK(failure.index == rule.index && failure.related == rule.related);
        // 진단 인자가 없어도 같은 결과다.
        CHECK(!scene.ValidateBlend());
        // 원인 하나가 문제 여럿으로 보이지 않는다.
        Array<AnimationBlendDiagnostic> issues(env.allocator);
        REQUIRE(scene.CollectBlend(issues));
        REQUIRE(issues.Size() == 1);
        CHECK(issues[0].issue == rule.issue && issues[0].code == rule.code &&
              issues[0].index == rule.index && issues[0].related == rule.related);
    }
}

// 검증: 비어 있지 않지만 풀리지 않는 참조는 MissingDependency이고 원래 오류를 남긴다.
TEST(AnimationBlend_ValidateUnresolved) {
    struct Case {
        SceneAsset CompositionScene::* discarded;
        Issue issue;
        uint32 index;
    };

    constexpr Case Cases[] = {
        {&CompositionScene::skeleton, Issue::MissingSkeleton, AnimationBlendNoIndex},
        {&CompositionScene::recover, Issue::MissingClip, 1},
        // recover를 swing의 기준 클립으로도 쓴다. 앞 번호인 swing에서 먼저 걸린다.
        {&CompositionScene::recover, Issue::BaseClip, 0},
    };

    for (const Case& item : Cases) {
        asset_test::AssetEnv env;
        REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
        BlendScene scene(env, *env.source);
        REQUIRE(scene.ready);
        if (item.issue == Issue::BaseClip) {
            REQUIRE(
                scene.MakeAdditive(scene.swing, AdditiveBasePose::Scaled, scene.recover.object));
        }

        REQUIRE(env.source->Discard(env.source->OwnerAccess(), (scene.*item.discarded).package));
        AnimationBlendDiagnostic failure;
        CHECK(scene.ValidateBlend(&failure).Error() == ErrorCode::Destroyed);
        CHECK(failure.code == AssetDiagnosticCode::MissingDependency &&
              failure.error == ErrorCode::Destroyed);
        CHECK(failure.issue == item.issue && failure.index == item.index);
    }
}

// 모으기: 함께 있는 문제를 규칙의 차례대로 모두 돌려준다. 앞의 내용은 버린다.
TEST(AnimationBlend_CollectIssues) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    BlendScene scene(env, *env.source);
    REQUIRE(scene.ready);
    Array<AnimationBlendDiagnostic> issues(env.allocator);
    REQUIRE(issues.TryPushBack(AnimationBlendDiagnostic{}));
    REQUIRE(scene.CollectBlend(issues));
    CHECK(issues.IsEmpty());

    AnimationBlend& value = *scene.Blend();
    value.axes[0].gridDivisions = 0;
    value.axes[0].smoothingTime = -1.0f;
    value.axes[1].maxSpeed = ClipNaN();
    scene.Clip(scene.swing)->rateScale = 0.0f;
    scene.Clip(scene.recover)->additive.type = AdditiveType::LocalSpace;
    value.samples[1].position.x = MaxSpeed + 1.0f;
    value.samples[1].rateScale = 0.0f;
    value.samples[2].position = value.samples[0].position;
    value.samples[2].singleFrameTime = 2.0f;
    REQUIRE(value.samples.TryPushBack(BlendScene::Sample(7, 100.0f, 0.0f)));
    value.diagonal = static_cast<AnimationBlendDiagonal>(AnimationBlendDiagonalCount);
    value.weightSpeed = -1.0f;
    value.boneWeightSpeeds[0].speed = ClipNaN();
    value.boneWeightSpeeds[1].bone = Name{};
    value.boneProfileSpeed = 1.0f;
    value.eventMode = static_cast<AnimationBlendEventMode>(AnimationBlendEventModeCount);
    REQUIRE(scene.CollectBlend(issues));
    struct Expected {
        Issue issue;
        uint32 index = AnimationBlendNoIndex;
        uint32 related = AnimationBlendNoIndex;
    };

    constexpr Expected Table[] = {
        {Issue::AxisGrid, 0},
        {Issue::AxisSmoothing, 0},
        {Issue::AxisSmoothing, 1},
        {Issue::ClipRate, 0},
        {Issue::ClipAdditiveType, 1},
        {Issue::SamplePosition, 1},
        {Issue::SampleRate, 1},
        {Issue::DuplicatePosition, 2, 0},
        {Issue::SampleFrameTime, 2},
        {Issue::SampleClip, 3},
        {Issue::Diagonal},
        {Issue::WeightSpeed},
        {Issue::BoneWeightSpeed, 0},
        {Issue::BoneWeightSpeed, 1},
        {Issue::BoneProfileSpeed},
        {Issue::EventMode},
    };

    usize at = 0;
    for (const Expected& expected : Table) {
        REQUIRE(at < issues.Size());
        const AnimationBlendDiagnostic& found = issues[at++];
        CHECK(StringView(AnimationBlendIssueName(found.issue)) ==
              StringView(AnimationBlendIssueName(expected.issue)));
        CHECK(found.index == expected.index && found.related == expected.related);
    }

    CHECK(at == issues.Size());
}

// 모으기: 앞의 문제 때문에 뜻이 없는 검사는 하지 않는다.
TEST(AnimationBlend_CollectSkipsDependentIssues) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    BlendScene scene(env, *env.source);
    REQUIRE(scene.ready);
    AnimationBlend& value = *scene.Blend();
    Array<AnimationBlendDiagnostic> issues(env.allocator);

    // 같은 클립의 뒤의 번호만 써도 앞의 것은 쓴 것이다.
    REQUIRE(asset_test::WithBorrow<AnimationBlend>(
        *env.source, scene.blend.object, [&](AnimationBlend& target) noexcept {
            return env.source
                ->AddReference(env.source->OwnerAccess(), scene.blend.object, target.clips,
                               scene.recover.object)
                .IsOk();
        }));
    value.samples[1].clip = 2;
    REQUIRE(scene.CollectBlend(issues));
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].issue == Issue::DuplicateClip && issues[0].index == 2 &&
          issues[0].related == 1);
    REQUIRE(asset_test::WithBorrow<AnimationBlend>(
        *env.source, scene.blend.object, [&](AnimationBlend& target) noexcept {
            return env.source
                ->RemoveReferenceAt(env.source->OwnerAccess(), scene.blend.object, target.clips, 2)
                .IsOk();
        }));
    value.samples[1].clip = 1;

    // 범위가 틀린 축에서는 밖에 있다고 하지 않는다. 유한하지 않은 값과 같은 자리는 알린다. 다른
    // 축은 그대로 본다.
    value.axes[0].min = ClipInfinity();
    value.samples[0].position = Vec2(9000.0f, 0.0f);
    value.samples[1].position = Vec2(0.0f, MaxAngle + 1.0f);
    value.samples[2].position = Vec2(ClipNaN(), 0.0f);
    REQUIRE(value.samples.TryPushBack(BlendScene::Sample(0, 9000.0f, 0.0f)));
    REQUIRE(value.samples.TryPushBack(BlendScene::Sample(0, 9000.001f, 0.0f)));
    REQUIRE(scene.CollectBlend(issues));
    REQUIRE(issues.Size() == 4);
    CHECK(issues[0].issue == Issue::AxisRange && issues[0].index == 0);
    CHECK(issues[1].issue == Issue::SamplePosition && issues[1].index == 1);
    CHECK(issues[2].issue == Issue::SamplePosition && issues[2].index == 2);
    CHECK(issues[3].issue == Issue::DuplicatePosition && issues[3].index == 3 &&
          issues[3].related == 0);

    // 축의 수가 틀리면 위치와 속도를 맞출 축을 보지 않는다. 열거 밖의 값은 알린다.
    value.axes.Clear();
    REQUIRE(scene.CollectBlend(issues));
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].issue == Issue::AxisCount);
    value.rateAxis = static_cast<AnimationBlendRateAxis>(AnimationBlendRateAxisCount);
    REQUIRE(scene.CollectBlend(issues));
    REQUIRE(issues.Size() == 2);
    CHECK(issues[1].issue == Issue::RateAxis);

    // 클립을 읽지 못하면 그 길이와 비교하지 않는다. 유한하지 않은 시간은 틀리다. 스켈레톤이 없으면
    // 프로필을 찾지 않는다.
    value.rateAxis = AnimationBlendRateAxis::None;
    value.samples[1].useSingleFrame = true;
    value.samples[1].singleFrameTime = 100.0f;
    value.boneWeightSpeeds.Clear();
    value.boneProfile = scene.N("Nowhere");
    REQUIRE(env.source->Discard(env.source->OwnerAccess(), scene.recover.package));
    REQUIRE(scene.SetSkeleton(scene.blend.object, &value, ObjectHandle{}));
    REQUIRE(scene.CollectBlend(issues));
    REQUIRE(issues.Size() == 3);
    CHECK(issues[0].issue == Issue::MissingSkeleton && issues[1].issue == Issue::AxisCount &&
          issues[2].issue == Issue::MissingClip && issues[2].error == ErrorCode::Destroyed);
    value.samples[1].singleFrameTime = ClipInfinity();
    REQUIRE(scene.CollectBlend(issues));
    REQUIRE(issues.Size() == 4);
    CHECK(issues[3].issue == Issue::SampleFrameTime && issues[3].index == 1);
}

// 같은 자리: 값으로 가깝거나 범위로 나눠 가까우면 같다. 두 축이 다른 기준으로 가까운 것은 같지
// 않다.
TEST(AnimationBlend_SamePosition) {
    AnimationBlendAxis axes[2];
    axes[0].max = 600.0f;
    axes[1].max = 1.0f;
    const Span<const AnimationBlendAxis> both(axes);
    const Vec2 origin(0.0f, 0.0f);
    CHECK(IsSameAnimationBlendPosition(both, origin, Vec2(0.0001f, -0.0001f)));
    CHECK(IsSameAnimationBlendPosition(both, Vec2(0.005f, 0.0f), origin));
    CHECK(!IsSameAnimationBlendPosition(both, origin, Vec2(0.007f, 0.0f)));
    CHECK(!IsSameAnimationBlendPosition(both, origin, Vec2(0.005f, 0.00005f)));
    CHECK(!IsSameAnimationBlendPosition(both, origin, Vec2(ClipNaN(), 0.0f)));
    // 축이 하나면 y는 보지 않는다.
    CHECK(IsSameAnimationBlendPosition(both.Slice(0, 1), origin, Vec2(0.0f, 1.0f)));
    CHECK(!IsSameAnimationBlendPosition(both.Slice(0, 0), origin, origin));
    // 범위가 틀리면 나누지 않은 값만 본다.
    axes[0].max = ClipInfinity();
    CHECK(!HasUsableAnimationBlendRange(axes[0]) && HasUsableAnimationBlendRange(axes[1]));
    CHECK(!IsSameAnimationBlendPosition(both, origin, Vec2(0.005f, 0.0f)));
    CHECK(IsSameAnimationBlendPosition(both, origin, Vec2(0.0001f, 0.0f)));
}

// 모으기의 할당 실패: 그 오류이고 목록은 비어 있다.
TEST(AnimationBlend_CollectAllocationFailures) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    test::NFailAllocator failing(env.allocator);
    auto registry = MakeRegistry(env, failing, &env.names);
    REQUIRE(registry);
    BlendScene scene(env, *registry.Value());
    REQUIRE(scene.ready);
    scene.Blend()->axes[1].gridDivisions = 0;
    scene.Blend()->weightSpeed = -1.0f;
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        Array<AnimationBlendDiagnostic> issues(failing);
        failing.FailOnAttempt(attempt);
        auto collected = scene.CollectBlend(issues);
        failing.DisableFailure();
        if (collected) {
            CHECK(issues.Size() == 2 && issues[1].issue == Issue::WeightSpeed);
            break;
        }

        REQUIRE(collected.Error() == ErrorCode::OutOfMemory && issues.IsEmpty());
        ++failures;
    }

    // 클립 표와 결과 목록이다.
    CHECK(failures >= 2);
}

// 검증의 할당 실패: 모든 할당 위치에서 그 오류이고 진단 코드와 규칙은 None이다.
TEST(AnimationBlend_ValidateAllocationFailures) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    test::NFailAllocator failing(env.allocator);
    auto registry = MakeRegistry(env, failing, &env.names);
    REQUIRE(registry);
    BlendScene scene(env, *registry.Value());
    REQUIRE(scene.ready);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        AnimationBlendDiagnostic failure;
        auto valid = scene.ValidateBlend(&failure);
        failing.DisableFailure();
        if (valid) {
            break;
        }

        REQUIRE(valid.Error() == ErrorCode::OutOfMemory && failure.error == ErrorCode::OutOfMemory);
        CHECK(failure.code == AssetDiagnosticCode::None && failure.issue == Issue::None);
        ++failures;
    }

    // 클립 표다.
    CHECK(failures >= 1);
}

// 저장 → 로드: 다른 Registry에 함께 로드하면 필드가 같고 검증을 통과한다. 같은 에셋을 두 번 쓴
// byte는 같다. 규칙을 어긴 에셋도 저장은 된다.
TEST(AnimationBlend_PackageRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    BlendScene scene(env, *env.source);
    REQUIRE(scene.ready);
    scene.Blend()->boneProfile = scene.N("FastHead");
    scene.Blend()->boneProfileSpeed = 3.0f;
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(scene.FillEditorFields());
#endif
    const SceneAsset assets[] = {scene.skeleton, scene.swing, scene.recover, scene.blend};
    constexpr usize Count = 4;
    constexpr usize BlendAt = Count - 1;
    Array<uint8> files[Count] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                                 Array<uint8>(env.allocator), Array<uint8>(env.allocator)};
    for (usize at = 0; at < Count; ++at) {
        files[at] = asset_test::Write(env.allocator, *env.source, assets[at].package,
                                      asset_test::EditorOptions());
        REQUIRE(!files[at].IsEmpty());
    }

    const Array<uint8> again = asset_test::Write(env.allocator, *env.source, scene.blend.package,
                                                 asset_test::EditorOptions());
    CHECK(asset_test::SameBytes(files[BlendAt].View(), again.View()));

    RootRef<Object> roots[Count];
    ObjectHandle handles[Count];
    REQUIRE(
        asset_test::LoadAll(env, *env.target, files, PackageKind::Editor, nullptr, roots, handles));
    auto found = env.target->FindObject(env.target->OwnerAccess(), handles[BlendAt], StringView());
    REQUIRE(found);
    AnimationBlend* loaded = asset_test::Pointer<AnimationBlend>(*env.target, found.Value());
    REQUIRE(loaded != nullptr);
    const AnimationBlend& value = *scene.Blend();
    REQUIRE(loaded->clips.Size() == 2 && loaded->axes.Size() == 2 && loaded->samples.Size() == 3);
    const AnimationClip* recover =
        asset_test::Pointer<AnimationClip>(*env.target, loaded->clips[1]);
    REQUIRE(recover != nullptr);
    CHECK(recover->source.frameCount == 15 && recover->rateScale == 2.0f);
    CHECK(SameAxis(loaded->axes[0], value.axes[0]) && SameAxis(loaded->axes[1], value.axes[1]));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(loaded->axes[0].snapToGrid && !loaded->axes[1].snapToGrid);
    CHECK(loaded->samples[0].includeInAnalyzeAll && !loaded->samples[1].includeInAnalyzeAll);
    REQUIRE(loaded->analysis.Size() == 2);
    CHECK(SameAnalysis(loaded->analysis[0], value.analysis[0]) &&
          SameAnalysis(loaded->analysis[1], value.analysis[1]));
    CHECK(loaded->previewMesh.asset == asset_test::FixedId(PreviewMeshId) &&
          loaded->previewBaseClip.asset == asset_test::FixedId(RecoverPackageId));
#endif
    for (usize at = 0; at < loaded->samples.Size(); ++at) {
        CHECK(SameSample(loaded->samples[at], value.samples[at]));
    }

    REQUIRE(loaded->boneWeightSpeeds.Size() == 2);
    CHECK(loaded->boneWeightSpeeds[0].bone == scene.N("head") &&
          loaded->boneWeightSpeeds[0].speed == 4.0f &&
          loaded->boneWeightSpeeds[1].bone == scene.N("spine") &&
          loaded->boneWeightSpeeds[1].speed == 0.0f);
    CHECK(loaded->useGrid && loaded->diagonal == AnimationBlendDiagonal::Radial &&
          loaded->rateAxis == AnimationBlendRateAxis::First && loaded->weightSpeed == 2.0f &&
          !loaded->weightEaseInOut && loaded->boneProfile == scene.N("FastHead") &&
          loaded->boneProfileSpeed == 3.0f && loaded->meshSpaceBoneBlend);
    CHECK(!loaded->loop && !loaded->markerSync && loaded->matchMarkerPhases &&
          loaded->eventMode == AnimationBlendEventMode::AllSamples);

    // 두 가지 본별 속도를 함께 쓴 에셋이라 저장은 됐지만 거부한다. 고치면 통과한다.
    AnimationBlendDiagnostic failure;
    CHECK(!ValidateAnimationBlend(*env.target, env.target->OwnerAccess(), *loaded, &failure));
    CHECK(failure.issue == Issue::BoneProfile);
    loaded->boneWeightSpeeds.Clear();
    CHECK(ValidateAnimationBlend(*env.target, env.target->OwnerAccess(), *loaded));
}

// 진단 이름: 모든 규칙이 고유한 이름을 갖고 열거 밖은 "Unknown"이다. 위치는 detail로 옮긴다.
TEST(AnimationBlend_DiagnosticNames) {
    constexpr uint32 last = static_cast<uint32>(Issue::EventMode);
    for (uint32 index = 0; index <= last; ++index) {
        const StringView name(AnimationBlendIssueName(static_cast<Issue>(index)));
        CHECK(name != StringView("Unknown"));
        for (uint32 other = 0; other < index; ++other) {
            CHECK(name != StringView(AnimationBlendIssueName(static_cast<Issue>(other))));
        }
    }

    CHECK(StringView(AnimationBlendIssueName(static_cast<Issue>(last + 1))) ==
          StringView("Unknown"));
    AnimationBlendDiagnostic diagnostic;
    diagnostic.code = AssetDiagnosticCode::InvalidAnimationBlend;
    diagnostic.error = ErrorCode::InvalidArgument;
    diagnostic.index = 3;
    const AssetId asset = asset_test::FixedId(BlendPackageId);
    const AssetDiagnostic moved = ToAssetDiagnostic(diagnostic, asset);
    CHECK(moved.code == diagnostic.code && moved.error == diagnostic.error &&
          moved.asset == asset && moved.detail == 3);
    diagnostic.index = AnimationBlendNoIndex;
    CHECK(ToAssetDiagnostic(diagnostic, asset).detail == 0);
}

} // namespace animation_blend_tests_file
