#include "ScriptMath.h"

#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/Memory.h>

namespace rocks::script_math {

namespace {

constexpr LogCategory LogScriptMath{"ScriptHost"};

// C++ 형식별 성분 변환이다(VM 순서 — 12절 EI2f4 표). From은 성분을 그 형식의 정밀도로 넣는다(float
// 범위 검사는 호출자가 먼저 한다).
template <class T>
struct Codec;

template <class S>
struct Codec<Vector2<S>> {
    static void To(const Vector2<S>& value, double* out) noexcept {
        out[0] = value.x;
        out[1] = value.y;
    }

    static void From(const double* in, Vector2<S>& value) noexcept {
        value.x = static_cast<S>(in[0]);
        value.y = static_cast<S>(in[1]);
    }
};

template <class S>
struct Codec<Vector3<S>> {
    static void To(const Vector3<S>& value, double* out) noexcept {
        out[0] = value.x;
        out[1] = value.y;
        out[2] = value.z;
    }

    static void From(const double* in, Vector3<S>& value) noexcept {
        value.x = static_cast<S>(in[0]);
        value.y = static_cast<S>(in[1]);
        value.z = static_cast<S>(in[2]);
    }
};

template <class S>
struct Codec<Vector4<S>> {
    static void To(const Vector4<S>& value, double* out) noexcept {
        out[0] = value.x;
        out[1] = value.y;
        out[2] = value.z;
        out[3] = value.w;
    }

    static void From(const double* in, Vector4<S>& value) noexcept {
        value.x = static_cast<S>(in[0]);
        value.y = static_cast<S>(in[1]);
        value.z = static_cast<S>(in[2]);
        value.w = static_cast<S>(in[3]);
    }
};

template <class S>
struct Codec<Quaternion<S>> {
    static void To(const Quaternion<S>& value, double* out) noexcept {
        out[0] = value.x;
        out[1] = value.y;
        out[2] = value.z;
        out[3] = value.w;
    }

    static void From(const double* in, Quaternion<S>& value) noexcept {
        value.x = static_cast<S>(in[0]);
        value.y = static_cast<S>(in[1]);
        value.z = static_cast<S>(in[2]);
        value.w = static_cast<S>(in[3]);
    }
};

template <class S>
struct Codec<Rotator<S>> {
    static void To(const Rotator<S>& value, double* out) noexcept {
        out[0] = value.pitch;
        out[1] = value.yaw;
        out[2] = value.roll;
    }

    static void From(const double* in, Rotator<S>& value) noexcept {
        value.pitch = static_cast<S>(in[0]);
        value.yaw = static_cast<S>(in[1]);
        value.roll = static_cast<S>(in[2]);
    }
};

template <>
struct Codec<LinearColor> {
    static void To(const LinearColor& value, double* out) noexcept {
        out[0] = value.r;
        out[1] = value.g;
        out[2] = value.b;
        out[3] = value.a;
    }

    static void From(const double* in, LinearColor& value) noexcept {
        value.r = static_cast<float>(in[0]);
        value.g = static_cast<float>(in[1]);
        value.b = static_cast<float>(in[2]);
        value.a = static_cast<float>(in[3]);
    }
};

// TRS의 VM 배치(Location 3·Rotation 4·Scale 3 — SparksBytecode 2절)다.
constexpr usize TransformRotationSlot = 3;
constexpr usize TransformScaleSlot = 7;

// Transform(멤버가 모두 double)과 Transform3<S>가 같은 멤버 이름을 쓴다.
template <class T>
struct TrsCodec {
    static void To(const T& value, double* out) noexcept {
        Codec<RemoveCvT<decltype(value.translation)>>::To(value.translation, out);
        Codec<RemoveCvT<decltype(value.rotation)>>::To(value.rotation, out + TransformRotationSlot);
        Codec<RemoveCvT<decltype(value.scale)>>::To(value.scale, out + TransformScaleSlot);
    }

