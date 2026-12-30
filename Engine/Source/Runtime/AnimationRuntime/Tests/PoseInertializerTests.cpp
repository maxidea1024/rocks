#include <AnimationRuntime/InertialOffset.h>
#include <AnimationRuntime/PoseInertializer.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// ACM11a2 시험이다(Docs/Design/AnimationComposition 7.4절): 관성 블렌드의 계산. 시간은 모두 이진
// 소수다.
namespace rocks::test {
namespace pose_inertializer_tests_file {

constexpr float Tolerance = 1.0e-4f;
constexpr uint16 Root = 0;
constexpr uint16 Child = 1;
constexpr float Frame = 0.25f;
constexpr ObjectHandle OtherActor = {1, 7, 1};
// 멈춰 있던 크기 1이 1초에 줄 때 0.25초와 0.5초의 값이다: 1 − 10t³ + 15t⁴ − 6t⁵.
constexpr float QuarterLeft = 0.896484375f;
constexpr float HalfLeft = 0.5f;
// 크기 1이 초당 −2로 줄고 있었을 때의 값이다: 1 − 2t + 2t³ − t⁴.
constexpr float MovingQuarterLeft = 0.52734375f;
constexpr float MovingHalfLeft = 0.1875f;

TEST(InertialOffset_Values) {
    CHECK(EvaluateInertialOffset(1.0f, 0.0f, 0.0f, 1.0f) == 1.0f);
    CHECK(Near(EvaluateInertialOffset(1.0f, 0.0f, 0.25f, 1.0f), QuarterLeft, Tolerance));
    CHECK(Near(EvaluateInertialOffset(1.0f, 0.0f, 0.5f, 1.0f), HalfLeft, Tolerance));
    CHECK(EvaluateInertialOffset(1.0f, 0.0f, 1.0f, 1.0f) == 0.0f);
    CHECK(Near(EvaluateInertialOffset(1.0f, -2.0f, 0.5f, 1.0f), MovingHalfLeft, Tolerance));
    // 음수는 부호만 다르다.
    CHECK(Near(EvaluateInertialOffset(-1.0f, 2.0f, 0.5f, 1.0f), -MovingHalfLeft, Tolerance));
    // 멀어지던 속도는 0으로 본다.
    CHECK(Near(EvaluateInertialOffset(1.0f, 9.0f, 0.5f, 1.0f), HalfLeft, Tolerance));
    // 초당 −8이면 0.625초에 끝나고 (1 − t ÷ 0.625)⁵이다.
    CHECK(Near(EvaluateInertialOffset(1.0f, -8.0f, 0.3125f, 1.0f), 0.03125f, Tolerance));
    CHECK(EvaluateInertialOffset(1.0f, -8.0f, 0.625f, 1.0f) == 0.0f);

    CHECK(EvaluateInertialOffset(1.0f, 0.0f, 0.0f, 0.0f) == 0.0f);
    CHECK(EvaluateInertialOffset(1.0f, 0.0f, -1.0f, 1.0f) == 1.0f);
    CHECK(EvaluateInertialOffset(platform::PlatformMath::QuietNaN<float>(), 0.0f, 0.0f, 1.0f) ==
          0.0f);
}

// 어떤 속도로 시작해도 0을 지나치지 않고 처음 크기를 넘지 않는다.
TEST(InertialOffset_NeverOvershoots) {
    constexpr uint32 Steps = 64;
    for (const float speed : {0.0f, -0.5f, -2.5f, -5.0f, -20.0f, -1000.0f}) {
        float previous = 1.0f;
        for (uint32 step = 0; step <= Steps; ++step) {
            const float time = static_cast<float>(step) / static_cast<float>(Steps);
            const float left = EvaluateInertialOffset(1.0f, speed, time, 1.0f);
            CHECK(left >= -Tolerance && left <= previous + Tolerance);
            previous = left;
        }
    }
}

bool NearVector(const Vec3& a, const Vec3& b) noexcept {
    return Near(a.x, b.x, Tolerance) && Near(a.y, b.y, Tolerance) && Near(a.z, b.z, Tolerance);
}

Vec3 X(float value) noexcept {
    return Vec3(value, 0.0f, 0.0f);
}

Quat Yaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

Transform At(double x, float yaw = 0.0f) noexcept {
    return Transform(Quatd(Yaw(yaw)), Vec3d(x, 0.0, 0.0), Vec3d::One());
}

// root와 child 두 본이다. 프로필은 child만 다르다. Apply가 할당하는 곳은 failing이다.
struct InertialFixture {
    InertialFixture() noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), bones(allocator),
          required(allocator), failing(allocator), inertializer(failing), curves(failing) {
        ready = names.Initialize(NamePoolConfig{}).IsOk() && AddBone("root", NoParentBone) &&
                AddBone("child", Root) &&
                AddProfile("Fast", BoneBlendProfileMode::TimeFactor, 0.5f) &&
                AddProfile("Slow", BoneBlendProfileMode::TimeFactor, 2.0f) &&
                AddProfile("Heavy", BoneBlendProfileMode::WeightFactor, 2.0f) &&
                AddProfile("Zero", BoneBlendProfileMode::WeightFactor, 0.0f);
        PoseSkeletonReport report(allocator);
        ready = ready && BuildPoseSkeleton(mesh, skeleton, bones, report).IsOk() &&
                Require({Root, Child});
        frame.bones = &bones;
        frame.required = &required;
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBone(StringView text, int32 parent) noexcept {
        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = N(text);
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(Transform::Identity())) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    bool AddProfile(StringView name, BoneBlendProfileMode mode, float scale) noexcept {
        BoneBlendProfile profile(allocator);
        profile.name = N(name);
        profile.mode = mode;
        BoneBlendScale bone;
        bone.boneName = N("child");
        bone.scale = scale;
        return profile.bones.TryPushBack(bone) &&
               skeleton.blendProfiles.TryPushBack(Move(profile)).IsOk();
    }

    bool Require(std::initializer_list<uint16> list) noexcept {
        Array<uint16> lod(allocator);
        for (const uint16 bone : list) {
            if (!lod.TryPushBack(bone)) {
                return false;
            }
        }

        RequiredBonesInput input;
        input.lodRequiredBones = lod.View();
        return BuildRequiredBones(bones, input, required).IsOk();
    }

    // 두 본의 local 이동 x가 root와 child인 pose를 seconds 뒤에 적용한다. 결과는 local에 남는다.
    Result<void> Try(float root, float child, float seconds) noexcept {
        local[Root] = Transform3f(Quat::Identity(), X(root), Vec3::One());
        local[Child] = Transform3f(Quat::Identity(), X(child), Vec3::One());
        inertializer.AddTime(seconds);
        return inertializer.Apply(frame, local, curves);
    }

    bool Pose(float root, float child, float seconds = Frame) noexcept {
        return Try(root, child, seconds).IsOk();
    }

    bool Ask(float duration, StringView profile = {}) noexcept {
        return inertializer.Request(duration, profile.IsEmpty() ? Name{} : N(profile)).IsOk();
    }

    bool Is(float root, float child) const noexcept {
        return NearVector(local[Root].translation, X(root)) &&
               NearVector(local[Child].translation, X(child));
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    RequiredBones required;
    NFailAllocator failing;
    PoseInertializer inertializer;
    CurveSet curves;
    PoseInertializerFrame frame;
    Transform3f local[2];
    bool ready = false;
};

// 멈춰 있던 pose에서 새 pose로: 차이가 다항식대로 줄고 끝나면 새 pose다.
TEST(PoseInertializer_Still) {
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Pose(10.0f, 4.0f) && fixture.Pose(10.0f, 4.0f));
    CHECK(fixture.Is(10.0f, 4.0f) && !fixture.inertializer.IsActive());
    REQUIRE(fixture.Ask(1.0f));
    CHECK(fixture.inertializer.IsActive());
    REQUIRE(fixture.Pose(0.0f, 0.0f));
    CHECK(fixture.Is(10.0f * QuarterLeft, 4.0f * QuarterLeft));
    // 새 동작이 움직이면 그 위에 남은 차이를 더한다.
    REQUIRE(fixture.Pose(1.0f, 0.0f));
    CHECK(fixture.Is(1.0f + 10.0f * HalfLeft, 4.0f * HalfLeft));
    REQUIRE(fixture.Pose(2.0f, 0.0f, 0.5f));
    CHECK(fixture.Is(2.0f, 0.0f) && !fixture.inertializer.IsActive());
}

// 움직이던 pose는 그 속도를 이어받는다.
TEST(PoseInertializer_Moving) {
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Pose(1.5f, 0.0f) && fixture.Pose(1.0f, 0.0f) &&
            fixture.Ask(1.0f) && fixture.Pose(0.0f, 0.0f));
    CHECK(fixture.Is(MovingQuarterLeft, 0.0f));
    REQUIRE(fixture.Pose(0.0f, 0.0f));
    CHECK(fixture.Is(MovingHalfLeft, 0.0f));
}

// 회전은 최단 축으로, scale은 방향과 크기로 줄인다.
TEST(PoseInertializer_RotationAndScale) {
    InertialFixture fixture;
    REQUIRE(fixture.ready);
    const auto apply = [&](const Quat& rotation, const Vec3& scale, float seconds) noexcept {
        fixture.local[Root] = Transform3f(rotation, Vec3::Zero(), scale);
        fixture.local[Child] = Transform3f::Identity();
        fixture.inertializer.AddTime(seconds);
        return fixture.inertializer.Apply(fixture.frame, fixture.local, fixture.curves).IsOk();
    };
    const auto rootIs = [&](float yaw, const Vec3& scale) noexcept {
        const Quat& rotation = fixture.local[Root].rotation;
        return Near(math::Abs(Dot(rotation, Yaw(yaw))), 1.0f, Tolerance) &&
               NearVector(fixture.local[Root].scale, scale);
    };

    const Vec3 big(3.0f, 1.0f, 1.0f);
    // 부호가 반대인 같은 회전도 최단 경로다.
    const Quat turned(-Yaw(90.0f).x, -Yaw(90.0f).y, -Yaw(90.0f).z, -Yaw(90.0f).w);
    REQUIRE(apply(turned, big, Frame) && apply(turned, big, Frame) && fixture.Ask(1.0f) &&
            apply(Quat::Identity(), Vec3::One(), 0.5f));
    CHECK(rootIs(45.0f, Vec3(2.0f, 1.0f, 1.0f)));

    // 크기 60도, 초당 −120도다.
    fixture.inertializer.Reset();
    REQUIRE(apply(Yaw(90.0f), Vec3::One(), Frame) && apply(Yaw(60.0f), Vec3::One(), Frame) &&
            fixture.Ask(1.0f) && apply(Quat::Identity(), Vec3::One(), 0.5f));
    CHECK(rootIs(60.0f * MovingHalfLeft, Vec3::One()));
}

// 커브: 한쪽에만 있으면 없는 쪽은 0이다. 끝나면 새 pose의 커브만 남는다.
TEST(PoseInertializer_Curves) {
    InertialFixture fixture;
    REQUIRE(fixture.ready);
    const Name old = fixture.N("Old");
    const Name fresh = fixture.N("Fresh");
    const auto apply = [&](Name name, float value, float seconds) noexcept {
        fixture.curves.Clear();
        return fixture.curves.TrySet(name, value) && fixture.Pose(0.0f, 0.0f, seconds);
    };
    REQUIRE(apply(old, 4.0f, Frame) && apply(old, 4.0f, Frame) && fixture.Ask(1.0f) &&
            apply(fresh, 2.0f, 0.5f));
    CHECK(Near(fixture.curves.Get(old), 2.0f, Tolerance) &&
          Near(fixture.curves.Get(fresh), 1.0f, Tolerance));
    REQUIRE(apply(fresh, 2.0f, 0.5f));
    CHECK(!fixture.curves.Contains(old) && fixture.curves.Get(fresh) == 2.0f);

    // 변하던 속도를 이어받는다. 새 pose에도 있는 커브의 속도는 새 값과 상관없다.
    fixture.inertializer.Reset();
    REQUIRE(apply(old, 8.5f, Frame) && apply(old, 8.0f, Frame) && fixture.Ask(1.0f) &&
            apply(old, 7.0f, 0.5f));
    CHECK(Near(fixture.curves.Get(old), 7.0f + MovingHalfLeft, Tolerance));
}

// 기록이 없으면 요청을 버린다. Seed는 지금 보이는 pose를 첫 기록으로 넣는다.
TEST(PoseInertializer_History) {
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Ask(1.0f) && fixture.Pose(5.0f, 0.0f));
    CHECK(fixture.Is(5.0f, 0.0f) && !fixture.inertializer.IsActive());
    CHECK(fixture.inertializer.HasHistory());
    fixture.inertializer.Reset();
    CHECK(!fixture.inertializer.HasHistory());

