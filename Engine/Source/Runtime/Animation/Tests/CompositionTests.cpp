#include "CompositionTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <TestSupport/NFailAllocator.h>

// 애니메이션 컴포지션 에셋 시험이다(Docs/Design/AnimationComposition 4장, 11.2절 — ACM1): 기본값,
// 클립 목록, 슬롯 그룹 찾기, 검증 규칙마다 통과·실패, 할당 실패, 패키지 왕복, 진단 이름.
using namespace rocks;
namespace animation_composition_tests_file {

using namespace rocks::composition_test;
using Issue = AnimationCompositionIssue;

namespace {

// 규칙 하나를 어기는 변경과 기대하는 진단이다.
struct BrokenRule {
    bool (*apply)(CompositionScene& scene) noexcept;
    Issue issue;
    uint32 index = AnimationCompositionNoIndex;
    uint32 related = AnimationCompositionNoIndex;
    ClipIssue clipIssue = ClipIssue::None;
    AssetDiagnosticCode code = AssetDiagnosticCode::InvalidAnimationComposition;
    // 문제를 모두 모았을 때의 수다. 하나를 고장 냈으면 하나여야 한다.
    uint32 issues = 1;
};

constexpr BrokenRule BrokenRules[] = {
    {[](CompositionScene& s) noexcept {
         return s.SetSkeleton(s.composition.object, s.Value(), ObjectHandle{});
     },
     Issue::MissingSkeleton, AnimationCompositionNoIndex, AnimationCompositionNoIndex,
     ClipIssue::None, AssetDiagnosticCode::MissingDependency},
    {[](CompositionScene& s) noexcept {
         return asset_test::WithBorrow<AnimationComposition>(
             s.registry, s.composition.object, [&](AnimationComposition& value) noexcept {
                 return s.registry
                     .SetReferenceAt(s.registry.OwnerAccess(), s.composition.object, value.clips, 1,
                                     ObjectHandle{})
                     .IsOk();
             });
     },
     Issue::MissingClip, 1, AnimationCompositionNoIndex, ClipIssue::None,
     AssetDiagnosticCode::MissingDependency},
    {[](CompositionScene& s) noexcept {
         return asset_test::WithBorrow<AnimationComposition>(
             s.registry, s.composition.object, [&](AnimationComposition& value) noexcept {
                 return s.registry
                     .AddReference(s.registry.OwnerAccess(), s.composition.object, value.clips,
                                   s.swing.object)
                     .IsOk();
             });
     },
     Issue::DuplicateClip, 2, 0},
    {[](CompositionScene& s) noexcept {
         SceneAsset other;
         return s.Create<Skeleton>(0x81f0, other) &&
                s.SetSkeleton(s.recover.object, s.Clip(s.recover), other.object);
     },
     Issue::ClipSkeleton, 1},
    {[](CompositionScene& s) noexcept {
         SceneAsset other;
         SceneAsset base;
         return s.Create<Skeleton>(0x81f2, other) && s.CreateClip(BasePackageId, 30, 1.0f, base) &&
                s.SetSkeleton(base.object, s.Clip(base), other.object) &&
                s.MakeAdditive(s.recover, AdditiveBasePose::Frame, base.object);
     },
     Issue::BaseClip, 1, AnimationCompositionNoIndex, ClipIssue::None,
     AssetDiagnosticCode::InvalidAnimationComposition, 2}, // 가산 종류도 섞인다
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks.Clear();
         return true;
     },
     Issue::NoSlotTracks},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[1].slot = s.N("LowerBody");
         return true;
     },
     Issue::UnknownSlot, 1},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[0].slot = Name{};
         return true;
     },
     Issue::UnknownSlot, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[1].slot = s.N("defaultslot"); // 이름은 대소문자를 가리지 않는다
         return true;
     },
     Issue::DuplicateSlot, 1, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[1].slot = s.N("Mouth"); // Face 그룹
         return true;
     },
     Issue::SlotGroup, 1},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[0].segments[1].clip = 2;
         return true;
     },
     Issue::SegmentClip, 0, 1, ClipIssue::None, AssetDiagnosticCode::InvalidAnimationComposition,
     2}, // 쓰이지 않는 클립이 남는다
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[1].segments[0].clipStartTime = -0.25f;
         return true;
     },
     Issue::SegmentRange, 1, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[1].segments[0].clipStartTime = 0.75f; // 길이 0
         return true;
     },
     Issue::SegmentRange, 1, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[0].segments[1].clipEndTime = 0.501f; // 클립은 0.5초
         return true;
     },
     Issue::SegmentRange, 0, 1},
    {[](CompositionScene& s) noexcept {
         // 끝은 허용 오차 안이지만 시작이 클립 끝(0.5초)을 넘어 남는 구간이 없다.
         s.Value()->slotTracks[0].segments[1].clipStartTime = 0.50002f;
         s.Value()->slotTracks[0].segments[1].clipEndTime = 0.50008f;
         return true;
     },
     Issue::SegmentRange, 0, 1, ClipIssue::None, AssetDiagnosticCode::InvalidAnimationComposition,
     3}, // 짧아져 섹션과 이벤트가 밖이다
    {[](CompositionScene& s) noexcept {
         s.Clip(s.recover)->source.frameCount = 0; // 길이가 0인 클립이다
         s.Value()->slotTracks[0].segments[1].clipEndTime = 0.00005f;
         return true;
     },
     Issue::SegmentRange, 0, 1, ClipIssue::None, AssetDiagnosticCode::InvalidAnimationComposition,
     3}, // 짧아져 섹션과 이벤트가 밖이다
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[0].segments[0].clipEndTime = ClipNaN();
         return true;
     },
     Issue::SegmentRange, 0, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[0].segments[0].clipStartTime = ClipNaN();
         return true;
     },
     Issue::SegmentRange, 0, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[0].segments[0].clipEndTime = ClipInfinity();
         return true;
     },
     Issue::SegmentRange, 0, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[0].segments[1].playRate = 0.0f;
         return true;
     },
     Issue::SegmentRate, 0, 1},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[0].segments[0].playRate = ClipInfinity();
         return true;
     },
     Issue::SegmentRate, 0, 0},
    {[](CompositionScene& s) noexcept {
         s.Clip(s.recover)->rateScale = 0.0f; // 클립이 나중에 바뀐 경우다
         return true;
     },
     Issue::SegmentRate, 0, 1},
    {[](CompositionScene& s) noexcept {
         s.Value()->slotTracks[1].segments[0].loopCount = 0;
         return true;
     },
     Issue::SegmentLoopCount, 1, 0},
    {[](CompositionScene& s) noexcept {
         s.Clip(s.recover)->additive.type = AdditiveType::LocalSpace;
         return true;
     },
     Issue::SegmentAdditiveType, 0, 1},
    {[](CompositionScene& s) noexcept {
         return s.Value()->slotTracks[0].segments.TryRemoveAt(1).IsOk();
     },
     Issue::UnusedClip, 1, AnimationCompositionNoIndex, ClipIssue::None,
     AssetDiagnosticCode::InvalidAnimationComposition, 3}, // 짧아져 섹션과 이벤트가 밖이다
    {[](CompositionScene& s) noexcept {
         // double로는 유한하지만 float를 넘는 길이다.
         s.Value()->slotTracks[0].segments[0].playRate = 2.0e-38f;
         s.Value()->slotTracks[0].segments[0].loopCount = 1000;
         return true;
     },
     Issue::Length},
    {[](CompositionScene& s) noexcept {
         // double로는 0보다 크지만 float에서 0이 되는 길이다.
         constexpr float Fast = 1.0e30f;
         s.Clip(s.swing)->rateScale = Fast;
         s.Clip(s.recover)->rateScale = Fast;
         for (AnimationCompositionSlotTrack& track : s.Value()->slotTracks) {
             for (AnimationCompositionSegment& segment : track.segments) {
                 segment.playRate = Fast;
             }
         }

         return true;
     },
     Issue::Length},
    {[](CompositionScene& s) noexcept {
         s.Value()->sections.Clear();
         return true;
     },
     Issue::NoSections},
    {[](CompositionScene& s) noexcept {
         s.Value()->sections[1].name = Name{};
         return true;
     },
     Issue::SectionName, 1, AnimationCompositionNoIndex, ClipIssue::None,
     AssetDiagnosticCode::InvalidAnimationComposition, 3}, // 연결 둘이 끊긴다
    {[](CompositionScene& s) noexcept {
         s.Value()->sections[2].name = s.N("loop");
         return true;
     },
     Issue::SectionName, 2, 1},
    {[](CompositionScene& s) noexcept {
         s.Value()->sections[0].startTime = 0.125f;
         return true;
     },
     Issue::SectionTime, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->sections[2].startTime = 0.5f; // 앞 섹션과 같은 시간
         return true;
     },
     Issue::SectionTime, 2},
    {[](CompositionScene& s) noexcept {
         s.Value()->sections[2].startTime = CompositionLength; // 길이와 같으면 빈 섹션이다
         return true;
     },
     Issue::SectionTime, 2},
    {[](CompositionScene& s) noexcept {
         s.Value()->sections[1].startTime = ClipNaN();
         return true;
     },
     Issue::SectionTime, 1},
    {[](CompositionScene& s) noexcept {
         // 길이가 double로는 1.5보다 조금 크고 float로 바꾸면 1.5다.
         constexpr float ClipEnd = 0.3f;
         constexpr uint32 Loops = 5;
         static_assert(static_cast<double>(ClipEnd) * Loops > 1.5 &&
                       static_cast<float>(static_cast<double>(ClipEnd) * Loops) == 1.5f);
         AnimationComposition& value = *s.Value();
         value.slotTracks[0].segments[0] = s.Segment(0, 0.0f, ClipEnd, 1.0f, Loops);
         value.sections[2].startTime = 1.5f;
         return value.slotTracks[0].segments.TryRemoveAt(1).IsOk() &&
                value.slotTracks[1].segments.TryPushBack(s.Segment(1, 0.0f, 0.5f, 1.0f, 1)).IsOk();
     },
     Issue::SectionTime, 2},
    {[](CompositionScene& s) noexcept {
         s.Value()->sections[0].nextSection = s.N("Finish");
         return true;
     },
     Issue::NextSection, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->events[1].time = 1.75f;
         return true;
     },
     Issue::Event, 1, AnimationCompositionNoIndex, ClipIssue::EventTime},
    {[](CompositionScene& s) noexcept {
         s.Value()->events[1].duration = 0.625f;
         return true;
     },
     Issue::Event, 1, AnimationCompositionNoIndex, ClipIssue::EventDuration},
    {[](CompositionScene& s) noexcept {
         s.Value()->events[0].triggerChance = -0.5f;
         return true;
     },
     Issue::Event, 0, AnimationCompositionNoIndex, ClipIssue::EventChance},
    {[](CompositionScene& s) noexcept {
         s.Value()->events[0].filterLod = -1;
         return true;
     },
     Issue::Event, 0, AnimationCompositionNoIndex, ClipIssue::EventFilter},
    {[](CompositionScene& s) noexcept {
         s.Value()->events[0].track = -1;
         return true;
     },
     Issue::Event, 0, AnimationCompositionNoIndex, ClipIssue::EventTrack},
    {[](CompositionScene& s) noexcept {
         s.Value()->events[1].time = 0.25f;
         return true;
     },
     Issue::Event, 1, 0, ClipIssue::EventOrder},
    {[](CompositionScene& s) noexcept {
         s.Value()->curves[0].name = Name{};
         return true;
     },
     Issue::Curve, 0, AnimationCompositionNoIndex, ClipIssue::InvalidCurveName},
    {[](CompositionScene& s) noexcept {
         s.Value()->curves[1].name = s.N("glow");
         return true;
     },
     Issue::Curve, 1, 0, ClipIssue::DuplicateCurve},
    {[](CompositionScene& s) noexcept {
         s.Value()->blendIn.time = -0.125f;
         return true;
     },
     Issue::BlendTime, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->blendOut.time = ClipNaN();
         return true;
     },
     Issue::BlendTime, 1},
    {[](CompositionScene& s) noexcept {
         s.Value()->blendIn.easing = static_cast<BlendEasing>(BlendEasingCount);
         return true;
     },
     Issue::BlendEasingRange, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->blendOut.mode = static_cast<CompositionBlendMode>(CompositionBlendModeCount);
         return true;
     },
     Issue::BlendModeRange, 1},
    {[](CompositionScene& s) noexcept { return s.SetCurve(s.Value()->blendOut, ObjectHandle{}); },
     Issue::BlendCurve, 1},
    {[](CompositionScene& s) noexcept {
         SceneAsset empty; // 키가 없는 커브
         return s.Create<FloatCurveAsset>(0x81f1, empty) &&
                s.SetCurve(s.Value()->blendOut, empty.object);
     },
     Issue::BlendCurve, 1},
    {[](CompositionScene& s) noexcept {
         s.Value()->blendIn.boneProfile = s.N("Missing");
         return true;
     },
     Issue::BlendProfile, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->blendIn.boneProfile = s.N("FastHead");
         s.Value()->blendOut.boneProfile = s.N("DefaultGroup"); // 프로필이 아닌 이름
         return true;
     },
     Issue::BlendProfile, 1},
    // 섞기 마스크는 컴포지션의 블렌드가 쓰지 못한다.
    {[](CompositionScene& s) noexcept {
         s.SkeletonValue()->blendProfiles[0].mode = BoneBlendProfileMode::BlendMask;
         s.Value()->blendIn.boneProfile = s.N("FastHead");
         return true;
     },
     Issue::BlendProfile, 0},
    {[](CompositionScene& s) noexcept {
         s.Value()->blendOutTriggerTime = ClipNaN();
         return true;
     },
     Issue::BlendOutTriggerTime},
    {[](CompositionScene& s) noexcept {
         s.Value()->rateScale = ClipInfinity();
         return true;
     },
     Issue::RateScale},
    {[](CompositionScene& s) noexcept {
         s.Value()->timeStretchCurve = s.N("Loop"); // 커브가 아닌 이름
         return true;
     },
     Issue::TimeStretchCurve},
    {[](CompositionScene& s) noexcept {
         s.Value()->syncGroup = s.N("Feet");
         s.Value()->syncSlot = s.N("Face"); // 스켈레톤에는 있어도 트랙이 없는 슬롯
         return true;
     },
     Issue::SyncSlot},
};

