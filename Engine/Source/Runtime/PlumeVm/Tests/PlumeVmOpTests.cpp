#include "PlumeVmTestSupport.h"

#include <Base/InitializerList.h>

#include <Core/Math/Float16.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Platform/PlatformMath.h>

#include <stdio.h>

// PU1 연산 의미 시험이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.12·7.13절, 22-Testing VM 줄):
// - 초월 함수 밖의 계산 연산 전부를 7.12절 표를 그대로 옮긴 스칼라 기준과
//   특수값·무작위 입력에서 bit로 대조한다(모든 폭).
// - 모든 계산 연산(초월 함수·noise·난수 포함)이 폭마다 bit까지 같고, 결과 digest가 고정값이다
//   (x64·Arm64 같은 값 — PUD48).
// - 초월 함수 정확도를 DeterministicMath double 기준과 ulp로 잰다(7.13절 상한).
// - simplex noise를 독립 스칼라 기준 구현과 bit로 대조하고 범위·연속성을 본다.
// - random은 7.13절 Rand01 식, chunk 분할 무관. UE HLSL rand3·VVM_SafeIntDivide 대조.
namespace plume_vm_op_tests_file {

using namespace rocks;
using namespace rocks::plume_vm_test;

namespace {

constexpr uint32 SignBit = 0x80000000u;
constexpr float Epsilon = 1.0e-8f;
constexpr float TwoPow31 = 2147483648.0f;
constexpr uint32 RandomRows = 10000;

// 특수 float 값이다(±0, 반올림 경계, 보호 문턱 1e-8 근처, 비정규 수, 극값, ±∞, NaN, 정수 변환
// 경계).
constexpr uint32 SpecialFloatBits[] = {0x00000000u,
                                       0x80000000u,
                                       0x3F800000u,
                                       0xBF800000u,
                                       0x3F000000u,
                                       0xBF000000u,
                                       0x3FC00000u,
                                       0xBFC00000u,
                                       0x40200000u,
                                       0xC0200000u,
                                       0x322BCC77u /* 1e-8 */,
                                       0xB22BCC77u,
                                       0x322BCC78u,
                                       0x3E9FFFFFu,
                                       0x3EFFFFFFu /* 0.49999997 */,
                                       0x00800000u /* 2^-126 */,
                                       0x007FFFFFu,
                                       0x00000001u,
                                       0x80000001u,
                                       0x7F7FFFFFu,
                                       0xFF7FFFFFu,
                                       0x7F800000u,
                                       0xFF800000u,
                                       0x7FC00000u,
                                       0xFFC00000u,
                                       0x7FC12345u,
                                       0x4B000000u /* 2^23 */,
                                       0x4AFFFFFFu /* 2^23 - 0.5 */,
                                       0xCAFFFFFFu,
                                       0x4F000000u /* 2^31 */,
                                       0xCF000000u,
                                       0x4EFFFFFFu,
                                       0x4F32D05Eu /* 3e9 */,
                                       0xCF32D05Eu,
                                       0x42C88000u /* 100.25 */,
                                       0xC0F80000u /* -7.75 */,
                                       0x40490FDBu /* pi */,
                                       0x3FC90FDBu /* pi/2 */,
                                       0x461C4000u /* 10000 */};

constexpr uint32 SpecialIntBits[] = {
    0u,          1u,          0xFFFFFFFFu, 2u,          0xFFFFFFFEu, 7u,          0xFFFFFFF9u,
    31u,         32u,         33u,         0xFFFFFFE0u, 0x80000000u, 0x7FFFFFFFu, 0x80000001u,
    0x55555555u, 0x40000000u, 0x3F800000u, 0x0000FFFFu, 0x00007C00u};

float F(uint32 bits) noexcept {
    return BitsFloat(bits);
}

uint32 B(float value) noexcept {
    return FloatBits(value);
}

uint32 Mask(bool value) noexcept {
    return value ? 0xFFFFFFFFu : 0u;
}

float Abs(float value) noexcept {
    return F(B(value) & ~SignBit);
}

float Sqrt(float value) noexcept {
    return platform::PlatformMath::Sqrt(value);
}

// 결과가 0이면 입력 부호를 붙인다(IEEE 정수 반올림의 −0).
float WithZeroSign(double rounded, float source) noexcept {
    const float result = static_cast<float>(rounded);
    return result == 0.0f ? F(B(result) | (B(source) & SignBit)) : result;
}

float RefTrunc(float a) noexcept {
    return WithZeroSign(deterministic::Trunc(a), a);
}

float RefFloor(float a) noexcept {
    return WithZeroSign(deterministic::Floor(a), a);
}

float RefCeil(float a) noexcept {
    return -RefFloor(-a);
}

float RefRound(float a) noexcept {
    return WithZeroSign(deterministic::RoundHalfEven(a), a);
}

float RefMin(float a, float b) noexcept {
    return a < b ? a : b;
}

float RefMax(float a, float b) noexcept {
    return a > b ? a : b;
}

int32 RefFloatToInt(float a) noexcept {
    if (a != a) {
        return 0;
    }

    if (a >= TwoPow31) {
        return 0x7FFFFFFF;
    }

    if (a <= -TwoPow31) {
        return static_cast<int32>(SignBit);
    }

    return static_cast<int32>(a);
}

int32 SignedOf(uint32 bits) noexcept {
    return static_cast<int32>(bits);
}

// 7.12절 표를 그대로 옮긴 스칼라 기준이다(초월 함수·난수·noise 밖).
uint32 Reference(PlumeVmOp op, uint32 a, uint32 b, uint32 c) noexcept {
    const float fa = F(a);
    const float fb = F(b);
    const float fc = F(c);
    const int32 ia = SignedOf(a);
    const int32 ib = SignedOf(b);
    switch (op) {
    case PlumeVmOp::Add:
        return B(fa + fb);
    case PlumeVmOp::Sub:
        return B(fa - fb);
    case PlumeVmOp::Mul:
        return B(fa * fb);
    case PlumeVmOp::Div:
        return Abs(fb) > Epsilon ? B(fa / fb) : 0u;
    case PlumeVmOp::Mad:
        return B(fa * fb + fc);
    case PlumeVmOp::Lerp:
        return B(fb * fc + fa * (1.0f - fc));
    case PlumeVmOp::Rcp:
        return Abs(fa) > Epsilon ? B(1.0f / fa) : 0u;
    case PlumeVmOp::Rsq:
        return fa > Epsilon ? B(1.0f / Sqrt(fa)) : 0u;
    case PlumeVmOp::Sqrt:
        return fa > Epsilon ? B(Sqrt(fa)) : 0u;
    case PlumeVmOp::Neg:
        return a ^ SignBit;
    case PlumeVmOp::Abs:
        return a & ~SignBit;
    case PlumeVmOp::Ceil:
        return B(RefCeil(fa));
    case PlumeVmOp::Floor:
        return B(RefFloor(fa));
    case PlumeVmOp::Fmod:
        return Abs(fb) > Epsilon ? B(fa - fb * RefTrunc(fa / fb)) : 0u;
    case PlumeVmOp::Frac:
        return B(fa - RefFloor(fa));
    case PlumeVmOp::Trunc:
        return B(RefTrunc(fa));
    case PlumeVmOp::Clamp:
        return B(RefMin(RefMax(fa, fb), fc));
    case PlumeVmOp::Min:
        return B(RefMin(fa, fb));
    case PlumeVmOp::Max:
        return B(RefMax(fa, fb));
    case PlumeVmOp::Round:
        return B(RefRound(fa));
    case PlumeVmOp::Sign:
        return fa > 0.0f ? B(1.0f) : (fa < 0.0f ? B(-1.0f) : 0u);
    case PlumeVmOp::Step:
        return fb >= fa ? B(1.0f) : 0u;
    case PlumeVmOp::CmpLt:
        return Mask(fa < fb);
    case PlumeVmOp::CmpLe:
        return Mask(fa <= fb);
    case PlumeVmOp::CmpGt:
        return Mask(fa > fb);
    case PlumeVmOp::CmpGe:
        return Mask(fa >= fb);
    case PlumeVmOp::CmpEq:
        return Mask(fa == fb);
    case PlumeVmOp::CmpNeq:
        return Mask(!(fa == fb));
    case PlumeVmOp::Select:
        return (a & b) | (~a & c);
    case PlumeVmOp::AddI:
        return a + b;
    case PlumeVmOp::SubI:
        return a - b;
    case PlumeVmOp::MulI:
        return a * b;
    case PlumeVmOp::DivI:
        if (ib == 0) {
            return 0;
        }

        if (ib == -1 && ia == static_cast<int32>(SignBit)) {
            return 0x7FFFFFFFu;
        }

        return static_cast<uint32>(ia / ib);
    case PlumeVmOp::ClampI: {
        const int32 low = ia > ib ? ia : ib;
        const int32 high = SignedOf(c);
        return static_cast<uint32>(low < high ? low : high);
    }
    case PlumeVmOp::MinI:
        return static_cast<uint32>(ia < ib ? ia : ib);
    case PlumeVmOp::MaxI:
        return static_cast<uint32>(ia > ib ? ia : ib);
    case PlumeVmOp::AbsI:
        return ia < 0 ? 0u - a : a;
    case PlumeVmOp::NegI:
        return 0u - a;
    case PlumeVmOp::SignI:
        return ia > 0 ? 1u : (ia < 0 ? 0xFFFFFFFFu : 0u);
    case PlumeVmOp::CmpLtI:
        return Mask(ia < ib);
    case PlumeVmOp::CmpLeI:
        return Mask(ia <= ib);
    case PlumeVmOp::CmpGtI:
        return Mask(ia > ib);
    case PlumeVmOp::CmpGeI:
        return Mask(ia >= ib);
    case PlumeVmOp::CmpEqI:
        return Mask(ia == ib);
    case PlumeVmOp::CmpNeqI:
        return Mask(ia != ib);
    case PlumeVmOp::BitAnd:
    case PlumeVmOp::LogicAnd:
        return a & b;
    case PlumeVmOp::BitOr:
    case PlumeVmOp::LogicOr:
        return a | b;
    case PlumeVmOp::BitXor:
    case PlumeVmOp::LogicXor:
        return a ^ b;
    case PlumeVmOp::BitNot:
    case PlumeVmOp::LogicNot:
        return ~a;
    case PlumeVmOp::BitLShift:
        return a << (b & 31u);
    case PlumeVmOp::BitRShift:
        return static_cast<uint32>(ia >> (b & 31u));
    case PlumeVmOp::F2I:
        return static_cast<uint32>(RefFloatToInt(fa));
    case PlumeVmOp::I2F:
        return B(static_cast<float>(ia));
    case PlumeVmOp::F2B:
        return Mask(fa > 0.0f);
    case PlumeVmOp::B2F:
        return a & B(1.0f);
    case PlumeVmOp::I2B:
        return Mask(ia > 0);
    case PlumeVmOp::B2I:
        return a & 1u;
    case PlumeVmOp::HalfToFloat:
        return B(Float16::FromBits(static_cast<uint16>(a)).ToFloat());
    case PlumeVmOp::Fasi:
    case PlumeVmOp::Iasf:
        return a;
    default:
        return 0;
    }
}

constexpr PlumeVmOp ReferencedOps[] = {
    PlumeVmOp::Add,     PlumeVmOp::Sub,         PlumeVmOp::Mul,       PlumeVmOp::Div,
    PlumeVmOp::Mad,     PlumeVmOp::Lerp,        PlumeVmOp::Rcp,       PlumeVmOp::Rsq,
    PlumeVmOp::Sqrt,    PlumeVmOp::Neg,         PlumeVmOp::Abs,       PlumeVmOp::Ceil,
    PlumeVmOp::Floor,   PlumeVmOp::Fmod,        PlumeVmOp::Frac,      PlumeVmOp::Trunc,
    PlumeVmOp::Clamp,   PlumeVmOp::Min,         PlumeVmOp::Max,       PlumeVmOp::Round,
    PlumeVmOp::Sign,    PlumeVmOp::Step,        PlumeVmOp::CmpLt,     PlumeVmOp::CmpLe,
    PlumeVmOp::CmpGt,   PlumeVmOp::CmpGe,       PlumeVmOp::CmpEq,     PlumeVmOp::CmpNeq,
    PlumeVmOp::Select,  PlumeVmOp::AddI,        PlumeVmOp::SubI,      PlumeVmOp::MulI,
    PlumeVmOp::DivI,    PlumeVmOp::ClampI,      PlumeVmOp::MinI,      PlumeVmOp::MaxI,
    PlumeVmOp::AbsI,    PlumeVmOp::NegI,        PlumeVmOp::SignI,     PlumeVmOp::CmpLtI,
    PlumeVmOp::CmpLeI,  PlumeVmOp::CmpGtI,      PlumeVmOp::CmpGeI,    PlumeVmOp::CmpEqI,
    PlumeVmOp::CmpNeqI, PlumeVmOp::BitAnd,      PlumeVmOp::BitOr,     PlumeVmOp::BitXor,
    PlumeVmOp::BitNot,  PlumeVmOp::BitLShift,   PlumeVmOp::BitRShift, PlumeVmOp::LogicAnd,
    PlumeVmOp::LogicOr, PlumeVmOp::LogicXor,    PlumeVmOp::LogicNot,  PlumeVmOp::F2I,
    PlumeVmOp::I2F,     PlumeVmOp::F2B,         PlumeVmOp::B2F,       PlumeVmOp::I2B,
    PlumeVmOp::B2I,     PlumeVmOp::HalfToFloat, PlumeVmOp::Fasi,      PlumeVmOp::Iasf};

// 초월 함수·noise·난수다(폭 bit 동일성과 digest만 본다).
constexpr PlumeVmOp ApproximatedOps[] = {
    PlumeVmOp::Exp,     PlumeVmOp::Exp2,   PlumeVmOp::Log,    PlumeVmOp::Log2,    PlumeVmOp::Sin,
    PlumeVmOp::Cos,     PlumeVmOp::Tan,    PlumeVmOp::Asin,   PlumeVmOp::Acos,    PlumeVmOp::Atan,
    PlumeVmOp::Atan2,   PlumeVmOp::Pow,    PlumeVmOp::Random, PlumeVmOp::RandomI, PlumeVmOp::Noise,
    PlumeVmOp::Noise2D, PlumeVmOp::Noise3D};

bool IsIntegerOp(PlumeVmOp op) noexcept {
    const uint16 index = static_cast<uint16>(op);
    return (index >= static_cast<uint16>(PlumeVmOp::AddI) &&
            index <= static_cast<uint16>(PlumeVmOp::LogicNot)) ||
           op == PlumeVmOp::I2F || op == PlumeVmOp::I2B || op == PlumeVmOp::B2F ||
           op == PlumeVmOp::B2I || op == PlumeVmOp::HalfToFloat || op == PlumeVmOp::Iasf ||
           op == PlumeVmOp::Select;
}

// 입력 열 셋(연산 입력 수만큼 쓴다)이다: 특수값끼리의 모든 짝 + 무작위 행.
struct OperandColumns {
    Array<uint32> a{TestAllocator()};
    Array<uint32> b{TestAllocator()};
    Array<uint32> c{TestAllocator()};
};

void PushRow(OperandColumns& columns, uint32 a, uint32 b, uint32 c) noexcept {
    Need(columns.a.TryPushBack(a) && columns.b.TryPushBack(b) && columns.c.TryPushBack(c),
         "operand allocation failed");
}

OperandColumns MakeOperands(bool integer, uint32 seed) noexcept {
    OperandColumns columns;
    const uint32* specials = integer ? SpecialIntBits : SpecialFloatBits;
    const usize specialCount = integer ? sizeof(SpecialIntBits) / sizeof(uint32)
                                       : sizeof(SpecialFloatBits) / sizeof(uint32);
    for (usize i = 0; i < specialCount; ++i) {
        for (usize j = 0; j < specialCount; ++j) {
            PushRow(columns, specials[i], specials[j], specials[(i + j) % specialCount]);
        }
    }

    TestRandom random;
    random.state ^= seed;
    // 인자의 계산 순서는 컴파일러마다 다르므로 하나씩 뽑는다. GoldenDigest를 만든 Windows 빌드의
    // 순서(마지막 인자부터)다.
    for (uint32 row = 0; row < RandomRows; ++row) {
        uint32 a = 0;
        uint32 b = 0;
        uint32 c = 0;
        switch (row % 4) {
        case 0: // 임의 bit(NaN·비정규 포함)
            c = random.Next();
            b = random.Next();
            a = random.Next();
            break;
        case 1:
            c = B(random.Uniform(-4.0f, 4.0f));
            b = B(random.Uniform(-4.0f, 4.0f));
            a = B(random.Uniform(-4.0f, 4.0f));
            break;
        case 2:
            c = B(random.Uniform(0.0f, 1.0f));
            b = B(random.Uniform(-100.0f, 100.0f));
            a = B(random.Uniform(-1.0e6f, 1.0e6f));
            break;
        default: // 작은 정수
            c = static_cast<uint32>(static_cast<int32>(random.Next() % 200) - 100);
            b = static_cast<uint32>(static_cast<int32>(random.Next() % 70) - 35);
            a = static_cast<uint32>(static_cast<int32>(random.Next() % 200) - 100);
            break;
        }

        PushRow(columns, a, b, c);
    }

    return columns;
}

Array<uint32> RunOp(PlumeVmOp op, const OperandColumns& columns, PlumeVmWidth width,
                    uint32 seed = 0, uint32 chunkRows = 128) noexcept {
    switch (PlumeVmOpInfoOf(op).inputCount) {
    case 1:
        return EvaluateOp(op, {&columns.a}, width, seed, chunkRows);
    case 2:
        return EvaluateOp(op, {&columns.a, &columns.b}, width, seed, chunkRows);
    default:
        return EvaluateOp(op, {&columns.a, &columns.b, &columns.c}, width, seed, chunkRows);
    }
}

// float ulp 거리다(부호가 다르면 0을 사이에 둔 거리의 합).
uint64 UlpDistance(uint32 left, uint32 right) noexcept {
    auto ordered = [](uint32 bits) noexcept -> int64 {
        return (bits & SignBit) != 0 ? -static_cast<int64>(bits & ~SignBit)
                                     : static_cast<int64>(bits);
    };
    const int64 difference = ordered(left) - ordered(right);
    return static_cast<uint64>(difference < 0 ? -difference : difference);
}

struct Accuracy {
    uint64 maxUlp = 0;
    float worstA = 0.0f;
    float worstB = 0.0f;
};

uint64 NoAllowance(float, float) noexcept {
    return 0;
}

// op를 a(, b)에 실행해 기준(double)을 float로 반올림한 값과의 최대 ulp를 잰다. skip이 참인 행은
// 뺀다. allowance는 행마다 상한에 더하는 ulp다(pow처럼 상한이 입력에 따라 자라는 연산). 잰 값은
// 그만큼 뺀 초과분이다.
template <class ReferenceFunction, class SkipFunction,
          class AllowanceFunction = uint64 (*)(float, float) noexcept>
Accuracy MeasureAccuracy(PlumeVmOp op, const Array<uint32>& a, const Array<uint32>& b,
                         ReferenceFunction reference, SkipFunction skip,
                         AllowanceFunction allowance = &NoAllowance) noexcept {
    const Array<uint32> result = PlumeVmOpInfoOf(op).inputCount == 1
                                     ? EvaluateOp(op, {&a}, PlumeVmWidth::Scalar)
                                     : EvaluateOp(op, {&a, &b}, PlumeVmWidth::Scalar);
    Accuracy accuracy;
    for (usize row = 0; row < a.Size(); ++row) {
        const float fa = F(a[row]);
        const float fb = F(b[row]);
        const double expected = reference(static_cast<double>(fa), static_cast<double>(fb));
        if (skip(fa, fb, expected)) {
            continue;
        }

        const uint64 distance = UlpDistance(result[row], B(static_cast<float>(expected)));
        const uint64 extra = allowance(fa, fb);
        const uint64 ulp = distance > extra ? distance - extra : 0;
        if (ulp > accuracy.maxUlp) {
            accuracy.maxUlp = ulp;
            accuracy.worstA = fa;
            accuracy.worstB = fb;
        }
    }

    printf("PlumeVm accuracy %s: max %llu ulp at (%.9g, %.9g)\n", PlumeVmOpInfoOf(op).name,
           static_cast<unsigned long long>(accuracy.maxUlp), static_cast<double>(accuracy.worstA),
           static_cast<double>(accuracy.worstB));
    return accuracy;
}

Array<uint32> UniformColumn(float low, float high, uint32 count, uint32 seed) noexcept {
    Array<uint32> column(TestAllocator());
    TestRandom random;
    random.state ^= seed;
    for (uint32 row = 0; row < count; ++row) {
        Need(static_cast<bool>(column.TryPushBack(B(random.Uniform(low, high)))),
             "column allocation failed");
    }

    return column;
}

// 양의 유한 float 전체(비정규 포함)에서 bit 균등으로 고른다.
Array<uint32> PositiveFloatColumn(uint32 count, uint32 seed) noexcept {
    Array<uint32> column(TestAllocator());
    TestRandom random;
    random.state ^= seed;
    for (uint32 row = 0; row < count; ++row) {
        Need(static_cast<bool>(column.TryPushBack(1u + random.Next() % 0x7F7FFFFFu)),
             "column allocation failed");
    }

    return column;
}

Array<uint32> ZeroColumn(uint32 count) noexcept {
    Array<uint32> column(TestAllocator());
    Need(static_cast<bool>(column.TryResize(count)), "column allocation failed");
    return column;
}

bool NeverSkip(float, float, double) noexcept {
    return false;
}

constexpr uint32 AccuracyRows = 200000;
constexpr double Ln2 = 0.693147180559945309417232121458;
constexpr double Log2OfE = 1.44269504088896340735992468100;

// ---- simplex noise 기준 구현(7.13절 식을 스칼라 C++로 그대로 옮긴 것) ----

constexpr float Noise2F2 = 0.366025403f;
constexpr float Noise2G2 = 0.211324865f;
constexpr float Noise3F3 = 0.333333333f;
constexpr float Noise3G3 = 0.166666667f;

float ClampUnitRef(float value) noexcept {
    value = -1.0f < value ? value : -1.0f;
    return value < 1.0f ? value : 1.0f;
}

uint32 Lattice(int32 i) noexcept {
    return PlumeVmHash(static_cast<uint32>(i));
}

uint32 Lattice(int32 i, int32 j) noexcept {
    return PlumeVmHash(PlumeVmHash(static_cast<uint32>(i)) ^ static_cast<uint32>(j));
}

uint32 Lattice(int32 i, int32 j, int32 k) noexcept {
    return PlumeVmHash(PlumeVmHash(PlumeVmHash(static_cast<uint32>(i)) ^ static_cast<uint32>(j)) ^
                       static_cast<uint32>(k));
}

float Gradient1Ref(uint32 hash, float x) noexcept {
    float gradient = static_cast<float>(1 + (hash & 7u));
    if ((hash & 8u) != 0) {
        gradient = -gradient;
    }

    return gradient * x;
}

float Gradient2Ref(uint32 hash, float x, float y) noexcept {
    switch (hash & 7u) {
    case 0:
        return x + y;
    case 1:
        return -x + y;
    case 2:
        return x - y;
    case 3:
        return -x - y;
    case 4:
        return x;
    case 5:
        return -x;
    case 6:
        return y;
    default:
        return -y;
    }
}

float Gradient3Ref(uint32 hash, float x, float y, float z) noexcept {
    const uint32 h = hash & 15u;
    const float u = h < 8 ? x : y;
    const float v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1u) != 0 ? -u : u) + ((h & 2u) != 0 ? -v : v);
}

