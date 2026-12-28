#include "RigNodeProbe.h"

#include <stdio.h>

// 값 노드의 시험이다(Docs/Design/ControlRig 10.11절). 표에 노드마다, 받는 타입마다 한 줄이 넘게
// 있어야 한다. 빠지면 RigValueNodes_TheTableCoversEveryNode가 실패한다.
using namespace rocks;
using namespace rocks::rig_test;

namespace {

using Type = RigValueType;

constexpr double Huge = 1.0e308;
constexpr double Pi = math::Pi<double>;
constexpr double NotNumber = __builtin_nan("");

struct Numbers {
    static constexpr uint32 MaxCount = 24;

    template <typename... Values>
    constexpr Numbers(Values... numbers) noexcept
        : values{static_cast<double>(numbers)...}, count(sizeof...(numbers)) {
    }

    double values[MaxCount];
    uint32 count;
};

// 입력 핀의 값을 핀의 차례로 이어 적는다. 모자란 핀은 기본값이다. 배열은 끝까지 읽는다. expected는
// 출력 핀의 값을 이어 적은 것이다.
struct NodeCase {
    static constexpr uint32 NoError = RigNodeErrorCount;

    constexpr NodeCase(StringView nodeKey, Type any, Numbers inputs, Numbers outputs,
                       uint32 failure = NoError) noexcept
        : key(nodeKey), type(any), given(inputs), expected(outputs), error(failure) {
    }

    constexpr NodeCase(StringView nodeKey, Type any, Numbers inputs, Numbers outputs,
                       RigNodeError failure) noexcept
        : NodeCase(nodeKey, any, inputs, outputs, static_cast<uint32>(failure)) {
    }