    const Transform3f shown[] = {Transform3f(Quat::Identity(), X(10.0f), Vec3::One()),
                                 Transform3f::Identity()};
    REQUIRE(fixture.inertializer.Seed(fixture.frame, shown, fixture.curves) && fixture.Ask(1.0f) &&
            fixture.Pose(0.0f, 0.0f, 0.5f));
    CHECK(fixture.Is(5.0f, 0.0f));
    // 기록이 있으면 Seed는 아무것도 하지 않는다.
    REQUIRE(fixture.inertializer.Seed(fixture.frame, shown, fixture.curves) && fixture.Ask(1.0f) &&
            fixture.Pose(0.0f, 0.0f, 0.0f));
    CHECK(fixture.Is(5.0f, 0.0f));

    CHECK(fixture.inertializer.Request(-1.0f, Name{}).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.inertializer.Request(platform::PlatformMath::QuietNaN<float>(), Name{}).Error() ==
          ErrorCode::InvalidArgument);
}

struct ProfileCase {
    StringView profile;
    // 0.5초 뒤 child에 남은 비율이다(처음 크기 1, 요청 1초).
    float childLeft;
};

// 프로필은 본의 시간을 바꾼다. 가장 늦은 본이 끝날 때까지 진행한다.
TEST(PoseInertializer_Profiles) {
    const ProfileCase cases[] = {{"Fast", 0.0f},
                                 // 2초의 0.5초다.
                                 {"Slow", QuarterLeft},
                                 // 가중이 두 배면 절반의 시간이다.
                                 {"Heavy", 0.0f},
                                 {"Zero", HalfLeft},
                                 {"Missing", HalfLeft}};
    for (const ProfileCase& item : cases) {
        InertialFixture fixture;
        REQUIRE(fixture.ready && fixture.Pose(1.0f, 1.0f) && fixture.Pose(1.0f, 1.0f) &&
                fixture.Ask(1.0f, item.profile) && fixture.Pose(0.0f, 0.0f, 0.5f));
        CHECK(fixture.Is(HalfLeft, item.childLeft));
        REQUIRE(fixture.Pose(0.0f, 0.0f, 0.5f));
        CHECK(fixture.inertializer.IsActive() == (item.profile == StringView("Slow")));
    }
}