bool SameDiagnostic(const AnimationCompositionDiagnostic& left,
                    const AnimationCompositionDiagnostic& right) noexcept {
    return left.code == right.code && left.error == right.error && left.issue == right.issue &&
           left.clipIssue == right.clipIssue && left.index == right.index &&
           left.related == right.related;
}

} // namespace

// 기본값: 새 에셋은 비어 있어 검증이 거부하고, 채운 뒤에는 DefaultSlot 트랙과 0초 Default 섹션이
// 있다. 두 번 채우면 AlreadyExists다. 설정 기본값은 UE와 같다.
TEST(AnimationComposition_Defaults) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    CompositionScene scene(env, *env.source);
    REQUIRE(scene.ready);
    SceneAsset fresh;
    REQUIRE(scene.Create<AnimationComposition>(0x81f1, fresh));
    AnimationComposition* value =
        asset_test::Pointer<AnimationComposition>(*env.source, fresh.object);
    REQUIRE(value != nullptr);
    REQUIRE(scene.SetSkeleton(fresh.object, value, scene.skeleton.object));
    AnimationCompositionDiagnostic failure;
    CHECK(!ValidateAnimationComposition(*env.source, env.source->OwnerAccess(), *value, &failure));
    CHECK(failure.issue == Issue::NoSlotTracks);
    REQUIRE(InitializeAnimationComposition(*value, env.names));
    REQUIRE(value->slotTracks.Size() == 1 && value->sections.Size() == 1);
    CHECK(value->slotTracks[0].slot == scene.N("DefaultSlot") &&
          value->slotTracks[0].segments.IsEmpty());
    CHECK(value->sections[0].name == scene.N("Default") && value->sections[0].startTime == 0.0f &&
          value->sections[0].nextSection.IsNone());
    CHECK(value->blendIn.time == 0.25f && value->blendOut.time == 0.25f);
    CHECK(value->blendIn.easing == BlendEasing::Hermite &&
          value->blendOut.easing == BlendEasing::Hermite);
    CHECK(value->blendOutTriggerTime == -1.0f && value->autoBlendOut && value->rateScale == 1.0f);
    // 세그먼트가 없으면 길이가 0이다.
    CHECK(!ValidateAnimationComposition(*env.source, env.source->OwnerAccess(), *value, &failure));
    CHECK(failure.issue == Issue::Length);
    CHECK(InitializeAnimationComposition(*value, env.names).Error() == ErrorCode::AlreadyExists);
}