    StringView key;
    Type type;
    Numbers given;
    Numbers expected;
    uint32 error;
};

constexpr auto Invalid = RigNodeError::InvalidValue;
constexpr auto NotFinite = RigNodeError::NotFinite;
constexpr int32 Lowest = -2147483647 - 1;
constexpr int32 Highest = 2147483647;

// 항등 변환의 열 수다.
#define IDENTITY 0, 0, 0, 1, 0, 0, 0, 1, 1, 1

constexpr NodeCase Cases[] = {
    {"Rig.Math.Add", Type::Int, {2, 3}, {5}},
    {"Rig.Math.Add", Type::Int, {Highest, 1}, {Lowest}},
    {"Rig.Math.Add", Type::Float, {0.5, 0.25}, {0.75}},
    {"Rig.Math.Add", Type::Float, {Huge, Huge}, {0}, NotFinite},
    {"Rig.Math.Add", Type::Vec2, {1, 2, 10, 20}, {11, 22}},
    {"Rig.Math.Add", Type::Vec3, {1, 2, 3, 10, 20, 30}, {11, 22, 33}},
    // 넘친 성분만 0이다.
    {"Rig.Math.Add", Type::Vec3, {1, Huge, 3, 10, Huge, 30}, {11, 0, 33}, NotFinite},
    {"Rig.Math.Add", Type::Rotator, {10, 170, 0, 0, 30, 5}, {10, 200, 5}},
    {"Rig.Math.Add", Type::Color, {0.5, 0, 0, 1, 0.25, 1, 0, 1}, {0.75, 1, 0, 2}},
    {"Rig.Math.Subtract", Type::Int, {2, 3}, {-1}},
    {"Rig.Math.Subtract", Type::Int, {Lowest, 1}, {Highest}},
    {"Rig.Math.Subtract", Type::Float, {0.5, 0.25}, {0.25}},
    {"Rig.Math.Subtract", Type::Vec2, {1, 2, 10, 20}, {-9, -18}},
    {"Rig.Math.Subtract", Type::Vec3, {1, 2, 3, 10, 20, 30}, {-9, -18, -27}},
    {"Rig.Math.Subtract", Type::Rotator, {10, 20, 30, 1, 2, 3}, {9, 18, 27}},
    {"Rig.Math.Subtract", Type::Color, {1, 1, 1, 1, 0.25, 0.5, 0, 1}, {0.75, 0.5, 1, 0}},
    {"Rig.Math.Multiply", Type::Int, {-2, 3}, {-6}},
    {"Rig.Math.Multiply", Type::Int, {65536, 65536}, {0}},
    {"Rig.Math.Multiply", Type::Float, {4, 0.5}, {2}},
    // B의 기본값은 1이다.
    {"Rig.Math.Multiply", Type::Float, {4}, {4}},
    {"Rig.Math.Multiply", Type::Vec2, {3, 4}, {3, 4}},
    {"Rig.Math.Multiply", Type::Vec3, {1, 2, 3, 2, 3, 4}, {2, 6, 12}},
    {"Rig.Math.Multiply", Type::Color, {0.5, 1, 2, 1, 0.5, 0.5, 0.5, 1}, {0.25, 0.5, 1, 1}},
    {"Rig.Math.Multiply", Type::Color, {1e30, 1, 1, 1, 1e30, 1, 1, 1}, {0, 1, 1, 1}, NotFinite},
    {"Rig.Math.Divide", Type::Int, {7, 2}, {3}},
    {"Rig.Math.Divide", Type::Int, {-7, 2}, {-3}},
    {"Rig.Math.Divide", Type::Int, {7, 0}, {0}, Invalid},
    {"Rig.Math.Divide", Type::Int, {Lowest, -1}, {Lowest}},
    {"Rig.Math.Divide", Type::Float, {1, 4}, {0.25}},
    {"Rig.Math.Divide", Type::Float, {1, 1e-9}, {0}, Invalid},
    {"Rig.Math.Divide", Type::Vec2, {1, 2, 2, 4}, {0.5, 0.5}},
    // 한 성분이라도 틀리면 전체가 0이다.
    {"Rig.Math.Divide", Type::Vec3, {1, 2, 3, 2, 0, 2}, {0, 0, 0}, Invalid},
    {"Rig.Math.Divide", Type::Vec3, {1, 2, 3, 2, 2, 2}, {0.5, 1, 1.5}},
    {"Rig.Math.Modulo", Type::Int, {-7, 3}, {-1}},
    {"Rig.Math.Modulo", Type::Int, {7, -3}, {0}, Invalid},
    {"Rig.Math.Modulo", Type::Float, {5.5, 2}, {1.5}},
    {"Rig.Math.Modulo", Type::Float, {5.5, 0}, {0}, Invalid},
    {"Rig.Math.Modulo", Type::Vec2, {5, 7, 3, 4}, {2, 3}},
    {"Rig.Math.Modulo", Type::Vec3, {5, 7, -9, 3, 4, 5}, {2, 3, -4}},
    {"Rig.Math.Scale", Type::Vec2, {1, 2, 3}, {3, 6}},
    {"Rig.Math.Scale", Type::Vec3, {1, 2, 3}, {1, 2, 3}},
    {"Rig.Math.Scale", Type::Rotator, {10, 20, 30, 0.5}, {5, 10, 15}},
    {"Rig.Math.Scale", Type::Color, {0.5, 1, 0, 1, 2}, {1, 2, 0, 2}},
    {"Rig.Math.Minimum", Type::Int, {2, -3}, {-3}},
    {"Rig.Math.Minimum", Type::Float, {2, 3}, {2}},
    {"Rig.Math.Minimum", Type::Float, {NotNumber, 3}, {0}, NotFinite},
    {"Rig.Math.Minimum", Type::Vec2, {1, 5, 3, 4}, {1, 4}},
    {"Rig.Math.Minimum", Type::Vec3, {1, 5, 3, 3, 4, 3}, {1, 4, 3}},
    {"Rig.Math.Maximum", Type::Int, {2, -3}, {2}},
    {"Rig.Math.Maximum", Type::Float, {2, 3}, {3}},
    {"Rig.Math.Maximum", Type::Float, {3, NotNumber}, {0}, NotFinite},
    {"Rig.Math.Maximum", Type::Vec2, {1, 5, 3, 4}, {3, 5}},
    {"Rig.Math.Maximum", Type::Vec3, {1, 5, 3, 3, 4, 3}, {3, 5, 3}},
    {"Rig.Math.Negate", Type::Int, {5}, {-5}},
    {"Rig.Math.Negate", Type::Int, {Lowest}, {Lowest}},
    {"Rig.Math.Negate", Type::Float, {-0.5}, {0.5}},
    {"Rig.Math.Negate", Type::Vec2, {1, -2}, {-1, 2}},
    {"Rig.Math.Negate", Type::Vec3, {1, -2, 0}, {-1, 2, 0}},
    {"Rig.Math.Absolute", Type::Int, {-5}, {5}},
    {"Rig.Math.Absolute", Type::Int, {Lowest}, {Lowest}},
    {"Rig.Math.Absolute", Type::Float, {-0.5}, {0.5}},
    {"Rig.Math.Absolute", Type::Vec2, {1, -2}, {1, 2}},
    {"Rig.Math.Absolute", Type::Vec3, {1, -2, 0}, {1, 2, 0}},
    {"Rig.Math.Sign", Type::Int, {0}, {1}},
    {"Rig.Math.Sign", Type::Int, {-9}, {-1}},
    {"Rig.Math.Sign", Type::Float, {0}, {1}},
    {"Rig.Math.Sign", Type::Float, {-0.1}, {-1}},
    {"Rig.Math.Sign", Type::Vec2, {4, -2}, {1, -1}},
    {"Rig.Math.Sign", Type::Vec3, {4, -2, 0}, {1, -1, 1}},
    {"Rig.Math.OneMinus", Type::Float, {0.25}, {0.75}},
    {"Rig.Math.Power", Type::Int, {3, 4}, {81}},
    {"Rig.Math.Power", Type::Int, {7}, {7}},
    {"Rig.Math.Power", Type::Int, {0, 0}, {1}},
    {"Rig.Math.Power", Type::Int, {2, -1}, {0}},
    {"Rig.Math.Power", Type::Int, {1, -5}, {1}},
    {"Rig.Math.Power", Type::Int, {-1, -5}, {-1}},
    {"Rig.Math.Power", Type::Int, {-1, -4}, {1}},
    {"Rig.Math.Power", Type::Int, {0, -1}, {0}, Invalid},
    {"Rig.Math.Power", Type::Int, {2, 32}, {0}},
    {"Rig.Math.Power", Type::Float, {4, 0.5}, {2}},
    {"Rig.Math.Power", Type::Float, {2, -1}, {0.5}},
    {"Rig.Math.Power", Type::Float, {0, -1}, {0}, Invalid},
    {"Rig.Math.Power", Type::Float, {-1, 0.5}, {0}, Invalid},
    {"Rig.Math.Power", Type::Float, {10, 400}, {0}, NotFinite},
    {"Rig.Math.Power", Type::Float, {NotNumber, 2}, {0}, NotFinite},
    {"Rig.Math.SquareRoot", Type::Float, {9}, {3}},
    {"Rig.Math.SquareRoot", Type::Float, {-1}, {0}, Invalid},
    {"Rig.Math.Exponential", Type::Float, {0}, {1}},
    {"Rig.Math.Exponential", Type::Float, {1}, {2.718281828459045}},
    {"Rig.Math.Exponential", Type::Float, {1000}, {0}, NotFinite},
    {"Rig.Math.Sum", Type::Int, {}, {0}},
    {"Rig.Math.Sum", Type::Int, {1, 2, 3}, {6}},
    {"Rig.Math.Sum", Type::Int, {Highest, 1}, {Lowest}},
    {"Rig.Math.Sum", Type::Float, {0.5, 0.25}, {0.75}},
    {"Rig.Math.Sum", Type::Vec2, {1, 2, 3, 4}, {4, 6}},
    {"Rig.Math.Sum", Type::Vec3, {1, 2, 3, 4, 5, 6}, {5, 7, 9}},
    {"Rig.Math.Average", Type::Int, {1, 2, 4}, {2}},
    {"Rig.Math.Average", Type::Int, {-1, -2}, {-1}},
    {"Rig.Math.Average", Type::Int, {Highest, Highest}, {Highest}},
    {"Rig.Math.Average", Type::Float, {}, {0}},
    {"Rig.Math.Average", Type::Float, {1, 2}, {1.5}},
    {"Rig.Math.Average", Type::Vec2, {1, 2, 3, 4}, {2, 3}},
    {"Rig.Math.Average", Type::Vec3, {1, 2, 3, 4, 5, 6}, {2.5, 3.5, 4.5}},
    {"Rig.Math.MathConstant", Type::Float, {}, {Pi}},
    {"Rig.Math.MathConstant", Type::Float, {1}, {Pi / 2}},
    {"Rig.Math.MathConstant", Type::Float, {2}, {Pi * 2}},
    {"Rig.Math.MathConstant", Type::Float, {3}, {2.718281828459045}},

    {"Rig.Math.Floor", Type::Float, {-1.5}, {-2}},
    {"Rig.Math.Floor", Type::Vec2, {1.9, -0.1}, {1, -1}},
    {"Rig.Math.Floor", Type::Vec3, {1.9, -0.1, 3}, {1, -1, 3}},
    {"Rig.Math.Ceiling", Type::Float, {-1.5}, {-1}},
    {"Rig.Math.Ceiling", Type::Vec2, {1.1, -0.1}, {2, 0}},
    {"Rig.Math.Ceiling", Type::Vec3, {1.1, -0.1, 3}, {2, 0, 3}},
    {"Rig.Math.Round", Type::Float, {2.5}, {3}},
    {"Rig.Math.Round", Type::Float, {-2.5}, {-2}},
    {"Rig.Math.Round", Type::Float, {0.49999999999999994}, {0}},
    {"Rig.Math.Round", Type::Float, {4503599627370497.0}, {4503599627370497.0}},
    {"Rig.Math.Round", Type::Vec2, {1.4, 1.6}, {1, 2}},
    {"Rig.Math.Round", Type::Vec3, {1.4, 1.6, -1.6}, {1, 2, -2}},
    {"Rig.Math.FloorToInt", Type::Float, {-1.5}, {-2}},
    {"Rig.Math.FloorToInt", Type::Float, {1e20}, {Highest}},
    {"Rig.Math.FloorToInt", Type::Float, {NotNumber}, {0}, NotFinite},
    {"Rig.Math.CeilingToInt", Type::Float, {1.1}, {2}},
    {"Rig.Math.CeilingToInt", Type::Float, {-1e20}, {Lowest}},
    {"Rig.Math.RoundToInt", Type::Float, {2.5}, {3}},
    {"Rig.Math.RoundToInt", Type::Float, {2147483647.5}, {Highest}},
    {"Rig.Math.TruncateToInt", Type::Float, {-1.9}, {-1}},
    {"Rig.Math.TruncateToInt", Type::Float, {-2147483648.9}, {Lowest}},
    {"Rig.Math.ToFloat", Type::Float, {-3}, {-3}},
    {"Rig.Math.EnumToInt", Type::Enum, {4}, {4}},
    {"Rig.Math.Clamp", Type::Int, {5, 0, 3}, {3}},
    {"Rig.Math.Clamp", Type::Int, {5}, {1}},
    {"Rig.Math.Clamp", Type::Int, {5, 9, 3}, {9}},
    {"Rig.Math.Clamp", Type::Float, {-0.5}, {0}},
    {"Rig.Math.Clamp", Type::Float, {0.5, 2, 1}, {2}},
    {"Rig.Math.Clamp", Type::Vec2, {-1, 5, 0, 0, 1, 2}, {0, 2}},
    {"Rig.Math.Clamp", Type::Vec3, {-1, 5, 0.5}, {0, 1, 0.5}},
    {"Rig.Math.Wrap", Type::Float, {1.25}, {0.25}},
    {"Rig.Math.Wrap", Type::Float, {-0.25}, {0.75}},
    {"Rig.Math.Wrap", Type::Float, {190, -180, 180}, {-170}},
    {"Rig.Math.Wrap", Type::Float, {1}, {1}},
    {"Rig.Math.Wrap", Type::Float, {7, 3, 3}, {3}},
    {"Rig.Math.Wrap", Type::Float, {7, 3, 1}, {3}, Invalid},
    {"Rig.Math.Remap", Type::Float, {5, 0, 10, 100, 200}, {150}},
    {"Rig.Math.Remap", Type::Float, {15, 0, 10, 100, 200}, {250}},
    {"Rig.Math.Remap", Type::Float, {15, 0, 10, 100, 200, 1}, {200}},
    {"Rig.Math.Remap", Type::Float, {5, 10, 0, 100, 200, 1}, {150}},
    {"Rig.Math.Remap", Type::Float, {5, 3, 3, 100, 200}, {100}, Invalid},
    {"Rig.Math.Remap", Type::Vec2, {0.5, 0.25}, {0.5, 0.25}},
    // 폭이 0인 성분만 나가는 최소다.
    {"Rig.Math.Remap",
     Type::Vec3,
     {5, 5, 5, 0, 3, 0, 10, 3, 10, 0, 7, 0, 1, 9, 1},
     {0.5, 7, 0.5},
     Invalid},
    {"Rig.Math.Lerp", Type::Float, {10, 20, 0.25}, {12.5}},
    {"Rig.Math.Lerp", Type::Float, {10, 20, 1.5}, {25}},
    {"Rig.Math.Lerp", Type::Float, {}, {0}},
    {"Rig.Math.Lerp", Type::Vec2, {0, 0, 2, 4, 0.5}, {1, 2}},
    {"Rig.Math.Lerp", Type::Vec3, {0, 0, 0, 2, 4, 6, 0.5}, {1, 2, 3}},
    {"Rig.Math.Lerp", Type::Color, {0, 0, 0, 1, 1, 0.5, 0, 0, 0.5}, {0.5, 0.25, 0, 0.5}},
    {"Rig.Math.Lerp",
     Type::Quaternion,
     {0, 0, 0, 1, 0, 0, 1, 0, 0.5},
     {0, 0, 0.7071067811865476, 0.7071067811865476}},
    {"Rig.Math.Lerp", Type::Quaternion, {}, {0, 0, 0, 1}},
    {"Rig.Math.Lerp",
     Type::Quaternion,
     {0, 0, 0, 1, 0, 0, 0, 1, NotNumber},
     {0, 0, 0, 1},
     NotFinite},
    {"Rig.Math.Lerp",
     Type::Transform,
     {IDENTITY, 0, 0, 0, 1, 2, 4, 6, 3, 3, 3, 0.5},
     {0, 0, 0, 1, 1, 2, 3, 2, 2, 2}},

    {"Rig.Math.Sine", Type::Float, {Pi / 2}, {1}},
    {"Rig.Math.Cosine", Type::Float, {Pi}, {-1}},
    {"Rig.Math.Tangent", Type::Float, {Pi / 4}, {1}},
    {"Rig.Math.ArcSine", Type::Float, {1}, {Pi / 2}},
    {"Rig.Math.ArcSine", Type::Float, {1.5}, {0}, Invalid},
    {"Rig.Math.ArcCosine", Type::Float, {-1}, {Pi}},
    {"Rig.Math.ArcCosine", Type::Float, {-1.5}, {0}, Invalid},
    {"Rig.Math.ArcTangent", Type::Float, {1}, {Pi / 4}},
    {"Rig.Math.ArcTangent2", Type::Float, {1, -1}, {Pi * 3 / 4}},
    {"Rig.Math.ArcTangent2", Type::Float, {0, 0}, {0}},
    {"Rig.Math.ToDegrees", Type::Float, {Pi}, {180}},
    {"Rig.Math.ToDegrees", Type::Vec3, {Pi, 0, -Pi / 2}, {180, 0, -90}},
    {"Rig.Math.ToRadians", Type::Float, {180}, {Pi}},
    {"Rig.Math.ToRadians", Type::Vec3, {180, 0, -90}, {Pi, 0, -Pi / 2}},
    {"Rig.Math.LawOfCosines",
     Type::Float,
     {3, 4, 5},
     {0.6435011087932844, 0.9272952180016122, Pi / 2, 1}},
    {"Rig.Math.LawOfCosines", Type::Float, {1e200, 1e200, 1e200}, {Pi / 3, Pi / 3, Pi / 3, 1}},
    {"Rig.Math.LawOfCosines", Type::Float, {1, 1, 2}, {0, 0, Pi, 1}},
    {"Rig.Math.LawOfCosines", Type::Float, {1, 1, 3}, {0, 0, 0, 0}},
    {"Rig.Math.LawOfCosines", Type::Float, {}, {0, 0, 0, 0}},
    {"Rig.Math.LawOfCosines", Type::Float, {NotNumber, 1, 1}, {0, 0, 0, 0}, NotFinite},

    {"Rig.Math.Dot", Type::Vec2, {1, 2, 3, 4}, {11}},
    {"Rig.Math.Dot", Type::Vec3, {1, 2, 3, 4, 5, 6}, {32}},
    {"Rig.Math.Dot", Type::Quaternion, {0, 0, 0, 1, 0, 0, 1, 0}, {0}},
    {"Rig.Math.Cross", Type::Vec3, {1, 0, 0, 0, 1, 0}, {0, 0, 1}},
    {"Rig.Math.Cross", Type::Vec3, {1e200, 0, 0, 0, 1e200, 0}, {0, 0, 0}, NotFinite},
    {"Rig.Math.Length", Type::Vec2, {3, 4}, {5}},
    {"Rig.Math.Length", Type::Vec3, {2, 3, 6}, {7}},
    {"Rig.Math.Length", Type::Vec3, {NotNumber, 3, 6}, {0}, NotFinite},
    {"Rig.Math.LengthSquared", Type::Vec2, {3, 4}, {25}},
    {"Rig.Math.LengthSquared", Type::Vec3, {2, 3, 6}, {49}},
    {"Rig.Math.LengthSquared", Type::Vec3, {1e200, 3, 6}, {0}, NotFinite},
    {"Rig.Math.Distance", Type::Vec2, {1, 1, 4, 5}, {5}},
    {"Rig.Math.Distance", Type::Vec3, {1, 1, 1, 3, 4, 7}, {7}},
    {"Rig.Math.Normalize", Type::Vec2, {3, 4}, {0.6, 0.8}},
    {"Rig.Math.Normalize", Type::Vec3, {0, 0, -5}, {0, 0, -1}},
    {"Rig.Math.Normalize", Type::Vec3, {0, 0, -1e200}, {0, 0, -1}},
    {"Rig.Math.Normalize", Type::Vec3, {0, 0, 1e-5}, {0, 0, 0}, Invalid},
    {"Rig.Math.Normalize", Type::Quaternion, {0, 0, 3, 4}, {0, 0, 0.6, 0.8}},
    {"Rig.Math.Normalize", Type::Quaternion, {0, 0, 0, 0}, {0, 0, 0, 1}, Invalid},
    {"Rig.Math.SetLength", Type::Vec2, {3, 4, 10}, {6, 8}},
    {"Rig.Math.SetLength", Type::Vec3, {0, 0, 5}, {0, 0, 1}},
    {"Rig.Math.SetLength", Type::Vec3, {0, 0, 0, 5}, {0, 0, 0}, Invalid},
    {"Rig.Math.ClampLength", Type::Vec2, {3, 4}, {0.6, 0.8}},
    {"Rig.Math.ClampLength", Type::Vec3, {0, 0, 0.5}, {0, 0, 0.5}},
    {"Rig.Math.ClampLength", Type::Vec3, {0, 0, 0.5, 2, 3}, {0, 0, 2}},
    {"Rig.Math.ClampLength", Type::Vec3, {0, 0, 0.5, 2, 1}, {0, 0, 2}},
    {"Rig.Math.ClampLength", Type::Vec3, {0, 0, 0}, {0, 0, 0}},
    {"Rig.Math.ClampLength", Type::Vec3, {0, 0, 0, 2, 3}, {0, 0, 0}, Invalid},
    {"Rig.Math.ClampLength", Type::Vec3, {0, 0, 5, 0, 0}, {0, 0, 0}},
    {"Rig.Math.ClampLength", Type::Vec3, {0, 0, 5, 0, -1}, {0, 0, 0}},
    {"Rig.Math.ReflectVector", Type::Vec3, {1, 2, 3}, {-1, 2, 3}},
    {"Rig.Math.ReflectVector", Type::Vec3, {1, 2, 3, 0, 5, 0}, {1, -2, 3}},
    {"Rig.Math.ReflectVector", Type::Vec3, {1, 2, 3, 0, 0, 0}, {0, 0, 0}, Invalid},
    {"Rig.Math.AngleBetween", Type::Vec3, {2, 0, 0, 0, 3, 0}, {Pi / 2}},
    {"Rig.Math.AngleBetween", Type::Vec3, {1, 0, 0, -1, 0, 0}, {Pi}},
    {"Rig.Math.AngleBetween", Type::Vec3, {1, 0, 0, 1, 1e-9, 0}, {1e-9}},
    {"Rig.Math.AngleBetween", Type::Vec3, {1, 0, 0}, {0}, Invalid},
    {"Rig.Math.IsParallel", Type::Vec3, {1, 0, 0, -3, 0, 0}, {1}},
    {"Rig.Math.IsParallel", Type::Vec3, {1, 0, 0, 1, 0.017, 0}, {1}},
    {"Rig.Math.IsParallel", Type::Vec3, {1, 0, 0, 1, 0.02, 0}, {0}},
    {"Rig.Math.IsParallel", Type::Vec3, {1, 0, 0, 0, 0, 0}, {0}, Invalid},
    {"Rig.Math.IsOrthogonal", Type::Vec3, {1, 0, 0, 0, -3, 0}, {1}},
    {"Rig.Math.IsOrthogonal", Type::Vec3, {1, 0, 0, 0.02, 1, 0}, {0}},
    {"Rig.Math.IsOrthogonal", Type::Vec3, {1, 0, 0, 0.02, 1, 0, 0.1}, {1}},
    {"Rig.Math.IsOrthogonal", Type::Vec3, {}, {0}, Invalid},
    {"Rig.Math.Bezier",
     Type::Vec3,
     {0, 0, 0, 0, 3, 0, 3, 3, 0, 3, 0, 0, 0.5},
     {1.5, 2.25, 0, 1, 0, 0}},
    {"Rig.Math.Bezier", Type::Vec3, {1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 0.5}, {1, 2, 3, 0, 0, 0}},

    {"Rig.Logic.Not", Type::Bool, {1}, {0}},
    {"Rig.Logic.Not", Type::Bool, {0}, {1}},
    {"Rig.Logic.And", Type::Bool, {1, 0}, {0}},
    {"Rig.Logic.And", Type::Bool, {1, 1}, {1}},
    {"Rig.Logic.Or", Type::Bool, {0, 0}, {0}},
    {"Rig.Logic.Or", Type::Bool, {0, 1}, {1}},
    {"Rig.Logic.Xor", Type::Bool, {1, 1}, {0}},
    {"Rig.Logic.Xor", Type::Bool, {0, 1}, {1}},
    {"Rig.Logic.Nand", Type::Bool, {1, 1}, {0}},
    {"Rig.Logic.Nand", Type::Bool, {0, 1}, {1}},
    {"Rig.Logic.AnyTrue", Type::Bool, {}, {0}},
    {"Rig.Logic.AnyTrue", Type::Bool, {0, 1, 0}, {1}},
    {"Rig.Logic.AnyTrue", Type::Bool, {0, 0}, {0}},
    {"Rig.Logic.AllTrue", Type::Bool, {}, {1}},
    {"Rig.Logic.AllTrue", Type::Bool, {1, 1}, {1}},
    {"Rig.Logic.AllTrue", Type::Bool, {1, 0}, {0}},
    {"Rig.Logic.Less", Type::Int, {1, 2}, {1}},
    {"Rig.Logic.Less", Type::Float, {2, 2}, {0}},
    {"Rig.Logic.Less", Type::Float, {NotNumber, 2}, {0}},
    {"Rig.Logic.LessEqual", Type::Int, {2, 2}, {1}},
    {"Rig.Logic.LessEqual", Type::Float, {2.5, 2}, {0}},
    {"Rig.Logic.Greater", Type::Int, {1, 2}, {0}},
    {"Rig.Logic.Greater", Type::Float, {2.5, 2}, {1}},
    {"Rig.Logic.GreaterEqual", Type::Int, {2, 2}, {1}},
    {"Rig.Logic.GreaterEqual", Type::Float, {1.5, 2}, {0}},
    {"Rig.Logic.NearlyEqual", Type::Float, {1, 1.00005}, {1}},
    {"Rig.Logic.NearlyEqual", Type::Float, {1, 1.001}, {0}},
    {"Rig.Logic.NearlyEqual", Type::Float, {1, 1.001, 0.01}, {1}},
    {"Rig.Logic.NearlyEqual", Type::Float, {1, 1, -1}, {1}},
    {"Rig.Logic.NearlyEqual", Type::Float, {0.00001}, {1}},
    {"Rig.Logic.NearlyEqual", Type::Vec2, {1, 2, 1, 2.1}, {0}},
    {"Rig.Logic.NearlyEqual", Type::Vec3, {1, 2, 3, 1, 2, 3.00001}, {1}},
    {"Rig.Logic.NearlyEqual", Type::Quaternion, {0, 0, 0, 1, 0, 0, 0, -1}, {1}},
    {"Rig.Logic.NearlyEqual", Type::Quaternion, {0, 0, 0, 1, 0, 0, 1, 0}, {0}},
    {"Rig.Logic.NearlyEqual", Type::Transform, {IDENTITY, 0, 0, 0, -1, 0, 0, 0, 1, 1, 1}, {1}},
    {"Rig.Logic.NearlyEqual", Type::Transform, {IDENTITY, 0, 0, 0, 1, 0, 0, 0, 1, 2, 1}, {0}},

    {"Rig.Math.MakeVector2D", Type::Float, {1, 2}, {1, 2}},
    {"Rig.Math.MakeVector", Type::Float, {1, 2, 3}, {1, 2, 3}},
    {"Rig.Math.MakeRotator", Type::Float, {1, 200, 3}, {1, 200, 3}},
    {"Rig.Math.MakeColor", Type::Float, {0.5, 0.25, 0.125}, {0.5, 0.25, 0.125, 1}},
    {"Rig.Math.MakeColor", Type::Float, {1e300, 0.25, 0.125}, {0, 0.25, 0.125, 1}, NotFinite},
    {"Rig.Math.MakeTransform", Type::Float, {}, {IDENTITY}},
    {"Rig.Math.MakeTransform",
     Type::Float,
     {1, 2, 3, 0, 0, 1, 0, 4, 5, 6},
     {0, 0, 1, 0, 1, 2, 3, 4, 5, 6}},
    {"Rig.Math.MakeTransform", Type::Float, {NotNumber, 2, 3}, {IDENTITY}, NotFinite},
    {"Rig.Math.BreakVector2D", Type::Float, {1, 2}, {1, 2}},
    {"Rig.Math.BreakVector", Type::Float, {1, 2, 3}, {1, 2, 3}},
    {"Rig.Math.BreakVector", Type::Float, {1, NotNumber, 3}, {1, 0, 3}, NotFinite},
    {"Rig.Math.BreakRotator", Type::Float, {1, 200, 3}, {1, 200, 3}},
    {"Rig.Math.BreakColor", Type::Float, {0.5, 0.25, 0.125, 1}, {0.5, 0.25, 0.125, 1}},
    {"Rig.Math.BreakTransform",
     Type::Float,
     {0, 0, 1, 0, 1, 2, 3, 4, 5, 6},
     {1, 2, 3, 0, 0, 1, 0, 4, 5, 6}},
};

// 같은지의 표다. Equal과 Not Equal이 서로 반대의 결과를 낸다.
constexpr NodeCase EqualCases[] = {
    {"Rig.Logic.Equal", Type::Bool, {1, 1}, {1}},
    {"Rig.Logic.Equal", Type::Bool, {1, 0}, {0}},
    {"Rig.Logic.Equal", Type::Int, {3, 3}, {1}},
    {"Rig.Logic.Equal", Type::Int, {3, 4}, {0}},
    {"Rig.Logic.Equal", Type::Enum, {3, 3}, {1}},
    {"Rig.Logic.Equal", Type::Enum, {3, 4}, {0}},
    {"Rig.Logic.Equal", Type::Float, {-0.0, 0}, {1}},
    {"Rig.Logic.Equal", Type::Float, {NotNumber, NotNumber}, {0}},
    {"Rig.Logic.Equal", Type::Name, {1, 1}, {1}},
    {"Rig.Logic.Equal", Type::Name, {1, 2}, {0}},
    {"Rig.Logic.Equal", Type::Name, {0, 0}, {1}},
    {"Rig.Logic.Equal", Type::Vec2, {1, 2, 1, 2}, {1}},
    {"Rig.Logic.Equal", Type::Vec2, {1, 2, 1, 3}, {0}},
    {"Rig.Logic.Equal", Type::Vec3, {1, 2, 3, 1, 2, 3}, {1}},
    {"Rig.Logic.Equal", Type::Vec3, {1, 2, 3, 1, 2, 4}, {0}},
    {"Rig.Logic.Equal", Type::Rotator, {1, 2, 3, 1, 2, 3}, {1}},
    // 같은 회전이지만 각도가 다르다.
    {"Rig.Logic.Equal", Type::Rotator, {0, 360, 0, 0, 0, 0}, {0}},
    {"Rig.Logic.Equal", Type::Quaternion, {0, 0, 0, 1, 0, 0, 0, 1}, {1}},
    {"Rig.Logic.Equal", Type::Quaternion, {0, 0, 0, 1, 0, 0, 0, -1}, {0}},
    {"Rig.Logic.Equal", Type::Transform, {IDENTITY, IDENTITY}, {1}},
    {"Rig.Logic.Equal", Type::Transform, {IDENTITY, 0, 0, 0, 1, 0, 0, 0, 1, 1, 2}, {0}},
    {"Rig.Logic.Equal", Type::Color, {1, 0, 0, 1, 1, 0, 0, 1}, {1}},
    {"Rig.Logic.Equal", Type::Color, {1, 0, 0, 1, 1, 0, 0, 0.5}, {0}},
    {"Rig.Logic.Equal", Type::Element, {0, 1, 0, 1}, {1}},
    {"Rig.Logic.Equal", Type::Element, {0, 1, 1, 1}, {0}},
    {"Rig.Logic.Equal", Type::Element, {0, 1, 0, 2}, {0}},
};

#undef IDENTITY

void GiveInputs(RigNodeProbe& probe, const Numbers& given) noexcept {
    uint32 next = 0;
    for (uint32 pin = 0; pin < probe.inputs.Size() && next < given.count; ++pin) {
        const RigValueSlot slot = probe.Input(pin);
        if (!slot.IsArray()) {
            next += probe.WriteValue(slot.Type(), given.values + next, slot.Data());
            continue;
        }

        const uint32 stride = RigValueLayoutOf(slot.Type()).numberCount;
        CHECK(slot.Resize((given.count - next) / stride));
        for (uint32 item = 0; next < given.count; ++item) {
            // 배열은 원소의 타입을 알아야 쓸 자리를 준다. 시험은 타입을 모른 채 채운다.
            next += probe.WriteValue(slot.Type(), given.values + next,
                                     const_cast<void*>(slot.AsArray().At(item)));
        }
    }

    CHECK(next == given.count);
}

void CheckCase(const NodeCase& each, uint32 index) noexcept {
    RigNodeProbe probe(each.key, each.type);
    GiveInputs(probe, each.given);
    const RigExecuteResult result = probe.Run();
    bool isRight = result.isComplete &&
                   (each.error == NodeCase::NoError
                        ? result.failureCount == 0
                        : result.failureCount != 0 &&
                              static_cast<uint32>(result.firstFailure.error) == each.error);
    uint32 next = 0;
    for (uint32 pin = 0; pin < probe.outputs.Size(); ++pin) {
        double found[10] = {};
        const RigValueSlot output = probe.Output(pin);
        const uint32 count = RigNodeProbe::ReadValue(output, found);
        for (uint32 number = 0; number < count; ++number, ++next) {
            const double expected = each.expected.values[next];
            const double tolerance = output.Type() == Type::Color ? 1.0e-6 : 1.0e-12;
            isRight = isRight && next < each.expected.count &&
                      math::Abs(found[number] - expected) <=
                          tolerance * math::Max(1.0, math::Abs(expected));
        }
    }

    CHECK(isRight && next == each.expected.count);
    if (!isRight) {
        fprintf(stderr, "  case %u: %.*s\n", index, static_cast<int>(each.key.ByteCount()),
                each.key.Data());
    }
}

} // namespace

