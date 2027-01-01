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
    const double low[] = {-10.001, -1.0e300, -Infinity};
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

    // NaN은 0이고, 0이 범위에 없으면 가까운 끝이다.
    bool clamped = false;
    CHECK(DequantizeFixed(QuantizeFixed(NotANumber, range, clamped), range) == 0.0 && clamped);
    CHECK(QuantizeFixed(NotANumber, {5.0, 6.0, 0.1}, clamped) == 0);
    CHECK(QuantizeFixed(NotANumber, {-6.0, -5.0, 0.1}, clamped) == 10);
}

// 0.3처럼 double로 정확하지 않은 단위로 나누어떨어지는 범위다.
TEST(NetQuantize_FixedStepCountIgnoresRoundingError) {
    CHECK((NetFixedRange{-5.0, 3.4, 0.3}.LastStep() == 28));
    CHECK((NetFixedRange{-5.0, -4.1, 0.3}.LastStep() == 3));
    CHECK((NetFixedRange{-5.0, -4.0, 0.3}.LastStep() == 4));
    RandomStream random(5);
    for (uint32 round = 0; round < 20'000; ++round) {
        const double precision = math::Floor(RandomIn(random, 1.0, 1000.0)) / 1000.0;
        const double minimum = math::Floor(RandomIn(random, -5000.0, 5000.0)) / 10.0;
        const double steps = math::Floor(RandomIn(random, 1.0, 5000.0));
        const NetFixedRange range{minimum, minimum + steps * precision, precision};
        CHECK(range.LastStep() == static_cast<uint64>(steps));
        bool clamped = false;
        for (const uint64 step : {range.LastStep(), range.LastStep() - 1, uint64{0}}) {
            CHECK(QuantizeFixed(DequantizeFixed(step, range), range, clamped) == step);
        }

        CHECK(!clamped);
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
        const uint64 packed = QuantizeRotation(Quatd::Identity(), bits, false, clamped);
        CHECK(DequantizeRotation(packed, bits) == Quatd::Identity());
        CHECK(QuantizeRotation(Quatd(0.0, 0.0, 0.0, -1.0), bits, false, clamped) == packed);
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
            const uint64 packed = QuantizeRotation(value, bits, false, clamped);
            CHECK(AngularDistance(DequantizeRotation(packed, bits), value) <= limit);
            CHECK(QuantizeRotation(Quatd(-value.x, -value.y, -value.z, -value.w), bits, false,
                                   clamped) == packed);
            CHECK(!clamped);
        }
    }
}

Quatd ToSingle(const Quatd& value) noexcept {
    return Quatd(static_cast<float>(value.x), static_cast<float>(value.y),
                 static_cast<float>(value.z), static_cast<float>(value.w));
}

// 되돌린 값을 다시 줄이면 같은 정수여야 한다. 아니면 멈춘 회전이 계속 바뀐 것으로 보인다.
void CheckRotationSettles(const Quatd& value) noexcept {
    for (const uint32 bits :
         {NetMinComponentBits, 8u, NetDefaultRotationBits, 15u, NetMaxComponentBits}) {
        for (const bool single : {false, true}) {
            bool clamped = false;
            const uint64 packed = QuantizeRotation(value, bits, single, clamped);
            Quatd back = DequantizeRotation(packed, bits);
            back = single ? ToSingle(back) : back;
            CHECK(QuantizeRotation(back, bits, single, clamped) == packed);
            CHECK(!clamped);
            // 정규형은 읽어도 그대로다.
            uint8 bytes[16];
            NetBitWriter writer{Span<uint8>(bytes)};
            WriteRotation(writer, packed, bits);
            NetBitReader reader(writer.View());
            CHECK(ReadRotation(reader, bits, single) == packed);
        }
    }
}

TEST(NetQuantize_RotationSettlesOnEqualComponents) {
    constexpr double Half = 0.70710678118654752440;
    const double magnitudes[] = {-1.0, 0.0, 1.0};
    for (const double x : magnitudes) {
        for (const double y : magnitudes) {
            for (const double z : magnitudes) {
                for (const double w : magnitudes) {
                    if (auto unit = Quatd(x, y, z, w).TryNormalize(); unit) {
                        CheckRotationSettles(unit.Value());
                    }
                }
            }
        }
    }

    CheckRotationSettles(Quatd(0.0, 0.0, Half, Half));
    // 축 하나로 도는 값은 90도와 270도 언저리에서 동률을 지난다.
    for (double degrees = 0.0; degrees < 720.0; degrees += 0.25) {
        const double radians = math::DegreesToRadians(degrees);
        CheckRotationSettles(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), radians));
        CheckRotationSettles(Quatd::FromUnitAxisAngle(Vec3d::UnitX(), radians + 1.0e-7));
    }
}

TEST(NetQuantize_RotationSettlesOnRandomValues) {
    RandomStream random(6);
    for (uint32 index = 0; index < 20'000; ++index) {
        const double x = RandomIn(random, -1.0, 1.0);
        const double y = RandomIn(random, -1.0, 1.0);
        const double z = RandomIn(random, -1.0, 1.0);
        const double w = RandomIn(random, -1.0, 1.0);
        if (auto unit = Quatd(x, y, z, w).TryNormalize(); unit) {
            CheckRotationSettles(unit.Value());
        }
    }
}

