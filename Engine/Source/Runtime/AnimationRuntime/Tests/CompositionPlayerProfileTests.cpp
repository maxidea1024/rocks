#include "CompositionPlayerTestSupport.h"

#include <AnimationRuntime/Composition/AnimationCompositionPlayer.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <AnimationRuntime/Composition/AnimationSlotPlayback.h>
#include <AnimationRuntime/Composition/AnimationSlotSnapshot.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Curves/TangentCurve.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 재생기가 본별 블렌드 프로필을 슬롯 평가에 넘기는 규칙의 시험이다(Docs/Design/AnimationComposition
// 7.3절).
namespace rocks::test {
namespace composition_player_profile_tests_file {

using namespace composition_player_fixture;

// 블렌드 인은 In, 블렌드 아웃은 Out 프로필을 쓰는 재생이다. 블렌드는 앞뒤 모두 0.25초 Linear다.
struct ProfileFixture : PlayerFixture {
    ProfileFixture() noexcept
        : playbacks(allocator), mesh(allocator), skeleton(allocator), bones(allocator) {
        ready = ready && AddBone("root", NoParentBone) && AddBone("arm", 0) &&
                AddProfile("In", BoneBlendProfileMode::TimeFactor, 0.5f) &&
                AddProfile("Out", BoneBlendProfileMode::TimeFactor, 0.25f) &&
                AddProfile("Given", BoneBlendProfileMode::TimeFactor, 0.75f);
        PoseSkeletonReport report(allocator);
        ready = ready && BuildPoseSkeleton(mesh, skeleton, bones, report);
    }

    bool AddBone(StringView name, int32 parent) noexcept {
        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = N(name);
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(Transform::Identity())) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    // arm의 scale만 적은 프로필이다.
    bool AddProfile(StringView name, BoneBlendProfileMode mode, float scale) noexcept {
        BoneBlendProfile profile(allocator);
        profile.name = N(name);
        profile.mode = mode;
        BoneBlendScale arm;
        arm.boneName = N("arm");
        arm.scale = scale;
        return profile.bones.TryPushBack(arm) &&
               skeleton.blendProfiles.TryPushBack(Move(profile)).IsOk();
    }

    MutableData MakeProfiled(StringView group, StringView in, StringView out) noexcept {
        return AddProfiles(Make(group), in, out);
    }

    // 슬롯 Upper의 트랙과 블렌드 프로필을 더한다.
    MutableData AddProfiles(MutableData data, StringView in, StringView out) noexcept {
        AnimationCompositionTrack track(allocator);
        track.slot = N("Upper");
        if (!data || !data->tracks.TryPushBack(Move(track))) {
            return {};
        }

        data->blendIn.boneProfile = in.IsEmpty() ? Name{} : N(in);
        data->blendOut.boneProfile = out.IsEmpty() ? Name{} : N(out);
        return data;
    }

    // 재생 handle이 지금 슬롯 평가에 넘기는 자료다. 없으면 null이다.
    const AnimationSlotPlayback* Collect(AnimationCompositionHandle handle) noexcept {
        playbacks.Clear();
        if (!player.CollectSlot(N("Upper"), playbacks)) {
            return nullptr;
        }

        for (const AnimationSlotPlayback& playback : playbacks) {
            if (playback.handle == handle) {
                return &playback;
            }
        }

        return nullptr;
    }

    // 지금 블렌드의 프로필과 단계 수가 맞고, 지금 단계로 구한 가중이 재생 가중과 같은지다.
    bool Uses(AnimationCompositionHandle handle, StringView profile, usize stepCount) noexcept {
        const AnimationSlotPlayback* playback = Collect(handle);
        if (playback == nullptr || playback->blendSteps.Size() != stepCount) {
            return false;
        }

        const AnimationCompositionBlendStep& step = playback->blendSteps[stepCount - 1];
        const float moved = EvaluateBlendEasing(step.easing, step.alpha, step.customCurve);
        return step.boneProfile == N(profile) &&
               Near(step.from + (step.to - step.from) * moved, playback->weight, Tolerance);
    }

    // arm의 가중이다. 재생이 없으면 음수다.
    float ArmWeight(AnimationCompositionHandle handle) noexcept {
        constexpr uint16 Bones[] = {0, 1};
        const AnimationSlotPlayback* playback = Collect(handle);
        float weights[2] = {-1.0f, -1.0f};
        if (playback != nullptr) {
            EvaluateBoneBlendWeights(bones, playback->blendSteps, playback->weight, Bones, weights);
        }

        return weights[1];
    }