// 기본값 채우기의 할당 실패: 모든 할당 위치에서 트랙과 섹션이 빈 채로 남고, 다시 부르면 채운다.
TEST(AnimationComposition_InitializeAllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        NamePool names(failing);
        REQUIRE(names.Initialize());
        AnimationComposition composition(failing);
        failing.FailOnAttempt(attempt);
        auto initialized = InitializeAnimationComposition(composition, names);
        failing.DisableFailure();
        if (initialized) {
            break;
        }

        REQUIRE(initialized.Error() == ErrorCode::OutOfMemory);
        CHECK(composition.slotTracks.IsEmpty() && composition.sections.IsEmpty());
        CHECK(InitializeAnimationComposition(composition, names));
        ++failures;
    }

    // 이름, 트랙, 섹션이다.
    CHECK(failures >= 3);
}

// 클립 목록: 같은 클립은 앞 번호를 돌려주고 늘지 않는다. null과 클립이 아닌 객체는 거부한다.
TEST(AnimationComposition_AddClip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    CompositionScene scene(env, *env.source);
    REQUIRE(scene.ready);
    const ObjectAccessContext access = env.source->OwnerAccess();
    const ObjectHandle target = scene.composition.object;
    auto again = AddAnimationCompositionClip(*env.source, access, target, scene.recover.object);
    REQUIRE(again);
    CHECK(again.Value() == 1 && scene.Value()->clips.Size() == 2);
    CHECK(AddAnimationCompositionClip(*env.source, access, target, ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(AddAnimationCompositionClip(*env.source, access, target, scene.skeleton.object).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(scene.Value()->clips.Size() == 2);
}

// 클립 목록의 할당 실패: 목록은 그대로이고, 다시 부르면 더한다.
TEST(AnimationComposition_AddClipAllocationFailures) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    test::NFailAllocator failing(env.allocator);
    auto registry = MakeRegistry(env, failing, &env.names);
    REQUIRE(registry);
    ObjectRegistry& objects = *registry.Value();
    CompositionScene scene(env, objects);
    REQUIRE(scene.ready);
    SceneAsset fresh;
    REQUIRE(scene.Create<AnimationComposition>(0x81f1, fresh));
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto added = AddAnimationCompositionClip(objects, objects.OwnerAccess(), fresh.object,
                                                 scene.swing.object);
        failing.DisableFailure();
        const AnimationComposition* value =
            asset_test::Pointer<AnimationComposition>(objects, fresh.object);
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

// 슬롯 그룹: 적힌 슬롯은 그 그룹, DefaultSlot은 스켈레톤에 적혀 있지 않아도 DefaultGroup이다.
TEST(AnimationSlotGroup_Find) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    Skeleton skeleton(env.allocator);
    // 이름이 pool에 없을 때도 없는 슬롯이다.
    CHECK(FindAnimationSlotGroup(skeleton, env.names, Intern(env.names, "UpperBody")).Error() ==
          ErrorCode::NotFound);
    CHECK(FindAnimationSlotGroup(skeleton, env.names, Name{}).Error() == ErrorCode::NotFound);
    const Name slot = Intern(env.names, "DefaultSlot");
    auto implicit = FindAnimationSlotGroup(skeleton, env.names, slot);
    REQUIRE(implicit);
    CHECK(implicit.Value() == ImplicitAnimationSlotGroup);

    // 다른 이름의 그룹만 있으면 그대로 암시 그룹이고, DefaultGroup이 있으면 그 번호다.
    AnimationSlotGroup face(env.allocator);
    face.name = Intern(env.names, "Face");
    REQUIRE(face.slots.TryPushBack(Intern(env.names, "Mouth")));
    AnimationSlotGroup body(env.allocator);
    body.name = Intern(env.names, "DefaultGroup");
    REQUIRE(body.slots.TryPushBack(Intern(env.names, "UpperBody")));
    REQUIRE(skeleton.slotGroups.TryPushBack(Move(face)));
    auto still = FindAnimationSlotGroup(skeleton, env.names, slot);
    REQUIRE(still);
    CHECK(still.Value() == ImplicitAnimationSlotGroup);
    REQUIRE(skeleton.slotGroups.TryPushBack(Move(body)));
    auto listed = FindAnimationSlotGroup(skeleton, env.names, slot);
    auto upper = FindAnimationSlotGroup(skeleton, env.names, Intern(env.names, "UpperBody"));
    auto mouth = FindAnimationSlotGroup(skeleton, env.names, Intern(env.names, "mouth"));
    REQUIRE(listed && upper && mouth);
    CHECK(listed.Value() == 1 && upper.Value() == 1 && mouth.Value() == 0);

    // 스켈레톤이 DefaultSlot을 다른 그룹에 적었으면 그 그룹이다.
    REQUIRE(skeleton.slotGroups[0].slots.TryPushBack(slot));
    auto moved = FindAnimationSlotGroup(skeleton, env.names, slot);
    REQUIRE(moved);
    CHECK(moved.Value() == 0);
}

// 검증: 정상 컴포지션과 경계값(길이 끝의 이벤트, 허용 오차 안의 클립 끝)은 통과한다.
TEST(AnimationComposition_ValidateAccepts) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    CompositionScene scene(env, *env.source);
    REQUIRE(scene.ready);
    REQUIRE(scene.Validate());
    AnimationComposition& value = *scene.Value();
    value.slotTracks[0].segments[1].clipEndTime = 0.50005f;
    CHECK(scene.Validate());
    value.slotTracks[0].segments[1].clipEndTime = 0.5f;
    value.events[1].time = CompositionLength;
    value.events[1].duration = 0.0f;
    CHECK(scene.Validate());
    value.blendIn.time = 0.0f;
    value.rateScale = -1.0f;
    CHECK(scene.Validate());
    value.blendIn.boneProfile = scene.N("fasthead");
    value.blendOut.boneProfile = scene.N("SoftSpine");
    value.blendOut.mode = CompositionBlendMode::Inertial;
    value.timeStretchCurve = scene.N("heat");
    CHECK(scene.Validate());
    // 동기 그룹이 없으면 슬롯을 보지 않는다. 슬롯이 비었으면 첫 트랙이다.
    value.syncSlot = scene.N("Face");
    CHECK(scene.Validate());
    value.syncGroup = scene.N("Feet");
    CHECK(!scene.Validate());
    value.syncSlot = scene.N("UpperBody");
    CHECK(scene.Validate());
    value.syncSlot = Name();
    CHECK(scene.Validate());
    // 가산 종류가 모두 같은 클립은 한 트랙에 함께 놓을 수 있다.
    scene.Clip(scene.swing)->additive.type = AdditiveType::LocalSpace;
    scene.Clip(scene.recover)->additive.type = AdditiveType::LocalSpace;
    CHECK(scene.Validate());
    // 기준 클립은 비어 있어도 되고, 있으면 스켈레톤이 같아야 한다.
    REQUIRE(scene.MakeAdditive(scene.swing, AdditiveBasePose::Scaled, ObjectHandle{}));
    CHECK(scene.Validate());
    SceneAsset base;
    REQUIRE(scene.CreateClip(BasePackageId, 30, 1.0f, base) &&
            scene.MakeAdditive(scene.swing, AdditiveBasePose::Scaled, base.object));
    CHECK(scene.Validate());
    // 스켈레톤이 슬롯을 하나도 적지 않아도 DefaultSlot은 쓸 수 있다.
    scene.SkeletonValue()->slotGroups.Clear();
    REQUIRE(value.slotTracks.TryRemoveAt(1));
    CHECK(scene.Validate());
}

// 검증: 규칙을 하나씩 어기면 그 규칙과 위치를 알린다.
TEST(AnimationComposition_ValidateRejects) {
    for (const BrokenRule& rule : BrokenRules) {
        asset_test::AssetEnv env;
        REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
        CompositionScene scene(env, *env.source);
        REQUIRE(scene.ready);
        REQUIRE(rule.apply(scene));
        AnimationCompositionDiagnostic failure;
        auto valid = scene.Validate(&failure);
        CHECK(!valid && valid.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.error == ErrorCode::InvalidArgument && failure.code == rule.code);
        CHECK(StringView(AnimationCompositionIssueName(failure.issue)) ==
              StringView(AnimationCompositionIssueName(rule.issue)));
        CHECK(failure.index == rule.index && failure.related == rule.related);
        CHECK(failure.clipIssue == rule.clipIssue);
        // 진단 인자가 없어도 같은 결과다.
        CHECK(!scene.Validate());
        // 모으면 첫째가 같고, 원인 하나가 여러 문제로 보이지 않는다.
        Array<AnimationCompositionDiagnostic> issues(env.allocator);
        REQUIRE(scene.Collect(issues) && !issues.IsEmpty());
        CHECK(SameDiagnostic(issues[0], failure));
        CHECK(issues.Size() == rule.issues);
    }
}

// 검증: 비어 있지 않지만 풀리지 않는 참조는 MissingDependency이고 원래 오류를 남긴다. 이름 pool이
// 없는 Registry는 규칙 위반이 아니라 InvalidArgument다.
TEST(AnimationComposition_ValidateUnresolved) {
    struct Case {
        SceneAsset CompositionScene::* discarded;
        Issue issue;
        uint32 index;
    };

    constexpr Case Cases[] = {
        {&CompositionScene::skeleton, Issue::MissingSkeleton, AnimationCompositionNoIndex},
        {&CompositionScene::recover, Issue::MissingClip, 1},
        {&CompositionScene::curve, Issue::BlendCurve, 1},
    };

    for (const Case& item : Cases) {
        asset_test::AssetEnv env;
        REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
        CompositionScene scene(env, *env.source);
        REQUIRE(scene.ready);
        REQUIRE(env.source->Discard(env.source->OwnerAccess(), (scene.*item.discarded).package));
        AnimationCompositionDiagnostic failure;
        CHECK(scene.Validate(&failure).Error() == ErrorCode::Destroyed);
        CHECK(failure.code == AssetDiagnosticCode::MissingDependency &&
              failure.error == ErrorCode::Destroyed);
        CHECK(failure.issue == item.issue && failure.index == item.index);
    }

    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    CompositionScene scene(env, *env.source);
    REQUIRE(scene.ready);
    auto nameless = MakeRegistry(env, env.allocator, nullptr);
    REQUIRE(nameless);
    ObjectRegistry& objects = *nameless.Value();
    AnimationCompositionDiagnostic failure;
    CHECK(ValidateAnimationComposition(objects, objects.OwnerAccess(), *scene.Value(), &failure)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::None && failure.issue == Issue::None);
}

// 검증의 할당 실패: 모든 할당 위치에서 그 오류이고 진단 코드와 규칙은 None이다.
TEST(AnimationComposition_ValidateAllocationFailures) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    test::NFailAllocator failing(env.allocator);
    auto registry = MakeRegistry(env, failing, &env.names);
    REQUIRE(registry);
    CompositionScene scene(env, *registry.Value());
    REQUIRE(scene.ready);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        AnimationCompositionDiagnostic failure;
        auto valid = scene.Validate(&failure);
        failing.FailOnAttempt(0);
        if (valid) {
            break;
        }

        REQUIRE(valid.Error() == ErrorCode::OutOfMemory && failure.error == ErrorCode::OutOfMemory);
        CHECK(failure.code == AssetDiagnosticCode::None && failure.issue == Issue::None);
        ++failures;
    }

    // 클립 표와 커브 이름 표다.
    CHECK(failures >= 2);
}

