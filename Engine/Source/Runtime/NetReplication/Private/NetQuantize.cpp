#include <NetReplication/NetQuantize.h>

#include <Base/InitializerList.h>
#include <Core/Assert.h>

namespace rocks::net {
namespace {

// 단위 quaternion에서 가장 큰 성분을 뺀 나머지의 최대 절댓값이다(1 / √2).
constexpr double SmallestThreeLimit = 0.70710678118654752440;

constexpr uint32 RotationComponentCount = 4;

// 뺀 성분이 나머지보다 이만큼 크면 다시 양자화해도 같은 성분이 뽑힌다. float 반올림보다 크고 가장
// 촘촘한 격자의 칸보다 작다.
constexpr double SettledMargin = 1.0e-6;

// 정규형을 찾는 되풀이의 상한이다. 순환은 동률인 성분 사이를 오가므로 이보다 짧다.
constexpr uint32 MaxSettleRounds = 8;
constexpr uint32 RotationIndexBits = 2;
// 짧은 형식에서 뺄 수 있는 첫 성분(z)이다.
constexpr uint32 UprightFirstLargest = 2;

// 0을 정확히 담는 대칭 격자의 반쪽 칸 수다. 격자 번호는 [0, 2 × half]이고 half가 0이다. 가장 큰 bit
// 패턴 하나는 쓰지 않는다.
constexpr uint64 HalfSteps(uint32 bitCount) noexcept {
    return (uint64{1} << (bitCount - 1)) - 1;
}

constexpr uint64 LastSignedStep(uint32 bitCount) noexcept {
    return HalfSteps(bitCount) * 2;
}

constexpr bool IsComponentBits(uint32 bitCount) noexcept {
    return bitCount >= NetMinComponentBits && bitCount <= NetMaxComponentBits;
}

// 가까운 정수로 반올림한다. 가운데 값은 0에서 먼 쪽이다(부호를 바꾸면 결과도 부호만 바뀐다).
double RoundAway(double value) noexcept {
    return value < 0.0 ? -math::Floor(0.5 - value) : math::Floor(value + 0.5);
}

// [-1, 1]의 값을 격자 번호로 바꾼다. 계산 오차로 조금 넘은 값은 끝으로 맞춘다.
uint64 QuantizeSigned(double value, uint32 bitCount) noexcept {
    const double half = static_cast<double>(HalfSteps(bitCount));
    double step = RoundAway(value * half);
    step = step < -half ? -half : (step > half ? half : step);
    return static_cast<uint64>(step + half);
}

double DequantizeSigned(uint64 step, uint32 bitCount) noexcept {
    const double half = static_cast<double>(HalfSteps(bitCount));
    return (static_cast<double>(step) - half) / half;
}

// 성분 count개를 하위 bit부터 이어 싣는다.
void WriteComponents(NetBitWriter& writer, uint64 packed, uint32 bitCount, uint32 count) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        writer.WriteBounded((packed >> (index * bitCount)) & NetLowBitMask(bitCount),
                            LastSignedStep(bitCount));
    }
}

uint64 ReadComponents(NetBitReader& reader, uint32 bitCount, uint32 count) noexcept {
    uint64 packed = 0;
    for (uint32 index = 0; index < count; ++index) {
        packed |= reader.ReadBounded(LastSignedStep(bitCount)) << (index * bitCount);
    }

    return reader.HasFailed() ? 0 : packed;
}

double SignOf(double value) noexcept {
    return value < 0.0 ? -1.0 : 1.0;
}

// (범위 / 단위)의 칸 수다. 나누어떨어지는 범위가 계산 오차로 한 칸 늘지 않게, 정수에 오차만큼
// 가까우면 그 정수로 본다.
double FixedStepCount(const NetFixedRange& range) noexcept {
    const double ratio = (range.maximum - range.minimum) / range.precision;
    const double nearest = math::Floor(ratio + 0.5);
    constexpr double DoubleEpsilon = 0x1p-52;
    constexpr double MaxTolerance = 0.25;
    const double tolerance =
        4.0 * DoubleEpsilon *
        ((math::Abs(range.minimum) + math::Abs(range.maximum)) / range.precision);
    const bool whole = nearest >= 1.0 && math::Abs(ratio - nearest) <=
                                             (tolerance < MaxTolerance ? tolerance : MaxTolerance);
    return whole ? nearest : math::Ceil(ratio);
}