float CornerRef(float t, float gradient) noexcept {
    if (t < 0.0f) {
        return 0.0f;
    }

    const float squared = t * t;
    return squared * squared * gradient;
}

float Noise1Ref(float x) noexcept {
    const float cell = RefFloor(x);
    const int32 i0 = static_cast<int32>(cell);
    const float x0 = x - cell;
    const float x1 = x0 - 1.0f;
    float t0 = 1.0f - x0 * x0;
    t0 *= t0;
    const float n0 = t0 * t0 * Gradient1Ref(Lattice(i0), x0);
    float t1 = 1.0f - x1 * x1;
    t1 *= t1;
    const float n1 = t1 * t1 * Gradient1Ref(Lattice(i0 + 1), x1);
    return ClampUnitRef(0.395f * (n0 + n1));
}

float Noise2Ref(float x, float y) noexcept {
    const float s = (x + y) * Noise2F2;
    const float ci = RefFloor(x + s);
    const float cj = RefFloor(y + s);
    const float t = (ci + cj) * Noise2G2;
    const float x0 = x - (ci - t);
    const float y0 = y - (cj - t);
    const int32 i1 = x0 > y0 ? 1 : 0;
    const int32 j1 = x0 > y0 ? 0 : 1;
    const float x1 = x0 - static_cast<float>(i1) + Noise2G2;
    const float y1 = y0 - static_cast<float>(j1) + Noise2G2;
    const float x2 = x0 - 1.0f + 2.0f * Noise2G2;
    const float y2 = y0 - 1.0f + 2.0f * Noise2G2;
    const int32 i = static_cast<int32>(ci);
    const int32 j = static_cast<int32>(cj);
    const float n0 = CornerRef(0.5f - x0 * x0 - y0 * y0, Gradient2Ref(Lattice(i, j), x0, y0));
    const float n1 =
        CornerRef(0.5f - x1 * x1 - y1 * y1, Gradient2Ref(Lattice(i + i1, j + j1), x1, y1));
    const float n2 =
        CornerRef(0.5f - x2 * x2 - y2 * y2, Gradient2Ref(Lattice(i + 1, j + 1), x2, y2));
    return ClampUnitRef(70.0f * (n0 + n1 + n2));
}