TEST(NetQuantize_DirectionSettlesAndHasOneForm) {
    RandomStream random(7);
    for (const uint32 bits :
         {NetMinComponentBits, 8u, NetDefaultDirectionBits, NetMaxComponentBits}) {
        for (uint32 index = 0; index < 20'000; ++index) {
            bool clamped = false;
            const uint64 packed = QuantizeDirection(RandomVector(random, 1.0), bits, clamped);
            const Vec3d back = DequantizeDirection(packed, bits);
            const Vec3d single(static_cast<float>(back.x), static_cast<float>(back.y),
                               static_cast<float>(back.z));
            CHECK(QuantizeDirection(back, bits, clamped) == packed);
            CHECK(QuantizeDirection(single, bits, clamped) == packed);
        }

        // 바깥 변의 두 점은 같은 방향이다. 하나만 받는다.
        const uint64 last = (uint64{1} << bits) - 2;
        const uint64 edge = last | (uint64{1} << bits);
        const uint64 mirrored = last | ((last - 1) << bits);
        CHECK(DequantizeDirection(edge, bits) == DequantizeDirection(mirrored, bits));
        for (const uint64 packed : {edge, mirrored}) {
            uint8 bytes[8];
            NetBitWriter writer{Span<uint8>(bytes)};
            WriteDirection(writer, packed, bits);
            NetBitReader reader(writer.View());
            CHECK((ReadDirection(reader, bits) == packed) == (packed == mirrored));
            CHECK(reader.HasFailed() == (packed == edge));
        }
    }
}

TEST(NetQuantize_RotationThatCannotBeNormalizedIsIdentity) {
    for (const Quatd& value : {Quatd(0.0, 0.0, 0.0, 0.0), Quatd(NotANumber, 0.0, 0.0, 1.0)}) {
        bool clamped = false;
        const uint64 packed = QuantizeRotation(value, NetDefaultRotationBits, false, clamped);
        CHECK(clamped);
        CHECK(DequantizeRotation(packed, NetDefaultRotationBits) == Quatd::Identity());
    }
}

TEST(NetQuantize_RotationAndDirectionBitsAreExact) {
    uint8 bytes[16];
    bool clamped = false;
    NetBitWriter writer{Span<uint8>(bytes)};
    const uint64 rotation = QuantizeRotation(Quatd(0.5, -0.5, 0.5, 0.5), 10, false, clamped);
    const uint64 direction = QuantizeDirection(Vec3d(1.0, 2.0, -3.0), 12, clamped);
    WriteRotation(writer, rotation, 10);
    CHECK(writer.BitPosition() == 33);
    WriteDirection(writer, direction, 12);
    CHECK(writer.BitPosition() == 57);

    NetBitReader reader(writer.View());
    CHECK(ReadRotation(reader, 10, false) == rotation);
    CHECK(ReadDirection(reader, 12) == direction);
    CHECK(!reader.HasFailed());

    // 잘린 입력이다.
    NetBitReader cut{Span<const uint8>(bytes, 3)};
    CHECK(ReadRotation(cut, 10, false) == 0);
    CHECK(cut.HasFailed());
}

// 수직축으로만 도는 회전은 짧은 형식으로 간다. 상태는 같다.
TEST(NetQuantize_UprightRotationIsShort) {
    for (const uint32 bits : {NetMinComponentBits, 10U, NetMaxComponentBits}) {
        for (int32 step = -36; step <= 36; ++step) {
            const double radians = static_cast<double>(step) * 0.0873;
            bool clamped = false;
            const uint64 packed = QuantizeRotation(
                Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), radians), bits, false, clamped);
            uint8 bytes[16];
            NetBitWriter writer{Span<uint8>(bytes)};
            WriteRotation(writer, packed, bits);
            CHECK(writer.BitPosition() == bits + 2);
            NetBitReader reader(writer.View());
            CHECK(ReadRotation(reader, bits, false) == packed && !reader.HasFailed());
        }
    }

    // 다른 축으로 반 바퀴 돌면 남은 두 칸이 0이어도 뺀 성분이 x나 y다.
    for (const Vec3d axis : {Vec3d::UnitX(), Vec3d::UnitY()}) {
        bool clamped = false;
        const uint64 packed = QuantizeRotation(Quatd(axis.x, axis.y, 0.0, 0.0), 10, false, clamped);
        uint8 bytes[16];
        NetBitWriter writer{Span<uint8>(bytes)};
        WriteRotation(writer, packed, 10);
        CHECK(writer.BitPosition() == 33);
        NetBitReader reader(writer.View());
        CHECK(ReadRotation(reader, 10, false) == packed && !reader.HasFailed());
    }
}

// 같은 값을 싣는 길은 하나다.
TEST(NetQuantize_UprightRotationInTheLongFormIsRejected) {
    bool clamped = false;
    for (const Quatd value : {Quatd::Identity(), Quatd(0.0, 0.0, 1.0, 0.0)}) {
        const uint64 packed = QuantizeRotation(value, 10, false, clamped);
        uint8 bytes[16];
        NetBitWriter writer{Span<uint8>(bytes)};
        writer.WriteBool(false);
        for (uint32 index = 0; index < 3; ++index) {
            writer.WriteBounded((packed >> (index * 10)) & 1023, 1022);
        }

        writer.WriteBits(packed >> 30, 2);
        NetBitReader reader(writer.View());
        CHECK(ReadRotation(reader, 10, false) == 0 && reader.HasFailed());
    }
}

TEST(NetQuantize_UnusedComponentPatternIsRejected) {
    uint8 ones[8];
    platform::MemorySet(ones, 0xFF, sizeof(ones));
    NetBitReader rotation{Span<const uint8>(ones)};
    CHECK(ReadRotation(rotation, 10, false) == 0 && rotation.HasFailed());
    uint8 longForm[8];
    platform::MemorySet(longForm, 0xFF, sizeof(longForm));
    longForm[0] = 0xFE;
    NetBitReader full{Span<const uint8>(longForm)};
    CHECK(ReadRotation(full, 10, false) == 0 && full.HasFailed());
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
