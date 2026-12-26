#include <Animation/Blend/AnimationBlendAnalysis.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <AnimationTools/AnimationClipAnalysis.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 클립 분석 시험이다(Docs/Design/AnimationBlend 10.4, 10.10절). 클립은 초당 30프레임이고 기대 값은
// 손으로 계산했다.
using namespace rocks;
namespace animation_clip_analysis_tests_file {

namespace {

using Function = AnimationBlendAnalysisFunction;
using Axis = AnimationBlendAnalysisAxis;
using Angle = AnimationBlendAnalysisAngle;
using Space = AnimationBlendAnalysisSpace;

constexpr float Tolerance = 2.0e-2f;

Quat Turn(double pitch, double yaw, double roll) noexcept {
    const Quatd turn = Rotator<double>(pitch, yaw, roll).ToQuaternion();
    return Quat(static_cast<float>(turn.x), static_cast<float>(turn.y), static_cast<float>(turn.z),
                static_cast<float>(turn.w));
}

// 스켈레톤은 root → hip(0, 0, 100) → foot(0, 0, -90), root → prop(원점)이다. 트랙을 주지 않은 본은
// 기준 자세에 머문다.
struct AnalysisScene {
    explicit AnalysisScene(uint32 frames) noexcept
        : failing(allocator), names(allocator), skeleton(allocator), source(allocator),
          playback(failing) {
        ready = names.Initialize(NamePoolConfig{}).IsOk() && AddBone("root", NoParentBone, {}) &&
                AddBone("hip", 0, Vec3d(0.0, 0.0, 100.0)) &&
                AddBone("foot", 1, Vec3d(0.0, 0.0, -90.0)) && AddBone("prop", 0, {});
        source.frameCount = frames;
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBone(StringView name, int32 parent, const Vec3d& at) noexcept {
        BoneInfo bone(allocator);
        bone.name = N(name);
        bone.parentIndex = parent;
        return skeleton.bones.bones.TryPushBack(Move(bone)) &&
               skeleton.bones.referencePose.TryPushBack(
                   Transform(Quatd::Identity(), at, Vec3d::One())) &&
               skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation);
    }

    // 본의 트랙을 더한다. 프레임마다 translation(frame)과 rotation(frame)이다.
    template <typename Translation, typename Rotation>
    bool AddTrack(StringView bone, Translation&& translation, Rotation&& rotation,
                  const Vec3& scale = Vec3::One()) noexcept {
        ClipTrack track(allocator);
        track.bone = N(bone);
        for (uint32 frame = 0; frame <= source.frameCount; ++frame) {
            const float at = static_cast<float>(frame);
            if (!track.translation.TryPushBack(translation(at)) ||
                !track.rotation.TryPushBack(rotation(at))) {
                return false;
            }
        }

        return track.scale.TryPushBack(scale) && source.tracks.TryPushBack(Move(track));
    }

    // 프레임마다 step만큼 옮겨 간다.
    bool AddMove(StringView bone, const Vec3& start, const Vec3& step) noexcept {
        return AddTrack(
            bone, [&](float frame) noexcept { return start + step * frame; },
            [](float) noexcept { return Quat::Identity(); });
    }

    // 프레임마다 yaw가 start에서 step도씩 돈다.
    bool AddYaw(StringView bone, double start, double step) noexcept {
        return AddTrack(
            bone, [](float) noexcept { return Vec3::Zero(); },
            [&](float frame) noexcept { return Turn(0.0, start + step * frame, 0.0); });
    }

    // 움직이지 않는 prop의 방향이다.
    bool HoldProp(const Quat& rotation) noexcept {
        return AddTrack(
            "prop", [](float) noexcept { return Vec3::Zero(); },
            [&](float) noexcept { return rotation; });
    }

    bool Build() noexcept {
        return ready && ValidateClipSource(source, allocator) &&
               BuildClipAnalysisPlayback(source, skeleton, ClipInterpolation::Linear, playback);
    }

    Result<float> Measure(const AnimationBlendAnalysis& analysis) const noexcept {
        AnimationClipAnalysisInput input;
        input.skeleton = &skeleton;
        input.playback = &playback;
        input.retargetSource = retargetSource;
        input.clipRateScale = clipRateScale;
        input.sampleRateScale = sampleRateScale;
        return AnalyzeAnimationClip(input, analysis);
    }