float Noise3Ref(float x, float y, float z) noexcept {
    const float s = (x + y + z) * Noise3F3;
    const float ci = RefFloor(x + s);
    const float cj = RefFloor(y + s);
    const float ck = RefFloor(z + s);
    const float t = (ci + cj + ck) * Noise3G3;
    const float x0 = x - (ci - t);
    const float y0 = y - (cj - t);
    const float z0 = z - (ck - t);
    int32 i1, j1, k1, i2, j2, k2;
    if (x0 >= y0) {
        if (y0 >= z0) {
            i1 = 1, j1 = 0, k1 = 0, i2 = 1, j2 = 1, k2 = 0;
        } else if (x0 >= z0) {
            i1 = 1, j1 = 0, k1 = 0, i2 = 1, j2 = 0, k2 = 1;
        } else {
            i1 = 0, j1 = 0, k1 = 1, i2 = 1, j2 = 0, k2 = 1;
        }
    } else {
        if (y0 < z0) {
            i1 = 0, j1 = 0, k1 = 1, i2 = 0, j2 = 1, k2 = 1;
        } else if (x0 < z0) {
            i1 = 0, j1 = 1, k1 = 0, i2 = 0, j2 = 1, k2 = 1;
        } else {
            i1 = 0, j1 = 1, k1 = 0, i2 = 1, j2 = 1, k2 = 0;
        }
    }

    const float x1 = x0 - static_cast<float>(i1) + Noise3G3;
    const float y1 = y0 - static_cast<float>(j1) + Noise3G3;
    const float z1 = z0 - static_cast<float>(k1) + Noise3G3;
    const float x2 = x0 - static_cast<float>(i2) + 2.0f * Noise3G3;
    const float y2 = y0 - static_cast<float>(j2) + 2.0f * Noise3G3;
    const float z2 = z0 - static_cast<float>(k2) + 2.0f * Noise3G3;
    const float x3 = x0 - 1.0f + 3.0f * Noise3G3;
    const float y3 = y0 - 1.0f + 3.0f * Noise3G3;
    const float z3 = z0 - 1.0f + 3.0f * Noise3G3;
    const int32 i = static_cast<int32>(ci);
    const int32 j = static_cast<int32>(cj);
    const int32 k = static_cast<int32>(ck);
    const float n0 =
        CornerRef(0.6f - x0 * x0 - y0 * y0 - z0 * z0, Gradient3Ref(Lattice(i, j, k), x0, y0, z0));
    const float n1 = CornerRef(0.6f - x1 * x1 - y1 * y1 - z1 * z1,
                               Gradient3Ref(Lattice(i + i1, j + j1, k + k1), x1, y1, z1));
    const float n2 = CornerRef(0.6f - x2 * x2 - y2 * y2 - z2 * z2,
                               Gradient3Ref(Lattice(i + i2, j + j2, k + k2), x2, y2, z2));
    const float n3 = CornerRef(0.6f - x3 * x3 - y3 * y3 - z3 * z3,
                               Gradient3Ref(Lattice(i + 1, j + 1, k + 1), x3, y3, z3));
    return ClampUnitRef(32.0f * (n0 + n1 + n2 + n3));
}

} // namespace

