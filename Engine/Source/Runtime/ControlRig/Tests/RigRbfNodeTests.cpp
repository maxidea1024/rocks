#include "RigTimedProbe.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigRbfInputType.generated.h>
#include <ControlRig/RigRbfInterpolateProperties.generated.h>
#include <ControlRig/RigRbfKernel.generated.h>
#include <ControlRig/RigRbfRotationDistance.generated.h>
#include <ControlRig/RigRbfVectorDistance.generated.h>

// 보기마다의 값을 가까움으로 섞는 노드를 시험한다(Docs/Design/ControlRig 14.4절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_rbf_node_tests_file {

namespace {

using Type = RigValueType;
using Turn = RigRbfRotationDistance;
using Place = RigRbfVectorDistance;
using Kernel = RigRbfKernel;

constexpr StringView RbfNodes[] = {"Rig.RbfInterpolate"};
constexpr Kernel Kernels[] = {Kernel::Gaussian, Kernel::Exponential, Kernel::Linear, Kernel::Cubic,
                              Kernel::Quintic};
constexpr Turn Turns[] = {Turn::ArcLength, Turn::Euclidean, Turn::SwingAngle, Turn::TwistAngle};
constexpr Place Places[] = {Place::Euclidean, Place::Manhattan, Place::ArcLength};

const Vec3d UnitX(1.0, 0.0, 0.0);
const Vec3d UnitY(0.0, 1.0, 0.0);
const Vec3d UnitZ(0.0, 0.0, 1.0);

struct RbfOptions {
    RigRbfInputType input = RigRbfInputType::Quaternion;
    Turn turn = Turn::ArcLength;
    Place place = Place::Euclidean;
    Kernel kernel = Kernel::Gaussian;
};

RbfOptions Rotations(Turn turn, Kernel kernel = Kernel::Gaussian) noexcept {
    return RbfOptions{RigRbfInputType::Quaternion, turn, Place::Euclidean, kernel};
}

RbfOptions Vectors(Place place, Kernel kernel = Kernel::Gaussian) noexcept {
    return RbfOptions{RigRbfInputType::Vector, Turn::ArcLength, place, kernel};
}

struct RbfProbe : RigNodeProbe {
    explicit RbfProbe(const RbfOptions& options, Type value = Type::Float) noexcept
        : RigNodeProbe("Rig.RbfInterpolate", value, SettingsOf(options)),
          radius(options.input == RigRbfInputType::Quaternion &&
                         (options.turn == Turn::SwingAngle || options.turn == Turn::TwistAngle)
                     ? 5
                     : 4),
          normalize(radius + 1) {
    }

    static RigNodeSettings SettingsOf(const RbfOptions& options) noexcept {
        return RigNodeSettings::With<RigRbfInterpolateProperties>(
            [&options](nodegraph::NodePropertyWriter& writer) noexcept {
                CHECK(writer.WriteEnum("inputType", options.input));
                CHECK(writer.WriteEnum("rotationDistance", options.turn));
                CHECK(writer.WriteEnum("vectorDistance", options.place));
                CHECK(writer.WriteEnum("kernel", options.kernel));
            });
    }

    template <typename T>
    void Aim(const T& value) noexcept {
        Input(0).Get<T>() = value;
    }

    template <typename T>
    void Add(const T& target, double value = 0.0) noexcept {
        const RigValueSlot targets = Input(1);
        const RigValueSlot values = Input(2);
        const uint32 count = static_cast<uint32>(targets.AsArray().Count());
        CHECK(targets.Resize(count + 1) && values.Resize(count + 1));
        targets.Values<T>()[count] = target;
        if (values.Type() == Type::Float) {
            values.Values<double>()[count] = value;
        }
    }

    double Weight(uint32 index) noexcept {
        return Output(1).Values<double>()[index];
    }

    double Number() noexcept {
        return Output(0).Get<double>();
    }

    void MustRun() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }

    bool Fails(RigNodeError error) noexcept {
        return IsFailure(Run(), error, RigElementKey());
    }

    uint32 radius;
    uint32 normalize;
};