TEST(RigValueNodes_CasesGiveTheirResults) {
    uint32 index = 0;
    for (const NodeCase& each : Cases) {
        CheckCase(each, index++);
    }
}

TEST(RigValueNodes_NotEqualIsTheOppositeOfEqual) {
    uint32 index = 0;
    for (NodeCase each : EqualCases) {
        CheckCase(each, index);
        each.key = "Rig.Logic.NotEqual";
        each.expected.values[0] = 1.0 - each.expected.values[0];
        CheckCase(each, index++);
    }
}

// 노드를 더하고 시험을 빠뜨리면 여기서 걸린다.
TEST(RigValueNodes_TheTableCoversEveryNode) {
    const auto isTested = [](StringView key, Type type, bool usesAny) noexcept {
        const auto matches = [&](const NodeCase& each) noexcept {
            return each.key == key && (!usesAny || each.type == type);
        };
        for (const NodeCase& each : Cases) {
            if (matches(each)) {
                return true;
            }
        }

        for (NodeCase each : EqualCases) {
            if (matches(each)) {
                return true;
            }

            each.key = "Rig.Logic.NotEqual";
            if (matches(each)) {
                return true;
            }
        }

        return false;
    };

    for (const RegisteredRigNode& node : EngineRigNodes().Nodes()) {
        const bool usesAny = !node.type.anyTypes.IsEmpty();
        CHECK(usesAny || isTested(node.type.key, Type::Bool, false));
        for (const Type type : node.type.anyTypes) {
            const bool found = isTested(node.type.key, type, true);
            CHECK(found);
            if (!found) {
                fprintf(stderr, "  no case: %.*s, type %u\n",
                        static_cast<int>(node.type.key.ByteCount()), node.type.key.Data(),
                        static_cast<uint32>(type));
            }
        }

        CHECK(!node.type.tooltip.IsEmpty() && !node.type.category.IsEmpty() &&
              !node.type.keywords.IsEmpty());
    }
}