TEST(PlumeVm_OpsMatchSemanticsTable) {
    const Array<PlumeVmWidth> widths = TestWidths();
    for (const PlumeVmOp op : ReferencedOps) {
        const OperandColumns columns = MakeOperands(IsIntegerOp(op), static_cast<uint32>(op));
        for (const PlumeVmWidth width : widths) {
            const Array<uint32> result = RunOp(op, columns, width);
            usize mismatches = 0;
            for (usize row = 0; row < result.Size(); ++row) {
                const uint32 expected =
                    Reference(op, columns.a[row], columns.b[row], columns.c[row]);
                const bool same =
                    result[row] == expected || (IsNaNBits(result[row]) && IsNaNBits(expected));
                if (!same && mismatches++ == 0) {
                    printf("PlumeVm %s width %u row %zu: a=%08X b=%08X c=%08X got %08X expected "
                           "%08X\n",
                           PlumeVmOpInfoOf(op).name, static_cast<unsigned>(width),
                           static_cast<size_t>(row), columns.a[row], columns.b[row], columns.c[row],
                           result[row], expected);
                }
            }

            CHECK(mismatches == 0);
        }
    }
}

TEST(PlumeVm_AllWidthsBitIdenticalWithGoldenDigest) {
    const Array<PlumeVmWidth> widths = TestWidths();
    uint64 digest = FnvOffset;
    auto check = [&](PlumeVmOp op) noexcept {
        const OperandColumns columns =
            MakeOperands(IsIntegerOp(op), 0x9E3779B9u * static_cast<uint32>(op));
        const Array<uint32> scalar = RunOp(op, columns, PlumeVmWidth::Scalar, 77u);
        for (const PlumeVmWidth width : widths) {
            const Array<uint32> result =
                RunOp(op, columns, width, 77u, width == PlumeVmWidth::Eight ? 64u : 16u);
            usize mismatches = 0;
            for (usize row = 0; row < result.Size(); ++row) {
                if (result[row] != scalar[row] && mismatches++ == 0) {
                    printf(
                        "PlumeVm %s width %u row %zu: a=%08X b=%08X c=%08X got %08X scalar %08X\n",
                        PlumeVmOpInfoOf(op).name, static_cast<unsigned>(width),
                        static_cast<size_t>(row), columns.a[row], columns.b[row], columns.c[row],
                        result[row], scalar[row]);
                }
            }

            CHECK(mismatches == 0);
        }

        for (const uint32 bits : scalar) {
            digest = Fnv(digest, bits);
        }
    };

    for (const PlumeVmOp op : ReferencedOps) {
        check(op);
    }

    for (const PlumeVmOp op : ApproximatedOps) {
        check(op);
    }

    printf("PlumeVm op digest: 0x%016llX\n", static_cast<unsigned long long>(digest));
    // 이 값은 7.12·7.13절 식이 바뀌면 바뀐다(식을 바꾸면 버전과 함께 고친다). x64·Arm64가 같아야
    // 한다.
    constexpr uint64 GoldenDigest = 0xCA0EC03F09DD0B7Dull;
    CHECK(digest == GoldenDigest);
}

