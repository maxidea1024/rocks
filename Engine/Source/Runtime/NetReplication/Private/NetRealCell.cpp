#include "NetRealCell.h"

#include <Core/Assert.h>
#include <Core/Math/Rotator.h>
#include <Platform/Memory.h>

namespace rocks::net::real_cell {
namespace {

constexpr uint32 AngleBits = 16;
constexpr double AngleSteps = 65536.0;
constexpr double FullTurn = 360.0;
// 가변 길이 정수 하나가 NetMaxStep까지 담을 때의 bit 수다.
constexpr uint32 MaxStepBits = 64;

// 성분을 이어 놓은 배치로 읽고 쓴다.
static_assert(sizeof(Vec3) == 3 * sizeof(float) && sizeof(Vec3d) == 3 * sizeof(double));
static_assert(sizeof(Quaternion<float>) == 4 * sizeof(float) &&
              sizeof(Quaternion<double>) == 4 * sizeof(double));
static_assert(sizeof(Rotator<float>) == 3 * sizeof(float) &&
              sizeof(Rotator<double>) == 3 * sizeof(double));

uint32 ComponentCount(const NetValueNode& node) noexcept {
    switch (node.form) {
    case NetValueForm::Vector:
    case NetValueForm::Angles:
        return 3;
    case NetValueForm::Rotation:
        return 4;
    default:
        return 1;
    }
}

uint32 ComponentBytes(const NetValueNode& node) noexcept {
    return IsSingle(node) ? sizeof(float) : sizeof(double);
}

template <class T>
T LoadAt(const uint8* source, usize index) noexcept {
    T value;
    platform::MemoryCopy(&value, source + index * sizeof(T), sizeof(T));
    return value;
}

template <class T>
void StoreAt(uint8* target, usize index, T value) noexcept {
    platform::MemoryCopy(target + index * sizeof(T), &value, sizeof(T));
}

// float의 -0도 0으로 담는다. 칸은 byte로 비교하므로 부호만 다른 0이 바뀐 값으로 보이면 안 된다.
template <class T>
T WithoutNegativeZero(T value) noexcept {
    return value + T{0};
}

// 회전으로 받아들이는 제곱 길이의 오차다. 보내는 쪽은 앞의 값 안으로 맞추고 받는 쪽은 뒤의 값까지
// 받는다.
constexpr double SentUnitTolerance = 1.0e-4;
constexpr double ReceivedUnitTolerance = 2.0e-4;

struct Components {
    double values[MaxComponents] = {};
};

Components LoadComponents(const NetValueNode& node, const uint8* source) noexcept {
    Components loaded;
    const uint32 count = ComponentCount(node);
    for (uint32 index = 0; index < count; ++index) {
        loaded.values[index] = IsSingle(node) ? static_cast<double>(LoadAt<float>(source, index))
                                              : LoadAt<double>(source, index);
    }

    return loaded;
}

bool IsUnit(const Components& rotation, double tolerance) noexcept {
    double squares = 0.0;
    for (const double value : rotation.values) {
        squares += value * value;
    }

    return math::Abs(squares - 1.0) <= tolerance; // NaN은 거짓이다
}

// 줄이지 않고 싣는 회전도 단위여야 한다. 단위에 충분히 가까우면 그대로 둔다.
void MakeUnit(Components& rotation, bool& clamped) noexcept {
    if (IsUnit(rotation, SentUnitTolerance)) {
        return;
    }

    double* v = rotation.values;
    const auto unit = Quaternion<double>(v[0], v[1], v[2], v[3]).TryNormalize();
    clamped = clamped || !unit;
    const Quaternion<double> value = unit ? unit.Value() : Quaternion<double>::Identity();
    v[0] = value.x;
    v[1] = value.y;
    v[2] = value.z;
    v[3] = value.w;
}

// 필드가 담을 수 있는 범위다. float 필드의 끝은 float로 반올림한 값까지다(0.1f는 0.1보다 크다).
struct RealLimits {
    double low = 0.0;
    double high = 0.0;
};

RealLimits LimitsOf(const NetValueNode& node, const NetFixedRange& range) noexcept {
    if (!IsSingle(node)) {
        return RealLimits{range.minimum, range.maximum};
    }

    return RealLimits{
        math::Min(range.minimum, static_cast<double>(static_cast<float>(range.minimum))),
        math::Max(range.maximum, static_cast<double>(static_cast<float>(range.maximum)))};
}

// 범위가 있는 실수를 범위 안으로 옮긴다.
double Bounded(const NetValueNode& node, const NetFixedRange& range, double value,
               bool& clamped) noexcept {
    const RealLimits limits = LimitsOf(node, range);
    if (!(value >= limits.low && value <= limits.high)) {
        clamped = true;
        value = math::IsNaN(value) ? 0.0 : value;
    }

    return math::Clamp(value, range.minimum, range.maximum);
}

// 유한한 값만 담는다. float 성분은 float 범위로 자른다.
double Finite(double value, bool single, bool& clamped) noexcept {
    const double limit =
        single ? static_cast<double>(NumericLimits<float>::Max()) : NumericLimits<double>::Max();
    if (value >= -limit && value <= limit) {
        return value;
    }

    clamped = true;
    if (value > limit) {
        return limit;
    }

    return value < -limit ? -limit : 0.0; // 0은 NaN이다
}

void StoreComponents(const NetValueNode& node, const Components& source, uint8* target,
                     bool& clamped) noexcept {
    const bool single = IsSingle(node);
    const uint32 count = ComponentCount(node);
    for (uint32 index = 0; index < count; ++index) {
        const double value = Finite(source.values[index], single, clamped);
        if (single) {
            StoreAt<float>(target, index, WithoutNegativeZero(static_cast<float>(value)));
        } else {
            StoreAt<double>(target, index, WithoutNegativeZero(value));
        }
    }
}

// 크기 배율이다(6.28절). 칸은 float 셋이다. 앞 bit가 0이면 모두 1이고, 다음 bit가 0이면 셋이 같다.
constexpr uint32 ScaleComponents = 3;
constexpr uint32 ScaleFlagBits = 2;

bool IsUniform(const uint8* cell) noexcept {
    const float first = LoadAt<float>(cell, 0);
    return LoadAt<float>(cell, 1) == first && LoadAt<float>(cell, 2) == first;
}

void WriteScale(const uint8* cell, NetBitWriter& writer) noexcept {
    const bool uniform = IsUniform(cell);
    const bool unit = uniform && LoadAt<float>(cell, 0) == 1.0F;
    writer.WriteBool(!unit);
    if (unit) {
        return;
    }

    writer.WriteBool(!uniform);
    for (uint32 index = 0; index < (uniform ? 1 : ScaleComponents); ++index) {
        writer.WriteFloat(LoadAt<float>(cell, index));
    }
}

void ReadScale(NetBitReader& reader, uint8* cell) noexcept {
    const bool unit = !reader.ReadBool();
    const bool uniform = unit || !reader.ReadBool();
    for (uint32 index = 0; index < ScaleComponents; ++index) {
        float value = 1.0F;
        if (!unit) {
            value = uniform && index != 0 ? LoadAt<float>(cell, 0) : reader.ReadFloat();
        }

        if (!math::IsFinite(value)) {
            reader.MarkFailed();
            return;
        }

        StoreAt<float>(cell, index, WithoutNegativeZero(value));
    }

    // 짧게 실을 수 있는 값을 길게 실었다.
    if (!unit && IsUniform(cell) && (!uniform || LoadAt<float>(cell, 0) == 1.0F)) {
        reader.MarkFailed();
    }
}

uint16 QuantizeAngle(double degrees, bool& clamped) noexcept {
    if (!math::IsFinite(degrees)) {
        clamped = true;
        return 0;
    }

    const double steps = Rotator<double>::ClampAxis(degrees) * (AngleSteps / FullTurn);
    // 한 바퀴로 반올림되는 값은 0이다.
    return static_cast<uint16>(static_cast<uint32>(math::Floor(steps + 0.5)) & 0xFFFF);
}

void Encode(const NetValueNode& node, const NetEncoding& encoding, const Components& source,
            uint8* cell, bool& clamped) noexcept {
    const double* v = source.values;
    switch (encoding.kind) {
    case NetEncodingKind::Full:
        if (node.form == NetValueForm::Rotation) {
            Components rotation = source;
            MakeUnit(rotation, clamped);
            StoreComponents(node, rotation, cell, clamped);
        } else {
            StoreComponents(node, source, cell, clamped);
        }

        return;
    case NetEncodingKind::Fixed: {
        const double value = Bounded(node, encoding.range, v[0], clamped);
        StoreAt<uint32>(cell, 0,
                        static_cast<uint32>(QuantizeFixed(value, encoding.range, clamped)));
        return;
    }
    case NetEncodingKind::Step:
        for (uint32 index = 0; index < ComponentCount(node); ++index) {
            StoreAt<int64>(cell, index, QuantizeStep(v[index], encoding.precision, clamped));
        }

        return;
    case NetEncodingKind::Direction:
        StoreAt<uint64>(cell, 0,
                        QuantizeDirection(Vec3d(v[0], v[1], v[2]), encoding.bits, clamped));
        return;
    case NetEncodingKind::Smallest:
        StoreAt<uint64>(cell, 0,
                        QuantizeRotation(Quaternion<double>(v[0], v[1], v[2], v[3]), encoding.bits,
                                         IsSingle(node), clamped));
        return;
    case NetEncodingKind::Short:
        for (uint32 index = 0; index < ComponentCount(node); ++index) {
            StoreAt<uint16>(cell, index, QuantizeAngle(v[index], clamped));
        }

        return;
    case NetEncodingKind::Scale:
        for (uint32 index = 0; index < ScaleComponents; ++index) {
            StoreAt<float>(
                cell, index,
                WithoutNegativeZero(static_cast<float>(Finite(v[index], true, clamped))));
        }

        return;
    }
}

Components Decode(const NetValueNode& node, const NetEncoding& encoding,
                  const uint8* cell) noexcept {
    Components decoded;
    double* v = decoded.values;
    switch (encoding.kind) {
    case NetEncodingKind::Full:
        return LoadComponents(node, cell);
    case NetEncodingKind::Fixed:
        v[0] = DequantizeFixed(LoadAt<uint32>(cell, 0), encoding.range);
        break;
    case NetEncodingKind::Step:
        for (uint32 index = 0; index < ComponentCount(node); ++index) {
            v[index] = DequantizeStep(LoadAt<int64>(cell, index), encoding.precision);
        }

        break;
    case NetEncodingKind::Direction: {
        const Vec3d direction = DequantizeDirection(LoadAt<uint64>(cell, 0), encoding.bits);
        v[0] = direction.x;
        v[1] = direction.y;
        v[2] = direction.z;
        break;
    }
    case NetEncodingKind::Smallest: {
        const Quaternion<double> rotation =
            DequantizeRotation(LoadAt<uint64>(cell, 0), encoding.bits);
        v[0] = rotation.x;
        v[1] = rotation.y;
        v[2] = rotation.z;
        v[3] = rotation.w;
        break;
    }
    case NetEncodingKind::Short:
        for (uint32 index = 0; index < ComponentCount(node); ++index) {
            v[index] = LoadAt<uint16>(cell, index) * (FullTurn / AngleSteps);
        }

        break;
    case NetEncodingKind::Scale:
        for (uint32 index = 0; index < ScaleComponents; ++index) {
            v[index] = static_cast<double>(LoadAt<float>(cell, index));
        }

        break;
    }

    return decoded;
}

void WriteCell(const NetValueNode& node, const NetEncoding& encoding, const uint8* cell,
               NetBitWriter& writer) noexcept {
    const uint32 count = ComponentCount(node);
    switch (encoding.kind) {
    case NetEncodingKind::Full:
        for (uint32 index = 0; index < count; ++index) {
            if (IsSingle(node)) {
                writer.WriteFloat(LoadAt<float>(cell, index));
            } else {
                writer.WriteDouble(LoadAt<double>(cell, index));
            }
        }

        return;
    case NetEncodingKind::Fixed:
        writer.WriteBounded(LoadAt<uint32>(cell, 0), encoding.range.LastStep());
        return;
    case NetEncodingKind::Step:
        for (uint32 index = 0; index < count; ++index) {
            writer.WriteVarInt(LoadAt<int64>(cell, index));
        }

        return;
    case NetEncodingKind::Direction:
        WriteDirection(writer, LoadAt<uint64>(cell, 0), encoding.bits);
        return;
    case NetEncodingKind::Smallest:
        WriteRotation(writer, LoadAt<uint64>(cell, 0), encoding.bits);
        return;
    case NetEncodingKind::Short:
        for (uint32 index = 0; index < count; ++index) {
            const uint16 angle = LoadAt<uint16>(cell, index);
            writer.WriteBool(angle != 0);
            if (angle != 0) {
                writer.WriteBits(angle, AngleBits);
            }
        }

        return;
    case NetEncodingKind::Scale:
        WriteScale(cell, writer);
        return;
    }
}

void ReadCell(const NetValueNode& node, const NetEncoding& encoding, NetBitReader& reader,
              uint8* cell) noexcept {
    const uint32 count = ComponentCount(node);
    switch (encoding.kind) {
    case NetEncodingKind::Full: {
        Components received;
        for (uint32 index = 0; index < count; ++index) {
            const double value =
                IsSingle(node) ? static_cast<double>(reader.ReadFloat()) : reader.ReadDouble();
            if (!math::IsFinite(value)) {
                reader.MarkFailed();
                return;
            }

            received.values[index] = value;
        }

        if (node.form == NetValueForm::Rotation && !IsUnit(received, ReceivedUnitTolerance)) {
            reader.MarkFailed();
            return;
        }

        bool clamped = false;
        StoreComponents(node, received, cell, clamped);
        return;
    }
    case NetEncodingKind::Fixed:
        StoreAt<uint32>(cell, 0,
                        static_cast<uint32>(reader.ReadBounded(encoding.range.LastStep())));
        return;
    case NetEncodingKind::Step:
        for (uint32 index = 0; index < count; ++index) {
            const int64 step = reader.ReadVarInt();
            if (step < -NetMaxStep || step > NetMaxStep) {
                reader.MarkFailed();
                return;
            }

            StoreAt<int64>(cell, index, step);
        }

        return;
    case NetEncodingKind::Direction:
        StoreAt<uint64>(cell, 0, ReadDirection(reader, encoding.bits));
        return;
    case NetEncodingKind::Smallest:
        StoreAt<uint64>(cell, 0, ReadRotation(reader, encoding.bits, IsSingle(node)));
        return;
    case NetEncodingKind::Short:
        for (uint32 index = 0; index < count; ++index) {
            if (!reader.ReadBool()) {
                StoreAt<uint16>(cell, index, 0);
                continue;
            }

            const uint16 angle = static_cast<uint16>(reader.ReadBits(AngleBits));
            if (angle == 0) {
                reader.MarkFailed(); // 0은 앞 bit로 싣는다
                return;
            }

            StoreAt<uint16>(cell, index, angle);
        }

        return;
    case NetEncodingKind::Scale:
        ReadScale(reader, cell);
        return;
    }
}

// 상태는 줄이지 않지만 범위는 지켜야 하는 값이다(Predicted + NetRange).
bool HasUnstoredRange(const NetValueNode& node) noexcept {
    return node.stored.kind == NetEncodingKind::Full &&
           node.observed.kind == NetEncodingKind::Fixed;
}

} // namespace

bool IsSingle(const NetValueNode& node) noexcept {
    return node.math == NetMathType::Vec3 || node.math == NetMathType::Quat ||
           node.math == NetMathType::Rotator || node.kind == ValueKind::Float32;
}

uint32 ValueBytes(const NetValueNode& node) noexcept {
    return ComponentCount(node) * ComponentBytes(node);
}

uint32 StateBytes(const NetValueNode& node, const NetEncoding& encoding) noexcept {
    const uint32 count = ComponentCount(node);
    switch (encoding.kind) {
    case NetEncodingKind::Full:
        return count * ComponentBytes(node);
    case NetEncodingKind::Fixed:
        return sizeof(uint32);
    case NetEncodingKind::Step:
        return count * static_cast<uint32>(sizeof(int64));
    case NetEncodingKind::Short:
        return count * static_cast<uint32>(sizeof(uint16));
    case NetEncodingKind::Scale:
        return ScaleComponents * static_cast<uint32>(sizeof(float));
    case NetEncodingKind::Direction:
    case NetEncodingKind::Smallest:
        break;
    }

    return sizeof(uint64);
}

uint32 StateAlignment(const NetValueNode& node, const NetEncoding& encoding) noexcept {
    switch (encoding.kind) {
    case NetEncodingKind::Full:
        return ComponentBytes(node);
    case NetEncodingKind::Fixed:
        return alignof(uint32);
    case NetEncodingKind::Short:
        return alignof(uint16);
    case NetEncodingKind::Scale:
        return alignof(float);
    default:
        return alignof(uint64);
    }
}

uint64 MaxBits(const NetValueNode& node, const NetEncoding& encoding) noexcept {
    const uint64 count = ComponentCount(node);
    switch (encoding.kind) {
    case NetEncodingKind::Full:
        return count * ComponentBytes(node) * NetBitsPerByte;
    case NetEncodingKind::Fixed:
        return NetBitsForRange(encoding.range.LastStep());
    case NetEncodingKind::Step:
        return count * MaxStepBits;
    case NetEncodingKind::Direction:
        return uint64{2} * encoding.bits;
    case NetEncodingKind::Smallest:
        return uint64{3} * encoding.bits + 3; // 짧은 형식인지와 뺀 성분의 번호
    case NetEncodingKind::Short:
        return count * (AngleBits + 1);
    case NetEncodingKind::Scale:
        return ScaleFlagBits + ScaleComponents * sizeof(float) * NetBitsPerByte;
    }

    return 0;
}

void Quantize(const NetValueNode& node, const void* value, uint8* cell, bool& clamped) noexcept {
    Components source = LoadComponents(node, static_cast<const uint8*>(value));
    if (HasUnstoredRange(node)) {
        source.values[0] = Bounded(node, node.observed.range, source.values[0], clamped);
    }

    Encode(node, node.stored, source, cell, clamped);
}

void Initialize(const NetValueNode& node, uint8* cell) noexcept {
    Components source;
    if (node.form == NetValueForm::Rotation) {
        source.values[MaxComponents - 1] = 1.0; // 항등 회전
    } else if (node.stored.kind == NetEncodingKind::Direction) {
        source.values[0] = 1.0; // +X
    } else if (node.stored.kind == NetEncodingKind::Scale) {
        for (uint32 index = 0; index < ScaleComponents; ++index) {
            source.values[index] = 1.0;
        }
    }

    // 범위에 0이 없으면 가장 가까운 끝이다.
    bool clamped = false;
    if (HasUnstoredRange(node)) {
        source.values[0] = Bounded(node, node.observed.range, source.values[0], clamped);
    }

    Encode(node, node.stored, source, cell, clamped);
}

void Dequantize(const NetValueNode& node, const uint8* cell, void* value) noexcept {
    // 칸의 값은 유한하지만 단위를 곱한 결과가 float 범위를 넘을 수는 있다.
    bool clamped = false;
    StoreComponents(node, Decode(node, node.stored, cell), static_cast<uint8*>(value), clamped);
}

void Write(const NetValueNode& node, const NetEncoding& wire, const uint8* cell,
           NetBitWriter& writer) noexcept {
    if (wire.SameAs(node.stored)) {
        WriteCell(node, wire, cell, writer);
        return;
    }

    bool clamped = false;
    uint8 reduced[MaxBytes] = {};
    Encode(node, wire, Decode(node, node.stored, cell), reduced, clamped);
    WriteCell(node, wire, reduced, writer);
}

void Read(const NetValueNode& node, const NetEncoding& wire, NetBitReader& reader,
          uint8* cell) noexcept {
    if (wire.SameAs(node.stored)) {
        ReadCell(node, wire, reader, cell);
        if (HasUnstoredRange(node) && !reader.HasFailed()) {
            const RealLimits limits = LimitsOf(node, node.observed.range);
            const double value = LoadComponents(node, cell).values[0];
            if (value < limits.low || value > limits.high) {
                reader.MarkFailed();
            }
        }

        return;
    }

    uint8 reduced[MaxBytes] = {};
    ReadCell(node, wire, reader, reduced);
    if (reader.HasFailed()) {
        return;
    }

    bool clamped = false;
    Encode(node, node.stored, Decode(node, wire, reduced), cell, clamped);
}

uint32 Observe(const NetValueNode& node, const NetEncoding& wire, const uint8* cell,
               double (&values)[MaxComponents]) noexcept {
    Components seen = Decode(node, node.stored, cell);
    if (!wire.SameAs(node.stored)) {
        bool clamped = false;
        uint8 reduced[MaxBytes] = {};
        Encode(node, wire, seen, reduced, clamped);
        seen = Decode(node, wire, reduced);
    }

    const uint32 count = ComponentCount(node);
    for (uint32 index = 0; index < count; ++index) {
        values[index] = seen.values[index];
    }

    return count;
}

} // namespace rocks::net::real_cell