// 한 프레임의 요청이 여럿이면 본마다 가장 짧은 시간이다.
TEST(PoseInertializer_MergesRequests) {
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Pose(1.0f, 1.0f) && fixture.Pose(1.0f, 1.0f));
    REQUIRE(fixture.Ask(2.0f, "Fast") && fixture.Ask(2.0f, "Fast") && fixture.Ask(1.5f) &&
            fixture.Pose(0.0f, 0.0f, 0.5f));
    // root는 1.5초, child는 1초다.
    CHECK(Near(fixture.local[Root].translation.x, EvaluateInertialOffset(1.0f, 0.0f, 0.5f, 1.5f),
               Tolerance));
    CHECK(Near(fixture.local[Child].translation.x, HalfLeft, Tolerance));
}

// 프로필마다 가장 짧은 시간 하나만 남으므로 Apply 없이 되풀이해도 쌓이지 않는다.
TEST(PoseInertializer_KeepsOneRequestPerProfile) {
    constexpr uint32 Requests = 1000;
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Pose(1.0f, 1.0f) && fixture.Pose(1.0f, 1.0f));
    REQUIRE(fixture.Ask(2.0f) && fixture.Ask(2.0f, "Fast"));
    const uint64 before = fixture.failing.Attempts();
    for (uint32 request = 0; request < Requests; ++request) {
        REQUIRE(fixture.Ask(request == Requests / 2 ? 1.0f : 3.0f) && fixture.Ask(4.0f, "Fast"));
    }

    CHECK(fixture.failing.Attempts() == before);
    // 프로필이 없는 1초와 child가 1초인 Fast의 2초다.
    REQUIRE(fixture.Pose(0.0f, 0.0f, 0.5f));
    CHECK(fixture.Is(HalfLeft, HalfLeft));
}

