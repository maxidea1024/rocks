#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <NetReplication/NetQuantize.h>

namespace rocks::net::test {
namespace net_quantize_tests_file {

using Quatd = Quaternion<double>;

constexpr double Infinity = platform::PlatformMath::Infinity<double>();
constexpr double NotANumber = platform::PlatformMath::QuietNaN<double>();

double RandomIn(RandomStream& random, double low, double high) noexcept {
    return low + (high - low) * random.NextDouble01();
}

Vec3d RandomVector(RandomStream& random, double extent) noexcept {
    const double x = RandomIn(random, -extent, extent);
    const double y = RandomIn(random, -extent, extent);
    const double z = RandomIn(random, -extent, extent);
    return Vec3d(x, y, z);
}

TEST(NetQuantize_FixedRangeValidity) {
    CHECK((NetFixedRange{0.0, 1.0, 0.25}.IsValid()));
    CHECK((NetFixedRange{0.0, 1.0, 0.25}.LastStep() == 4));
    CHECK((NetFixedRange{0.0, 1.0, 0.3}.LastStep() == 4));
    CHECK((NetFixedRange{0.0, 1.0, 2.0}.LastStep() == 1));
    CHECK((NetFixedRange{0.0, 4294967295.0, 1.0}.IsValid()));
    CHECK((!NetFixedRange{0.0, 4294967296.0, 1.0}.IsValid()));
    CHECK((!NetFixedRange{1.0, 1.0, 0.1}.IsValid()));
    CHECK((!NetFixedRange{2.0, 1.0, 0.1}.IsValid()));
    CHECK((!NetFixedRange{0.0, 1.0, 0.0}.IsValid()));
    CHECK((!NetFixedRange{0.0, 1.0, -0.1}.IsValid()));
    CHECK((!NetFixedRange{0.0, Infinity, 1.0}.IsValid()));
    CHECK((!NetFixedRange{NotANumber, 1.0, 1.0}.IsValid()));
    CHECK((!NetFixedRange{-1.7e308, 1.7e308, 1.0e300}.IsValid()));
}

TEST(NetQuantize_FixedKeepsEndsAndErrorWithinHalfAStep) {
    const NetFixedRange ranges[] = {{0.0, 100.0, 0.5}, {-1.0, 1.0, 0.3}, {-180.0, 180.0, 0.01}};
    RandomStream random(1);
    for (const NetFixedRange& range : ranges) {
        bool clamped = false;
        CHECK(QuantizeFixed(range.minimum, range, clamped) == 0);
        CHECK(QuantizeFixed(range.maximum, range, clamped) == range.LastStep());
        CHECK(DequantizeFixed(0, range) == range.minimum);
        CHECK(DequantizeFixed(range.LastStep(), range) == range.maximum);
        for (uint32 index = 0; index < 2000; ++index) {
            const double value = RandomIn(random, range.minimum, range.maximum);
            const uint64 step = QuantizeFixed(value, range, clamped);
            const double back = DequantizeFixed(step, range);
            CHECK(math::Abs(back - value) <= range.precision * 0.5 + 1.0e-9);
            CHECK(QuantizeFixed(back, range, clamped) == step);
        }

        CHECK(!clamped);
    }
}

TEST(NetQuantize_FixedClampsOutsideValues) {
    const NetFixedRange range{-10.0, 10.0, 0.1};
    const double low[] = {-10.001, -1.0e300, -Infinity, NotANumber};
    for (const double value : low) {
        bool clamped = false;
        CHECK(QuantizeFixed(value, range, clamped) == 0);
        CHECK(clamped);
    }

    for (const double value : {10.001, 1.0e300, Infinity}) {
        bool clamped = false;
        CHECK(QuantizeFixed(value, range, clamped) == range.LastStep());
        CHECK(clamped);
    }
}

TEST(NetQuantize_StepRoundsAwayFromZeroAndClamps) {
    bool clamped = false;
    CHECK(QuantizeStep(0.5, 1.0, clamped) == 1 && QuantizeStep(-0.5, 1.0, clamped) == -1);
    CHECK(QuantizeStep(0.49, 1.0, clamped) == 0 && QuantizeStep(-0.0, 1.0, clamped) == 0);
    CHECK(QuantizeStep(12.34, 0.01, clamped) == 1234);
    CHECK(!clamped);

    CHECK(QuantizeStep(1.0e300, 1.0, clamped) == NetMaxStep && clamped);
    clamped = false;
    CHECK(QuantizeStep(-Infinity, 1.0, clamped) == -NetMaxStep && clamped);
    clamped = false;
    CHECK(QuantizeStep(NotANumber, 1.0, clamped) == 0 && clamped);
}

TEST(NetQuantize_VectorRoundTripsThroughBits) {
    RandomStream random(2);
    for (const double precision : {1.0, 0.1, 0.01, 1.0 / 1024.0}) {
        for (uint32 index = 0; index < 500; ++index) {
            const Vec3d value = RandomVector(random, 1.0e6);
            bool clamped = false;
            const NetSteps3 steps = QuantizeVector(value, precision, clamped);
            uint8 bytes[32];
            NetBitWriter writer{Span<uint8>(bytes)};
            WriteSteps(writer, steps);
            REQUIRE(!writer.HasOverflowed() && !clamped);

            NetBitReader reader(writer.View());
            const NetSteps3 received = ReadSteps(reader);
            REQUIRE(!reader.HasFailed());
            CHECK(received == steps);
            const Vec3d back = DequantizeVector(received, precision);
            CHECK(math::Abs(back.x - value.x) <= precision * 0.5 + 1.0e-6);
            CHECK(math::Abs(back.y - value.y) <= precision * 0.5 + 1.0e-6);
            CHECK(math::Abs(back.z - value.z) <= precision * 0.5 + 1.0e-6);
            CHECK(QuantizeVector(back, precision, clamped) == steps);
        }
    }
}

TEST(NetQuantize_ReadStepsRejectsStepsPastTheLimit) {
    for (const int64 step : {NetMaxStep + 1, -NetMaxStep - 1, NumericLimits<int64>::Min()}) {
        uint8 bytes[32];
        NetBitWriter writer{Span<uint8>(bytes)};
        WriteSteps(writer, NetSteps3{0, step, 0});
        NetBitReader reader(writer.View());
        CHECK(ReadSteps(reader) == NetSteps3{});
        CHECK(reader.HasFailed());
    }
}

TEST(NetQuantize_DirectionKeepsAxesExactly) {
    const Vec3d axes[] = {{1.0, 0.0, 0.0},  {-1.0, 0.0, 0.0}, {0.0, 1.0, 0.0},
                          {0.0, -1.0, 0.0}, {0.0, 0.0, 1.0},  {0.0, 0.0, -1.0}};
    for (uint32 bits = NetMinComponentBits; bits <= NetMaxComponentBits; ++bits) {
        for (const Vec3d& axis : axes) {
            bool clamped = false;
            const Vec3d back = DequantizeDirection(QuantizeDirection(axis, bits, clamped), bits);
            CHECK(back == axis);
            CHECK(!clamped);
        }
    }
}

TEST(NetQuantize_DirectionErrorIsBounded) {
    RandomStream random(3);
    for (const uint32 bits : {8u, NetDefaultDirectionBits, 16u, NetMaxComponentBits}) {
        // 좌표 하나의 반올림은 반 칸이고 접힌 면이 그것을 가장 크게 늘리는 비율이 3보다 작다.
        const double limit = 3.0 / static_cast<double>(uint64{1} << (bits - 1));
        for (uint32 index = 0; index < 2000; ++index) {
            const Vec3d value = RandomVector(random, 50.0);
            auto unit = value.TryNormalize();
            if (!unit) {
                continue;
            }

            bool clamped = false;
            const uint64 packed = QuantizeDirection(value, bits, clamped);
            const Vec3d back = DequantizeDirection(packed, bits);
            const Vec3d difference = back - unit.Value();
            CHECK(math::Sqrt(Dot(difference, difference)) <= limit);
            CHECK(back.IsNormalized(1.0e-9));
            CHECK(!clamped);
        }
    }
}

TEST(NetQuantize_DirectionWithoutLengthIsForward) {
    for (const Vec3d& value : {Vec3d(), Vec3d(NotANumber, 0.0, 0.0), Vec3d(Infinity, 0.0, 0.0)}) {
        bool clamped = false;
        const uint64 packed = QuantizeDirection(value, NetDefaultDirectionBits, clamped);
        CHECK(clamped);
        CHECK(DequantizeDirection(packed, NetDefaultDirectionBits) == Vec3d::UnitX());
    }
}

TEST(NetQuantize_RotationKeepsIdentityExactlyInAnySign) {
    for (uint32 bits = NetMinComponentBits; bits <= NetMaxComponentBits; ++bits) {
        bool clamped = false;
        const uint64 packed = QuantizeRotation(Quatd::Identity(), bits, clamped);
        CHECK(DequantizeRotation(packed, bits) == Quatd::Identity());
        CHECK(QuantizeRotation(Quatd(0.0, 0.0, 0.0, -1.0), bits, clamped) == packed);
        CHECK(!clamped);
    }
}

TEST(NetQuantize_RotationErrorIsBoundedAndIgnoresSign) {
    RandomStream random(4);
    for (const uint32 bits : {8u, NetDefaultRotationBits, 16u, NetMaxComponentBits}) {
        // 세 성분이 반 칸씩 어긋나고 뺀 성분이 그만큼 더 어긋나도 각은 이 값을 넘지 않는다.
        const double limit = 4.0 / static_cast<double>(uint64{1} << (bits - 1));
        for (uint32 index = 0; index < 2000; ++index) {
            const double x = RandomIn(random, -1.0, 1.0);
            const double y = RandomIn(random, -1.0, 1.0);
            const double z = RandomIn(random, -1.0, 1.0);
            const double w = RandomIn(random, -1.0, 1.0);
            auto unit = Quatd(x, y, z, w).TryNormalize();
            if (!unit) {
                continue;
            }

            const Quatd value = unit.Value();
            bool clamped = false;
            const uint64 packed = QuantizeRotation(value, bits, clamped);
            CHECK(AngularDistance(DequantizeRotation(packed, bits), value) <= limit);
            CHECK(QuantizeRotation(Quatd(-value.x, -value.y, -value.z, -value.w), bits, clamped) ==
                  packed);
            CHECK(!clamped);
        }
    }
}

TEST(NetQuantize_RotationThatCannotBeNormalizedIsIdentity) {
    for (const Quatd& value : {Quatd(0.0, 0.0, 0.0, 0.0), Quatd(NotANumber, 0.0, 0.0, 1.0)}) {
        bool clamped = false;
        const uint64 packed = QuantizeRotation(value, NetDefaultRotationBits, clamped);
        CHECK(clamped);
        CHECK(DequantizeRotation(packed, NetDefaultRotationBits) == Quatd::Identity());
    }
}

TEST(NetQuantize_RotationAndDirectionBitsAreExact) {
    uint8 bytes[16];
    bool clamped = false;
    NetBitWriter writer{Span<uint8>(bytes)};
    const uint64 rotation = QuantizeRotation(Quatd(0.5, -0.5, 0.5, 0.5), 10, clamped);
    const uint64 direction = QuantizeDirection(Vec3d(1.0, 2.0, -3.0), 12, clamped);
    WriteRotation(writer, rotation, 10);
    CHECK(writer.BitPosition() == 32);
    WriteDirection(writer, direction, 12);
    CHECK(writer.BitPosition() == 56);

    NetBitReader reader(writer.View());
    CHECK(ReadRotation(reader, 10) == rotation);
    CHECK(ReadDirection(reader, 12) == direction);
    CHECK(!reader.HasFailed());

    // 잘린 입력이다.
    NetBitReader cut{Span<const uint8>(bytes, 3)};
    CHECK(ReadRotation(cut, 10) == 0);
    CHECK(cut.HasFailed());
}

TEST(NetQuantize_UnusedComponentPatternIsRejected) {
    uint8 ones[8];
    platform::MemorySet(ones, 0xFF, sizeof(ones));
    NetBitReader rotation{Span<const uint8>(ones)};
    CHECK(ReadRotation(rotation, 10) == 0 && rotation.HasFailed());
    NetBitReader direction{Span<const uint8>(ones)};
    CHECK(ReadDirection(direction, 12) == 0 && direction.HasFailed());
}

TEST(NetQuantize_HostileRotationStillDecodesToAUnitRotation) {
    // 세 성분이 모두 끝값이면 제곱합이 1.5다.
    uint64 packed = 0;
    for (uint32 index = 0; index < 3; ++index) {
        packed |= uint64{1022} << (index * 10);
    }

    for (uint64 largest = 0; largest < 4; ++largest) {
        const Quatd value = DequantizeRotation(packed | (largest << 30), 10);
        CHECK(math::Abs(value.x * value.x + value.y * value.y + value.z * value.z +
                        value.w * value.w - 1.0) < 1.0e-12);
    }
}

} // namespace net_quantize_tests_file
} // namespace rocks::net::test
