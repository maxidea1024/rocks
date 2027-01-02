#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ChildCompositionTestSupport.h"

#include <Animation/Tests/EventSettingsTestSupport.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 파생 컴포지션을 부모와 합치는 계산의 시험이다(Docs/Design/AnimationComposition 14.2·14.4절).
using namespace rocks;
namespace child_animation_composition_tests_file {

using namespace rocks::child_composition_test;
using Issue = AnimationCompositionIssue;

namespace {

// 클립의 배율이다.
float RateOf(ObjectRegistry& registry, ObjectHandle clip) noexcept {
    return asset_test::Pointer<AnimationClip>(registry, clip)->rateScale;
}

// 두 컴포지션의 세그먼트가 모두 같은 길이인지다.
bool HasSameLengths(ObjectRegistry& registry, const AnimationComposition& a,
                    const AnimationComposition& b) noexcept {
    constexpr double Tolerance = 1.0e-5;
    bool isSame = a.slotTracks.Size() == b.slotTracks.Size();
    for (usize track = 0; isSame && track < a.slotTracks.Size(); ++track) {
        const auto& left = a.slotTracks[track].segments;
        const auto& right = b.slotTracks[track].segments;
        isSame = left.Size() == right.Size();
        for (usize at = 0; isSame && at < left.Size(); ++at) {
            const double before = AnimationCompositionSegmentLength(
                left[at], RateOf(registry, a.clips.View()[left[at].clip]));
            const double after = AnimationCompositionSegmentLength(
                right[at], RateOf(registry, b.clips.View()[right[at].clip]));
            isSame = math::Abs(before - after) < Tolerance;
        }
    }

    return isSame;
}

// 이름이 name인 필드만 견준다.
struct FieldComparer {
    template <class T>
    void Field(StringView field, const T& value) noexcept {
        if (field == name) {
            all.Field(field, value);
        }
    }

    StringView name;
    ContentComparer<AnimationComposition> all;
};

bool HasSameField(const AnimationComposition& a, const AnimationComposition& b,
                  StringView name) noexcept {
    FieldComparer comparer{name, {a, b}};
    GeneratedType<AnimationComposition>::VisitFields(a, comparer);
    return comparer.all.count == 1 && comparer.all.different.IsEmpty();
}

} // namespace

// 바꾼 클립이 없으면 부모와 모든 필드가 같다. 필드를 더하고 복사하지 않으면 여기에서 걸린다.
TEST(ChildComposition_CopiesEveryField) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules));
    ChildScene rig(env);
    REQUIRE(rig.ready);
    CompositionScene& scene = rig.scene;
    AnimationComposition& parent = *scene.Value();
    REQUIRE(event_settings_test::RegisterSettings(env.modules) &&
            event_settings_test::AddAim(env.types, rig.registry.ObjectAllocator(), parent.events[1],
                                        scene.N("Door")));
    REQUIRE(parent.eventTracks.TryPushBack(scene.N("First")) &&
            parent.eventTracks.TryPushBack(scene.N("Second")));
    parent.sections[1].linkMethod = AnimationLinkMethod::Proportional;
    parent.sections[1].linkSlot = scene.N("UpperBody");
    parent.blendIn.mode = CompositionBlendMode::Inertial;
    parent.blendIn.boneProfile = scene.N("FastArms");
    parent.timeStretchCurve = scene.N("Glow");
    parent.syncGroup = scene.N("Locomotion");
    parent.syncSlot = scene.N("UpperBody");
    REQUIRE(scene.SetCurve(parent.blendIn, scene.curve.object));

    // 견주는 값이 새 객체의 값이면 복사하지 않아도 같다.
    SceneAsset fresh;
    REQUIRE(scene.Create<AnimationComposition>(OtherPackageId, fresh));
    const AnimationComposition& blank =
        *asset_test::Pointer<AnimationComposition>(rig.registry, fresh.object);
    for (const FieldSchema& field : GeneratedType<AnimationComposition>::Schema().fields) {
        const StringView name(field.name.Data(), field.name.Size());
        CHECK(IsOwnField(name) || !HasSameField(parent, blank, name));
    }

    REQUIRE(rig.Child()->previewMesh.TryAssign(asset_test::FixedId(0x8106), StringView()));
    uint32 reads = 0;
    REQUIRE(rig.Read([&](const AnimationComposition& merged) noexcept {
        ++reads;
        CHECK(DifferentField(parent, merged) == StringView());
        CHECK(merged.skeleton.Handle() == scene.skeleton.object);
        CHECK(!IsChildAnimationComposition(merged) && merged.substitutions.IsEmpty() &&
              merged.previewMesh.IsNull());
        CHECK(event_settings_test::HasAim(merged.events[1].settings, scene.N("Door")) &&
              merged.events[1].settings.Get<event_settings_test::AimEventSettings>() !=
                  parent.events[1].settings.Get<event_settings_test::AimEventSettings>());
    }));
    CHECK(reads == 1 && rig.issues.IsEmpty());

    // 자식은 그대로 비어 있다. 자신에게 합친 뒤 되돌려도 같다.
    CHECK(rig.Child()->slotTracks.IsEmpty() && rig.Child()->clips.IsEmpty());
    const ObjectAccessContext access = rig.registry.OwnerAccess();
    REQUIRE(MergeChildAnimationComposition(rig.registry, access, rig.child.object, rig.child.object,
                                           rig.issues));
    CHECK(DifferentField(parent, *rig.Child()) == StringView());
    CHECK(rig.Child()->Id() == asset_test::FixedId(ChildPackageId));
    CHECK(rig.Child()->parent.Handle() == scene.composition.object &&
          !rig.Child()->previewMesh.IsNull());
    REQUIRE(ClearMergedAnimationComposition(rig.registry, access, rig.child.object));
    REQUIRE(scene.SetSkeleton(fresh.object,
                              asset_test::Pointer<AnimationComposition>(rig.registry, fresh.object),
                              scene.skeleton.object));
    CHECK(DifferentField(blank, *rig.Child()) == StringView());
    CHECK(rig.Child()->parent.Handle() == scene.composition.object);

    // 부모가 없으면 자신을 그대로 읽는다.
    REQUIRE(ReadMergedAnimationComposition(rig.registry, access, scene.composition.object,
                                           AnimationCompositionReader::CreateLambda(
                                               [&](const AnimationComposition& value) noexcept {
                                                   CHECK(&value == &parent);
                                                   return Result<void>::Failure(
                                                       ErrorCode::Cancelled);
                                               }))
                .Error() == ErrorCode::Cancelled);
}