// 모으기: 서로 다른 문제를 규칙의 차례로 모두 준다. 목록은 먼저 비우고, 정상이면 빈 목록이다.
TEST(AnimationComposition_CollectIssues) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    CompositionScene scene(env, *env.source);
    REQUIRE(scene.ready);
    Array<AnimationCompositionDiagnostic> issues(env.allocator);
    REQUIRE(issues.TryPushBack(AnimationCompositionDiagnostic{}));
    REQUIRE(scene.Collect(issues));
    CHECK(issues.IsEmpty());

    AnimationComposition& value = *scene.Value();
    value.slotTracks[0].segments[0].clipEndTime = 1.5f; // 클립은 1초다. 길이는 셀 수 있다.
    value.slotTracks[0].segments[1].playRate = 0.0f;
    value.slotTracks[0].segments[1].loopCount = 0;
    value.slotTracks[1].slot = scene.N("LowerBody");
    value.sections[1].name = value.sections[0].name;
    value.sections[2].startTime = ClipNaN();
    value.events[0].triggerChance = 2.0f;
    value.events[1].time = -1.0f;
    value.curves[0].name = Name{};
    value.blendIn.time = -1.0f;
    value.blendOut.boneProfile = scene.N("Missing");
    value.rateScale = ClipNaN();
    REQUIRE(scene.Collect(issues));
    struct Expected {
        Issue issue;
        uint32 index;
        uint32 related = AnimationCompositionNoIndex;
        ClipIssue clipIssue = ClipIssue::None;
    };

    constexpr uint32 None = AnimationCompositionNoIndex;
    constexpr Expected Table[] = {
        {Issue::SegmentRange, 0, 0},
        {Issue::SegmentRate, 0, 1},
        {Issue::SegmentLoopCount, 0, 1},
        {Issue::UnknownSlot, 1},
        {Issue::SectionName, 1, 0},
        {Issue::SectionTime, 2},
        {Issue::NextSection, 0},
        {Issue::NextSection, 1},
        {Issue::Event, 0, None, ClipIssue::EventChance},
        {Issue::Event, 1, None, ClipIssue::EventTime},
        {Issue::Event, 1, 0, ClipIssue::EventOrder},
        {Issue::Curve, 0, None, ClipIssue::InvalidCurveName},
        {Issue::BlendTime, 0},
        {Issue::BlendProfile, 1},
        {Issue::RateScale, None},
    };

    usize at = 0;
    for (const Expected& expected : Table) {
        REQUIRE(at < issues.Size());
        const AnimationCompositionDiagnostic& found = issues[at++];
        CHECK(StringView(AnimationCompositionIssueName(found.issue)) ==
              StringView(AnimationCompositionIssueName(expected.issue)));
        CHECK(found.index == expected.index && found.related == expected.related &&
              found.clipIssue == expected.clipIssue);
    }

    CHECK(at == issues.Size());
}