    static void From(const double* in, T& value) noexcept {
        Codec<RemoveCvT<decltype(value.translation)>>::From(in, value.translation);
        Codec<RemoveCvT<decltype(value.rotation)>>::From(in + TransformRotationSlot,
                                                         value.rotation);
        Codec<RemoveCvT<decltype(value.scale)>>::From(in + TransformScaleSlot, value.scale);
    }
};

template <>
struct Codec<Transform> : TrsCodec<Transform> {};

template <class S>
struct Codec<Transform3<S>> : TrsCodec<Transform3<S>> {};

template <class T>
Result<void> SetArgument(FunctionCall& call, usize index, const double* values) noexcept {
    T value{};
    Codec<T>::From(values, value);
    return call.SetArgumentValue(index, value);
}

template <class T>
bool ReadResult(const FunctionCall& call, double* values) noexcept {
    const T* value = call.ResultValue<T>();
    if (value == nullptr) {
        return false;
    }

    Codec<T>::To(*value, values);
    return true;
}

template <class T>
void FromBox(const void* value, double* values) noexcept {
    Codec<T>::To(*static_cast<const T*>(value), values);
}

template <class T>
void ToBox(const double* values, void* value) noexcept {
    Codec<T>::From(values, *static_cast<T*>(value));
}

constexpr MathLeaf XY[] = {{nullptr, "x"}, {nullptr, "y"}};
constexpr MathLeaf XYZ[] = {{nullptr, "x"}, {nullptr, "y"}, {nullptr, "z"}};
constexpr MathLeaf XYZW[] = {{nullptr, "x"}, {nullptr, "y"}, {nullptr, "z"}, {nullptr, "w"}};
constexpr MathLeaf PitchYawRoll[] = {{nullptr, "pitch"}, {nullptr, "yaw"}, {nullptr, "roll"}};
constexpr MathLeaf RGBA[] = {{nullptr, "r"}, {nullptr, "g"}, {nullptr, "b"}, {nullptr, "a"}};
constexpr MathLeaf TRS[] = {{"translation", "x"}, {"translation", "y"}, {"translation", "z"},
                            {"rotation", "x"},    {"rotation", "y"},    {"rotation", "z"},
                            {"rotation", "w"},    {"scale", "x"},       {"scale", "y"},
                            {"scale", "z"}};

template <class T>
constexpr MathMirror Mirror(const char* letter, uint8 slots, bool narrow,
                            const MathLeaf* leaves) noexcept {
    return MathMirror{TypeIdOf<T>(),   letter,         slots,       narrow,   leaves,
                      &SetArgument<T>, &ReadResult<T>, &FromBox<T>, &ToBox<T>};
}

// Transform(rocks::Transform)은 모든 멤버가 double이다(CoreValueTypes.h TransformBinding).
constexpr MathMirror Mirrors[] = {
    Mirror<Vec2>("v2", 2, true, XY),
    Mirror<Vec2d>("v2", 2, false, XY),
    Mirror<Vec3>("v3", 3, true, XYZ),
    Mirror<Vec3d>("v3", 3, false, XYZ),
    Mirror<Vec4>("v4", 4, true, XYZW),
    Mirror<Vec4d>("v4", 4, false, XYZW),
    Mirror<Quat>("q", 4, true, XYZW),
    Mirror<Quatd>("q", 4, false, XYZW),
    Mirror<Rotator<float>>("r", 3, true, PitchYawRoll),
    Mirror<Rotator<double>>("r", 3, false, PitchYawRoll),
    Mirror<LinearColor>("c", 4, true, RGBA),
    Mirror<Transform>("t", 10, false, TRS),
    Mirror<Transform3f>("t", 10, true, TRS),
    Mirror<Transform3d>("t", 10, false, TRS),
};

static_assert(sizeof(Mirrors) / sizeof(Mirrors[0]) == MathMirrorCount,
              "MathMirrorCount must match the mirror table");
static_assert(MathMirrorCount <= 32, "the host keeps one resolved bit per mirror in a uint32");

} // namespace

const MathMirror* FindMathMirror(TypeId type) noexcept {
    for (const MathMirror& mirror : Mirrors) {
        if (mirror.type == type) {
            return &mirror;
        }
    }

    return nullptr;
}

usize MathMirrorIndex(const MathMirror& mirror) noexcept {
    return static_cast<usize>(&mirror - Mirrors);
}

bool ValuesFromSlots(const MathMirror& mirror, const uint64* slots, double* values) noexcept {
    for (usize index = 0; index < mirror.slots; ++index) {
        const double value = platform::BitCast<double>(slots[index]);
        values[index] = mirror.narrow ? static_cast<double>(static_cast<float>(value)) : value;
        if (!math::IsFinite(values[index])) {
            Log::Error(LogScriptMath,
                       "Script math value component {Index} ({Value}) does not fit the engine "
                       "float32 component",
                       index, value);
            return false;
        }
    }

    return true;
}

bool SlotsFitEngine(const MathMirror& mirror, const uint64* slots) noexcept {
    if (!mirror.narrow) {
        return true;
    }

    for (usize index = 0; index < mirror.slots; ++index) {
        const double value = platform::BitCast<double>(slots[index]);
        if (!math::IsFinite(static_cast<double>(static_cast<float>(value)))) {
            return false;
        }
    }

    return true;
}

bool SlotsFromValues(const MathMirror& mirror, const double* values, uint64* slots) noexcept {
    for (usize index = 0; index < mirror.slots; ++index) {
        if (!math::IsFinite(values[index])) {
            Log::Error(LogScriptMath,
                       "Engine math value component {Index} is not finite ({Value}); scripts only "
                       "receive finite numbers",
                       index, values[index]);
            return false;
        }

        slots[index] = platform::BitCast<uint64>(values[index]);
    }

    return true;
}

} // namespace rocks::script_math
