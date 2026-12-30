#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <Core/Math/PerlinNoise.h>
#include <Platform/PlatformMath.h>

// 난수와 소음의 노드를 시험한다(Docs/Design/ControlRig 10.9절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_random_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView RandomNodeKeys[] = {"Rig.Math.Random", "Rig.Math.Noise"};

enum RandomPin : uint32 {
    Seed,
    RandomMinimum,
    RandomMaximum,
    Hold
};

enum NoisePin : uint32 {
    Place,
    Speed,
    Frequency,
    NoiseMinimum,
    NoiseMaximum
};

struct RandomProbe : RigNodeProbe {
    explicit RandomProbe(RigRandomType type = RigRandomType::Float, int32 seed = 0) noexcept
        : RigNodeProbe("Rig.Math.Random", Type::Float, type) {
        Input(Seed).Get<int32>() = seed;
        input.deltaSeconds = 0.25;
    }

    // 오류 없이 돌린 결과다.
    template <typename T = double>
    T Next() noexcept {
        CHECK(Run().failureCount == 0);
        return Output(0).Get<T>();
    }
};

struct NoiseProbe : RigNodeProbe {
    explicit NoiseProbe(RigNoiseType type = RigNoiseType::Float) noexcept
        : RigNodeProbe("Rig.Math.Noise", Type::Float, type) {
        input.deltaSeconds = 0.25;
    }

    template <typename T = double>
    T Next() noexcept {
        CHECK(Run().failureCount == 0);
        return Output(0).Get<T>();
    }
};

double NoiseAt(double place) noexcept {
    return math::PerlinNoise1D(static_cast<float>(place));
}

// 반복 안에서 Random을 부르고 결과를 log에 적는다. isRunning이 거짓이면 건너뛴다.
struct RandomLoop : RigProgramScene {
    explicit RandomLoop(uint32 iterations) noexcept {
        CHECK(RegisterBuiltInRigNodes(nodes));
        const RigOperand runs = tables.Variable(Text("runs"), tables.Constant(Type::Bool, 1));
        const RigOperand value = tables.Work(Type::Float);
        tables.Event(RigEvent::Forward);
        const uint32 skip = tables.JumpIfFalse(runs);
        const uint32 loop =
            tables.BeginLoop(tables.Constant(Type::Int, static_cast<double>(iterations)));
        (void)tables.Call("Rig.Math.Random", tables.Constant(Type::Int, 5), tables.Number(0.0),
                          tables.Number(1.0), tables.Number(0.0), value);
        Append(value);
        tables.EndLoop(loop);
        tables.PatchJump(skip);
        (void)tables.Emit(RigOpcode::End);
        Start();
    }

    Span<const double> Log() noexcept {
        return runner.Variable(log.Index()).Values<double>();
    }
};

// 겹친 반복 안의 Random이다. 안쪽의 횟수는 변수 inner다.
struct NestedRandomLoop : RigProgramScene {
    explicit NestedRandomLoop(uint32 outerCount) noexcept {
        CHECK(RegisterBuiltInRigNodes(nodes));
        const RigOperand innerCount = tables.Variable(Text("inner"), tables.Constant(Type::Int, 1));
        const RigOperand value = tables.Work(Type::Float);
        tables.Event(RigEvent::Forward);
        const uint32 outer =
            tables.BeginLoop(tables.Constant(Type::Int, static_cast<double>(outerCount)));
        const uint32 inner = tables.BeginLoop(innerCount);
        (void)tables.Call("Rig.Math.Random", tables.Constant(Type::Int, 5), tables.Number(0.0),
                          tables.Number(1.0), tables.Number(0.0), value);
        Append(value);
        tables.EndLoop(inner);
        tables.EndLoop(outer);
        (void)tables.Emit(RigOpcode::End);
        Start();
    }

    Span<const double> Log() noexcept {
        return runner.Variable(log.Index()).Values<double>();
    }
};

} // namespace

} // namespace rig_random_node_tests_file

namespace rocks::rig_test {

Span<const StringView> RandomNodeTests() noexcept {
    return rig_random_node_tests_file::RandomNodeKeys;
}

} // namespace rocks::rig_test