// 방향으로도 비틀림으로도 서로 60도 넘게 떨어진 회전 여섯이다. 비트는 축은 X다.
Quatd SpreadRotation(uint32 index) noexcept {
    const Quatd swings[] = {Quatd::Identity(),  About(UnitZ, 90.0),  About(UnitZ, -90.0),
                            About(UnitY, 90.0), About(UnitY, -90.0), About(UnitZ, 180.0)};
    return swings[index] * About(UnitX, 60.0 * index);
}

Vec3d SpreadVector(uint32 index) noexcept {
    const Vec3d places[] = {Vec3d(6.0, 0.0, 0.0),  Vec3d(0.0, 7.0, 0.0),  Vec3d(0.0, 0.0, 8.0),
                            Vec3d(-6.0, 0.0, 0.0), Vec3d(0.0, -7.0, 0.0), Vec3d(0.0, 0.0, -8.0)};
    return places[index];
}

constexpr uint32 SpreadCount = 6;

double FalloffOf(Kernel kernel, double ratio) noexcept {
    switch (kernel) {
    case Kernel::Gaussian:
        return platform::PlatformMath::Exp(-ratio * ratio);
    case Kernel::Exponential:
        return platform::PlatformMath::Exp(-2.0 * ratio);
    case Kernel::Linear:
        return ratio < 1.0 ? 1.0 - ratio : 0.0;
    case Kernel::Cubic:
        return ratio < 1.0 ? 1.0 - platform::PlatformMath::Pow(ratio, 3.0) : 0.0;
    case Kernel::Quintic:
        return ratio < 1.0 ? 1.0 - platform::PlatformMath::Pow(ratio, 5.0) : 0.0;
    }

    return 0.0;
}

// 목표 둘의 가중은 손으로 풀린다. first와 second는 입력에서, between은 목표 사이의 거리다.
void CheckTwoWeights(RbfProbe& probe, Kernel kernel, double radius, double first, double second,
                     double between) noexcept {
    const double one = FalloffOf(kernel, first / radius);
    const double two = FalloffOf(kernel, second / radius);
    const double both = FalloffOf(kernel, between / radius);
    const double divisor = 1.0 - both * both;
    const double expected[] = {math::Clamp((one - both * two) / divisor, 0.0, 1.0),
                               math::Clamp((two - both * one) / divisor, 0.0, 1.0)};
    probe.MustRun();
    CHECK(math::Abs(probe.Weight(0) - expected[0]) < 1.0e-9);
    CHECK(math::Abs(probe.Weight(1) - expected[1]) < 1.0e-9);
}

} // namespace

} // namespace rig_rbf_node_tests_file

namespace rocks::rig_test {

Span<const StringView> RbfNodeTests() noexcept {
    return rig_rbf_node_tests_file::RbfNodes;
}

} // namespace rocks::rig_test