// 기록만 지우면 요청은 남아 새로 넣은 pose에서 시작한다.
TEST(PoseInertializer_ForgetHistoryKeepsTheRequest) {
    for (const bool keepsRequest : {true, false}) {
        InertialFixture fixture;
        REQUIRE(fixture.ready && fixture.Pose(9.0f, 9.0f) && fixture.Pose(9.0f, 9.0f) &&
                fixture.Ask(1.0f) && fixture.Pose(5.0f, 5.0f) && fixture.Ask(1.0f));
        if (keepsRequest) {
            fixture.inertializer.ForgetHistory();
        } else {
            fixture.inertializer.Reset();
        }

        CHECK(!fixture.inertializer.HasHistory());
        CHECK(fixture.inertializer.IsActive() == keepsRequest);
        const Transform3f shown[] = {Transform3f(Quat::Identity(), X(1.0f), Vec3::One()),
                                     Transform3f(Quat::Identity(), X(1.0f), Vec3::One())};
        REQUIRE(fixture.inertializer.Seed(fixture.frame, shown, fixture.curves) &&
                fixture.Pose(0.0f, 0.0f, 0.5f));
        const float left = keepsRequest ? HalfLeft : 0.0f;
        CHECK(fixture.Is(left, left));
    }
}

// 진행 중에 끊으면 보이던 pose에서 다시 시작한다. 연달아 끊으면 남아 있던 시간을 뺀다.
TEST(PoseInertializer_Interrupted) {
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Pose(1.0f, 0.0f) && fixture.Pose(1.0f, 0.0f) &&
            fixture.Ask(1.0f) && fixture.Pose(0.0f, 0.0f));
    REQUIRE(fixture.Is(QuarterLeft, 0.0f) && fixture.Ask(1.0f));
    // 시간이 흐르지 않으면 보이던 pose 그대로다.
    REQUIRE(fixture.Pose(5.0f, 0.0f, 0.0f));
    CHECK(fixture.Is(QuarterLeft, 0.0f));
    REQUIRE(fixture.Pose(5.0f, 0.0f));
    CHECK(fixture.local[Root].translation.x > QuarterLeft && fixture.inertializer.IsActive());
    // 1초 가운데 0.25초만 지났고 앞의 끊김도 갚지 못했으므로 0.75초를 뺀 0.25초가 된다.
    REQUIRE(fixture.Ask(1.0f) && fixture.Pose(9.0f, 0.0f));
    CHECK(fixture.Is(9.0f, 0.0f) && !fixture.inertializer.IsActive());
}