TEST(PlumeVm_TrigonometryAccuracy) {
    const Array<uint32> wide = UniformColumn(-8192.0f, 8192.0f, AccuracyRows, 1);
    const Array<uint32> narrow = UniformColumn(-4.0f, 4.0f, AccuracyRows, 2);
    const Array<uint32> zeros = ZeroColumn(AccuracyRows);
    auto sine = [](double x, double) noexcept { return deterministic::Sin(x); };
    auto cosine = [](double x, double) noexcept { return deterministic::Cos(x); };
    auto tangent = [](double x, double) noexcept {
        return deterministic::Sin(x) / deterministic::Cos(x);
    };
    // 극 근처(|cos x| < 1e-2)는 7.13절 상한 밖이다.
    auto nearPole = [](float x, float, double) noexcept {
        const double c = deterministic::Cos(static_cast<double>(x));
        return c > -1.0e-2 && c < 1.0e-2;
    };
    CHECK(MeasureAccuracy(PlumeVmOp::Sin, wide, zeros, sine, NeverSkip).maxUlp <= 2);
    CHECK(MeasureAccuracy(PlumeVmOp::Sin, narrow, zeros, sine, NeverSkip).maxUlp <= 2);
    CHECK(MeasureAccuracy(PlumeVmOp::Cos, wide, zeros, cosine, NeverSkip).maxUlp <= 2);
    CHECK(MeasureAccuracy(PlumeVmOp::Cos, narrow, zeros, cosine, NeverSkip).maxUlp <= 2);
    CHECK(MeasureAccuracy(PlumeVmOp::Tan, wide, zeros, tangent, nearPole).maxUlp <= 4);
    CHECK(MeasureAccuracy(PlumeVmOp::Tan, narrow, zeros, tangent, nearPole).maxUlp <= 4);
}

TEST(PlumeVm_ExponentialAndLogarithmAccuracy) {
    const Array<uint32> zeros = ZeroColumn(AccuracyRows);
    const Array<uint32> expInputs = UniformColumn(-103.0f, 88.7f, AccuracyRows, 3);
    const Array<uint32> exp2Inputs = UniformColumn(-149.0f, 127.99f, AccuracyRows, 4);
    const Array<uint32> positives = PositiveFloatColumn(AccuracyRows, 5);
    auto exponential = [](double x, double) noexcept { return deterministic::Exp2(x * Log2OfE); };
    auto exponential2 = [](double x, double) noexcept { return deterministic::Exp2(x); };
    auto logarithm = [](double x, double) noexcept { return deterministic::Log2(x) * Ln2; };
    auto logarithm2 = [](double x, double) noexcept { return deterministic::Log2(x); };
    CHECK(MeasureAccuracy(PlumeVmOp::Exp, expInputs, zeros, exponential, NeverSkip).maxUlp <= 2);
    CHECK(MeasureAccuracy(PlumeVmOp::Exp2, exp2Inputs, zeros, exponential2, NeverSkip).maxUlp <= 2);
    CHECK(MeasureAccuracy(PlumeVmOp::Log, positives, zeros, logarithm, NeverSkip).maxUlp <= 2);
    CHECK(MeasureAccuracy(PlumeVmOp::Log2, positives, zeros, logarithm2, NeverSkip).maxUlp <= 2);

    // pow: 결과가 정규 수인 행만, 상한 2 + |b · log2 a| ulp(7.13절 — 2^(b·log2 a)를 float로
    // 계산한다).
    TestRandom random;
    Array<uint32> bases(TestAllocator());
    Array<uint32> exponents(TestAllocator());
    for (uint32 row = 0; row < AccuracyRows; ++row) {
        const float base = static_cast<float>(
            deterministic::Exp2(static_cast<double>(random.Uniform(-20.0f, 20.0f))));
        Need(bases.TryPushBack(B(base)) && exponents.TryPushBack(B(random.Uniform(-6.0f, 6.0f))),
             "column allocation failed");
    }

    auto power = [](double a, double b) noexcept { return deterministic::Pow(a, b); };
    auto notNormal = [](float, float, double expected) noexcept {
        const double magnitude = expected < 0.0 ? -expected : expected;
        return !(magnitude >= 1.17549435e-38 && magnitude <= 3.4028234e38);
    };
    auto exponentSize = [](float a, float b) noexcept {
        const double t = static_cast<double>(b) * deterministic::Log2(static_cast<double>(a));
        return static_cast<uint64>(t < 0.0 ? -t : t);
    };
    CHECK(
        MeasureAccuracy(PlumeVmOp::Pow, bases, exponents, power, notNormal, exponentSize).maxUlp <=
        2);
}