    bool UsesNone(AnimationCompositionHandle handle) noexcept {
        const AnimationSlotPlayback* playback = Collect(handle);
        return playback != nullptr && playback->blendSteps.IsEmpty();
    }

    Array<AnimationSlotPlayback> playbacks;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
};

Optional<AnimationCompositionPlayBlend> ProfileBlend(ProfileFixture& fixture, float time,
                                                     StringView profile) noexcept {
    Optional<AnimationCompositionPlayBlend> blend = LinearBlend(time);
    blend->boneProfile = fixture.N(profile);
    return blend;
}

// 블렌드하는 동안만 넘긴다. 끝난 블렌드의 프로필은 쓰지 않는다.
TEST(CompositionPlayerProfile_WholePlay) {
    ProfileFixture fixture;
    const AnimationCompositionHandle handle =
        fixture.Play(fixture.MakeProfiled("Body", "In", "Out"));
    REQUIRE(!handle.IsNull());
    CHECK(fixture.Uses(handle, "In", 1));
    REQUIRE(fixture.Frame(0.1875));
    CHECK(fixture.Uses(handle, "In", 1));
    // 남은 시간이 0.0001초보다 짧으면 끝난 것으로 본다.
    REQUIRE(fixture.Frame(0.06245));
    CHECK(fixture.UsesNone(handle));
    REQUIRE(fixture.Frame(1.0));
    CHECK(fixture.UsesNone(handle));
    // 1.75초에 스스로 블렌드 아웃을 시작했다.
    REQUIRE(fixture.Frame(0.62505));
    CHECK(fixture.IsIn(handle, BlendPhase::AutoOut) && fixture.Uses(handle, "Out", 1));
    CHECK(fixture.HasWeight(handle, 0.5f));
}

// 정지: 끝나지 않은 앞 블렌드를 기억한다. 이미 내려가는 재생은 다시 정지해도 곡선과 프로필이
// 그대로다.
TEST(CompositionPlayerProfile_Stop) {
    ProfileFixture fixture;
    const MutableData data = fixture.MakeProfiled("Body", "In", "Out");
    const AnimationCompositionHandle early = fixture.Play(data);
    REQUIRE(fixture.Frame(0.0625) && fixture.player.Stop(early));
    CHECK(fixture.Uses(early, "Out", 2) && fixture.HasWeight(early, 0.25f));

    const AnimationCompositionHandle done = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5) && fixture.player.Stop(done, ProfileBlend(fixture, 1.0f, "Given")) &&
            fixture.Frame(0.5));
    CHECK(fixture.Uses(done, "Given", 1) && fixture.HasWeight(done, 0.5f));
    // 더 늦게 끝나는 정지는 무시하고, 더 일찍 끝나는 정지도 시간만 바꾼다.
    REQUIRE(fixture.player.Stop(done, ProfileBlend(fixture, 0.75f, "Late")));
    CHECK(fixture.Uses(done, "Given", 1));
    auto sooner = ProfileBlend(fixture, 0.25f, "Sooner");
    sooner->easing = BlendEasing::Hermite;
    REQUIRE(fixture.player.Stop(done, sooner));
    CHECK(fixture.Uses(done, "Given", 2) && fixture.HasWeight(done, 0.5f));
    CHECK(fixture.player.Find(done)->blendEasing == BlendEasing::Linear &&
          fixture.player.Find(done)->blendTime == 0.25f);

    // 프로필 없이 내려가던 재생에 새로 넣지도 않는다.
    const AnimationCompositionHandle plain = fixture.Play(data);
    REQUIRE(fixture.Frame(0.5) && fixture.player.Stop(plain, LinearBlend(1.0f)) &&
            fixture.Frame(0.25) && fixture.player.Stop(plain, ProfileBlend(fixture, 0.25f, "New")));
    CHECK(fixture.UsesNone(plain));
}

// 새 재생이 끊으면 새 재생의 블렌드 인 프로필로 함께 섞는다. 재생 설정이 에셋보다 우선한다.
TEST(CompositionPlayerProfile_Replaced) {
    ProfileFixture fixture;
    const AnimationCompositionHandle first =
        fixture.Play(fixture.MakeProfiled("Body", "In", "Out"));
    REQUIRE(fixture.Frame(0.5));
    const MutableData next = fixture.MakeProfiled("Body", "NextIn", "NextOut");
    const AnimationCompositionHandle second = fixture.Play(next);
    REQUIRE(fixture.Frame(0.125));
    CHECK(fixture.Uses(first, "NextIn", 1) && fixture.Uses(second, "NextIn", 1));

    AnimationCompositionPlaySettings settings;
    settings.blendIn = ProfileBlend(fixture, 0.5f, "Chosen");
    const AnimationCompositionHandle third = fixture.Play(next, settings);
    REQUIRE(!third.IsNull());
    CHECK(fixture.Uses(third, "Chosen", 1) && fixture.Uses(second, "Chosen", 2));
    // 이미 내려가던 첫 재생은 그대로다.
    CHECK(fixture.Uses(first, "NextIn", 1));
}