namespace rig_rbf_node_tests_file {

// 목표 위에서는 그 값 그대로고 다른 목표의 가중은 0이다.
TEST(RigRbf_GivesTheValueOnATarget) {
    for (const Type type :
         {Type::Float, Type::Vec3, Type::Quaternion, Type::Transform, Type::Color}) {
        for (const Kernel kernel : Kernels) {
            for (uint32 choice = 0; choice < 7; ++choice) {
                const bool isTurn = choice < 4;
                RbfProbe probe(isTurn ? Rotations(Turns[choice], kernel)
                                      : Vectors(Places[choice - 4], kernel),
                               type);
                probe.Input(probe.radius).Get<double>() = isTurn || choice == 6 ? 70.0 : 8.0;
                SpatialRandom random(choice + 1);
                double values[SpreadCount][RigPinDefault::MaxNumbers] = {};
                for (uint32 index = 0; index < SpreadCount; ++index) {
                    if (isTurn) {
                        probe.Add(SpreadRotation(index));
                    } else {
                        probe.Add(SpreadVector(index));
                    }

                    const Quatd turn = random.Rotation();
                    const double rotation[] = {turn.x, turn.y, turn.z, turn.w};
                    for (uint32 number = 0; number < RigPinDefault::MaxNumbers; ++number) {
                        const bool isTurned =
                            number < 4 && (type == Type::Quaternion || type == Type::Transform);
                        values[index][number] =
                            isTurned ? rotation[number] : random.Between(-9.0, 9.0);
                    }

                    probe.WriteValue(type, values[index], probe.Input(2).Item(index));
                }

                for (uint32 index = 0; index < SpreadCount; ++index) {
                    if (isTurn) {
                        // 부호만 다른 회전은 같은 회전이다.
                        const Quatd target = SpreadRotation(index);
                        probe.Aim(index % 2 == 0
                                      ? target
                                      : Quatd(-target.x, -target.y, -target.z, -target.w));
                    } else {
                        probe.Aim(SpreadVector(index));
                    }

                    probe.MustRun();
                    for (uint32 each = 0; each < SpreadCount; ++each) {
                        CHECK(math::Abs(probe.Weight(each) - (each == index ? 1.0 : 0.0)) < 1.0e-6);
                    }

                    double found[RigPinDefault::MaxNumbers] = {};
                    const uint32 count = RigNodeProbe::ReadValue(probe.Output(0), found);
                    double sign = 1.0;
                    if (type == Type::Quaternion || type == Type::Transform) {
                        double dot = 0.0;
                        for (uint32 number = 0; number < 4; ++number) {
                            dot += found[number] * values[index][number];
                        }

                        sign = dot < 0.0 ? -1.0 : 1.0;
                    }

                    for (uint32 number = 0; number < count; ++number) {
                        const double given = values[index][number];
                        CHECK(math::Abs(found[number] * (number < 4 ? sign : 1.0) - given) <
                              1.0e-4);
                    }
                }
            }
        }
    }
}

// 거리와 모양이 적은 식대로인지, 손으로 푼 두 목표의 가중과 견준다.
TEST(RigRbf_UsesTheChosenDistanceAndKernel) {
    for (const Kernel kernel : Kernels) {
        RbfProbe straight(Vectors(Place::Euclidean, kernel));
        RbfProbe manhattan(Vectors(Place::Manhattan, kernel));
        for (RbfProbe* const probe : {&straight, &manhattan}) {
            probe->Add(Vec3d());
            probe->Add(Vec3d(3.0, 4.0, 0.0));
            probe->Aim(Vec3d(0.0, 4.0, -1.0));
            probe->Input(probe->radius).Get<double>() = 6.0;
        }

        CheckTwoWeights(straight, kernel, 6.0, math::Sqrt(17.0), math::Sqrt(10.0), 5.0);
        CheckTwoWeights(manhattan, kernel, 6.0, 5.0, 4.0, 7.0);

        RbfProbe direction(Vectors(Place::ArcLength, kernel));
        direction.Add(Vec3d(2.0, 0.0, 0.0));
        direction.Add(Vec3d(0.0, 500.0, 0.0));
        direction.Aim(About(UnitZ, 30.0).RotateVector(Vec3d(0.01, 0.0, 0.0)));
        CHECK(direction.Input(direction.radius).Get<double>() == 45.0);
        direction.Input(direction.radius).Get<double>() = 80.0;
        CheckTwoWeights(direction, kernel, 80.0, 30.0, 60.0, 90.0);

        // 비트는 축에 수직으로 돌면 흔드는 각이고, 그 축으로 돌면 비트는 각이다. 다른 쪽으로 더
        // 돌려도 같다.
        for (const Turn turn : Turns) {
            const bool isSwing = turn == Turn::SwingAngle;
            const bool isTwist = turn == Turn::TwistAngle;
            RbfProbe probe(Rotations(turn, kernel));
            if (isSwing || isTwist) {
                probe.Input(4).Get<Vec3d>() = isTwist ? Vec3d(0.0, 0.0, 3.0) : UnitX;
            }

            const Quatd before = isTwist ? About(UnitX, 50.0) : Quatd::Identity();
            const Quatd after = isSwing ? About(UnitX, 70.0) : Quatd::Identity();
            probe.Add(before * About(UnitZ, 0.0));
            probe.Add(About(UnitZ, 90.0) * after);
            probe.Aim(before * About(UnitZ, 30.0) * after);
            CHECK(probe.Input(probe.radius).Get<double>() == 45.0);
            probe.Input(probe.radius).Get<double>() = 80.0;
            const auto measure = [turn](double degrees) noexcept {
                // 성분의 거리를 도로 적은 것이다.
                return turn == Turn::Euclidean ? 2.0 * math::Sin(degrees * Pi / 720.0) * 180.0 / Pi
                                               : degrees;
            };
            CheckTwoWeights(probe, kernel, 80.0, measure(30.0), measure(60.0), measure(90.0));
        }
    }
}

// 어느 목표에서도 멀면 Default다. Normalize면 가까운 정도의 비로 나눈다.
TEST(RigRbf_FillsTheRestWithTheDefault) {
    RbfProbe probe(Vectors(Place::Euclidean));
    probe.Input(3).Get<double>() = 7.0;
    probe.MustRun();
    CHECK(probe.Number() == 7.0 && probe.Output(1).AsArray().Count() == 0);

    // 하나뿐인 목표도 멀어지면 Default로 간다.
    probe.Add(Vec3d(), 107.0);
    probe.Aim(Vec3d(5.0, 0.0, 0.0));
    probe.MustRun();
    const double near = platform::PlatformMath::Exp(-1.0);
    CHECK(math::Abs(probe.Number() - (7.0 + 100.0 * near)) < 1.0e-9);
    probe.Input(probe.normalize).Get<bool>() = true;
    probe.MustRun();
    CHECK(math::Abs(probe.Number() - 107.0) < 1.0e-12);

    probe.Add(Vec3d(20.0, 0.0, 0.0), 7.0);
    probe.Aim(Vec3d(10.0, 0.0, 0.0));
    probe.MustRun();
    CHECK(math::Abs(probe.Number() - 57.0) < 1.0e-9);
    CHECK(math::Abs(probe.Weight(0) - 0.5) < 1.0e-12 && math::Abs(probe.Weight(1) - 0.5) < 1.0e-12);
    probe.Aim(Vec3d(1.0e6, 0.0, 0.0));
    probe.MustRun();
    CHECK(probe.Number() == 7.0 && probe.Weight(0) == 0.0);
    probe.Input(probe.normalize).Get<bool>() = false;
    probe.MustRun();
    CHECK(probe.Number() == 7.0);
}

// 회전은 짧은 쪽으로 섞는다. 값의 부호는 결과를 바꾸지 않는다.
TEST(RigRbf_BlendsRotationsTheShortWay) {
    for (uint32 signs = 0; signs < 8; ++signs) {
        RbfProbe probe(Vectors(Place::Euclidean, Kernel::Linear), Type::Quaternion);
        const auto signedTurn = [signs](uint32 bit, double degrees) noexcept {
            const Quatd turn = About(UnitZ, degrees);
            return (signs >> bit) % 2 == 0 ? turn : Quatd(-turn.x, -turn.y, -turn.z, -turn.w);
        };
        probe.Add(Vec3d());
        probe.Add(Vec3d(5.0, 0.0, 0.0));
        probe.Input(2).Values<Quatd>()[0] = signedTurn(0, 170.0);
        probe.Input(2).Values<Quatd>()[1] = signedTurn(1, -150.0);
        probe.Input(3).Get<Quatd>() = signedTurn(2, 170.0);
        probe.Aim(Vec3d(2.5, 0.0, 0.0));
        probe.MustRun();
        CHECK(GapOf(probe.Output(0).Get<Quatd>(), About(UnitZ, 190.0)) < 1.0e-9);
    }
}

// 가중이 0인 목표는 어디에 적어도 결과를 바꾸지 않는다. 179도와 181도 사이를 끊김 없이 지난다.
TEST(RigRbf_IgnoresTheFarRotation) {
    for (uint32 far = 0; far < 3; ++far) {
        RbfProbe probe(Vectors(Place::Euclidean, Kernel::Linear), Type::Quaternion);
        double degrees[3];
        uint32 used = 0;
        for (uint32 index = 0; index < 3; ++index) {
            const bool isFar = index == far;
            probe.Add(Vec3d(isFar ? 100.0 : 5.0 * used, 0.0, 0.0));
            degrees[index] = isFar ? 0.0 : 179.0 + 2.0 * used;
            used += isFar ? 0 : 1;
        }

        for (uint32 index = 0; index < 3; ++index) {
            probe.Input(2).Values<Quatd>()[index] = About(UnitZ, degrees[index]);
        }

        for (uint32 step = 0; step <= 20; ++step) {
            const double part = step / 20.0;
            probe.Aim(Vec3d(5.0 * part, 0.0, 0.0));
            probe.MustRun();
            CHECK(probe.Weight(far) == 0.0);
            CHECK(GapOf(probe.Output(0).Get<Quatd>(), About(UnitZ, 179.0 + 2.0 * part)) < 1.0e-5);
        }
    }
}

// 서로 반대쪽인 회전이 같은 가중으로 맞서면 앞의 것이다.
TEST(RigRbf_OppositeRotationsKeepOne) {
    RbfProbe probe(Vectors(Place::Euclidean, Kernel::Linear), Type::Quaternion);
    probe.Add(Vec3d());
    probe.Add(Vec3d(5.0, 0.0, 0.0));
    probe.Input(2).Values<Quatd>()[1] = Quatd(0.0, 0.0, 1.0, 0.0);
    probe.Aim(Vec3d(2.5, 0.0, 0.0));
    probe.MustRun();
    CHECK(GapOf(probe.Output(0).Get<Quatd>(), Quatd::Identity()) < 1.0e-12);
}

TEST(RigRbf_ReportsWrongInputs) {
    RbfProbe probe(Rotations(Turn::ArcLength));
    probe.Add(Quatd::Identity(), 1.0);
    probe.Add(About(UnitX, 60.0), 2.0);
    probe.MustRun();

    CHECK(probe.Input(2).Resize(3));
    CHECK(probe.Fails(Invalid));
    CHECK(probe.Input(2).Resize(2));
    for (const double radius : {0.0, -1.0}) {
        probe.Input(probe.radius).Get<double>() = radius;
        CHECK(probe.Fails(Invalid));
    }

    probe.Input(probe.radius).Get<double>() = NotNumber;
    CHECK(probe.Fails(NotFinite));
    probe.Input(probe.radius).Get<double>() = 45.0;
    probe.Aim(Quatd(0.0, 0.0, 0.0, 0.0));
    CHECK(probe.Fails(Invalid));
    probe.Aim(Quatd::Identity());
    probe.Input(2).Values<double>()[1] = NotNumber;
    CHECK(probe.Fails(NotFinite));
    probe.Input(2).Values<double>()[1] = 2.0;

    // 같은 목표가 둘이면 풀 수 없다. 두 번째 실행도 기억만 보고 알린다.
    const Quatd same = About(UnitX, 60.0);
    probe.Add(Quatd(-same.x, -same.y, -same.z, -same.w), 3.0);
    CHECK(probe.Fails(Invalid) && probe.Fails(Invalid));
    probe.Input(1).Values<Quatd>()[2] = About(UnitX, 60.001);
    CHECK(probe.Fails(Invalid));
    probe.Input(1).Values<Quatd>()[2] = About(UnitX, 120.0);
    probe.MustRun();

    RbfProbe direction(Vectors(Place::ArcLength));
    direction.Add(UnitX);
    CHECK(direction.Fails(Invalid));
    direction.Aim(UnitY);
    direction.MustRun();
    direction.Input(1).Values<Vec3d>()[0] = Vec3d();
    CHECK(direction.Fails(Invalid));

    RbfProbe twist(Rotations(Turn::TwistAngle));
    twist.Add(Quatd::Identity());
    twist.MustRun();
    twist.Input(4).Get<Vec3d>() = Vec3d();
    CHECK(twist.Fails(Invalid));
}

// 목표는 64개까지다.
TEST(RigRbf_LimitsTheTargets) {
    RbfProbe probe(Vectors(Place::Euclidean, Kernel::Exponential));
    SpatialRandom random(5);
    for (uint32 index = 0; index < 64; ++index) {
        probe.Add(Vec3d(index % 8 * 4.0, index / 8 * 4.0, 0.0), random.Between(-5.0, 5.0));
    }

    for (uint32 index = 0; index < 64; index += 7) {
        probe.Aim(probe.Input(1).Values<Vec3d>()[index]);
        probe.MustRun();
        CHECK(math::Abs(probe.Number() - probe.Input(2).Values<double>()[index]) < 1.0e-6);
    }

    probe.Add(Vec3d(100.0, 0.0, 0.0));
    CHECK(probe.Fails(RigNodeError::LimitExceeded));
}

// 목표나 설정이 바뀌면 다시 풀고, 그대로면 할당하지도 다시 풀지도 않는다. 기억을 얻지 못해도 답은
// 같다.
TEST(RigRbf_RemembersTheSolvedTargets) {
    SpatialRandom random(11);
    RbfProbe kept(Vectors(Place::Euclidean));
    for (uint32 round = 0; round < 60; ++round) {
        if (round % 3 == 0) {
            const uint32 count = 1 + round / 3 % 5;
            CHECK(kept.Input(1).Resize(count) && kept.Input(2).Resize(count));
            for (uint32 index = 0; index < count; ++index) {
                kept.Input(1).Values<Vec3d>()[index] = SpreadVector(index) + random.Vector(1.0);
                kept.Input(2).Values<double>()[index] = random.Between(-9.0, 9.0);
            }
        } else if (round % 3 == 1) {
            kept.Input(kept.radius).Get<double>() = random.Between(2.0, 6.0);
        }

        kept.Aim(random.Vector());
        kept.MustRun();
        const double found = kept.Number();
        for (uint64 attempt = 1; attempt < 10; ++attempt) {
            RbfProbe fresh(Vectors(Place::Euclidean));
            fresh.Aim(kept.Input(0).Get<Vec3d>());
            fresh.Input(fresh.radius).Get<double>() = kept.Input(kept.radius).Get<double>();
            for (uint32 index = 0; index < kept.Input(1).AsArray().Count(); ++index) {
                fresh.Add(kept.Input(1).Values<Vec3d>()[index],
                          kept.Input(2).Values<double>()[index]);
            }

            fresh.counting.FailOnAttempt(attempt);
            const RigExecuteResult result = fresh.Run();
            fresh.counting.DisableFailure();
            CHECK(result.isComplete);
            if (result.failureCount == 0) {
                CHECK(fresh.Number() == found);
            } else {
                CHECK(result.firstFailure.error == RigNodeError::OutOfMemory);
            }
        }
    }
}

// 비틀림이 반 바퀴를 넘고 축이 뒤집혀도 값이 튀지 않는다. 비트는 축이 정확히 뒤집힌 자리에서는
// 비틀림이 정해지지 않으므로, 비틀림만은 흔드는 각을 그대로 두고 돌린다.
TEST(RigRbf_ChangesSmoothly) {
    for (const Turn turn : Turns) {
        RbfProbe probe(Rotations(turn));
        probe.Input(probe.radius).Get<double>() = 60.0;
        for (uint32 index = 0; index < SpreadCount; ++index) {
            probe.Add(SpreadRotation(index), index * index * 1.0);
        }

        SpatialRandom random(static_cast<uint32>(turn) + 3);
        for (uint32 path = 0; path < 20; ++path) {
            const Vec3d axis = path == 0 ? UnitX : random.Rotation().RotateVector(UnitX);
            const Quatd start = path < 2 ? Quatd::Identity() : random.Rotation();
            const Vec3d sideways = About(UnitX, path * 40.0).RotateVector(UnitY);
            double before = 0.0;
            for (uint32 step = 0; step <= 1440; ++step) {
                probe.Aim(turn == Turn::TwistAngle
                              ? About(sideways, path * 8.0) * About(UnitX, step * 0.25)
                              : About(axis, step * 0.25) * start);
                probe.MustRun();
                CHECK(step == 0 || math::Abs(probe.Number() - before) < 1.0);
                before = probe.Number();
            }
        }
    }
}

} // namespace rig_rbf_node_tests_file