// 정팔면체의 바깥 변에서는 두 점이 같은 방향이다. 한쪽으로 모은다.
uint64 SettleDirection(uint64 packed, uint32 bitCount) noexcept {
    const uint64 half = HalfSteps(bitCount);
    const uint64 last = LastSignedStep(bitCount);
    uint64 u = packed & NetLowBitMask(bitCount);
    uint64 v = packed >> bitCount;
    if ((u == 0 || u == last) && v < half) {
        v = last - v;
    }

    if ((v == 0 || v == last) && u < half) {
        u = last - u;
    }

    return u | (v << bitCount);
}

// 회전 하나를 그 자리에서 줄인다. 같은 회전도 동률인 성분 가운데 무엇이 뽑히느냐로 표기가 갈릴 수
// 있어 SettleRotation을 거쳐야 정규형이다.
uint64 PackRotation(const Quaternion<double>& rotation, uint32 bitCount) noexcept {
    const double components[RotationComponentCount] = {rotation.x, rotation.y, rotation.z,
                                                       rotation.w};
    // 같은 크기면 뒤 성분을 고른다. 항등 회전에서 w가 뽑히는 것과 같은 방향이다.
    uint32 largest = 0;
    for (uint32 index = 1; index < RotationComponentCount; ++index) {
        if (math::Abs(components[index]) >= math::Abs(components[largest])) {
            largest = index;
        }
    }

    // 뺀 성분이 양수가 되는 쪽의 부호를 쓴다(q와 -q는 같은 회전이다).
    const double scale = SignOf(components[largest]) / SmallestThreeLimit;
    uint64 packed = 0;
    uint32 shift = 0;
    for (uint32 index = 0; index < RotationComponentCount; ++index) {
        if (index != largest) {
            packed |= QuantizeSigned(components[index] * scale, bitCount) << shift;
            shift += bitCount;
        }
    }

    return packed | (uint64{largest} << shift);
}

// 수직축으로만 도는 회전인지다. x와 y가 0의 칸이고 뺀 성분이 z나 w다. 그때 x와 y는 앞의 두 칸에
// 있다.
bool IsUprightRotation(uint64 packed, uint32 bitCount) noexcept {
    const uint64 zero = HalfSteps(bitCount);
    return (packed & NetLowBitMask(2 * bitCount)) == (zero | (zero << bitCount)) &&
           (packed >> (3 * bitCount)) >= UprightFirstLargest;
}

// 뺀 성분이 나머지보다 뚜렷하게 큰지다.
bool IsSettledRotation(uint64 packed, uint32 bitCount) noexcept {
    double squares = 0.0;
    double greatest = 0.0;
    for (uint32 index = 0; index + 1 < RotationComponentCount; ++index) {
        const double component =
            DequantizeSigned((packed >> (index * bitCount)) & NetLowBitMask(bitCount), bitCount) *
            SmallestThreeLimit;
        squares += component * component;
        greatest = math::Abs(component) > greatest ? math::Abs(component) : greatest;
    }

    return squares < 1.0 && math::Sqrt(1.0 - squares) > greatest + SettledMargin;
}

// 되돌린 값을 다시 줄여도 그대로인 정규형이다. 되돌리고 줄이기를 되풀이하면 멈추거나 동률인 표기
// 몇 개를 도는데, 도는 것들 가운데 가장 작은 번호를 고르면 그중 무엇에서 시작해도 같다.
uint64 SettleRotation(uint64 packed, uint32 bitCount, bool single) noexcept {
    if (IsSettledRotation(packed, bitCount)) {
        return packed;
    }

    uint64 seen[MaxSettleRounds];
    uint32 count = 0;
    while (count < MaxSettleRounds) {
        seen[count++] = packed;
        Quaternion<double> value = DequantizeRotation(packed, bitCount);
        if (single) {
            value = Quaternion<double>(static_cast<float>(value.x), static_cast<float>(value.y),
                                       static_cast<float>(value.z), static_cast<float>(value.w));
        }

        // 되돌린 값은 언제나 단위에 가깝다.
        packed = PackRotation(value.TryNormalize().Value(), bitCount);
        for (uint32 start = 0; start < count; ++start) {
            if (seen[start] != packed) {
                continue;
            }

            for (uint32 index = start; index < count; ++index) {
                packed = seen[index] < packed ? seen[index] : packed;
            }

            return packed;
        }
    }

    return packed;
}

} // namespace