// 모으기: 앞의 문제 때문에 뜻이 없는 검사는 하지 않는다. 클립을 읽지 못하면 그 클립의 길이나 섹션이
// 길이 안인지를 말하지 않고, 스켈레톤이 없으면 슬롯과 프로필을 말하지 않는다.
TEST(AnimationComposition_CollectSkipsDependentIssues) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    CompositionScene scene(env, *env.source);
    REQUIRE(scene.ready);
    AnimationComposition& value = *scene.Value();
    value.slotTracks[0].segments[1].clipEndTime = 100.0f;
    value.sections[2].startTime = 50.0f;
    value.events[1].time = 60.0f;
    const ObjectAccessContext access = env.source->OwnerAccess();
    REQUIRE(env.source->Discard(access, scene.recover.package));
    Array<AnimationCompositionDiagnostic> issues(env.allocator);
    REQUIRE(scene.Collect(issues));
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].issue == Issue::MissingClip && issues[0].index == 1 &&
          issues[0].error == ErrorCode::Destroyed);

    // 유한하지 않은 시간은 길이를 몰라도 틀리다.
    value.slotTracks[0].segments[1].clipEndTime = ClipInfinity();
    value.sections[2].startTime = ClipInfinity();
    value.events[1].time = ClipInfinity();
    REQUIRE(scene.Collect(issues));
    REQUIRE(issues.Size() == 4);
    CHECK(issues[1].issue == Issue::SegmentRange && issues[2].issue == Issue::SectionTime &&
          issues[3].issue == Issue::Event && issues[3].clipIssue == ClipIssue::EventTime);

    REQUIRE(scene.SetSkeleton(scene.composition.object, &value, ObjectHandle{}));
    value.slotTracks[1].slot = scene.N("LowerBody");
    value.blendIn.boneProfile = scene.N("Missing");
    REQUIRE(scene.Collect(issues));
    REQUIRE(issues.Size() == 5);
    CHECK(issues[0].issue == Issue::MissingSkeleton && issues[1].issue == Issue::MissingClip);
}