    bool Gives(const AnimationBlendAnalysis& analysis, float expected) const noexcept {
        const auto value = Measure(analysis);
        return value && test::Near(value.Value(), expected, Tolerance);
    }

    ErrorCode FailureOf(const AnimationBlendAnalysis& analysis) const noexcept {
        const auto value = Measure(analysis);
        return value ? ErrorCode::None : value.Error();
    }

    // bone의 값을 axis 방향에서 재는 설정이다.
    AnimationBlendAnalysis Linear(Function function, StringView bone, Axis axis,
                                  Space space = Space::Component) noexcept {
        AnimationBlendAnalysis analysis;
        analysis.function = function;
        analysis.bone = N(bone);
        analysis.axis = axis;
        analysis.space = space;
        if (space != Space::Component) {
            analysis.spaceBone = N("hip");
        }

        return analysis;
    }

    // prop의 각을 재는 설정이다. 캐릭터의 앞을 +X로 두면 prop의 pitch, yaw, roll이 그대로 나온다.
    AnimationBlendAnalysis Euler(Function function, Angle angle) noexcept {
        AnimationBlendAnalysis analysis;
        analysis.function = function;
        analysis.bone = N("prop");
        analysis.angle = angle;
        analysis.characterForward = Axis::PlusX;
        return analysis;
    }