bool NetFixedRange::IsValid() const noexcept {
    const double span = maximum - minimum;
    return math::IsFinite(minimum) && math::IsFinite(maximum) && math::IsFinite(precision) &&
           math::IsFinite(span) && span > 0.0 && precision > 0.0 &&
           FixedStepCount(*this) <= static_cast<double>(NetMaxFixedSteps);
}

uint64 NetFixedRange::LastStep() const noexcept {
    ROCKS_ASSERT(IsValid());
    return static_cast<uint64>(FixedStepCount(*this));
}

uint64 QuantizeFixed(double value, const NetFixedRange& range, bool& clamped) noexcept {
    const uint64 last = range.LastStep();
    if (math::IsNaN(value)) {
        clamped = true;
        value = math::Clamp(0.0, range.minimum, range.maximum);
    }

    if (value < range.minimum) {
        clamped = true;
        return 0;
    }

    if (value > range.maximum) {
        clamped = true;
        return last;
    }

    const double step = math::Floor((value - range.minimum) / range.precision + 0.5);
    const uint64 rounded = static_cast<uint64>(step);
    if (rounded >= last) {
        return last;
    }

    // 짧은 마지막 칸에서는 끝값이 더 가까울 수 있다.
    const double below = range.minimum + static_cast<double>(rounded) * range.precision;
    return rounded + 1 == last && range.maximum - value < value - below ? last : rounded;
}

double DequantizeFixed(uint64 step, const NetFixedRange& range) noexcept {
    if (step >= range.LastStep()) {
        return range.maximum;
    }

    // 마지막 앞 칸도 계산 오차로 끝을 넘을 수 있다.
    return math::Min(range.minimum + static_cast<double>(step) * range.precision, range.maximum);
}

int64 QuantizeStep(double value, double precision, bool& clamped) noexcept {
    ROCKS_ASSERT(precision > 0.0);
    constexpr double Limit = static_cast<double>(NetMaxStep);
    const double step = RoundAway(value / precision);
    if (step >= -Limit && step <= Limit) {
        return static_cast<int64>(step);
    }

    clamped = true;
    if (step > Limit) {
        return NetMaxStep;
    }

    return step < -Limit ? -NetMaxStep : 0; // 0은 NaN이다
}

NetSteps3 QuantizeVector(const Vec3d& value, double precision, bool& clamped) noexcept {
    return NetSteps3{QuantizeStep(value.x, precision, clamped),
                     QuantizeStep(value.y, precision, clamped),
                     QuantizeStep(value.z, precision, clamped)};
}

Vec3d DequantizeVector(const NetSteps3& steps, double precision) noexcept {
    return Vec3d(DequantizeStep(steps.x, precision), DequantizeStep(steps.y, precision),
                 DequantizeStep(steps.z, precision));
}

void WriteSteps(NetBitWriter& writer, const NetSteps3& steps) noexcept {
    writer.WriteVarInt(steps.x);
    writer.WriteVarInt(steps.y);
    writer.WriteVarInt(steps.z);
}

NetSteps3 ReadSteps(NetBitReader& reader) noexcept {
    NetSteps3 steps;
    steps.x = reader.ReadVarInt();
    steps.y = reader.ReadVarInt();
    steps.z = reader.ReadVarInt();
    for (const int64 step : {steps.x, steps.y, steps.z}) {
        if (step < -NetMaxStep || step > NetMaxStep) {
            reader.MarkFailed();
        }
    }

    return reader.HasFailed() ? NetSteps3{} : steps;
}

uint64 QuantizeDirection(const Vec3d& value, uint32 bitCount, bool& clamped) noexcept {
    ROCKS_ASSERT(IsComponentBits(bitCount));
    auto unit = value.TryNormalize();
    if (!unit) {
        clamped = true;
    }

    const Vec3d direction = unit ? unit.Value() : Vec3d::UnitX();
    const double length = math::Abs(direction.x) + math::Abs(direction.y) + math::Abs(direction.z);
    double u = direction.x / length;
    double v = direction.y / length;
    if (direction.z < 0.0) {
        // 아래 반구는 네 귀퉁이로 접는다.
        const double folded = (1.0 - math::Abs(v)) * SignOf(u);
        v = (1.0 - math::Abs(u)) * SignOf(v);
        u = folded;
    }

    return SettleDirection(QuantizeSigned(u, bitCount) | (QuantizeSigned(v, bitCount) << bitCount),
                           bitCount);
}