// root의 월드 위치가 멀리 옮겨지면 그 프레임의 요청을 버리고, 진행 중이던 것은 남긴다.
TEST(PoseInertializer_Teleport) {
    InertialFixture fixture;
    REQUIRE(fixture.ready);
    fixture.frame.teleportDistance = 300.0f;
    REQUIRE(fixture.Pose(1.0f, 1.0f) && fixture.Pose(1.0f, 1.0f) && fixture.Ask(1.0f));
    fixture.frame.componentToWorld = At(1000.0);
    REQUIRE(fixture.Pose(0.0f, 0.0f));
    CHECK(fixture.Is(0.0f, 0.0f) && !fixture.inertializer.IsActive());

    // 컴포넌트와 root를 반대로 옮기면 텔레포트가 아니다.
    REQUIRE(fixture.Pose(1.0f, 1.0f) && fixture.Pose(1.0f, 1.0f) && fixture.Ask(1.0f));
    fixture.frame.componentToWorld = At(0.0);
    REQUIRE(fixture.Pose(1001.0f, 0.0f, 0.5f));
    CHECK(Near(fixture.local[Child].translation.x, HalfLeft, Tolerance));

    fixture.frame.componentToWorld = At(5000.0);
    REQUIRE(fixture.Pose(1001.0f, 0.0f));
    CHECK(fixture.inertializer.IsActive() && fixture.local[Child].translation.x > 0.0f);
}