// 길이와 배율이 다른 클립으로 바꿔도 세그먼트의 길이와 나머지가 그대로다.
TEST(ChildComposition_KeepsTheTimeline) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules));
    ChildScene rig(env);
    REQUIRE(rig.ready && rig.Replace(rig.scene.swing, rig.heavy.object) &&
            rig.Replace(rig.scene.recover, rig.quick.object));
    const AnimationComposition& parent = *rig.scene.Value();
    REQUIRE(rig.Read([&](const AnimationComposition& merged) noexcept {
        REQUIRE(merged.clips.Size() == 2 && merged.clips.View()[0] == rig.heavy.object &&
                merged.clips.View()[1] == rig.quick.object);
        CHECK(HasSameLengths(rig.registry, parent, merged));
        const auto& base = merged.slotTracks[0].segments;
        const auto& upper = merged.slotTracks[1].segments;
        // swing 1초(배율 1)가 heavy 2초(배율 −0.5)가 된다.
        CHECK(base[0].clipStartTime == 0.0f && base[0].clipEndTime == 2.0f &&
              base[0].playRate == 4.0f);
        // recover 0.5초(배율 2)가 quick 0.1초(배율 4)가 된다. 거꾸로 두 번 도는 것은 그대로다.
        CHECK(base[1].clipEndTime == static_cast<float>(0.1) && base[1].loopCount == 2 &&
              math::Abs(base[1].playRate + 0.1f) < 1.0e-6f);
        CHECK(upper[0].clipStartTime == 0.5f && upper[0].clipEndTime == 1.5f &&
              upper[0].playRate == 2.0f);
        CHECK(merged.sections.Size() == parent.sections.Size() &&
              merged.sections[2].startTime == parent.sections[2].startTime &&
              merged.events[1].time == parent.events[1].time);
        CHECK(ValidateAnimationComposition(rig.registry, rig.registry.OwnerAccess(), merged));
    }));
    CHECK(rig.issues.IsEmpty());
}

