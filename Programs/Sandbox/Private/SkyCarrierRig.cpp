#include "SkyCarrierRig.h"

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace sandbox {

namespace {

using Channel = SkyCarrierChannel;

static_assert(sizeof(SkyCarrierLifterJoints) / sizeof(SkyCarrierLifterJoints[0]) <=
              SkyCarrierRig::MaxJoints);
static_assert(sizeof(SkyCarrierLifterRams) / sizeof(SkyCarrierLifterRams[0]) <=
              SkyCarrierRig::MaxRams);

// 조종면이 반쯤 꺾이는 회전 빠르기(도/초)와 구르기 가속(도/초²)이다. 강습기는 무거워 천천히 도는
// 만큼 작은 값에서 꺾인다.
struct Handling {
    double roll;
    double rollKick;
    double pitch;
    double yaw;
};

constexpr Handling FighterHandling{45.0, 150.0, 13.0, 9.0};
constexpr Handling LifterHandling{22.0, 80.0, 7.0, 6.0};
// 잔떨림의 크기(전체 꺾임에 대한 비율)다.
constexpr double Flutter = 0.045;
// 플랩이 다 내려오는 속력과 다 올라가는 속력(cm/s)이다.
constexpr double FlapSlow = 5000.0;
constexpr double FlapFast = 11000.0;
// 순항 추력과, 추력을 끝까지 올리는 앞 가속(cm/s²)이다.
constexpr double CruiseThrottle = 0.7;
constexpr double FullPush = 3500.0;

// 이함 순서(초)다. 날개는 뒷문이 닫히는 동안 펴지고, 바퀴는 갑판에서 떨어진 뒤 접힌다.
constexpr double RampCloseStart = 0.3;
constexpr double RampCloseEnd = 4.2;
constexpr double WingStart = 0.8;
constexpr double WingEnd = 5.4;
constexpr double CheckStart = 4.8;
constexpr double CheckEnd = 6.8;
constexpr double GearStart = 10.0;
constexpr double GearEnd = 13.6;
constexpr double DoorEnd = 15.4;
constexpr double PushStart = 14.0;
constexpr double PushEnd = 19.0;
// 다리가 다 늘어나는 높이(cm)다(주 다리의 행정 — SkyCarrierLayout.h).
constexpr double Stroke = 20.0;

// 세워 둔 강습기의 뒷문이 되풀이하는 주기와 여닫는 순서(초)다. 투어 70–94초의 갑판 장면에서
// 71초에 열리기 시작한다.
constexpr double RampPeriod = 44.0;
constexpr double RampOffset = 27.0;
constexpr double RampOpened = 5.0;
constexpr double RampClosing = 17.0;
constexpr double RampClosed = 22.0;

// 화염 길이의 배율이다: 순항 추력에서 1이다.
constexpr double FlameIdle = 0.4;
// 애프터버너의 세기 1이 더하는 화염의 길이와 굵기의 배율이다.
constexpr double BurnerLength = 2.0;
constexpr double BurnerWidth = 0.35;

double Ease(double from, double to, double value) noexcept {
    return rocks::math::SmoothStep(from, to, value);
}

// -1과 1 사이로 부드럽게 눌러 담는다. 1이면 0.71이다.
double Soft(double value) noexcept {
    return value / rocks::math::Sqrt(1.0 + value * value);
}

// from에서 to까지의 기체 좌표 회전 속도(도/초)다: x는 오른쪽으로 구름, y는 기수 올림, z는
// 오른쪽으로 돎이다.
rocks::Vec3d BodyRates(const rocks::Quatd& from, const rocks::Quatd& to, double step) noexcept {
    const rocks::Quatd turn = from.Conjugate() * to;
    const double sign = turn.w < 0.0 ? -1.0 : 1.0;
    const double scale = sign * rocks::math::RadiansToDegrees(2.0 / step);
    return rocks::Vec3d(-turn.x * scale, -turn.y * scale, turn.z * scale);
}

rocks::Span<const SkyCarrierJoint> JointsOf(SkyCarrierAirframe airframe) noexcept {
    using Joints = rocks::Span<const SkyCarrierJoint>;
    return airframe == SkyCarrierAirframe::Lifter    ? Joints(SkyCarrierLifterJoints)
           : airframe == SkyCarrierAirframe::Fighter ? Joints(SkyCarrierFighterJoints)
                                                     : Joints();
}

rocks::Span<const SkyCarrierRam> RamsOf(SkyCarrierAirframe airframe) noexcept {
    using Rams = rocks::Span<const SkyCarrierRam>;
    return airframe == SkyCarrierAirframe::Lifter ? Rams(SkyCarrierLifterRams) : Rams();
}

rocks::Vec3d VectorOf(const SkyCarrierOffset& offset) noexcept {
    return rocks::Vec3d(offset.x, offset.y, offset.z);
}

// 부모 좌표에서 부품의 자리와 회전이다.
SkyCarrierPose LocalOf(const SkyCarrierJoint& joint, float value) noexcept {
    SkyCarrierPose pose;
    pose.location = VectorOf(joint.pivot) + VectorOf(joint.slide) * static_cast<double>(value);
    const auto turn = rocks::Quatd::TryFromAxisAngle(
        VectorOf(joint.axis), rocks::math::DegreesToRadians(static_cast<double>(joint.turn) *
                                                            static_cast<double>(value)));
    // 표의 축은 단위 벡터라 실패하지 않는다.
    pose.rotation = turn ? turn.Value() : rocks::Quatd::Identity();
    return pose;
}

rocks::Result<void> Move(rocks::World& world, rocks::ObjectHandle component,
                         const SkyCarrierPose& pose) noexcept {
    if (component.IsNull()) {
        return rocks::Result<void>::Success();
    }

    return world.With<rocks::SceneComponent>(component,
                                             [&pose](rocks::SceneComponent& scene) noexcept {
                                                 rocks::Transform at = scene.RelativeTransform();
                                                 at.translation = pose.location;
                                                 at.rotation = pose.rotation;
                                                 return scene.SetRelativeTransform(at);
                                             });
}

// from에서 to를 보는 자세다. 위쪽은 기체의 옆 방향과 직각이다.
SkyCarrierPose Aimed(const rocks::Vec3d& from, const rocks::Vec3d& to) noexcept {
    const rocks::Vec3d forward = SkyCarrierDirection(to - from);
    SkyCarrierPose pose;
    pose.location = from;
    pose.rotation = SkyCarrierFacing(forward, rocks::Cross(forward, rocks::Vec3d(0.0, 1.0, 0.0)));
    return pose;
}

} // namespace

SkyCarrierControls SkyCarrierSteer(SkyCarrierAirframe airframe, const SkyCarrierPose (&around)[3],
                                   double seconds, rocks::uint32 seed) noexcept {
    SkyCarrierControls controls;
    if (airframe == SkyCarrierAirframe::Fixed) {
        return controls;
    }

    const bool lifter = airframe == SkyCarrierAirframe::Lifter;
    const Handling& handling = lifter ? LifterHandling : FighterHandling;
    const rocks::Vec3d before =
        BodyRates(around[0].rotation, around[1].rotation, SkyCarrierSteerStep);
    const rocks::Vec3d after =
        BodyRates(around[1].rotation, around[2].rotation, SkyCarrierSteerStep);
    const rocks::Vec3d rate = (before + after) * 0.5;
    const double kick = (after.x - before.x) / SkyCarrierSteerStep;
    const double roll = Soft(rate.x / handling.roll + kick / handling.rollKick);
    const double pull = Soft(rate.y / handling.pitch);
    const double yaw = Soft(rate.z / handling.yaw);

    const rocks::Vec3d velocity =
        (around[2].location - around[0].location) * (0.5 / SkyCarrierSteerStep);
    const rocks::Vec3d acceleration =
        (around[2].location - around[1].location * 2.0 + around[0].location) *
        (1.0 / (SkyCarrierSteerStep * SkyCarrierSteerStep));
    const double push =
        rocks::Dot(acceleration, around[1].rotation.RotateVector(rocks::Vec3d(1.0, 0.0, 0.0)));
    controls.throttle = static_cast<float>(
        rocks::math::Clamp(CruiseThrottle + (1.0 - CruiseThrottle) * push / FullPush, 0.25, 1.0));

    const auto wave = [seconds, seed](double speed, double phase) noexcept {
        const double at = seconds * speed + phase + 2.4 * static_cast<double>(seed);
        return Flutter * (rocks::math::Sin(at) + 0.6 * rocks::math::Sin(at * 2.7 + 1.0));
    };
    const auto set = [&controls](Channel channel, double value) noexcept {
        controls[channel] = static_cast<float>(rocks::math::Clamp(value, -1.0, 1.0));
    };
    // 오른쪽으로 구르면 왼쪽 뒷전이 내려가고, 기수를 들면 꼬리날개 뒷전이 올라간다. 방향타는
    // +가 왼쪽(좌현)이다.
    set(Channel::AileronL, roll + wave(1.9, 0.0));
    set(Channel::AileronR, -roll + wave(2.1, 1.3));
    set(Channel::ElevatorL, -pull + (lifter ? 0.0 : 0.35 * roll) + wave(1.6, 2.1));
    set(Channel::ElevatorR, -pull - (lifter ? 0.0 : 0.35 * roll) + wave(1.6, 2.4));
    set(Channel::RudderL, -yaw + wave(1.3, 0.7));
    set(Channel::RudderR, -yaw + wave(1.3, 0.7));
    if (!lifter) {
        // 전투기의 안쪽 조종면은 도움날개를 거든다.
        set(Channel::FlapL, 0.45 * roll);
        set(Channel::FlapR, -0.45 * roll);
        return controls;
    }

    const double flap = 1.0 - Ease(FlapSlow, FlapFast, velocity.Length());
    set(Channel::FlapL, flap + 0.2 * roll);
    set(Channel::FlapR, flap - 0.2 * roll);
    set(Channel::Stick, -pull);
    controls[Channel::MainLeg] = 1.0f;
    controls[Channel::Bogie] = 1.0f;
    controls[Channel::NoseLeg] = 1.0f;
    return controls;
}

void SkyCarrierLaunchControls(double seconds, double height,
                              SkyCarrierControls& controls) noexcept {
    const double up = Ease(GearStart, GearEnd, seconds);
    const auto leg = static_cast<float>(up);
    controls[Channel::Ramp] = static_cast<float>(1.0 - Ease(RampCloseStart, RampCloseEnd, seconds));
    controls[Channel::Fold] = static_cast<float>(1.0 - Ease(WingStart, WingEnd, seconds));
    controls[Channel::MainLeg] = leg;
    controls[Channel::Bogie] = leg;
    controls[Channel::NoseLeg] = leg;
    const auto doors = static_cast<float>(1.0 - Ease(GearEnd - 0.2, DoorEnd, seconds));
    controls[Channel::MainDoors] = doors;
    controls[Channel::NoseDoors] = doors;
    // 무게가 빠지면 다리가 늘어나고, 접으면서 다시 줄인다.
    controls[Channel::Oleo] = static_cast<float>(rocks::math::Clamp(height / Stroke, 0.0, 1.0) *
                                                 (1.0 - Ease(GearStart, GearStart + 1.4, seconds)));
    controls.throttle =
        static_cast<float>(0.12 + 0.4 * Ease(CheckEnd - 0.8, CheckEnd + 1.2, seconds) +
                           0.48 * Ease(PushStart, PushEnd, seconds));

    // 뜨기 전에 조종간을 한 바퀴 돌려 조종면이 끝까지 움직이는지 본다.
    const double age = (seconds - CheckStart) / (CheckEnd - CheckStart);
    if (age <= 0.0 || age >= 1.0) {
        return;
    }

    constexpr double Tau = 6.283185307179586;
    const double held = Ease(0.0, 0.15, age) * (1.0 - Ease(0.85, 1.0, age));
    const auto side = static_cast<float>(held * rocks::math::Sin(Tau * 1.5 * age));
    const auto pull = static_cast<float>(held * rocks::math::Cos(Tau * 1.5 * age));
    controls[Channel::AileronL] = side;
    controls[Channel::AileronR] = -side;
    controls[Channel::ElevatorL] = pull;
    controls[Channel::ElevatorR] = pull;
    controls[Channel::RudderL] = side;
    controls[Channel::RudderR] = side;
    controls[Channel::Stick] = pull;
}

SkyCarrierControls SkyCarrierParkedControls(double lapSeconds) noexcept {
    SkyCarrierControls controls;
    controls[Channel::Fold] = 1.0f;
    controls[Channel::MainDoors] = 1.0f;
    controls[Channel::NoseDoors] = 1.0f;
    controls.throttle = 0.0f;
    const double age =
        rocks::math::Fmod(rocks::math::Max(lapSeconds, 0.0) + RampPeriod - RampOffset, RampPeriod);
    controls[Channel::Ramp] =
        static_cast<float>(Ease(0.0, RampOpened, age) * (1.0 - Ease(RampClosing, RampClosed, age)));
    return controls;
}

rocks::Result<void> SkyCarrierRig::Apply(rocks::World& world,
                                         const SkyCarrierControls& controls) noexcept {
    const rocks::Span<const SkyCarrierJoint> table = JointsOf(airframe);
    // 부품의 기체 좌표 자세다(램의 끝을 찾는다).
    SkyCarrierPose placed[MaxJoints];
    bool moved[MaxJoints] = {};
    for (rocks::usize index = 0; index < table.Size(); ++index) {
        const SkyCarrierJoint& joint = table[index];
        const float value = controls[joint.channel];
        const SkyCarrierPose local = LocalOf(joint, value);
        moved[index] = !placed_ || value != applied_[index];
        if (moved[index]) {
            if (auto set = Move(world, joints[index], local); !set) {
                return set;
            }

            applied_[index] = value;
        }

        placed[index] = local;
        if (joint.parent >= 0) {
            const SkyCarrierPose& parent = placed[joint.parent];
            placed[index].location = parent.location + parent.rotation.RotateVector(local.location);
            placed[index].rotation = parent.rotation * local.rotation;
            moved[index] = moved[index] || moved[joint.parent];
        }
    }

    const rocks::Span<const SkyCarrierRam> rams = RamsOf(airframe);
    for (rocks::usize index = 0; index < rams.Size(); ++index) {
        const SkyCarrierRam& ram = rams[index];
        if (!moved[ram.joint]) {
            continue;
        }

        const SkyCarrierPose& joint = placed[ram.joint];
        const rocks::Vec3d from = VectorOf(ram.anchor);
        const rocks::Vec3d to = joint.location + joint.rotation.RotateVector(VectorOf(ram.end));
        auto set = Move(world, sleeves[index], Aimed(from, to));
        if (set) {
            set = Move(world, rods[index], Aimed(to, from));
        }

        if (!set) {
            return set;
        }
    }

    // 추력이 눈에 띄게 달라졌을 때만 화염 길이를 바꾼다.
    if (!placed_ || rocks::math::Abs(controls.throttle - throttle_) > 0.004f ||
        rocks::math::Abs(controls.burner - burner_) > 0.004f) {
        throttle_ = controls.throttle;
        burner_ = controls.burner;
        const double length = FlameIdle +
                              (1.0 - FlameIdle) * static_cast<double>(throttle_) / CruiseThrottle +
                              BurnerLength * static_cast<double>(burner_);
        const double width = 1.0 + BurnerWidth * static_cast<double>(burner_);
        for (rocks::usize index = 0; index < exhaustCount; ++index) {
            const rocks::Vec3d scale(exhaustScales[index].x * length,
                                     exhaustScales[index].y * width,
                                     exhaustScales[index].z * width);
            auto set = world.With<rocks::SceneComponent>(
                exhausts[index], [&scale](rocks::SceneComponent& scene) noexcept {
                    return scene.SetRelativeScale(scale);
                });
            if (!set) {
                return set;
            }
        }
    }

    placed_ = true;
    return rocks::Result<void>::Success();
}

} // namespace sandbox