TEST(PlumeVm_InverseTrigonometryAccuracy) {
    const Array<uint32> zeros = ZeroColumn(AccuracyRows);
    const Array<uint32> unit = UniformColumn(-1.0f, 1.0f, AccuracyRows, 6);
    TestRandom random;
    Array<uint32> mixedA(TestAllocator());
    Array<uint32> mixedB(TestAllocator());
    for (uint32 row = 0; row < AccuracyRows; ++row) {
        const float scaleA = static_cast<float>(
            deterministic::Exp2(static_cast<double>(random.Uniform(-30.0f, 30.0f))));
        const float scaleB = static_cast<float>(
            deterministic::Exp2(static_cast<double>(random.Uniform(-30.0f, 30.0f))));
        Need(mixedA.TryPushBack(B(random.Uniform(-1.0f, 1.0f) * scaleA)) &&
                 mixedB.TryPushBack(B(random.Uniform(-1.0f, 1.0f) * scaleB)),
             "column allocation failed");
    }

    auto arcTangent = [](double x, double) noexcept { return deterministic::Atan(x); };
    auto arcTangent2 = [](double y, double x) noexcept { return deterministic::Atan2(y, x); };
    auto arcCosine = [](double x, double) noexcept { return deterministic::Acos(x); };
    auto arcSine = [](double x, double) noexcept {
        return deterministic::Atan2(x, platform::PlatformMath::Sqrt((1.0 - x) * (1.0 + x)));
    };
    CHECK(MeasureAccuracy(PlumeVmOp::Atan, mixedA, zeros, arcTangent, NeverSkip).maxUlp <= 2);
    CHECK(MeasureAccuracy(PlumeVmOp::Atan2, mixedA, mixedB, arcTangent2, NeverSkip).maxUlp <= 2);
    CHECK(MeasureAccuracy(PlumeVmOp::Acos, unit, zeros, arcCosine, NeverSkip).maxUlp <= 2);
    // asin은 √((1 − a)(1 + a))와 나눗셈의 반올림이 atan2 앞에 쌓여 상한이 3이다(7.13절).
    CHECK(MeasureAccuracy(PlumeVmOp::Asin, unit, zeros, arcSine, NeverSkip).maxUlp <= 3);
}

TEST(PlumeVm_TranscendentalSpecialValues) {
    struct Case {
        PlumeVmOp op;
        float a;
        float b;
        uint32 expected;
    };
    const float Infinity = F(0x7F800000u);
    const uint32 nan = 0x7FC00000u;
    const Case cases[] = {
        {PlumeVmOp::Exp, -Infinity, 0.0f, B(0.0f)},
        {PlumeVmOp::Exp, Infinity, 0.0f, B(Infinity)},
        {PlumeVmOp::Exp, 0.0f, 0.0f, B(1.0f)},
        {PlumeVmOp::Exp, 100.0f, 0.0f, B(Infinity)},
        {PlumeVmOp::Exp2, 0.0f, 0.0f, B(1.0f)},
        {PlumeVmOp::Exp2, 10.0f, 0.0f, B(1024.0f)},
        {PlumeVmOp::Exp2, -149.0f, 0.0f, 0x00000001u},
        {PlumeVmOp::Exp2, 128.0f, 0.0f, B(Infinity)},
        {PlumeVmOp::Exp2, -200.0f, 0.0f, B(0.0f)},
        {PlumeVmOp::Log, 0.0f, 0.0f, B(0.0f)},
        {PlumeVmOp::Log, -1.0f, 0.0f, B(0.0f)},
        {PlumeVmOp::Log, 1.0f, 0.0f, B(0.0f)},
        {PlumeVmOp::Log, Infinity, 0.0f, B(Infinity)},
        {PlumeVmOp::Log2, 0.0f, 0.0f, B(-Infinity)},
        {PlumeVmOp::Log2, -0.0f, 0.0f, B(-Infinity)},
        {PlumeVmOp::Log2, -1.0f, 0.0f, nan},
        {PlumeVmOp::Log2, Infinity, 0.0f, B(Infinity)},
        {PlumeVmOp::Log2, 8.0f, 0.0f, B(3.0f)},
        {PlumeVmOp::Sin, Infinity, 0.0f, nan},
        {PlumeVmOp::Sin, -0.0f, 0.0f, B(-0.0f)},
        {PlumeVmOp::Cos, 0.0f, 0.0f, B(1.0f)},
        {PlumeVmOp::Tan, 0.0f, 0.0f, B(0.0f)},
        {PlumeVmOp::Atan, Infinity, 0.0f, B(1.57079637f)},
        {PlumeVmOp::Atan, -Infinity, 0.0f, B(-1.57079637f)},
        {PlumeVmOp::Atan2, 0.0f, -0.0f, B(3.14159274f)},
        {PlumeVmOp::Atan2, -0.0f, -0.0f, B(-3.14159274f)},
        {PlumeVmOp::Atan2, 0.0f, 0.0f, B(0.0f)},
        {PlumeVmOp::Atan2, -0.0f, 0.0f, B(-0.0f)},
        {PlumeVmOp::Atan2, 1.0f, 0.0f, B(1.57079637f)},
        {PlumeVmOp::Atan2, -1.0f, -0.0f, B(-1.57079637f)},
        {PlumeVmOp::Atan2, Infinity, Infinity, B(0.785398185f)},
        {PlumeVmOp::Atan2, Infinity, -Infinity, B(2.35619450f)},
        {PlumeVmOp::Atan2, -1.0f, -Infinity, B(-3.14159274f)},
        {PlumeVmOp::Atan2, 1.0f, Infinity, B(0.0f)},
        {PlumeVmOp::Acos, 1.0f, 0.0f, B(0.0f)},
        {PlumeVmOp::Acos, 2.0f, 0.0f, B(0.0f)},
        {PlumeVmOp::Acos, -1.0f, 0.0f, B(3.14159274f)},
        {PlumeVmOp::Acos, -2.0f, 0.0f, B(3.14159274f)},
        {PlumeVmOp::Asin, 1.0f, 0.0f, B(1.57079637f)},
        {PlumeVmOp::Asin, 2.0f, 0.0f, B(1.57079637f)},
        {PlumeVmOp::Asin, -2.0f, 0.0f, B(-1.57079637f)},
        {PlumeVmOp::Asin, -0.0f, 0.0f, B(-0.0f)},
        {PlumeVmOp::Pow, 0.0f, 2.0f, B(0.0f)},
        {PlumeVmOp::Pow, -1.0f, 2.0f, B(0.0f)},
        {PlumeVmOp::Pow, 2.0f, 10.0f, B(1024.0f)},
        {PlumeVmOp::Pow, 5.0f, 0.0f, B(1.0f)},
    };
    for (const Case& entry : cases) {
        Array<uint32> a(TestAllocator());
        Array<uint32> b(TestAllocator());
        REQUIRE(a.TryPushBack(B(entry.a)) && b.TryPushBack(B(entry.b)));
        for (const PlumeVmWidth width : TestWidths()) {
            const Array<uint32> result = PlumeVmOpInfoOf(entry.op).inputCount == 1
                                             ? EvaluateOp(entry.op, {&a}, width)
                                             : EvaluateOp(entry.op, {&a, &b}, width);
            const bool same =
                result[0] == entry.expected || (IsNaNBits(result[0]) && IsNaNBits(entry.expected));
            if (!same) {
                printf("PlumeVm %s(%g, %g) width %u: got %08X expected %08X\n",
                       PlumeVmOpInfoOf(entry.op).name, static_cast<double>(entry.a),
                       static_cast<double>(entry.b), static_cast<unsigned>(width), result[0],
                       entry.expected);
            }

            CHECK(same);
        }
    }

    // NaN은 모두 NaN이다(log·pow 보호는 0).
    for (const PlumeVmOp op :
         {PlumeVmOp::Exp, PlumeVmOp::Exp2, PlumeVmOp::Log2, PlumeVmOp::Sin, PlumeVmOp::Cos,
          PlumeVmOp::Tan, PlumeVmOp::Atan, PlumeVmOp::Acos, PlumeVmOp::Asin}) {
        Array<uint32> a(TestAllocator());
        REQUIRE(static_cast<bool>(a.TryPushBack(nan)));
        CHECK(IsNaNBits(EvaluateOp(op, {&a}, PlumeVmWidth::Scalar)[0]));
    }
}