// 부모의 끝이 허용 오차만큼 클립을 넘어도, 훨씬 긴 클립으로 바꾼 결과는 넘지 않는다.
TEST(ChildComposition_ClampsTheEnd) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules));
    ChildScene rig(env);
    REQUIRE(rig.ready && rig.Replace(rig.scene.swing, rig.heavy.object));
    constexpr uint32 LongFrames = 30 * 300;
    rig.scene.Clip(rig.heavy)->source.frameCount = LongFrames;
    rig.scene.Value()->slotTracks[0].segments[0].clipEndTime = 1.00008f;
    REQUIRE(rig.scene.Validate());
    REQUIRE(rig.Read([&](const AnimationComposition& merged) noexcept {
        CHECK(merged.slotTracks[0].segments[0].clipEndTime == 300.0f);
        CHECK(HasSameLengths(rig.registry, *rig.scene.Value(), merged));
        CHECK(ValidateAnimationComposition(rig.registry, rig.registry.OwnerAccess(), merged));
    }));

    // 부모의 잘못된 범위는 고치지 않는다. 검증이 알린다.
    rig.scene.Value()->slotTracks[0].segments[0].clipEndTime = 0.0f;
    REQUIRE(rig.Read([&](const AnimationComposition& merged) noexcept {
        CHECK(merged.slotTracks[0].segments[0].clipEndTime == 0.0f &&
              merged.slotTracks[0].segments[0].playRate == 1.0f);
        CHECK(!ValidateAnimationComposition(rig.registry, rig.registry.OwnerAccess(), merged));
    }));
}

// 바꾼 결과 같은 클립이 둘이 되면 하나로 합친다. 바꾸기는 한 번만 한다.
TEST(ChildComposition_MergesSameClips) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules));
    ChildScene rig(env);
    REQUIRE(rig.ready && rig.Replace(rig.scene.swing, rig.scene.recover.object));
    REQUIRE(rig.Read([&](const AnimationComposition& merged) noexcept {
        REQUIRE(merged.clips.Size() == 1 && merged.clips.View()[0] == rig.scene.recover.object);
        CHECK(merged.slotTracks[0].segments[0].clip == 0 &&
              merged.slotTracks[0].segments[1].clip == 0 &&
              merged.slotTracks[1].segments[0].clip == 0);
        // 바꾸지 않은 세그먼트는 그대로다.
        CHECK(merged.slotTracks[0].segments[1].clipEndTime == 0.5f &&
              merged.slotTracks[0].segments[1].playRate == -1.0f);
        CHECK(HasSameLengths(rig.registry, *rig.scene.Value(), merged));
        CHECK(ValidateAnimationComposition(rig.registry, rig.registry.OwnerAccess(), merged));
    }));

    // swing → recover, recover → quick이면 swing은 recover가 된다.
    REQUIRE(rig.Replace(rig.scene.recover, rig.quick.object));
    REQUIRE(rig.Read([&](const AnimationComposition& merged) noexcept {
        REQUIRE(merged.clips.Size() == 2);
        CHECK(merged.clips.View()[0] == rig.scene.recover.object &&
              merged.clips.View()[1] == rig.quick.object);
        CHECK(HasSameLengths(rig.registry, *rig.scene.Value(), merged));
    }));
    CHECK(rig.issues.IsEmpty());
}

// 쓸 수 없는 바꾸기는 알리고 그 클립을 바꾸지 않는다. 부모가 쓰지 않는 클립의 바꾸기는 문제가
// 아니다.
TEST(ChildComposition_BadSubstitutions) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules));
    ChildScene rig(env);
    CompositionScene& scene = rig.scene;
    REQUIRE(rig.ready && rig.Replace(rig.heavy, rig.quick.object) &&
            rig.Replace(scene.swing, ObjectHandle{}));
    const auto isParent = [&]() noexcept {
        bool isSame = false;
        const auto read = rig.Read([&](const AnimationComposition& merged) noexcept {
            isSame = DifferentField(*scene.Value(), merged).IsEmpty();
        });
        return read && isSame;
    };
    CHECK(isParent() && rig.issues.IsEmpty());

    REQUIRE(rig.Replace(scene.swing, scene.swing.object));
    CHECK(isParent() && rig.issues.Size() == 1 && rig.HasIssue(0, Issue::Substitution, 2));

    const auto setTarget = [&](ObjectHandle target) noexcept {
        return asset_test::WithBorrow<AnimationComposition>(
            rig.registry, rig.child.object, [&](AnimationComposition& value) noexcept {
                auto& items = value.substitutions;
                return rig.registry
                    .SetElementReference(rig.registry.OwnerAccess(), rig.child.object, items, 2,
                                         items[2].target, target)
                    .IsOk();
            });
    };
    REQUIRE(setTarget(rig.heavy.object) && !isParent() && rig.issues.IsEmpty());
    // 가산인지가 다르다.
    REQUIRE(scene.MakeAdditive(rig.heavy, AdditiveBasePose::RefPose, ObjectHandle{}));
    CHECK(isParent() && rig.HasIssue(0, Issue::Substitution, 2));
    scene.Clip(rig.heavy)->additive.type = AdditiveType::None;
    // 길이나 배율이 0이다.
    scene.Clip(rig.heavy)->source.frameCount = 0;
    CHECK(isParent() && rig.HasIssue(0, Issue::Substitution, 2));
    scene.Clip(rig.heavy)->source.frameCount = 60;
    scene.Clip(rig.heavy)->rateScale = 0.0f;
    CHECK(isParent() && rig.HasIssue(0, Issue::Substitution, 2));
    scene.Clip(rig.heavy)->rateScale = 1.0f;
    // 스켈레톤이 다르다.
    REQUIRE(scene.SetSkeleton(rig.heavy.object, scene.Clip(rig.heavy), ObjectHandle{}));
    CHECK(isParent() && rig.HasIssue(0, Issue::Substitution, 2));
    REQUIRE(scene.SetSkeleton(rig.heavy.object, scene.Clip(rig.heavy), scene.skeleton.object));
    CHECK(!isParent() && rig.issues.IsEmpty());

    // 같은 클립의 바꾸기가 둘이면 앞의 것을 쓴다.
    REQUIRE(rig.Replace(scene.swing, rig.quick.object));
    REQUIRE(rig.Read([&](const AnimationComposition& merged) noexcept {
        CHECK(merged.clips.View()[0] == rig.heavy.object);
    }));
    CHECK(rig.issues.Size() == 1 && rig.HasIssue(0, Issue::Substitution, 3, 2));
}