// 모으기: 트랙이 없으면 동기 슬롯을 따로 말하지 않고, 같은 클립의 뒤의 번호만 써도 앞의 것은 쓴
// 것이다.
TEST(AnimationComposition_CollectCountsCausesOnce) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    CompositionScene scene(env, *env.source);
    REQUIRE(scene.ready);
    AnimationComposition& value = *scene.Value();
    Array<AnimationCompositionDiagnostic> issues(env.allocator);
    REQUIRE(value.clips.Size() == 2);
    REQUIRE(asset_test::WithBorrow<AnimationComposition>(
        *env.source, scene.composition.object, [&](AnimationComposition& target) noexcept {
            return env.source
                ->AddReference(env.source->OwnerAccess(), scene.composition.object, target.clips,
                               scene.recover.object)
                .IsOk();
        }));
    for (AnimationCompositionSlotTrack& track : value.slotTracks) {
        for (AnimationCompositionSegment& segment : track.segments) {
            segment.clip = segment.clip == 1 ? 2 : segment.clip;
        }
    }

    REQUIRE(scene.Collect(issues));
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].issue == Issue::DuplicateClip && issues[0].index == 2 &&
          issues[0].related == 1);

    value.syncGroup = scene.N("Feet");
    value.syncSlot = scene.N("UpperBody");
    value.slotTracks.Clear();
    REQUIRE(scene.Collect(issues));
    REQUIRE(issues.Size() == 2);
    CHECK(issues[1].issue == Issue::NoSlotTracks);
}