namespace rig_random_node_tests_file {

TEST(RigRandomNodes_TheSameSeedGivesTheSameSequence) {
    RandomProbe first;
    RandomProbe second;
    RandomProbe other(RigRandomType::Float, 1);
    uint32 sameCount = 0;
    double previous = -1.0;
    double sum = 0.0;
    for (uint32 run = 0; run < 1000; ++run) {
        const double value = first.Next();
        CHECK(value >= 0.0 && value < 1.0 && value != previous);
        CHECK(value == second.Next());
        sameCount += value == other.Next() ? 1 : 0;
        previous = value;
        sum += value;
    }

    CHECK(sameCount == 0);
    CHECK(sum > 450.0 && sum < 550.0);
}

TEST(RigRandomNodes_HoldKeepsTheValue) {
    RandomProbe probe;
    probe.Input(Hold).Get<double>() = 0.5;
    const double first = probe.Next();
    CHECK(probe.Next() == first);
    const double second = probe.Next();
    CHECK(second != first && probe.Next() == second && probe.Next() != second);

    // 음수면 바꾸지 않는다. 오래 지난 뒤 0으로 하면 바로 새로 뽑는다.
    probe.Input(Hold).Get<double>() = -1.0;
    const double kept = probe.Next();
    for (uint32 run = 0; run < 100; ++run) {
        CHECK(probe.Next() == kept);
    }

    probe.Input(Hold).Get<double>() = 0.0;
    CHECK(probe.Next() != kept);
}

// 멈춘 게임과 편집기에서 rig가 떨리지 않는다.
TEST(RigRandomNodes_NoTimeKeepsTheValue) {
    for (const double hold : {0.0, 0.1}) {
        RandomProbe probe;
        probe.Input(Hold).Get<double>() = hold;
        const double first = probe.Next();
        probe.input.deltaSeconds = 0.0;
        CHECK(probe.Next() == first && probe.Next() == first);
        probe.input.deltaSeconds = 0.25;
        CHECK(probe.Next() != first);
    }
}

TEST(RigRandomNodes_ChangingTheSeedStartsAgain) {
    RandomProbe probe;
    probe.Input(Hold).Get<double>() = -1.0;
    const double first = probe.Next();
    probe.Input(Seed).Get<int32>() = -7;
    const double second = probe.Next();
    CHECK(second != first && probe.Next() == second);
    probe.Input(Seed).Get<int32>() = 0;
    CHECK(probe.Next() == first);
}

TEST(RigRandomNodes_IntegersIncludeBothEnds) {
    RandomProbe probe(RigRandomType::Int);
    CHECK(probe.Input(RandomMaximum).Get<int32>() == 1);
    uint32 counts[3] = {};
    probe.Input(RandomMinimum).Get<int32>() = -1;
    for (uint32 run = 0; run < 600; ++run) {
        const int32 value = probe.Next<int32>();
        const bool isInside = value >= -1 && value <= 1;
        CHECK(isInside);
        counts[isInside ? value + 1 : 0] += 1;
    }

    CHECK(counts[0] > 100 && counts[1] > 100 && counts[2] > 100);
    // 거꾸로 적은 범위와 가장 넓은 범위다.
    probe.Input(RandomMinimum).Get<int32>() = 5;
    probe.Input(RandomMaximum).Get<int32>() = 3;
    bool isLowSeen = false;
    bool isHighSeen = false;
    for (uint32 run = 0; run < 100; ++run) {
        const int32 value = probe.Next<int32>();
        CHECK(value >= 3 && value <= 5);
        isLowSeen = isLowSeen || value == 3;
        isHighSeen = isHighSeen || value == 5;
    }

    CHECK(isLowSeen && isHighSeen);
    probe.Input(RandomMinimum).Get<int32>() = Lowest;
    probe.Input(RandomMaximum).Get<int32>() = Highest;
    bool isNegativeSeen = false;
    bool isPositiveSeen = false;
    for (uint32 run = 0; run < 100; ++run) {
        const int32 value = probe.Next<int32>();
        isNegativeSeen = isNegativeSeen || value < -1000000;
        isPositiveSeen = isPositiveSeen || value > 1000000;
    }

    CHECK(isNegativeSeen && isPositiveSeen);
}

TEST(RigRandomNodes_RangesOfNumbers) {
    RandomProbe probe;
    CHECK(probe.Input(RandomMaximum).Get<double>() == 1.0);
    const auto use = [&probe](double minimum, double maximum) noexcept {
        probe.Input(RandomMinimum).Get<double>() = minimum;
        probe.Input(RandomMaximum).Get<double>() = maximum;
        return probe.Next();
    };
    for (uint32 run = 0; run < 200; ++run) {
        const double value = use(4.0, -2.0);
        CHECK(value >= -2.0 && value < 4.0);
        CHECK(math::IsFinite(use(-Huge, Huge)));
        // 두 수 사이에 다른 수가 없다. 최대는 내지 않는다.
        CHECK(use(1.0, 1.0000000000000002) == 1.0);
    }

    // 같은 두 수의 사이는 그 수다. 반올림으로 한 끗 벗어나지 않는다.
    CHECK(use(3.5, 3.5) == 3.5);
    double place = -1.2512615939459824;
    for (uint32 run = 0; run < 2000; ++run) {
        CHECK(use(place, place) == place);
        place = place * -1.0123456789 + 0.001;
    }

    for (const double wrong : {NotNumber, platform::PlatformMath::Infinity<double>()}) {
        probe.Input(RandomMaximum).Get<double>() = wrong;
        CHECK(IsFailure(probe.Run(), NotFinite, RigElementKey()));
        CHECK(probe.Output(0).Get<double>() == 0.0);
    }

    CHECK(use(3.5, 3.5) == 3.5);
}

TEST(RigRandomNodes_WrongHoldKeepsTheValue) {
    RandomProbe probe;
    const double first = probe.Next();
    probe.Input(Hold).Get<double>() = NotNumber;
    CHECK(IsFailure(probe.Run(), NotFinite, RigElementKey()));
    CHECK(probe.Output(0).Get<double>() == first);
}

TEST(RigRandomNodes_VectorsHaveTheirOwnRanges) {
    RandomProbe probe(RigRandomType::Vec3);
    CHECK(probe.Input(RandomMaximum).Get<Vec3d>() == Vec3d(1.0, 1.0, 1.0));
    const Vec3d first = probe.Next<Vec3d>();
    CHECK(first.x != first.y && first.y != first.z && first.x != first.z);
    probe.Input(RandomMinimum).Get<Vec3d>() = Vec3d(0.0, 10.0, 5.0);
    probe.Input(RandomMaximum).Get<Vec3d>() = Vec3d(1.0, 8.0, 5.0);
    for (uint32 run = 0; run < 100; ++run) {
        const Vec3d value = probe.Next<Vec3d>();
        CHECK(value.x >= 0.0 && value.x < 1.0 && value.y >= 8.0 && value.y < 10.0);
        CHECK(value.z == 5.0);
    }
}

// 손가락 다섯이 같은 값을 받지 않는다. 건너뛰어도 처음부터 다시 뽑지 않는다.
TEST(RigRandomNodes_IterationsHaveTheirOwnSequences) {
    constexpr uint32 Iterations = 5;
    RandomLoop loop(Iterations);
    RandomLoop steady(Iterations);
    double seen[Iterations * 3];
    uint32 count = 0;
    for (uint32 run = 0; run < 3; ++run) {
        loop.Variable("runs").Get<bool>() = false;
        CHECK(loop.Run().failureCount == 0 && loop.Log().IsEmpty());
        loop.Variable("runs").Get<bool>() = true;
        CHECK(loop.Run().failureCount == 0 && steady.Run().failureCount == 0);
        REQUIRE(loop.Log().Size() == Iterations && steady.Log().Size() == Iterations);
        for (uint32 index = 0; index < Iterations; ++index) {
            const double value = loop.Log()[index];
            CHECK(value == steady.Log()[index]);
            for (uint32 other = 0; other < count; ++other) {
                CHECK(seen[other] != value);
            }

            seen[count++] = value;
        }

        loop.Variable("log").Clear();
        steady.Variable("log").Clear();
    }
}

// 겹친 반복에서도 수열은 바깥과 안쪽의 차례로만 정해진다. 안쪽을 몇 번 돌았는지와 상관없다.
TEST(RigRandomNodes_NestedSequencesDoNotDependOnHistory) {
    constexpr uint32 Outer = 3;
    constexpr uint32 Inner = 4;
    NestedRandomLoop full(Outer);
    NestedRandomLoop grown(Outer);
    full.Variable("inner").Get<int32>() = Inner;
    CHECK(full.Run().failureCount == 0);
    const Span<const double> expected = full.Log();
    REQUIRE(expected.Size() == Outer * Inner);
    for (uint32 first = 0; first < expected.Size(); ++first) {
        for (uint32 second = 0; second < first; ++second) {
            CHECK(expected[first] != expected[second]);
        }
    }

    // 안쪽을 한 번씩만 돌면 바깥의 첫 차례들이다.
    grown.Variable("inner").Get<int32>() = 1;
    CHECK(grown.Run().failureCount == 0);
    REQUIRE(grown.Log().Size() == Outer);
    for (uint32 outer = 0; outer < Outer; ++outer) {
        CHECK(grown.Log()[outer] == expected[outer * Inner]);
    }

    // 늘린 뒤 처음 도는 차례는 처음부터 다 돈 것과 같다.
    grown.Variable("log").Clear();
    grown.Variable("inner").Get<int32>() = Inner;
    CHECK(grown.Run().failureCount == 0);
    REQUIRE(grown.Log().Size() == Outer * Inner);
    for (uint32 index = 0; index < Outer * Inner; ++index) {
        CHECK((grown.Log()[index] == expected[index]) == (index % Inner != 0));
    }
}

TEST(RigNoiseNodes_FollowTheNoiseOfTheEngine) {
    NoiseProbe probe;
    CHECK(probe.Input(Speed).Get<double>() == 0.1 && probe.Input(Frequency).Get<double>() == 1.0);
    CHECK(probe.Input(NoiseMinimum).Get<double>() == -1.0 &&
          probe.Input(NoiseMaximum).Get<double>() == 1.0);
    probe.Input(Speed).Get<double>() = 2.0;
    probe.Input(Frequency).Get<double>() = 3.0;
    double time = 0.0;
    for (uint32 run = 0; run < 600; ++run) {
        const double value = -4.0 + 0.017 * run;
        probe.Input(Place).Get<double>() = value;
        CHECK(math::Abs(probe.Next() - NoiseAt(value * 3.0 + time)) < 1.0e-4);
        time += 0.5;
    }

    // 시간이 흐르지 않으면 그대로다.
    probe.input.deltaSeconds = 0.0;
    const double still = probe.Next();
    CHECK(probe.Next() == still);
}

TEST(RigNoiseNodes_StayInTheRange) {
    NoiseProbe probe;
    probe.Input(NoiseMinimum).Get<double>() = 3.0;
    probe.Input(NoiseMaximum).Get<double>() = 7.0;
    probe.Input(Speed).Get<double>() = 1.3;
    double lowest = 7.0;
    double highest = 3.0;
    for (uint32 run = 0; run < 3000; ++run) {
        const double value = probe.Next();
        CHECK(value >= 3.0 && value <= 7.0);
        lowest = math::Min(lowest, value);
        highest = math::Max(highest, value);
    }

    CHECK(lowest < 4.2 && highest > 5.8);
    double place = -1.2512615939459824;
    for (uint32 run = 0; run < 2000; ++run) {
        probe.Input(NoiseMinimum).Get<double>() = place;
        probe.Input(NoiseMaximum).Get<double>() = place;
        CHECK(probe.Next() == place);
        place = place * -1.0123456789 + 0.001;
    }

    // 최소가 더 크면 거꾸로다.
    probe.Input(NoiseMinimum).Get<double>() = 7.0;
    probe.Input(NoiseMaximum).Get<double>() = 3.0;
    for (uint32 run = 0; run < 200; ++run) {
        const double value = probe.Next();
        CHECK(value >= 3.0 && value <= 7.0);
    }

    probe.Input(NoiseMinimum).Get<double>() = -Huge;
    probe.Input(NoiseMaximum).Get<double>() = Huge;
    CHECK(math::IsFinite(probe.Next()));
}

// 큰 자리와 오래 켜 둔 게임에서도 매끄럽다. float에는 이 자리의 소수가 남지 않는다.
TEST(RigNoiseNodes_AreSmoothFarAway) {
    NoiseProbe close;
    NoiseProbe distant;
    for (NoiseProbe* probe : {&close, &distant}) {
        probe->Input(Speed).Get<double>() = 0.0;
    }

    for (uint32 step = 0; step < 100; ++step) {
        const double value = step * 0.03125;
        close.Input(Place).Get<double>() = value;
        distant.Input(Place).Get<double>() = value + 256.0 * 4194304.0;
        CHECK(close.Next() == distant.Next());
    }

    close.Input(Speed).Get<double>() = 1.0;
    distant.Input(Speed).Get<double>() = 1.0;
    close.Input(Place).Get<double>() = 0.3;
    distant.Input(Place).Get<double>() = 0.3;
    distant.input.deltaSeconds = 256.0 * 4194304.0 + 0.25;
    for (uint32 run = 0; run < 20; ++run) {
        CHECK(math::Abs(close.Next() - distant.Next()) < 1.0e-5);
    }
}

TEST(RigNoiseNodes_VectorsMoveApart) {
    NoiseProbe probe(RigNoiseType::Vec3);
    CHECK(probe.Input(Speed).Get<Vec3d>() == Vec3d(0.1, 0.1, 0.1) &&
          probe.Input(Frequency).Get<Vec3d>() == Vec3d(1.0, 1.0, 1.0));
    uint32 apart = 0;
    for (uint32 run = 0; run < 100; ++run) {
        const Vec3d value = probe.Next<Vec3d>();
        apart += math::Abs(value.x - value.y) > 0.01 && math::Abs(value.y - value.z) > 0.01 ? 1 : 0;
    }

    CHECK(apart > 80);
    probe.Input(Frequency).Get<Vec3d>() = Vec3d(0.0, 1.0, 0.0);
    probe.Input(Speed).Get<Vec3d>() = Vec3d(0.0, 0.0, 0.0);
    const Vec3d before = probe.Next<Vec3d>();
    probe.Input(Place).Get<Vec3d>() = Vec3d(0.4, 0.4, 0.4);
    const Vec3d after = probe.Next<Vec3d>();
    CHECK(before.x == after.x && before.y != after.y && before.z == after.z);
}

TEST(RigNoiseNodes_WrongInputsAreReported) {
    NoiseProbe probe(RigNoiseType::Vec3);
    probe.Input(Place).Get<Vec3d>() = Vec3d(0.3, NotNumber, 0.3);
    CHECK(IsFailure(probe.Run(), NotFinite, RigElementKey()));
    const Vec3d partial = probe.Output(0).Get<Vec3d>();
    CHECK(partial.x != 0.0 && partial.y == 0.0 && partial.z != 0.0);

    // 틀린 속도는 쌓인 시간을 망치지 않는다.
    probe.Input(Place).Get<Vec3d>() = Vec3d(0.3, 0.3, 0.3);
    probe.input.deltaSeconds = 0.0;
    const Vec3d before = probe.Next<Vec3d>();
    probe.input.deltaSeconds = 0.25;
    for (const double wrong : {NotNumber, platform::PlatformMath::Infinity<double>()}) {
        probe.Input(Speed).Get<Vec3d>() = Vec3d(wrong, wrong, wrong);
        CHECK(IsFailure(probe.Run(), NotFinite, RigElementKey()));
        CHECK(probe.Output(0).Get<Vec3d>() == before);
    }

    probe.Input(Speed).Get<Vec3d>() = Vec3d::Zero();
    CHECK(probe.Next<Vec3d>() == before);
    probe.Input(NoiseMaximum).Get<double>() = NotNumber;
    CHECK(IsFailure(probe.Run(), NotFinite, RigElementKey()));
    CHECK(probe.Output(0).Get<Vec3d>() == Vec3d::Zero());
}

} // namespace rig_random_node_tests_file