// 붙은 Actor가 바뀌면 root의 차이를 월드에서 구한다. child는 local 그대로다.
TEST(PoseInertializer_AttachParentChanges) {
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Pose(0.0f, 1.0f) && fixture.Pose(0.0f, 1.0f) &&
            fixture.Ask(1.0f));
    fixture.frame.componentToWorld = At(100.0);
    fixture.frame.attachParent = OtherActor;
    REQUIRE(fixture.Pose(0.0f, 0.0f, 0.5f));
    CHECK(fixture.Is(-100.0f * HalfLeft, HalfLeft));
}

// 붙어 있지 않은 컴포넌트가 크게 돌면 root의 회전만 월드에서 구한다. 붙어 있으면 부모를 따른다.
TEST(PoseInertializer_ComponentTurns) {
    for (const ObjectHandle parent : {ObjectHandle{}, OtherActor}) {
        InertialFixture fixture;
        REQUIRE(fixture.ready);
        fixture.frame.attachParent = parent;
        REQUIRE(fixture.Pose(1.0f, 0.0f) && fixture.Pose(1.0f, 0.0f) && fixture.Ask(1.0f));
        fixture.frame.componentToWorld = At(50.0, 90.0f);
        REQUIRE(fixture.Pose(1.0f, 0.0f, 0.5f));
        const Quat expected = parent.IsNull() ? Yaw(-45.0f) : Quat::Identity();
        CHECK(Near(math::Abs(Dot(fixture.local[Root].rotation, expected)), 1.0f, Tolerance));
        CHECK(fixture.Is(1.0f, 0.0f));
    }
}

// 시간이 흐르지 않은 평가는 가장 최근 기록만 바꿔 속도를 잃지 않는다.
TEST(PoseInertializer_ZeroTimeKeepsSpeed) {
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Pose(1.5f, 0.0f) && fixture.Pose(1.0f, 0.0f) &&
            fixture.Pose(1.0f, 0.0f, 0.0f) && fixture.Pose(1.0f, 0.0f, 0.0f));
    REQUIRE(fixture.Ask(1.0f) && fixture.Pose(0.0f, 0.0f));
    CHECK(fixture.Is(MovingQuarterLeft, 0.0f));
}

