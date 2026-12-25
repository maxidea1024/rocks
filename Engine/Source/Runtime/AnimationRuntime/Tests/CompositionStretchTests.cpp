#include <AnimationRuntime/Composition/AnimationCompositionStretch.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Curves/TangentCurve.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// ACM11b 시험이다(Docs/Design/AnimationComposition 5.5절): 커브 굽기와 구간의 빠르기.
namespace rocks::test {
namespace composition_stretch_tests_file {

constexpr float Length = 2.0f;
constexpr double Tolerance = 1.0e-9;

using Marker = AnimationCompositionStretchMarker;
using Markers = Array<Marker>;

struct Key {
    float time = 0.0f;
    float value = 0.0f;
};

// 다음 키까지 값이 그대로인 커브를 굽는다.
Result<void> Bake(Allocator& allocator, std::initializer_list<Key> keys, float length,
                  Markers& out) noexcept {
    TangentCurve curve(allocator);
    for (const Key& key : keys) {
        if (auto added = curve.TryAddKey(key.time, key.value); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto set = curve.TrySetKeyInterp(curve.KeyCount() - 1, CurveInterp::Constant); !set) {
            return set;
        }
    }

    return BakeAnimationCompositionStretch(curve, length, out);
}

bool BakesTo(Allocator& allocator, std::initializer_list<Key> keys, float length,
             std::initializer_list<Marker> expected) noexcept {
    Markers out(allocator);
    // 앞에 있던 내용은 지운다.
    if (!out.TryPushBack(Marker{}) || !Bake(allocator, keys, length, out) ||
        out.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const Marker& marker : expected) {
        if (!Near(out[index].position, marker.position, 1.0e-6) ||
            !Near(out[index].strength, marker.strength, 1.0e-6f)) {
            return false;
        }

        ++index;
    }

    return true;
}

TEST(CompositionStretch_Bake) {
    SystemAllocator allocator;
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const float infinity = platform::PlatformMath::Infinity<float>();
    CHECK(BakesTo(allocator, {{0.0f, 0.0f}, {1.0f, 4.0f}}, Length, {{0.0, 0.0f}, {1.0, 1.0f}}));
    // 음수와 NaN은 0이다. 무한대는 가장 큰 값이다.
    CHECK(BakesTo(allocator, {{0.0f, -3.0f}, {1.0f, 4.0f}}, Length, {{0.0, 0.0f}, {1.0, 1.0f}}));
    CHECK(BakesTo(allocator, {{0.0f, nan}, {1.0f, 4.0f}}, Length, {{0.0, 0.0f}, {1.0, 1.0f}}));
    CHECK(BakesTo(allocator, {{0.0f, 4.0f}, {1.0f, infinity}}, Length, {{0.0, 0.0f}, {1.0, 1.0f}}));
    // 0.995는 앞의 1과 합치고 0.98은 남긴다.
    CHECK(BakesTo(allocator, {{0.0f, 1.0f}, {1.0f, 0.995f}, {1.5f, 0.98f}}, Length,
                  {{0.0, 1.0f}, {1.5, 0.98f}}));
    // 길이가 1/60초의 배수가 아니면 표본을 고르게 벌린다. 1.01초는 60개이고 31번째가 0.505초다.
    CHECK(BakesTo(allocator, {{0.0f, 0.0f}, {0.5f, 1.0f}}, 1.01f, {{0.0, 0.0f}, {0.505, 1.0f}}));
    // 0.7은 float에서 조금 작아지지만 표본은 42개 그대로다.
    CHECK(BakesTo(allocator, {{0.0f, 0.0f}, {0.5f, 1.0f}}, 0.7f, {{0.0, 0.0f}, {0.5, 1.0f}}));
    // 표본과 같은 시간의 키는 반올림이 있어도 그 표본부터다.
    for (uint32 index = 1; index < 60; ++index) {
        const double time = static_cast<double>(index) / 60.0;
        CHECK(BakesTo(allocator, {{0.0f, 0.0f}, {static_cast<float>(time), 1.0f}}, 1.0f,
                      {{0.0, 0.0f}, {time, 1.0f}}));
    }

    // 마지막 표본도 쓴다. 0.1초는 표본이 여섯이고 마지막은 0.0833초다.
    CHECK(BakesTo(allocator, {{0.0f, 1.0f}, {0.08f, 0.0f}}, 0.1f,
                  {{0.0, 1.0f}, {0.1 * 5.0 / 6.0, 0.0f}}));
}

// 재생을 바꾸지 않는 커브는 비운다.
TEST(CompositionStretch_BakeNothing) {
    SystemAllocator allocator;
    CHECK(BakesTo(allocator, {}, Length, {}));
    CHECK(BakesTo(allocator, {{0.0f, 5.0f}}, Length, {}));
    CHECK(BakesTo(allocator, {{0.0f, 0.0f}, {1.0f, -1.0f}}, Length, {}));
    CHECK(BakesTo(allocator, {{0.0f, 0.0f}, {1.0f, 0.5e-4f}}, Length, {}));
    CHECK(BakesTo(allocator, {{0.0f, 1.0f}, {1.0f, 0.992f}}, Length, {}));
    // 표본이 하나뿐이다.
    CHECK(BakesTo(allocator, {{0.0f, 0.0f}, {0.005f, 1.0f}}, 0.01f, {}));
}

TEST(CompositionStretch_BakeFailures) {
    SystemAllocator allocator;
    Markers out(allocator);
    // 마지막은 표본 수를 셀 수 없는 길이다.
    for (const float length : {0.0f, -1.0f, platform::PlatformMath::QuietNaN<float>(),
                               platform::PlatformMath::Infinity<float>(), 1.0e9f}) {
        const auto baked = Bake(allocator, {{0.0f, 1.0f}}, length, out);
        CHECK(!baked && baked.Error() == ErrorCode::InvalidArgument);
    }

    NFailAllocator failing(allocator);
    Markers limited(failing);
    failing.FailOnAttempt(1);
    const auto baked = Bake(allocator, {{0.0f, 0.0f}, {1.0f, 1.0f}}, Length, limited);
    failing.DisableFailure();
    CHECK(!baked && baked.Error() == ErrorCode::OutOfMemory);
}

struct StretchFixture {
    StretchFixture() noexcept : stretch(allocator) {
    }