// 스스로 블렌드 아웃하다가 섹션을 옮기면 에셋의 블렌드 인 프로필로 다시 올라간다.
TEST(CompositionPlayerProfile_Reactivated) {
    ProfileFixture fixture;
    const AnimationCompositionHandle handle =
        fixture.Play(fixture.MakeProfiled("Body", "In", "Out"));
    REQUIRE(fixture.Frame(1.8125) && fixture.Uses(handle, "Out", 1));
    REQUIRE(fixture.player.JumpToSection(handle, fixture.N("A")));
    CHECK(fixture.Uses(handle, "In", 2) && fixture.HasWeight(handle, 0.75f));
}

// 이어받은 재생은 프로필과 재생 가중이 같다. 앞 단계는 옮기지 않는다.
TEST(CompositionPlayerProfile_Resume) {
    ProfileFixture fixture;
    const MutableData data = fixture.MakeProfiled("Body", "In", "Out");
    const AnimationCompositionHandle original = fixture.Play(data);
    REQUIRE(fixture.Frame(0.125) &&
            fixture.player.Stop(original, ProfileBlend(fixture, 0.5f, "Given")) &&
            fixture.Frame(0.125));
    const auto status = fixture.player.Find(original);
    REQUIRE(status);
    CHECK(status->blendBoneProfile == fixture.N("Given") && fixture.Uses(original, "Given", 2));

    AnimationCompositionPlayResume resume;
    resume.phase = status->phase;
    resume.blend.time = status->blendTime;
    resume.blend.easing = status->blendEasing;
    resume.blend.boneProfile = status->blendBoneProfile;
    resume.blendFrom = status->blendFrom;
    resume.blendElapsed = status->blendElapsed;
    AnimationCompositionPlaySettings settings;
    settings.startPosition = status->position;
    settings.resume = resume;
    const AnimationCompositionHandle resumed = fixture.Play(data, settings);
    REQUIRE(!resumed.IsNull());
    CHECK(fixture.Uses(resumed, "Given", 1));
    CHECK(fixture.player.Find(resumed)->weight == status->weight);
}

// 블렌드를 언제 어떻게 바꿔도 그 순간 본의 가중은 그대로다.
TEST(CompositionPlayerProfile_ContinuesBones) {
    using Change = bool (*)(ProfileFixture&, AnimationCompositionHandle) noexcept;
    constexpr Change Changes[] = {// 에셋의 블렌드 아웃(프로필이 다르다)
                                  [](ProfileFixture& f, AnimationCompositionHandle h) noexcept {
                                      return f.player.Stop(h).IsOk();
                                  },
                                  [](ProfileFixture& f, AnimationCompositionHandle h) noexcept {
                                      return f.player.Stop(h, ProfileBlend(f, 0.5f, "In")).IsOk();
                                  },
                                  // 프로필 없는 정지와 곡선이 다른 정지
                                  [](ProfileFixture& f, AnimationCompositionHandle h) noexcept {
                                      return f.player.Stop(h, LinearBlend(0.5f)).IsOk();
                                  },
                                  [](ProfileFixture& f, AnimationCompositionHandle h) noexcept {
                                      auto blend = ProfileBlend(f, 0.5f, "Given");
                                      blend->easing = BlendEasing::QuadraticInOut;
                                      return f.player.Stop(h, blend).IsOk();
                                  },
                                  // 다른 재생이 끊는다.
                                  [](ProfileFixture& f, AnimationCompositionHandle) noexcept {
                                      return !f.Play(f.MakeProfiled("Body", "Given", "")).IsNull();
                                  }};
    for (const Change change : Changes) {
        for (const double time : {0.03125, 0.0625, 0.125, 0.1875, 0.5}) {
            ProfileFixture fixture;
            const AnimationCompositionHandle handle =
                fixture.Play(fixture.MakeProfiled("Body", "In", "Out"));
            REQUIRE(fixture.ready && fixture.Frame(time));
            float before = fixture.ArmWeight(handle);
            CHECK(Near(before, math::Min(static_cast<float>(time) * 8.0f, 1.0f), Tolerance));
            REQUIRE(change(fixture, handle));
            CHECK(Near(fixture.ArmWeight(handle), before, Tolerance));

            // 내려가는 중에 더 빨리 끝내도 같다.
            REQUIRE(fixture.Frame(0.03125));
            before = fixture.ArmWeight(handle);
            REQUIRE(fixture.player.Stop(handle, LinearBlend(0.0625f)));
            CHECK(fixture.player.Find(handle)->blendTime == 0.0625f);
            CHECK(Near(fixture.ArmWeight(handle), before, Tolerance));
            REQUIRE(fixture.Frame(0.0615));
            CHECK(fixture.ArmWeight(handle) < 0.05f);
        }
    }
}