TEST(PlumeVm_NoiseMatchesReferenceAndIsContinuous) {
    TestRandom random;
    Array<uint32> x(TestAllocator());
    Array<uint32> y(TestAllocator());
    Array<uint32> z(TestAllocator());
    for (uint32 row = 0; row < 20000; ++row) {
        const float scale = row % 2 == 0 ? 4.0f : 300.0f;
        REQUIRE(x.TryPushBack(B(random.Uniform(-scale, scale))) &&
                y.TryPushBack(B(random.Uniform(-scale, scale))) &&
                z.TryPushBack(B(random.Uniform(-scale, scale))));
    }

    for (const PlumeVmWidth width : TestWidths()) {
        const Array<uint32> n1 = EvaluateOp(PlumeVmOp::Noise, {&x}, width);
        const Array<uint32> n2 = EvaluateOp(PlumeVmOp::Noise2D, {&x, &y}, width);
        const Array<uint32> n3 = EvaluateOp(PlumeVmOp::Noise3D, {&x, &y, &z}, width);
        usize mismatches = 0;
        float peak = 0.0f;
        for (usize row = 0; row < x.Size(); ++row) {
            const float fx = F(x[row]);
            const float fy = F(y[row]);
            const float fz = F(z[row]);
            mismatches += n1[row] != B(Noise1Ref(fx)) ? 1u : 0u;
            mismatches += n2[row] != B(Noise2Ref(fx, fy)) ? 1u : 0u;
            mismatches += n3[row] != B(Noise3Ref(fx, fy, fz)) ? 1u : 0u;
            for (const uint32 value : {n1[row], n2[row], n3[row]}) {
                CHECK(F(value) >= -1.0f && F(value) <= 1.0f);
                peak = Abs(F(value)) > peak ? Abs(F(value)) : peak;
            }
        }

        CHECK(mismatches == 0);
        // 0만 내는 구현(UE VM)이 아니다.
        CHECK(peak > 0.5f);
    }

    // 연속성: 작은 이동에 값이 조금만 바뀐다(불연속이면 1e-3 이동에 0.1 넘게 뛴다 — 기울기 상한
    // 64로 본다).
    constexpr float Step = 1.0e-3f;
    for (uint32 row = 0; row < 5000; ++row) {
        const float fx = random.Uniform(-50.0f, 50.0f);
        const float fy = random.Uniform(-50.0f, 50.0f);
        const float fz = random.Uniform(-50.0f, 50.0f);
        CHECK(Abs(Noise1Ref(fx + Step) - Noise1Ref(fx)) <= 64.0f * Step);
        CHECK(Abs(Noise2Ref(fx + Step, fy) - Noise2Ref(fx, fy)) <= 64.0f * Step);
        CHECK(Abs(Noise3Ref(fx, fy, fz + Step) - Noise3Ref(fx, fy, fz)) <= 64.0f * Step);
    }
}

TEST(PlumeVm_RandomFollowsHashFormula) {
    // 7.13절 해시 고정값(lowbias32).
    CHECK(PlumeVmHash(0) == 0u);
    CHECK(PlumeVmHash(1) == 0x688990C0u);
    CHECK(PlumeVmHash(0x12345678u) == 0xF5E71C96u);

    Array<uint32> scale(TestAllocator());
    Array<uint32> range(TestAllocator());
    for (uint32 row = 0; row < 1000; ++row) {
        REQUIRE(scale.TryPushBack(B(1.0f + static_cast<float>(row % 7))) &&
                range.TryPushBack(static_cast<uint32>(row % 13) + 1u));
    }

    // EvaluateOp 프로그램에서 random 명령은 code word 4에 있다(inputdata_int32 4 word 뒤).
    constexpr uint32 Site = 4;
    constexpr uint32 Seed = 0xC0FFEEu;
    for (const PlumeVmWidth width : TestWidths()) {
        for (const uint32 chunkRows : {8u, 128u}) {
            const Array<uint32> random =
                EvaluateOp(PlumeVmOp::Random, {&scale}, width, Seed, chunkRows);
            const Array<uint32> randomInt =
                EvaluateOp(PlumeVmOp::RandomI, {&range}, width, Seed, chunkRows);
            for (uint32 row = 0; row < scale.Size(); ++row) {
                const float unit = PlumeVmRandom01(Seed, row, Site);
                CHECK(unit >= 0.0f && unit < 1.0f);
                CHECK(random[row] == B(unit * F(scale[row])));
                const int32 expected =
                    static_cast<int32>(unit * static_cast<float>(static_cast<int32>(range[row])));
                CHECK(static_cast<int32>(randomInt[row]) == expected);
                CHECK(static_cast<int32>(randomInt[row]) >= 0 &&
                      static_cast<int32>(randomInt[row]) < static_cast<int32>(range[row]));
            }
        }
    }

    // 다른 seed는 다른 수열이다.
    const Array<uint32> first = EvaluateOp(PlumeVmOp::Random, {&scale}, PlumeVmWidth::Scalar, 1u);
    const Array<uint32> second = EvaluateOp(PlumeVmOp::Random, {&scale}, PlumeVmWidth::Scalar, 2u);
    usize same = 0;
    for (usize row = 0; row < first.Size(); ++row) {
        same += first[row] == second[row] ? 1u : 0u;
    }

    CHECK(same < 10);
}