// 모으기의 할당 실패: 그 오류이고 목록은 비어 있다.
TEST(AnimationComposition_CollectAllocationFailures) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    test::NFailAllocator failing(env.allocator);
    auto registry = MakeRegistry(env, failing, &env.names);
    REQUIRE(registry);
    CompositionScene scene(env, *registry.Value());
    REQUIRE(scene.ready);
    scene.Value()->events[0].filterLod = -1;
    scene.Value()->curves[1].name = scene.N("Glow");
    scene.Value()->rateScale = ClipNaN();
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        Array<AnimationCompositionDiagnostic> issues(failing);
        failing.FailOnAttempt(attempt);
        auto collected = scene.Collect(issues);
        failing.DisableFailure();
        if (collected) {
            CHECK(issues.Size() == 3 && issues[1].clipIssue == ClipIssue::DuplicateCurve);
            break;
        }

        REQUIRE(collected.Error() == ErrorCode::OutOfMemory && issues.IsEmpty());
        ++failures;
    }

    // 클립 표, 이벤트와 커브의 임시 목록, 커브 이름 표, 결과 목록이다.
    CHECK(failures >= 5);
}

// 저장 → 로드: 다섯 패키지를 쓰고 다른 Registry에 함께 로드하면 필드가 같고 검증을 통과한다. 같은
// 에셋을 두 번 쓴 byte는 같다. 규칙을 어긴 에셋도 저장은 된다(ACD8).
TEST(AnimationComposition_PackageRoundTrip) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    CompositionScene scene(env, *env.source);
    REQUIRE(scene.ready);
    scene.Value()->timeStretchCurve = scene.N("Heat");
    scene.Value()->syncGroup = scene.N("Feet");
    scene.Value()->syncSlot = scene.N("UpperBody");
#if ROCKS_WITH_EDITOR_DATA
    // 없는 에셋을 가리켜도 저장하고 읽는다.
    constexpr uint64 PreviewMeshId = 0x8106;
    REQUIRE(scene.Value()->previewMesh.TryAssign(asset_test::FixedId(PreviewMeshId), StringView()));
    scene.Value()->sections[1].linkMethod = AnimationLinkMethod::Proportional;
    scene.Value()->sections[1].linkSlot = scene.N("UpperBody");
    scene.Value()->events[0].linkMethod = AnimationLinkMethod::Relative;
    scene.Value()->events[0].linkSlot = scene.N("UpperBody");