    bool Set(std::initializer_list<Marker> markers, float rate) noexcept {
        Markers list(allocator);
        for (const Marker& marker : markers) {
            if (!list.TryPushBack(marker)) {
                return false;
            }
        }

        speed = math::Abs(static_cast<double>(rate));
        return stretch.Update(list.View(), Length, rate).IsOk();
    }

    // 0초에서 position까지 걸리는 시간이 seconds이고, 전체는 길이 ÷ 배율인지다. 되돌린 위치도 본다.
    bool Takes(double position, double seconds) const noexcept {
        const double even = stretch.ToEven(position);
        const double tolerance = Tolerance * math::Max(seconds, 1.0);
        return Near(even / speed, seconds, tolerance) &&
               Near(stretch.ToPosition(even), position, Tolerance) && stretch.ToEven(0.0) == 0.0 &&
               stretch.ToEven(Length) == Length && stretch.ToPosition(0.0) == 0.0 &&
               stretch.ToPosition(Length) == Length;
    }

    SystemAllocator allocator;
    AnimationCompositionStretch stretch;
    double speed = 1.0;
};

// 앞 1초의 세기가 0, 뒤 1초가 1이다. 값은 5.5절의 식을 손으로 풀었다.
TEST(CompositionStretch_Speeds) {
    StretchFixture fixture;
    const auto half = {Marker{0.0, 0.0f}, Marker{1.0, 1.0f}};
    // S = −2/3: 앞은 그대로, 뒤는 1/3배다. 0.5는 float로 정확하다.
    REQUIRE(fixture.Set(half, 0.5f));
    CHECK(!fixture.stretch.IsUniform());
    CHECK(fixture.Takes(0.5, 0.5) && fixture.Takes(1.0, 1.0) && fixture.Takes(1.5, 2.5) &&
          fixture.Takes(2.0, 4.0));

    // S = 1: 뒤가 2배다. 방향은 상관없다. 배율이 float로 정확하지 않아 허용 차이가 크다.
    for (const float rate : {4.0f / 3.0f, -4.0f / 3.0f}) {
        REQUIRE(fixture.Set(half, rate));
        CHECK(Near(fixture.stretch.ToEven(1.0), 4.0 / 3.0, 1.0e-6) &&
              Near(fixture.stretch.ToEven(1.5), 4.0 / 3.0 * 1.25, 1.0e-6));
    }

    // 세기가 셋이다. S = 2면 빠르기가 1, 2, 3이고 앞 0.5초, 가운데 0.25초, 뒤 1/3초가 걸린다.
    constexpr double Third = 1.0 / 3.0;
    constexpr double Total = 0.5 + 0.25 + Third;
    REQUIRE(fixture.Set({{0.0, 0.0f}, {0.5, 0.5f}, {1.0, 1.0f}}, static_cast<float>(2.0 / Total)));
    CHECK(Near(fixture.stretch.ToEven(0.5), 2.0 * 0.5 / Total, 1.0e-6) &&
          Near(fixture.stretch.ToEven(1.0), 2.0 * 0.75 / Total, 1.0e-6) &&
          Near(fixture.stretch.ToEven(1.5), 2.0 * (0.75 + Third * 0.5) / Total, 1.0e-6));

    // 세기 0이 없으면 모든 구간이 변한다. S = 2면 앞이 3배, 뒤가 2배다.
    constexpr double Both = Third + 0.5;
    REQUIRE(fixture.Set({{0.0, 1.0f}, {1.0, 0.5f}}, static_cast<float>(2.0 / Both)));
    CHECK(Near(fixture.stretch.ToEven(1.0), 2.0 * Third / Both, 1.0e-6));
}

// 구간만 바꿔서는 맞출 수 없는 배율이다. 남은 몫은 모든 구간이 같은 비율로 나눈다.
TEST(CompositionStretch_SpeedsBeyondLimits) {
    StretchFixture fixture;
    const auto half = {Marker{0.0, 0.0f}, Marker{1.0, 1.0f}};
    // S = 100: 앞과 뒤의 시간이 1 : 1/101이다.
    constexpr double Fast = 1.0 / (1.0 + 1.0 / 101.0);
    REQUIRE(fixture.Set(half, 2.0f));
    CHECK(fixture.Takes(1.0, Fast) && fixture.Takes(2.0, 1.0));
    REQUIRE(fixture.Set(half, 1024.0f));
    CHECK(fixture.Takes(1.0, Fast / 512.0) && fixture.Takes(2.0, 1.0 / 512.0));
    // S = −0.99: 1 : 100이다.
    REQUIRE(fixture.Set(half, 0.0078125f));
    CHECK(fixture.Takes(1.0, 256.0 / 101.0) && fixture.Takes(2.0, 256.0));
}

// 배율이 1이거나 0이거나, 구간이 둘보다 적으면 위치가 그대로다.
TEST(CompositionStretch_Uniform) {
    StretchFixture fixture;
    const auto half = {Marker{0.0, 0.0f}, Marker{1.0, 1.0f}};
    for (const float rate : {1.0f, -1.0f, 0.0f}) {
        // 앞의 값이 남지 않는다.
        REQUIRE(fixture.Set(half, 0.5f) && fixture.Set(half, rate));
        CHECK(fixture.stretch.IsUniform() && fixture.stretch.ToEven(0.75) == 0.75 &&
              fixture.stretch.ToPosition(1.25) == 1.25);
    }

    REQUIRE(fixture.Set(half, 0.5f) && fixture.Set({{0.0, 1.0f}}, 0.5f));
    CHECK(fixture.stretch.IsUniform());
    REQUIRE(fixture.Set(half, 0.5f) && fixture.Set({}, 0.5f));
    CHECK(fixture.stretch.IsUniform());
}

// 순서가 바뀌지 않고, 옮겼다가 되돌리면 그 자리다.
TEST(CompositionStretch_OrderAndInverse) {
    constexpr uint32 Steps = 1000;
    StretchFixture fixture;
    for (const float rate : {0.01f, 0.3f, 0.999f, 1.001f, 1.7f, 3.3f, 1000.0f}) {
        REQUIRE(
            fixture.Set({{0.0, 0.3f}, {0.1, 0.0f}, {0.7, 1.0f}, {0.75, 0.2f}, {1.9, 0.9f}}, rate));
        double lastEven = -1.0;
        double lastPosition = -1.0;
        for (uint32 step = 0; step <= Steps; ++step) {
            const double value = 2.0 * static_cast<double>(step) / static_cast<double>(Steps);
            const double even = fixture.stretch.ToEven(value);
            const double position = fixture.stretch.ToPosition(value);
            CHECK(even > lastEven && position > lastPosition);
            CHECK(Near(fixture.stretch.ToPosition(even), value, Tolerance) &&
                  Near(fixture.stretch.ToEven(position), value, Tolerance));
            lastEven = even;
            lastPosition = position;
        }
    }
}

// 처음 한 번만 할당한다. 실패하면 앞의 값이 그대로다.
TEST(CompositionStretch_Allocation) {
    SystemAllocator allocator;
    NFailAllocator failing(allocator);
    const Marker half[] = {{0.0, 0.0f}, {1.0, 1.0f}};
    AnimationCompositionStretch stretch(failing);
    failing.FailOnAttempt(1);
    const auto failed = stretch.Update(half, Length, 0.5f);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory && stretch.IsUniform());

    // 배율 1로 시작해도 자리를 잡는다.
    failing.DisableFailure();
    REQUIRE(stretch.Update(half, Length, 1.0f));
    failing.FailFromAttempt(1);
    CHECK(stretch.Update(half, Length, 0.5f) && stretch.Update(half, Length, 0.0f) &&
          stretch.Update(half, Length, 3.0f) && stretch.Update(half, Length, 0.5f));

    const double even = stretch.ToEven(1.0);
    Markers many(allocator);
    for (uint32 index = 0; index < 100; ++index) {
        REQUIRE(
            many.TryPushBack({static_cast<double>(index) * 0.01, index % 2 == 0 ? 0.0f : 1.0f}));
    }

    const auto larger = stretch.Update(many.View(), Length, 3.0f);
    failing.DisableFailure();
    CHECK(!larger && larger.Error() == ErrorCode::OutOfMemory && stretch.ToEven(1.0) == even);
}

} // namespace composition_stretch_tests_file
} // namespace rocks::test