// 스스로 블렌드 아웃하다가 되돌아올 때도 본의 가중이 그대로고, 블렌드 인이 끝나면 1이다.
TEST(CompositionPlayerProfile_ReactivatedContinuesBones) {
    for (const double time : {1.765625, 1.78125, 1.8125, 1.9375}) {
        ProfileFixture fixture;
        const AnimationCompositionHandle handle =
            fixture.Play(fixture.MakeProfiled("Body", "In", "Out"));
        REQUIRE(fixture.ready && fixture.Frame(time));
        const float before = fixture.ArmWeight(handle);
        REQUIRE(fixture.IsIn(handle, BlendPhase::AutoOut) &&
                fixture.player.JumpToSection(handle, fixture.N("A")));
        CHECK(Near(fixture.ArmWeight(handle), before, Tolerance));
        // 블렌드 인의 1/4이라 arm은 남은 길의 절반을 갔다.
        REQUIRE(fixture.Frame(0.0625));
        CHECK(Near(fixture.ArmWeight(handle), before + (1.0f - before) * 0.5f, Tolerance));
        REQUIRE(fixture.Frame(0.1875));
        CHECK(fixture.UsesNone(handle) && fixture.HasWeight(handle, 1.0f));
    }
}

// 앞 단계는 자기 Custom 곡선을 쥔다. 넘긴 쪽이 커브를 놓아도 본의 가중이 이어진다.
TEST(CompositionPlayerProfile_KeepsPastCurve) {
    ProfileFixture fixture;
    AnimationCompositionPlaySettings settings;
    settings.blendIn = ProfileBlend(fixture, 0.25f, "In");
    {
        auto curve = SharedPtr<TangentCurve>::TryMake(fixture.allocator, fixture.allocator);
        REQUIRE(curve && curve.Value()->TryAddKey(0.0f, 0.0f) &&
                curve.Value()->TryAddKey(0.25f, 0.375f) && curve.Value()->TryAddKey(0.5f, 0.75f) &&
                curve.Value()->TryAddKey(1.0f, 1.0f));
        settings.blendIn->easing = BlendEasing::Custom;
        settings.blendIn->customCurve = curve.Value();
    }

    const WeakPtr<const TangentCurve> kept = settings.blendIn->customCurve;
    const AnimationCompositionHandle handle =
        fixture.Play(fixture.MakeProfiled("Body", "In", "Out"), settings);
    settings = {};
    REQUIRE(!handle.IsNull() && fixture.Frame(0.0625));
    // arm은 두 배로 앞서가 커브의 가운데에 있다.
    CHECK(fixture.HasWeight(handle, 0.375f) && Near(fixture.ArmWeight(handle), 0.75f, Tolerance));
    REQUIRE(fixture.player.Stop(handle, ProfileBlend(fixture, 0.5f, "Given")));
    CHECK(fixture.Uses(handle, "Given", 2));
    CHECK(Near(fixture.ArmWeight(handle), 0.75f, Tolerance) && kept.Lock());
    REQUIRE(fixture.Frame(0.1875));
    CHECK(Near(fixture.ArmWeight(handle), 0.375f, Tolerance));
    // 끝난 재생은 다음 프레임을 시작할 때 지운다.
    REQUIRE(fixture.Frame(0.5) && fixture.Frame(0.125));
    CHECK(!fixture.player.Find(handle) && !kept.Lock());
}