    SystemAllocator allocator;
    // 재생 자료와 분석의 작업 메모리만 여기에서 할당한다.
    test::NFailAllocator failing;
    NamePool names;
    Skeleton skeleton;
    ClipSource source;
    ClipPlayback playback;
    Name retargetSource;
    float clipRateScale = 1.0f;
    float sampleRateScale = 1.0f;
    bool ready = false;
};

} // namespace

// 발이 프레임마다 뒤로 10cm 간다.
TEST(AnimationClipAnalysis_LinearFunctions) {
    AnalysisScene scene(4);
    REQUIRE(scene.AddMove("foot", Vec3(0.0f, 3.0f, -90.0f), Vec3(-10.0f, 0.0f, 0.0f)));
    REQUIRE(scene.Build());
    CHECK(scene.Gives(scene.Linear(Function::Position, "foot", Axis::PlusX), -20.0f));
    CHECK(scene.Gives(scene.Linear(Function::Position, "foot", Axis::PlusY), 3.0f));
    CHECK(scene.Gives(scene.Linear(Function::Position, "foot", Axis::PlusZ), 10.0f));
    CHECK(scene.Gives(scene.Linear(Function::Position, "foot", Axis::MinusZ), -10.0f));
    CHECK(scene.Gives(scene.Linear(Function::DeltaPosition, "foot", Axis::PlusX), -40.0f));
    CHECK(scene.Gives(scene.Linear(Function::Velocity, "foot", Axis::PlusX), -300.0f));
    CHECK(scene.Gives(scene.Linear(Function::Velocity, "foot", Axis::MinusX), 300.0f));
    CHECK(scene.Gives(scene.Linear(Function::Velocity, "foot", Axis::MinusY), 0.0f));
}

// 구간은 비율에 프레임 수를 곱해 내림한 프레임이다. 위치가 frame²이라 구간이 다르면 값이 다르다.
TEST(AnimationClipAnalysis_Range) {
    AnalysisScene scene(4);
    REQUIRE(scene.AddTrack(
        "prop", [](float frame) noexcept { return Vec3(frame * frame, 0.0f, 0.0f); },
        [](float) noexcept { return Quat::Identity(); }));
    REQUIRE(scene.Build());

    struct RangeCase {
        float start;
        float end;
        float position;
        float delta;
        float speed;
    };

    const RangeCase cases[] = {// 프레임 0–4. 빠르기는 0–3이다: (1 + 3 + 5 + 7) / 4.
                               {0.0f, 1.0f, 6.0f, 16.0f, 4.0f * 30.0f},
                               // 프레임 2–4: (4 + 9 + 16) / 3, 빠르기는 2–3: (5 + 7) / 2.
                               {0.5f, 1.0f, 29.0f / 3.0f, 12.0f, 6.0f * 30.0f},
                               // 0.7 × 4 = 2.8은 프레임 2다.
                               {0.0f, 0.7f, 5.0f / 3.0f, 4.0f, 3.0f * 30.0f},
                               // 끝이 처음보다 앞이면 처음 하나다.
                               {0.5f, 0.25f, 4.0f, 0.0f, 5.0f * 30.0f},
                               // 끝에서 시작하면 빠르기는 마지막 두 프레임으로 잰다.
                               {1.0f, 1.0f, 16.0f, 0.0f, 7.0f * 30.0f},
                               // 범위 밖은 자른다.
                               {-1.0f, 2.0f, 6.0f, 16.0f, 4.0f * 30.0f}};
    for (const RangeCase& expected : cases) {
        auto analysis = scene.Linear(Function::Position, "prop", Axis::PlusX);
        analysis.startFraction = expected.start;
        analysis.endFraction = expected.end;
        CHECK(scene.Gives(analysis, expected.position));
        analysis.function = Function::DeltaPosition;
        CHECK(scene.Gives(analysis, expected.delta));
        analysis.function = Function::Velocity;
        CHECK(scene.Gives(analysis, expected.speed));
    }
}

// prop은 프레임마다 +X로 10cm 가고, 기준인 hip은 첫 프레임 뒤에 yaw 90도로 돈다.
TEST(AnimationClipAnalysis_Spaces) {
    AnalysisScene scene(2);
    REQUIRE(scene.AddMove("prop", Vec3::Zero(), Vec3(10.0f, 0.0f, 0.0f)));
    REQUIRE(scene.AddTrack(
        "hip", [](float) noexcept { return Vec3(0.0f, 0.0f, 100.0f); },
        [](float frame) noexcept { return Turn(0.0, frame > 0.0f ? 90.0 : 0.0, 0.0); }));
    REQUIRE(scene.Build());

    struct SpaceCase {
        Space space;
        Vec2 position;
        Vec2 velocity;
    };

    const SpaceCase cases[] = {{Space::Component, Vec2(10.0f, 0.0f), Vec2(300.0f, 0.0f)},
                               {Space::Fixed, Vec2(10.0f, 0.0f), Vec2(300.0f, 0.0f)},
                               {Space::Changing, Vec2(0.0f, -10.0f), Vec2(150.0f, -150.0f)},
                               {Space::Moving, Vec2(0.0f, -10.0f), Vec2(0.0f, -300.0f)}};
    for (const SpaceCase& expected : cases) {
        const auto gives = [&](Function function, const Vec2& value) noexcept {
            return scene.Gives(scene.Linear(function, "prop", Axis::PlusX, expected.space),
                               value.x) &&
                   scene.Gives(scene.Linear(function, "prop", Axis::PlusY, expected.space),
                               value.y);
        };
        CHECK(gives(Function::Position, expected.position));
        CHECK(gives(Function::Velocity, expected.velocity));
        // 어느 공간이든 첫 프레임의 기준으로 잰다.
        CHECK(gives(Function::DeltaPosition, Vec2(20.0f, 0.0f)));
    }

    // 높이는 기준에서 잰다. Component는 기준 본을 보지 않는다.
    CHECK(
        scene.Gives(scene.Linear(Function::Position, "prop", Axis::PlusZ, Space::Fixed), -100.0f));
    auto ignored = scene.Linear(Function::Position, "prop", Axis::PlusZ);
    ignored.spaceBone = scene.N("nobody");
    CHECK(scene.Gives(ignored, 0.0f));
}

TEST(AnimationClipAnalysis_AngularVelocity) {
    AnalysisScene scene(4);
    REQUIRE(scene.AddYaw("prop", 0.0, 10.0));
    REQUIRE(scene.AddYaw("hip", 0.0, 10.0));
    // foot의 키는 짝수 프레임마다 부호를 뒤집는다. 같은 회전이므로 값이 같아야 한다.
    REQUIRE(scene.AddTrack(
        "foot", [](float) noexcept { return Vec3::Zero(); },
        [](float frame) noexcept {
            const Quat turn = Turn(0.0, -20.0 * frame, 0.0);
            return static_cast<int32>(frame) % 2 == 0 ? Quat(-turn.x, -turn.y, -turn.z, -turn.w)
                                                      : turn;
        }));
    REQUIRE(scene.Build());
    const auto angular = Function::AngularVelocity;
    CHECK(scene.Gives(scene.Linear(angular, "prop", Axis::PlusZ), 300.0f));
    CHECK(scene.Gives(scene.Linear(angular, "prop", Axis::MinusZ), -300.0f));
    CHECK(scene.Gives(scene.Linear(angular, "prop", Axis::PlusX), 0.0f));
    // foot은 hip과 함께 10도 돌고 스스로 -20도 돈다.
    CHECK(scene.Gives(scene.Linear(angular, "foot", Axis::PlusZ), -300.0f));
    CHECK(scene.Gives(scene.Linear(angular, "foot", Axis::PlusZ, Space::Fixed), -300.0f));
    CHECK(scene.Gives(scene.Linear(angular, "foot", Axis::PlusZ, Space::Changing), -300.0f));
    CHECK(scene.Gives(scene.Linear(angular, "foot", Axis::PlusZ, Space::Moving), -600.0f));
}

TEST(AnimationClipAnalysis_OrientationAngles) {
    AnalysisScene scene(1);
    REQUIRE(scene.HoldProp(Turn(20.0, 30.0, 0.0)));
    REQUIRE(scene.Build());
    for (const AnimationBlendAnalysisYaw from :
         {AnimationBlendAnalysisYaw::AimDirection, AnimationBlendAnalysisYaw::PointDirection}) {
        auto analysis = scene.Euler(Function::Orientation, Angle::Pitch);
        analysis.yawFrom = from;
        CHECK(scene.Gives(analysis, 20.0f));
        analysis.angle = Angle::Yaw;
        CHECK(scene.Gives(analysis, 30.0f));
        analysis.angle = Angle::Roll;
        CHECK(scene.Gives(analysis, 0.0f));
    }

    // 기본 설정은 +Y가 앞이고 오른쪽은 -X다. +X를 향한 본은 왼쪽으로 90도다.
    auto standard = scene.Euler(Function::Orientation, Angle::Yaw);
    standard.characterForward = Axis::PlusY;
    CHECK(scene.Gives(standard, -60.0f));
}

// 앞 축 둘레로 돌린 본과, 바로 위를 넘겨 뒤로 겨눈 본이다. 두 방법이 갈리는 자리다.
TEST(AnimationClipAnalysis_YawMethods) {
    AnalysisScene rolled(1);
    REQUIRE(rolled.HoldProp(Turn(20.0, 30.0, 15.0)));
    REQUIRE(rolled.Build());
    auto analysis = rolled.Euler(Function::Orientation, Angle::Roll);
    analysis.yawFrom = AnimationBlendAnalysisYaw::PointDirection;
    CHECK(rolled.Gives(analysis, 15.0f));
    analysis.angle = Angle::Yaw;
    CHECK(rolled.Gives(analysis, 30.0f));
    analysis.angle = Angle::Pitch;
    CHECK(rolled.Gives(analysis, 20.0f));

    AnalysisScene over(1);
    REQUIRE(over.HoldProp(Turn(120.0, 0.0, 0.0)));
    REQUIRE(over.Build());
    analysis = over.Euler(Function::Orientation, Angle::Pitch);
    CHECK(over.Gives(analysis, 120.0f));
    analysis.angle = Angle::Yaw;
    CHECK(over.Gives(analysis, 0.0f));
    analysis.yawFrom = AnimationBlendAnalysisYaw::PointDirection;
    const auto yaw = over.Measure(analysis);
    REQUIRE(yaw);
    CHECK(test::Near(math::Abs(yaw.Value()), 180.0f, Tolerance));
    analysis.angle = Angle::Pitch;
    CHECK(over.Gives(analysis, 60.0f));
}

// yaw가 170, 180, 190, 200도다.
TEST(AnimationClipAnalysis_AcrossHalfTurn) {
    AnalysisScene scene(3);
    REQUIRE(scene.AddYaw("prop", 170.0, 10.0));
    REQUIRE(scene.Build());
    CHECK(scene.Gives(scene.Euler(Function::Orientation, Angle::Yaw), -175.0f));
    CHECK(scene.Gives(scene.Euler(Function::DeltaOrientation, Angle::Yaw), 30.0f));
    CHECK(scene.Gives(scene.Euler(Function::OrientationRate, Angle::Yaw), 300.0f));

    // 두 바퀴를 돈다.
    AnalysisScene spin(8);
    REQUIRE(spin.AddYaw("prop", 0.0, -90.0));
    REQUIRE(spin.Build());
    CHECK(spin.Gives(spin.Euler(Function::OrientationRate, Angle::Yaw), -2700.0f));
    CHECK(spin.Gives(spin.Euler(Function::DeltaOrientation, Angle::Yaw), 0.0f));
}

// foot은 hip에 붙어 스스로 10도씩, hip은 5도씩 돈다.
TEST(AnimationClipAnalysis_OrientationSpaces) {
    AnalysisScene scene(4);
    REQUIRE(scene.AddYaw("hip", 0.0, 5.0));
    REQUIRE(scene.AddYaw("foot", 0.0, 10.0));
    REQUIRE(scene.Build());

    struct SpaceCase {
        Space space;
        float mean;
        float delta;
        float rate;
    };

    const SpaceCase cases[] = {{Space::Component, 30.0f, 60.0f, 450.0f},
                               {Space::Fixed, 30.0f, 60.0f, 450.0f},
                               {Space::Changing, 20.0f, 40.0f, 450.0f},
                               {Space::Moving, 20.0f, 40.0f, 300.0f}};
    for (const SpaceCase& expected : cases) {
        auto analysis = scene.Euler(Function::Orientation, Angle::Yaw);
        analysis.bone = scene.N("foot");
        analysis.space = expected.space;
        analysis.spaceBone = scene.N("hip");
        CHECK(scene.Gives(analysis, expected.mean));
        analysis.function = Function::DeltaOrientation;
        CHECK(scene.Gives(analysis, expected.delta));
        analysis.function = Function::OrientationRate;
        CHECK(scene.Gives(analysis, expected.rate));
    }
}

// 배율은 빠르기를 재는 함수에만 든다. 클립은 두 프레임이다.
TEST(AnimationClipAnalysis_RateScales) {
    AnalysisScene scene(1);
    REQUIRE(scene.AddTrack(
        "prop", [](float frame) noexcept { return Vec3(10.0f * frame, 0.0f, 0.0f); },
        [](float frame) noexcept { return Turn(0.0, 10.0 * frame, 0.0); }));
    REQUIRE(scene.Build());
    scene.clipRateScale = 2.0f;
    scene.sampleRateScale = -0.25f;
    CHECK(scene.Gives(scene.Linear(Function::Velocity, "prop", Axis::PlusX), -150.0f));
    CHECK(scene.Gives(scene.Linear(Function::AngularVelocity, "prop", Axis::PlusZ), -150.0f));
    CHECK(scene.Gives(scene.Euler(Function::OrientationRate, Angle::Yaw), -150.0f));
    CHECK(scene.Gives(scene.Linear(Function::Position, "prop", Axis::PlusX), 5.0f));
    CHECK(scene.Gives(scene.Linear(Function::DeltaPosition, "prop", Axis::PlusX), 10.0f));
    CHECK(scene.Gives(scene.Euler(Function::DeltaOrientation, Angle::Yaw), 10.0f));
}

// root가 움직이는 클립과 소켓, 가상 본이다.
TEST(AnimationClipAnalysis_Places) {
    AnalysisScene scene(2);
    REQUIRE(scene.AddMove("root", Vec3::Zero(), Vec3(10.0f, 0.0f, 0.0f)));
    REQUIRE(scene.AddYaw("prop", 90.0, 0.0));
    BoneSocket muzzle;
    muzzle.name = scene.N("muzzle");
    muzzle.boneName = scene.N("prop");
    muzzle.relativeLocation = Vec3d(30.0, 0.0, 0.0);
    muzzle.relativeRotation = Rotator<double>(0.0, 45.0, 0.0);
    REQUIRE(scene.skeleton.sockets.TryPushBack(muzzle));
    VirtualBone virtualBone;
    virtualBone.sourceBone = scene.N("prop");
    virtualBone.targetBone = scene.N("foot");
    virtualBone.name = scene.N("VB prop_foot");
    REQUIRE(scene.skeleton.virtualBones.TryPushBack(virtualBone));
    REQUIRE(scene.Build());

    CHECK(scene.Gives(scene.Linear(Function::Velocity, "foot", Axis::PlusX), 300.0f));
    CHECK(scene.Gives(scene.Linear(Function::Velocity, "foot", Axis::PlusX, Space::Moving), 0.0f));
    CHECK(scene.Gives(scene.Linear(Function::Position, "VB prop_foot", Axis::PlusX), 10.0f));
    CHECK(scene.Gives(scene.Linear(Function::Position, "VB prop_foot", Axis::PlusZ), 10.0f));

    // 소켓이 있으면 본은 보지 않는다. prop이 yaw 90도라 소켓은 +Y로 30cm에 있다.
    auto socket = scene.Linear(Function::Position, "nobody", Axis::PlusY);
    socket.socket = muzzle.name;
    CHECK(scene.Gives(socket, 30.0f));
    auto facing = scene.Euler(Function::Orientation, Angle::Yaw);
    facing.socket = muzzle.name;
    CHECK(scene.Gives(facing, 135.0f));
    // 기준 자리도 소켓일 수 있다. 소켓에서 본 prop은 뒤쪽 30cm다(소켓은 45도 더 돌아 있다).
    auto from = scene.Linear(Function::Position, "prop", Axis::PlusX);
    from.space = Space::Fixed;
    from.spaceSocket = muzzle.name;
    from.endFraction = 0.0f;
    CHECK(scene.Gives(from, -30.0f * math::Sqrt(0.5f)));
}

// 자세는 스켈레톤의 비율로 구한다.
TEST(AnimationClipAnalysis_Retarget) {
    AnalysisScene scene(2);
    REQUIRE(scene.AddMove("hip", Vec3(0.0f, 0.0f, 200.0f), Vec3(20.0f, 0.0f, 0.0f)));
    REQUIRE(scene.AddMove("foot", Vec3(0.0f, 0.0f, -90.0f), Vec3(5.0f, 0.0f, 0.0f)));
    scene.skeleton.retargetModes[1] = BoneTranslationRetarget::AnimationScaled;
    scene.skeleton.retargetModes[2] = BoneTranslationRetarget::Skeleton;
    NamedReferencePose tall(scene.allocator);
    tall.name = scene.N("tall");
    REQUIRE(tall.pose.TryAppend(scene.skeleton.bones.referencePose.View()));
    tall.pose[1].translation = Vec3d(0.0, 0.0, 200.0);
    REQUIRE(scene.skeleton.retargetSources.TryPushBack(Move(tall)));
    REQUIRE(scene.Build());
    // 리타깃 원본이 없으면 스켈레톤의 기준 자세가 원본이므로 비가 1이다.
    const auto speed = scene.Linear(Function::Velocity, "hip", Axis::PlusX);
    CHECK(scene.Gives(speed, 600.0f));
    scene.retargetSource = scene.N("tall");
    CHECK(scene.Gives(speed, 300.0f));
    CHECK(scene.Gives(scene.Linear(Function::Position, "hip", Axis::PlusZ), 100.0f));
    // foot의 이동은 스켈레톤의 것이라 hip과 함께만 움직인다.
    CHECK(scene.Gives(scene.Linear(Function::Velocity, "foot", Axis::PlusX), 300.0f));
}

TEST(AnimationClipAnalysis_Failures) {
    AnalysisScene scene(2);
    REQUIRE(scene.AddMove("prop", Vec3::Zero(), Vec3(10.0f, 0.0f, 0.0f)));
    REQUIRE(scene.AddTrack(
        "hip", [](float) noexcept { return Vec3::Zero(); },
        [](float) noexcept { return Quat::Identity(); }, Vec3::Zero()));
    BoneSocket loose;
    loose.name = scene.N("loose");
    loose.boneName = scene.N("nobody");
    REQUIRE(scene.skeleton.sockets.TryPushBack(loose));
    REQUIRE(scene.Build());

    const auto valid = scene.Linear(Function::Velocity, "prop", Axis::PlusX);
    CHECK(scene.Gives(valid, 300.0f));
    CHECK(scene.FailureOf(AnimationBlendAnalysis{}) == ErrorCode::NotReady);

    auto changed = valid;
    changed.bone = Name{};
    CHECK(scene.FailureOf(changed) == ErrorCode::NotFound);
    changed.bone = scene.N("nobody");
    CHECK(scene.FailureOf(changed) == ErrorCode::NotFound);
    changed = valid;
    changed.socket = scene.N("nothing");
    CHECK(scene.FailureOf(changed) == ErrorCode::NotFound);
    changed.socket = loose.name;
    CHECK(scene.FailureOf(changed) == ErrorCode::NotFound);
    changed = valid;
    changed.space = Space::Fixed;
    CHECK(scene.FailureOf(changed) == ErrorCode::NotFound);
    // 크기가 0인 기준에서는 거리를 잴 수 없다.
    changed.spaceBone = scene.N("hip");
    for (const Function function :
         {Function::Position, Function::DeltaPosition, Function::Velocity}) {
        changed.function = function;
        CHECK(scene.FailureOf(changed) == ErrorCode::CorruptData);
    }

    const float nan = static_cast<float>(platform::PlatformMath::QuietNaN<double>());
    changed = valid;
    changed.startFraction = nan;
    CHECK(scene.FailureOf(changed) == ErrorCode::InvalidArgument);
    changed = valid;
    changed.endFraction = nan;
    CHECK(scene.FailureOf(changed) == ErrorCode::InvalidArgument);
    changed = valid;
    changed.axis = static_cast<Axis>(AnimationBlendAnalysisAxisCount);
    CHECK(scene.FailureOf(changed) == ErrorCode::InvalidArgument);

    // 나란한 두 축으로는 방향을 정할 수 없다. 방향을 재지 않는 함수는 보지 않는다.
    changed = scene.Euler(Function::Orientation, Angle::Yaw);
    changed.boneRight = Axis::MinusX;
    CHECK(scene.FailureOf(changed) == ErrorCode::InvalidArgument);
    changed = scene.Euler(Function::OrientationRate, Angle::Yaw);
    changed.characterUp = Axis::PlusX;
    CHECK(scene.FailureOf(changed) == ErrorCode::InvalidArgument);
    changed.function = Function::Position;
    CHECK(scene.Gives(changed, 10.0f));

    scene.clipRateScale = nan;
    CHECK(scene.FailureOf(valid) == ErrorCode::InvalidArgument);
    // 곱이 float를 넘는다.
    scene.clipRateScale = 1.0e30f;
    scene.sampleRateScale = 1.0e30f;
    CHECK(scene.FailureOf(valid) == ErrorCode::CorruptData);

    AnimationClipAnalysisInput empty;
    CHECK(AnalyzeAnimationClip(empty, valid).Error() == ErrorCode::InvalidArgument);
}

// 프레임이 하나뿐인 클립은 위치와 방향만 잰다. 원본의 비율은 그대로이고 모르는 트랙은 빠진다.
TEST(AnimationClipAnalysis_BuildPlayback) {
    AnalysisScene still(0);
    REQUIRE(still.AddTrack(
        "prop", [](float) noexcept { return Vec3(4.0f, 0.0f, 0.0f); },
        [](float) noexcept { return Turn(0.0, 40.0, 0.0); }));
    REQUIRE(still.Build());
    CHECK(still.Gives(still.Linear(Function::Position, "prop", Axis::PlusX), 4.0f));
    CHECK(still.Gives(still.Euler(Function::Orientation, Angle::Yaw), 40.0f));
    for (const Function function :
         {Function::DeltaPosition, Function::Velocity, Function::AngularVelocity,
          Function::DeltaOrientation, Function::OrientationRate}) {
        CHECK(still.FailureOf(still.Linear(function, "prop", Axis::PlusX)) == ErrorCode::NotReady);
    }

    AnalysisScene fast(6);
    fast.source.frameRate = FrameRate::TryCreate(120, 1).Value();
    REQUIRE(fast.AddMove("prop", Vec3::Zero(), Vec3(1.0f, 0.0f, 0.0f)));
    REQUIRE(fast.AddMove("cape", Vec3::Zero(), Vec3(1.0f, 0.0f, 0.0f)));
    REQUIRE(fast.Build());
    CHECK(fast.playback.sampleRate == fast.source.frameRate);
    CHECK(fast.playback.sampleCount == 7);
    CHECK(fast.playback.tracks.Size() == 1);
    CHECK(fast.Gives(fast.Linear(Function::Velocity, "prop", Axis::PlusX), 120.0f));
}

TEST(AnimationClipAnalysis_AllocationFailures) {
    AnalysisScene scene(2);
    REQUIRE(scene.AddMove("prop", Vec3::Zero(), Vec3(10.0f, 0.0f, 0.0f)));
    REQUIRE(scene.Build());
    const auto analysis = scene.Linear(Function::Velocity, "prop", Axis::PlusX, Space::Moving);
    constexpr uint64 AttemptLimit = 256;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= AttemptLimit; ++attempt) {
        scene.failing.FailOnAttempt(attempt);
        const auto value = scene.Measure(analysis);
        scene.failing.DisableFailure();
        if (value) {
            CHECK(test::Near(value.Value(), 300.0f, Tolerance));
            break;
        }

        CHECK(value.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 0 && failures < AttemptLimit);
}

} // namespace animation_clip_analysis_tests_file