// 시간이 흐르지 않았는데 자세나 커브가 달라졌으면 그 차이를 속도로 보지 않는다.
TEST(PoseInertializer_ZeroTimeJump) {
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Pose(4.0f, 0.0f) && fixture.Pose(4.0f, 0.0f) &&
            fixture.Pose(1.0f, 0.0f, 0.0f));
    REQUIRE(fixture.Ask(1.0f) && fixture.Pose(0.0f, 0.0f, 0.5f));
    CHECK(fixture.Is(HalfLeft, 0.0f));

    InertialFixture curved;
    const Name name = curved.N("smile");
    const auto apply = [&](float value, float seconds) noexcept {
        curved.curves.Clear();
        return curved.curves.TrySet(name, value).IsOk() && curved.Pose(0.0f, 0.0f, seconds);
    };
    REQUIRE(curved.ready && apply(4.0f, Frame) && apply(4.0f, Frame) && apply(1.0f, 0.0f) &&
            curved.Ask(1.0f) && apply(0.0f, 0.5f));
    CHECK(Near(curved.curves.Get(name), HalfLeft, Tolerance));
}

// 앞 기록에 없던 본에는 적용하지 않는다. 진행 중에 빠진 본은 쓰지 않는다.
TEST(PoseInertializer_BonesAppear) {
    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.Require({Root}) && fixture.Pose(1.0f, 9.0f) &&
            fixture.Pose(1.0f, 9.0f) && fixture.Require({Root, Child}) && fixture.Ask(1.0f) &&
            fixture.Pose(0.0f, 0.0f, 0.5f));
    CHECK(fixture.Is(HalfLeft, 0.0f));

    REQUIRE(fixture.Pose(0.0f, 3.0f, 0.5f) && fixture.Pose(0.0f, 3.0f) && fixture.Ask(1.0f) &&
            fixture.Pose(0.0f, 0.0f, 0.0f) && fixture.Require({Root}) &&
            fixture.Pose(0.0f, 0.0f, 0.5f));
    CHECK(fixture.Is(0.0f, 0.0f));
}

// 할당 실패: pose와 커브는 그대로이고 처음 상태가 된다. 버퍼가 갖춰진 뒤에는 할당하지 않는다.
TEST(PoseInertializer_Allocation) {
    constexpr uint64 MaxAttempts = 64;
    uint32 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        InertialFixture fixture;
        REQUIRE(fixture.ready && fixture.curves.TrySet(fixture.N("Old"), 1.0f));
        fixture.failing.FailOnAttempt(attempt);
        const auto applied = fixture.Try(1.0f, 1.0f, Frame);
        fixture.failing.DisableFailure();
        finished = applied.IsOk();
        CHECK(fixture.Is(1.0f, 1.0f) && fixture.curves.Get(fixture.N("Old")) == 1.0f);
        CHECK(fixture.inertializer.HasHistory() == finished);
        if (!finished) {
            CHECK(applied.Error() == ErrorCode::OutOfMemory);
            ++failures;
        }
    }

    CHECK(finished && failures > 0);

    InertialFixture fixture;
    REQUIRE(fixture.ready && fixture.curves.TrySet(fixture.N("Old"), 1.0f));
    REQUIRE(fixture.Pose(1.0f, 1.0f) && fixture.Pose(1.0f, 1.0f) && fixture.Ask(1.0f) &&
            fixture.Pose(0.0f, 0.0f) && fixture.Pose(0.0f, 0.0f));
    const uint64 before = fixture.failing.Attempts();
    REQUIRE(fixture.Ask(1.0f, "Fast") && fixture.Pose(2.0f, 0.0f) && fixture.Pose(2.0f, 0.0f) &&
            fixture.Pose(2.0f, 0.0f, 1.0f));
    CHECK(fixture.failing.Attempts() == before);
}

} // namespace pose_inertializer_tests_file
} // namespace rocks::test