#endif
    const SceneAsset assets[] = {scene.skeleton, scene.swing, scene.recover, scene.curve,
                                 scene.composition};
    constexpr usize Count = 5;
    constexpr usize CompositionAt = Count - 1;
    Array<uint8> files[Count] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                                 Array<uint8>(env.allocator), Array<uint8>(env.allocator),
                                 Array<uint8>(env.allocator)};
    for (usize at = 0; at < Count; ++at) {
        files[at] = asset_test::Write(env.allocator, *env.source, assets[at].package,
                                      asset_test::EditorOptions());
        REQUIRE(!files[at].IsEmpty());
    }

    const Array<uint8> again = asset_test::Write(
        env.allocator, *env.source, scene.composition.package, asset_test::EditorOptions());
    CHECK(asset_test::SameBytes(files[CompositionAt].View(), again.View()));

    RootRef<Object> roots[Count];
    ObjectHandle handles[Count];
    REQUIRE(
        asset_test::LoadAll(env, *env.target, files, PackageKind::Editor, nullptr, roots, handles));
    auto found =
        env.target->FindObject(env.target->OwnerAccess(), handles[CompositionAt], StringView());
    REQUIRE(found);
    const AnimationComposition* loaded =
        asset_test::Pointer<AnimationComposition>(*env.target, found.Value());
    REQUIRE(loaded != nullptr);
    AnimationCompositionDiagnostic failure;
    CHECK(ValidateAnimationComposition(*env.target, env.target->OwnerAccess(), *loaded, &failure));

    const AnimationComposition& value = *scene.Value();
    REQUIRE(loaded->clips.Size() == 2 && loaded->slotTracks.Size() == 2);
    const AnimationClip* recover =
        asset_test::Pointer<AnimationClip>(*env.target, loaded->clips[1]);
    REQUIRE(recover != nullptr);
    CHECK(recover->source.frameCount == 15 && recover->rateScale == 2.0f);
    for (usize track = 0; track < loaded->slotTracks.Size(); ++track) {
        const AnimationCompositionSlotTrack& a = value.slotTracks[track];
        const AnimationCompositionSlotTrack& b = loaded->slotTracks[track];
        REQUIRE(a.slot == b.slot && a.segments.Size() == b.segments.Size());
        for (usize at = 0; at < a.segments.Size(); ++at) {
            CHECK(a.segments[at].clip == b.segments[at].clip &&
                  a.segments[at].clipStartTime == b.segments[at].clipStartTime &&
                  a.segments[at].clipEndTime == b.segments[at].clipEndTime &&
                  a.segments[at].playRate == b.segments[at].playRate &&
                  a.segments[at].loopCount == b.segments[at].loopCount);
        }
    }

    REQUIRE(loaded->sections.Size() == value.sections.Size());
    for (usize at = 0; at < loaded->sections.Size(); ++at) {
        CHECK(loaded->sections[at].name == value.sections[at].name &&
              loaded->sections[at].startTime == value.sections[at].startTime &&
              loaded->sections[at].nextSection == value.sections[at].nextSection);
    }

    REQUIRE(loaded->events.Size() == 2 && loaded->curves.Size() == 2);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(loaded->previewMesh.asset == asset_test::FixedId(PreviewMeshId));
    CHECK(loaded->sections[0].linkMethod == AnimationLinkMethod::Absolute &&
          loaded->sections[0].linkSlot.IsNone() &&
          loaded->sections[1].linkMethod == AnimationLinkMethod::Proportional &&
          loaded->sections[1].linkSlot == scene.N("UpperBody"));
    CHECK(loaded->events[0].linkMethod == AnimationLinkMethod::Relative &&
          loaded->events[0].linkSlot == scene.N("UpperBody") &&
          loaded->events[1].linkMethod == AnimationLinkMethod::Absolute);
#endif
    CHECK(loaded->events[0].immediate && !loaded->events[1].immediate &&
          loaded->events[1].duration == 0.5f);
    CHECK(SameCurve(loaded->curves[0], value.curves[0]) &&
          SameCurve(loaded->curves[1], value.curves[1]));
    CHECK(loaded->blendIn.time == 0.125f && loaded->blendIn.easing == BlendEasing::Linear &&
          loaded->blendIn.customCurve.Handle().IsNull());
    CHECK(loaded->blendOut.time == 0.5f && loaded->blendOut.easing == BlendEasing::Custom);
    const FloatCurveAsset* curve =
        asset_test::Pointer<FloatCurveAsset>(*env.target, loaded->blendOut.customCurve.Handle());
    REQUIRE(curve != nullptr);
    CHECK(curve->Evaluate(1.0f) == 1.0f);
    CHECK(loaded->blendOutTriggerTime == 0.75f && !loaded->autoBlendOut &&
          loaded->rateScale == 1.5f && loaded->timeStretchCurve == scene.N("Heat") &&
          loaded->syncGroup == scene.N("Feet") && loaded->syncSlot == scene.N("UpperBody"));

    // 만들다 만 에셋도 저장된다.
    scene.Value()->sections.Clear();
    REQUIRE(!scene.Validate());
    CHECK(!asset_test::Write(env.allocator, *env.source, scene.composition.package,
                             asset_test::EditorOptions())
               .IsEmpty());
}

// 진단 이름: 모든 규칙이 고유한 이름을 갖고 열거 밖은 "Unknown"이다. 위치는 detail로 옮긴다.
TEST(AnimationComposition_DiagnosticNames) {
    constexpr uint32 last = static_cast<uint32>(Issue::SyncSlot);
    for (uint32 index = 0; index <= last; ++index) {
        const StringView name(AnimationCompositionIssueName(static_cast<Issue>(index)));
        CHECK(name != StringView("Unknown"));
        for (uint32 other = 0; other < index; ++other) {
            CHECK(name != StringView(AnimationCompositionIssueName(static_cast<Issue>(other))));
        }
    }

    CHECK(StringView(AnimationCompositionIssueName(static_cast<Issue>(last + 1))) ==
          StringView("Unknown"));
    CHECK(StringView(ClipIssueName(ClipIssue::ImmediateEvent)) == StringView("ImmediateEvent"));
    AnimationCompositionDiagnostic diagnostic;
    diagnostic.code = AssetDiagnosticCode::InvalidAnimationComposition;
    diagnostic.error = ErrorCode::InvalidArgument;
    diagnostic.index = 3;
    const AssetId asset = asset_test::FixedId(0x8104);
    const AssetDiagnostic moved = ToAssetDiagnostic(diagnostic, asset);
    CHECK(moved.code == diagnostic.code && moved.error == diagnostic.error &&
          moved.asset == asset && moved.detail == 3);
    diagnostic.index = AnimationCompositionNoIndex;
    CHECK(ToAssetDiagnostic(diagnostic, asset).detail == 0);
}

} // namespace animation_composition_tests_file