// 쓸 수 없는 부모는 알리고 합치지 않는다. 바로잡으면 다시 이어진다.
TEST(ChildComposition_BadParent) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules));
    ChildScene rig(env);
    CompositionScene& scene = rig.scene;
    REQUIRE(rig.ready && rig.Replace(scene.swing, rig.heavy.object));
    const auto isRefused = [&]() noexcept {
        bool isRead = false;
        const auto read = rig.Read([&](const AnimationComposition&) noexcept { isRead = true; });
        return read.Error() == ErrorCode::InvalidArgument && !isRead && rig.issues.Size() == 1 &&
               rig.HasIssue(0, Issue::Parent);
    };
    const auto isMerged = [&]() noexcept {
        return rig.Read([](const AnimationComposition&) noexcept {}).IsOk() && rig.issues.IsEmpty();
    };
    REQUIRE(isMerged());
    const ObjectAccessContext access = rig.registry.OwnerAccess();

    REQUIRE(rig.SetParent(rig.child.object));
    CHECK(isRefused());
    REQUIRE(rig.SetParent(scene.composition.object) && isMerged());

    REQUIRE(scene.SetSkeleton(rig.child.object, rig.Child(), ObjectHandle{}));
    CHECK(isRefused());
    REQUIRE(scene.SetSkeleton(rig.child.object, rig.Child(), scene.skeleton.object) && isMerged());

    SceneAsset grand;
    REQUIRE(scene.Create<AnimationComposition>(OtherPackageId, grand) &&
            rig.registry.SetReference(access, scene.composition.object, scene.Value()->parent,
                                      grand.object));
    CHECK(isRefused());
    REQUIRE(rig.registry.SetReference(access, scene.composition.object, scene.Value()->parent,
                                      ObjectHandle{}));
    CHECK(isMerged());

    // 부모가 없는 컴포지션은 합칠 수 없다.
    rig.issues.Clear();
    CHECK(MergeChildAnimationComposition(rig.registry, access, scene.composition.object,
                                         rig.child.object, rig.issues)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(rig.issues.IsEmpty() && rig.Child()->slotTracks.IsEmpty());
}

// 메모리가 어디에서 모자라도 오류로 끝나고, 부모와 자식은 그대로다.
TEST(ChildComposition_AllocationFailures) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules));
    test::NFailAllocator failing(env.allocator);
    auto registry = MakeRegistry(env, failing, &env.names);
    REQUIRE(registry);
    ChildScene rig(env, *registry.Value());
    REQUIRE(rig.ready && rig.Replace(rig.scene.swing, rig.heavy.object));
    constexpr uint64 MaxAttempts = 2000;
    bool isDone = false;
    uint64 attempt = 1;
    for (; !isDone && attempt < MaxAttempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        bool isRead = false;
        const auto read = rig.Read([&](const AnimationComposition&) noexcept { isRead = true; });
        const bool hasFailed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        isDone = !hasFailed;
        CHECK(hasFailed || (read && isRead));
        CHECK(read || read.Error() == ErrorCode::OutOfMemory);
        CHECK(rig.Child()->clips.IsEmpty() && rig.scene.Value()->clips.Size() == 2);
    }

    CHECK(isDone && attempt > 2);
}

} // namespace child_animation_composition_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