Vec3d DequantizeDirection(uint64 packed, uint32 bitCount) noexcept {
    ROCKS_ASSERT(IsComponentBits(bitCount));
    const uint64 mask = NetLowBitMask(bitCount);
    double x = DequantizeSigned(packed & mask, bitCount);
    double y = DequantizeSigned((packed >> bitCount) & mask, bitCount);
    const double z = 1.0 - math::Abs(x) - math::Abs(y);
    if (z < 0.0) {
        const double folded = (1.0 - math::Abs(y)) * SignOf(x);
        y = (1.0 - math::Abs(x)) * SignOf(y);
        x = folded;
    }

    // |x| + |y| + |z| = 1이라 길이가 0일 수 없다.
    const double length = math::Sqrt(x * x + y * y + z * z);
    return Vec3d(x / length, y / length, z / length);
}

void WriteDirection(NetBitWriter& writer, uint64 packed, uint32 bitCount) noexcept {
    WriteComponents(writer, packed, bitCount, 2);
}

uint64 ReadDirection(NetBitReader& reader, uint32 bitCount) noexcept {
    const uint64 packed = ReadComponents(reader, bitCount, 2);
    if (!reader.HasFailed() && SettleDirection(packed, bitCount) != packed) {
        reader.MarkFailed();
    }

    return reader.HasFailed() ? 0 : packed;
}

uint64 QuantizeRotation(const Quaternion<double>& value, uint32 bitCount, bool single,
                        bool& clamped) noexcept {
    ROCKS_ASSERT(IsComponentBits(bitCount));
    auto unit = value.TryNormalize();
    if (!unit) {
        clamped = true;
    }

    const uint64 packed =
        PackRotation(unit ? unit.Value() : Quaternion<double>::Identity(), bitCount);
    return SettleRotation(packed, bitCount, single);
}

Quaternion<double> DequantizeRotation(uint64 packed, uint32 bitCount) noexcept {
    ROCKS_ASSERT(IsComponentBits(bitCount));
    const uint64 mask = NetLowBitMask(bitCount);
    const uint32 largest = static_cast<uint32>(packed >> (3 * bitCount)) & 3;
    double components[RotationComponentCount] = {};
    double squares = 0.0;
    uint32 shift = 0;
    for (uint32 index = 0; index < RotationComponentCount; ++index) {
        if (index != largest) {
            components[index] =
                DequantizeSigned((packed >> shift) & mask, bitCount) * SmallestThreeLimit;
            squares += components[index] * components[index];
            shift += bitCount;
        }
    }

    // 상대가 보낸 세 성분의 제곱합은 1을 넘을 수 있다(최대 1.5). 그때는 뺀 성분을 0으로 두고
    // 정규화한다.
    components[largest] = squares < 1.0 ? math::Sqrt(1.0 - squares) : 0.0;
    const double length = math::Sqrt(squares + components[largest] * components[largest]);
    return Quaternion<double>(components[0] / length, components[1] / length,
                              components[2] / length, components[3] / length);
}

void WriteRotation(NetBitWriter& writer, uint64 packed, uint32 bitCount) noexcept {
    const uint64 largest = packed >> (3 * bitCount);
    const bool isUpright = IsUprightRotation(packed, bitCount);
    writer.WriteBool(isUpright);
    if (isUpright) {
        writer.WriteBool(largest != UprightFirstLargest);
        WriteComponents(writer, packed >> (2 * bitCount), bitCount, 1);
        return;
    }

    WriteComponents(writer, packed, bitCount, 3);
    writer.WriteBits(largest, RotationIndexBits);
}

uint64 ReadRotation(NetBitReader& reader, uint32 bitCount, bool single) noexcept {
    uint64 packed = 0;
    if (reader.ReadBool()) {
        const uint64 zero = HalfSteps(bitCount);
        const uint64 largest = UprightFirstLargest + (reader.ReadBool() ? 1 : 0);
        packed = zero | (zero << bitCount) |
                 (ReadComponents(reader, bitCount, 1) << (2 * bitCount)) |
                 (largest << (3 * bitCount));
    } else {
        packed = ReadComponents(reader, bitCount, 3);
        packed |= reader.ReadBits(RotationIndexBits) << (3 * bitCount);
        if (IsUprightRotation(packed, bitCount)) {
            reader.MarkFailed(); // 짧은 형식으로 싣는다
        }
    }

    // 정규형이 아닌 표기는 위반으로 보지 않고 맞춘다. 동률 판정은 실수 계산이라 다른 CPU의 상대와
    // 한 칸 다를 수 있다.
    return reader.HasFailed() ? 0 : SettleRotation(packed, bitCount, single);
}

} // namespace rocks::net