// 슬롯 스냅숏은 블렌드 단계의 커브를 쥔다. 재생이 사라져도 담은 때의 본 가중이 나온다.
TEST(CompositionPlayerProfile_SnapshotKeepsCurves) {
    ProfileFixture fixture;
    AnimationCompositionPlaySettings settings;
    settings.blendIn = ProfileBlend(fixture, 0.25f, "In");
    {
        auto curve = SharedPtr<TangentCurve>::TryMake(fixture.allocator, fixture.allocator);
        REQUIRE(curve && curve.Value()->TryAddKey(0.0f, 0.0f) &&
                curve.Value()->TryAddKey(1.0f, 1.0f));
        settings.blendIn->easing = BlendEasing::Custom;
        settings.blendIn->customCurve = curve.Value();
    }

    const WeakPtr<const TangentCurve> kept = settings.blendIn->customCurve;
    const AnimationCompositionHandle handle =
        fixture.Play(fixture.MakeProfiled("Body", "In", "Out"), settings);
    settings = {};
    REQUIRE(!handle.IsNull() && fixture.Frame(0.0625));
    // 정지하면 Custom 블렌드는 앞 단계가 된다.
    REQUIRE(fixture.player.Stop(handle, ProfileBlend(fixture, 0.25f, "Given")));
    const float before = fixture.ArmWeight(handle);
    AnimationSlotSnapshot snapshot(fixture.allocator);
    REQUIRE(fixture.player.SnapshotSlot(fixture.N("Upper"), snapshot));
    REQUIRE(snapshot.playbacks.Size() == 1 && snapshot.curves.Size() == 1);

    REQUIRE(fixture.Frame(0.5) && fixture.Frame(0.125));
    REQUIRE(!fixture.player.Find(handle) && !kept.IsExpired());
    constexpr uint16 Bones[] = {0, 1};
    float weights[2] = {};
    EvaluateBoneBlendWeights(fixture.bones, snapshot.playbacks[0].blendSteps,
                             snapshot.playbacks[0].weight, Bones, weights);
    CHECK(weights[1] == before);
    snapshot.Clear();
    CHECK(kept.IsExpired());
}

// 블렌드 인이 끝나기 전에 스스로 블렌드 아웃을 시작해도, 그것을 다시 정지해도 본이 이어진다.
TEST(CompositionPlayerProfile_AutoBlendOutContinuesBones) {
    ProfileFixture fixture;
    MutableData data = fixture.MakeEmpty("Body", 0.375f);
    REQUIRE(data && fixture.AddSection(*data, "A", 0.0f, ""));
    data = fixture.AddProfiles(Move(data), "In", "Out");
    const AnimationCompositionHandle handle = fixture.Play(data);
    // 0.125초에 arm은 1이고 재생 가중은 0.5다. 거기서 0.25초 동안 내려간다.
    REQUIRE(!handle.IsNull() && fixture.Frame(0.15625));
    CHECK(fixture.IsIn(handle, BlendPhase::AutoOut) && fixture.Uses(handle, "Out", 2));
    CHECK(fixture.HasWeight(handle, 0.4375f) && Near(fixture.ArmWeight(handle), 0.5f, Tolerance));

    // 더 빨리 끝내도 Out 프로필과 그 곡선을 쓴다.
    auto sooner = ProfileBlend(fixture, 0.0625f, "Given");
    sooner->easing = BlendEasing::Hermite;
    REQUIRE(fixture.player.Stop(handle, sooner));
    CHECK(fixture.IsIn(handle, BlendPhase::Stopped) && fixture.Uses(handle, "Out", 3));
    CHECK(fixture.HasWeight(handle, 0.4375f) && Near(fixture.ArmWeight(handle), 0.5f, Tolerance));
    const auto status = fixture.player.Find(handle);
    CHECK(status->blendEasing == BlendEasing::Linear && status->blendTime == 0.0625f);
}

// 끝나지 않은 블렌드를 계속 바꾸면 오래된 단계부터 버린다.
TEST(CompositionPlayerProfile_StepLimit) {
    constexpr float Times[] = {64.0f, 32.0f, 16.0f, 8.0f, 4.0f, 2.0f};
    ProfileFixture fixture;
    const AnimationCompositionHandle handle =
        fixture.Play(fixture.MakeProfiled("Body", "In", "Out"));
    REQUIRE(fixture.ready && fixture.Frame(0.0625));
    usize steps = 1;
    for (const float time : Times) {
        const bool drops = steps == MaxAnimationCompositionBlendSteps;
        const float before = fixture.ArmWeight(handle);
        REQUIRE(fixture.player.Stop(handle, ProfileBlend(fixture, time, "Given")));
        steps = math::Min(steps + 1, MaxAnimationCompositionBlendSteps);
        CHECK(fixture.Uses(handle, "Given", steps));
        CHECK(drops || Near(fixture.ArmWeight(handle), before, Tolerance));
        CHECK(fixture.ArmWeight(handle) >= 0.0f && fixture.ArmWeight(handle) <= 1.0f);
        REQUIRE(fixture.Frame(0.03125));
    }
}

} // namespace composition_player_profile_tests_file
} // namespace rocks::test