TEST(PlumeVm_DivideIntMatchesUnrealSafeIntDivide) {
    struct Case {
        int32 a;
        int32 b;
        int32 expected;
    };
    const Case cases[] = {{7, 2, 3},
                          {-7, 2, -3},
                          {7, -2, -3},
                          {-7, -2, 3},
                          {5, 0, 0},
                          {0, 0, 0},
                          {static_cast<int32>(SignBit), -1, 0x7FFFFFFF},
                          {static_cast<int32>(SignBit), 1, static_cast<int32>(SignBit)}};
    Array<uint32> a(TestAllocator());
    Array<uint32> b(TestAllocator());
    for (const Case& entry : cases) {
        REQUIRE(a.TryPushBack(static_cast<uint32>(entry.a)) &&
                b.TryPushBack(static_cast<uint32>(entry.b)));
    }

    for (const PlumeVmWidth width : TestWidths()) {
        const Array<uint32> result = EvaluateOp(PlumeVmOp::DivI, {&a, &b}, width);
        for (usize row = 0; row < a.Size(); ++row) {
            CHECK(static_cast<int32>(result[row]) == cases[row].expected);
        }
    }
}

TEST(PlumeVm_UnrealRand3ProgramMatchesHlsl) {
    // UE NiagaraEmitterInstanceShader.usf rand3(Seed1, Seed2, Seed3, Seed4)를 정수 연산 명령으로
    // 짠다.
    PlumeVmProgramBuilder builder;
    const uint16 dataSet = builder.AddDataSet({{0, 4, 0}, {3, 0, 0}});
    const uint16 seeds = builder.AddRegisters(4);
    for (uint16 seed = 0; seed < 4; ++seed) {
        builder.Emit(PlumeVmOp::InputDataInt32, {dataSet, seed, static_cast<uint16>(seeds + seed)});
    }

    const uint16 multiplier = builder.LiteralInt(1664525);
    const uint16 increment = builder.LiteralInt(1013904223);
    const uint16 v = builder.AddRegisters(3);
    const uint16 x = v;
    const uint16 y = static_cast<uint16>(v + 1);
    const uint16 z = static_cast<uint16>(v + 2);
    const uint16 temp = builder.AddRegister();
    builder.Emit(PlumeVmOp::MulI, {seeds, multiplier, x});
    builder.Emit(PlumeVmOp::AddI, {x, increment, x});
    builder.Emit(PlumeVmOp::MulI, {static_cast<uint16>(seeds + 1), multiplier, y});
    builder.Emit(PlumeVmOp::AddI, {y, increment, y});
    builder.Emit(PlumeVmOp::BitLShift,
                 {static_cast<uint16>(seeds + 2), builder.LiteralInt(16), temp});
    builder.Emit(PlumeVmOp::BitOr, {static_cast<uint16>(seeds + 3), temp, temp});
    builder.Emit(PlumeVmOp::MulI, {temp, multiplier, z});
    builder.Emit(PlumeVmOp::AddI, {z, increment, z});
    const uint16 order[6][3] = {{x, y, z}, {y, z, x}, {z, x, y}, {x, y, z}, {y, z, x}, {z, x, y}};
    for (const auto& step : order) {
        builder.Emit(PlumeVmOp::MulI, {step[1], step[2], temp});
        builder.Emit(PlumeVmOp::AddI, {step[0], temp, step[0]});
    }

    const uint16 eight = builder.LiteralInt(8);
    const uint16 mask = builder.LiteralInt(0x00FFFFFF);
    const uint16 divisor = builder.LiteralFloat(16777216.0f);
    for (uint16 component = 0; component < 3; ++component) {
        const uint16 source = static_cast<uint16>(v + component);
        builder.Emit(PlumeVmOp::BitRShift, {source, eight, source});
        builder.Emit(PlumeVmOp::BitAnd, {source, mask, source});
        builder.Emit(PlumeVmOp::I2F, {source, source});
        builder.Emit(PlumeVmOp::Div, {source, divisor, source});
    }

    builder.Emit(PlumeVmOp::AcquireIndex, {dataSet, builder.LiteralInt(-1)});
    for (uint16 component = 0; component < 3; ++component) {
        builder.Emit(PlumeVmOp::OutputDataFloat,
                     {dataSet, component, static_cast<uint16>(v + component)});
    }

    builder.Emit(PlumeVmOp::Done, {});
    const PlumeVmProgram program = LoadBuilt(builder);

    constexpr int32 Rows = 300;
    int32 seedColumns[4][Rows];
    TestRandom random;
    for (int32 row = 0; row < Rows; ++row) {
        seedColumns[0][row] = static_cast<int32>(random.Next());
        seedColumns[1][row] = row;
        seedColumns[2][row] = static_cast<int32>(random.Next() % 65536);
        seedColumns[3][row] = static_cast<int32>(random.Next() % 65536);
    }

    const int32* inputs[] = {seedColumns[0], seedColumns[1], seedColumns[2], seedColumns[3]};
    for (const PlumeVmWidth width : TestWidths()) {
        float outputs[3][Rows];
        float* outputColumns[] = {outputs[0], outputs[1], outputs[2]};
        PlumeVmDataSetBinding binding;
        binding.inputInt32 = inputs;
        binding.inputRowCount = Rows;
        binding.outputFloat = outputColumns;
        binding.outputCapacity = Rows;
        PlumeVmExecuteArgs args;
        args.rowCount = Rows;
        args.dataSets = Span<const PlumeVmDataSetBinding>(&binding, 1);
        args.options.width = width;
        REQUIRE(static_cast<bool>(ExecutePlumeVm(program, args)));
        for (int32 row = 0; row < Rows; ++row) {
            // HLSL 식 그대로(uint 감싸기).
            uint32 vx = static_cast<uint32>(seedColumns[0][row]) * 1664525u + 1013904223u;
            uint32 vy = static_cast<uint32>(seedColumns[1][row]) * 1664525u + 1013904223u;
            uint32 vz = (static_cast<uint32>(seedColumns[3][row]) |
                         (static_cast<uint32>(seedColumns[2][row]) << 16)) *
                            1664525u +
                        1013904223u;
            vx += vy * vz;
            vy += vz * vx;
            vz += vx * vy;
            vx += vy * vz;
            vy += vz * vx;
            vz += vx * vy;
            const uint32 expected[3] = {vx, vy, vz};
            for (int32 component = 0; component < 3; ++component) {
                const float value =
                    static_cast<float>(static_cast<int32>(
                        (static_cast<int32>(expected[component]) >> 8) & 0x00FFFFFF)) /
                    16777216.0f;
                CHECK(B(outputs[component][row]) == B(value));
            }
        }
    }
}

} // namespace plume_vm_op_tests_file
