#include <Base/NumericLimits.h>
#include <Base/TypeTraits.h>
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// 머티리얼 런타임 계산이다(Docs/Design/MaterialSystem 9.4절 MS4a). 연산 의미는 UE preshader
// (RE/Private/Shader/Preshader.cpp, ShaderValue.cpp:922–1013)와 같다.
namespace rocks::material {

namespace {

// UE GetSafeDivisor의 경계다(UE_DELTA — float 상수를 double 계산에도 그대로 쓴다,
// ShaderValue.cpp:929–940).
constexpr float SafeDivisorDelta = 0.00001f;
// UE FMath::Fmod가 0으로 보는 제수 크기다(UE_SMALL_NUMBER·UE_DOUBLE_SMALL_NUMBER —
// GenericPlatformMath.cpp:88–110).
constexpr float FmodSmallFloat = 1.e-8f;
constexpr double FmodSmallDouble = 1.e-8;
// Normalize의 최소 크기 제곱 근거다(UE_DELTA·UE_DOUBLE_DELTA — Preshader.cpp NormalizeInPlace).
constexpr float NormalizeDeltaFloat = 0.00001f;
constexpr double NormalizeDeltaDouble = 0.00001;
// Swizzle 성분 번호 mask다(MaterialConstantSwizzleBits bit).
constexpr uint64 SwizzleMask = (uint64{1} << MaterialConstantSwizzleBits) - 1;
// 값의 최대 성분 수다(float4).
constexpr uint8 MaxComponents = static_cast<uint8>(MaterialConstantWorkspace::ComponentsPerValue);
// 명령이 쓰는 피연산자 최대 수다(Clamp).
constexpr usize MaxUsedOperands = 3;
// 텍스처 크기의 차원 수다(x·y·z — UE TextureSize).
constexpr usize TextureDimensions = 3;
// UE FMath::Log2의 1/ln 2다(GenericPlatformMath.h:503–505).
constexpr float InverseLn2Float = 1.4426950f;
constexpr double InverseLn2Double = 1.442695040888963387;
// 상수 블록 NaN의 bit다(고정 quiet NaN — DeterministicMath의 double NaN을 float로 줄인 값과 같다).
constexpr uint32 CanonicalNanBits = 0x7FC00000u;

// 초월 함수와 fmod는 CRT 대신 DeterministicMath로 계산한다: 조명 굽기(Ignis 결정 IGD56)가 이 값을
// 그대로 구우므로 기계마다 같아야 한다. float는 double로 넓혀 계산하고 한 번 반올림한다.
template <class T>
T Rounded(double (*function)(double) noexcept, T value) noexcept {
    return static_cast<T>(function(static_cast<double>(value)));
}

template <class T>
T Rounded(double (*function)(double, double) noexcept, T left, T right) noexcept {
    return static_cast<T>(function(static_cast<double>(left), static_cast<double>(right)));
}

// 상수 블록에 쓰는 값이다. NaN은 고정 bit로 바꾼다(CPU마다 기본 NaN의 부호가 다르다).
float CanonicalFloat(float value) noexcept {
    if (value == value) {
        return value;
    }

    float quiet = 0.0f;
    platform::MemoryCopy(&quiet, &CanonicalNanBits, sizeof(quiet));
    return quiet;
}

template <class T>
T SafeDivisor(T value) noexcept {
    const T delta = static_cast<T>(SafeDivisorDelta);
    if (math::Abs(value) < delta) {
        return value < static_cast<T>(0) ? -delta : delta;
    }

    return value;
}

float UeFmod(float x, float y) noexcept {
    return math::Abs(y) <= FmodSmallFloat ? 0.0f : Rounded(deterministic::Fmod, x, y);
}

double UeFmod(double x, double y) noexcept {
    return math::Abs(y) <= FmodSmallDouble ? 0.0 : Rounded(deterministic::Fmod, x, y);
}

template <class T>
T NormalizeDelta() noexcept;

template <>
float NormalizeDelta<float>() noexcept {
    return NormalizeDeltaFloat;
}

template <>
double NormalizeDelta<double>() noexcept {
    return NormalizeDeltaDouble;
}

// UE FMath::Clamp(x < lo → lo, x < hi → x, 아니면 hi)다(Saturate).
template <class T>
T UeClamp(T value, T low, T high) noexcept {
    return value < low ? low : (value < high ? value : high);
}

// UE FMath::Min·Max(A < B, B < A)다.
template <class T>
T UeMin(T left, T right) noexcept {
    return left < right ? left : right;
}

template <class T>
T UeMax(T left, T right) noexcept {
    return right < left ? left : right;
}

// UE FMath::Abs((A < 0) ? −A : A — −0은 그대로)다.
template <class T>
T UeAbs(T value) noexcept {
    return value < static_cast<T>(0) ? -value : value;
}

// UE FMath::Asin·Acos가 입력을 [−1, 1]로 자른다(GenericPlatformMath.h:524–534).
template <class T>
T UnitRange(T value) noexcept {
    const T one = static_cast<T>(1);
    return value < -one ? -one : (value < one ? value : one);
}

float InverseLn2(float) noexcept {
    return InverseLn2Float;
}

double InverseLn2(double) noexcept {
    return InverseLn2Double;
}

// UE FMath::Sign이다.
template <class T>
T UeSign(T value) noexcept {
    const T zero = static_cast<T>(0);
    return value > zero ? static_cast<T>(1) : (value < zero ? static_cast<T>(-1) : zero);
}

// 피연산자 하나의 읽기다(1성분이면 넓힌다 — UE 이항 연산 규칙).
template <class T>
struct Operand {
    const double* values = nullptr;
    uint8 count = 0;

    T At(usize component) const noexcept {
        if (count == 0) {
            return static_cast<T>(0);
        }

        // 1성분이면 넓히고, 성분 수 밖은 0이다(UE AsType — ShaderValue.cpp:307–310).
        if (count == 1) {
            return static_cast<T>(values[0]);
        }

        return component < count ? static_cast<T>(values[component]) : static_cast<T>(0);
    }
};

// 단항 연산 하나다(성분마다).
template <class T>
bool Unary(MaterialConstantOp op, T value, T& out) noexcept {
    switch (op) {
    case MaterialConstantOp::Abs:
        out = UeAbs(value);
        return true;
    case MaterialConstantOp::Floor:
        out = platform::PlatformMath::Floor(value);
        return true;
    case MaterialConstantOp::Ceil:
        out = platform::PlatformMath::Ceil(value);
        return true;
    case MaterialConstantOp::Round:
        out = platform::PlatformMath::Floor(value + static_cast<T>(0.5));
        return true;
    case MaterialConstantOp::Truncate:
        out = platform::PlatformMath::Trunc(value);
        return true;
    case MaterialConstantOp::Frac:
        out = value - platform::PlatformMath::Floor(value);
        return true;
    case MaterialConstantOp::Saturate:
        out = UeClamp(value, static_cast<T>(0), static_cast<T>(1));
        return true;
    case MaterialConstantOp::Sign:
        out = UeSign(value);
        return true;
    case MaterialConstantOp::Sqrt:
        out = platform::PlatformMath::Sqrt(value);
        return true;
    case MaterialConstantOp::Reciprocal:
        out = static_cast<T>(1) / SafeDivisor(value);
        return true;
    case MaterialConstantOp::Sin:
        out = Rounded(deterministic::Sin, value);
        return true;
    case MaterialConstantOp::Cos:
        out = Rounded(deterministic::Cos, value);
        return true;
    case MaterialConstantOp::Tan:
        out = Rounded(deterministic::Tan, value);
        return true;
    case MaterialConstantOp::ASin:
        out = Rounded(deterministic::Asin, UnitRange(value));
        return true;
    case MaterialConstantOp::ACos:
        out = Rounded(deterministic::Acos, UnitRange(value));
        return true;
    case MaterialConstantOp::ATan:
        out = Rounded(deterministic::Atan, value);
        return true;
    case MaterialConstantOp::Exponential:
        out = Rounded(deterministic::Exp, value);
        return true;
    case MaterialConstantOp::Exponential2:
        // UE FMath::Exp2 = pow(2, x)(GenericPlatformMath.h:492–493).
        out = Rounded(deterministic::Pow, static_cast<T>(2), value);
        return true;
    case MaterialConstantOp::Logarithm:
        out = Rounded(deterministic::Log, value);
        return true;
    case MaterialConstantOp::Logarithm2:
        // UE FMath::Log2 = ln(x) × 1/ln 2.
        out = Rounded(deterministic::Log, value) * InverseLn2(value);
        return true;
    case MaterialConstantOp::Logarithm10:
        // UE FOpLog10: ln(x) × (1 / ln 10)(ShaderValue.cpp:981–987).
        out = Rounded(deterministic::Log, value) *
              (static_cast<T>(1) / Rounded(deterministic::Log, static_cast<T>(10)));
        return true;
    case MaterialConstantOp::Negate:
        out = -value;
        return true;
    default:
        return false;
    }
}

// 이항 연산 하나다(성분마다).
template <class T>
bool Binary(MaterialConstantOp op, T left, T right, T& out) noexcept {
    switch (op) {
    case MaterialConstantOp::Add:
        out = left + right;
        return true;
    case MaterialConstantOp::Subtract:
        out = left - right;
        return true;
    case MaterialConstantOp::Multiply:
        out = left * right;
        return true;
    case MaterialConstantOp::Divide:
        out = left / SafeDivisor(right);
        return true;
    case MaterialConstantOp::Min:
        out = UeMin(left, right);
        return true;
    case MaterialConstantOp::Max:
        out = UeMax(left, right);
        return true;
    case MaterialConstantOp::Fmod:
    case MaterialConstantOp::Modulo:
        // UE FOpFmod·FOpModulo: Fmod(lhs, GetSafeDivisor(rhs))(ShaderValue.cpp:1001–1012).
        out = UeFmod(left, SafeDivisor(right));
        return true;
    case MaterialConstantOp::ATan2:
        out = Rounded(deterministic::Atan2, left, right);
        return true;
    default:
        return false;
    }
}

// 명령 하나를 T(float·double)로 계산한다. false면 손상이다.
template <class T>
bool Compute(const MaterialConstantInstruction& instruction,
             const Operand<T> (&operands)[MaxUsedOperands], const MaterialConstantInputs& inputs,
             const MaterialArtifact& artifact, T (&out)[MaxComponents]) noexcept {
    const uint8 components = instruction.components;
    const MaterialConstantOp op = instruction.op;
    switch (op) {
    case MaterialConstantOp::Constant:
        for (usize index = 0; index < components; ++index) {
            if constexpr (IsSameV<T, float>) {
                const uint32 bits = static_cast<uint32>(instruction.immediates[index]);
                platform::MemoryCopy(&out[index], &bits, sizeof(bits));
            } else {
                platform::MemoryCopy(&out[index], &instruction.immediates[index], sizeof(double));
            }
        }

        return true;
    case MaterialConstantOp::Parameter: {
        const uint64 table = instruction.immediates[MaterialConstantTableImmediate];
        if (table >= artifact.parameters.Size() ||
            artifact.parameters[static_cast<usize>(table)] >= inputs.parameters.Size()) {
            return false;
        }

        const usize at = artifact.parameters[static_cast<usize>(table)];
        if (!inputs.parameterValues.IsEmpty()) {
            if (at >= inputs.parameterValues.Size()) {
                return false;
            }

            const Vec4d& value = inputs.parameterValues[at];
            const double values[MaterialParameterComponents] = {value.x, value.y, value.z, value.w};
            for (usize index = 0; index < components; ++index) {
                out[index] = static_cast<T>(values[index]);
            }

            return true;
        }

        const MaterialParameterInfo& parameter = inputs.parameters[at];
        for (usize index = 0; index < components; ++index) {
            out[index] = static_cast<T>(parameter.defaults[index]);
        }

        return true;
    }

    case MaterialConstantOp::TextureSize: {
        const MaterialConstantInstruction& texture = artifact.program[instruction.operands[0]];
        if (texture.op != MaterialConstantOp::Texture) {
            return false;
        }

        const uint64 slot = texture.immediates[MaterialConstantTableImmediate];
        const uint64 mode = instruction.immediates[0];
        if (slot >= inputs.textures.Size() ||
            (mode != MaterialTextureSizeLogical && mode != MaterialTextureSizeTexel)) {
            return false;
        }

        const MaterialTextureExtent extent = inputs.textures[static_cast<usize>(slot)];
        T size[TextureDimensions] = {static_cast<T>(0), static_cast<T>(0), static_cast<T>(0)};
        if (extent.x != 0) {
            const T x = static_cast<T>(static_cast<float>(extent.x));
            const T y = static_cast<T>(static_cast<float>(extent.y));
            const T z = static_cast<T>(static_cast<float>(extent.z));
            if (mode == MaterialTextureSizeTexel) {
                // UE EvaluateTexelSize(Preshader.cpp:911–934).
                size[0] = static_cast<T>(1) / x;
                size[1] = static_cast<T>(1) / y;
                size[2] = extent.z > 0 ? static_cast<T>(1) / z : static_cast<T>(0);
            } else {
                size[0] = x;
                size[1] = y;
                size[2] = z;
            }
        }

        for (usize index = 0; index < components; ++index) {
            out[index] = index < TextureDimensions ? size[index] : static_cast<T>(0);
        }

        return true;
    }

    case MaterialConstantOp::Length:
    case MaterialConstantOp::Normalize: {
        const Operand<T>& value = operands[0];
        T squared = static_cast<T>(0);
        for (usize index = 0; index < value.count; ++index) {
            squared += value.At(index) * value.At(index);
        }

        if (op == MaterialConstantOp::Length) {
            out[0] = platform::PlatformMath::Sqrt(squared);
            return true;
        }

        const T delta = NormalizeDelta<T>();
        const T inverse =
            static_cast<T>(1) /
            platform::PlatformMath::Sqrt(squared > delta * delta ? squared : delta * delta);
        for (usize index = 0; index < components; ++index) {
            out[index] = value.At(index) * inverse;
        }

        return true;
    }

    case MaterialConstantOp::Dot: {
        const uint8 count =
            operands[0].count > operands[1].count ? operands[0].count : operands[1].count;
        T sum = static_cast<T>(0);
        for (usize index = 0; index < count; ++index) {
            sum += operands[0].At(index) * operands[1].At(index);
        }

        out[0] = sum;
        return true;
    }

    case MaterialConstantOp::Cross: {
        const Operand<T>& a = operands[0];
        const Operand<T>& b = operands[1];
        out[0] = a.At(1) * b.At(2) - a.At(2) * b.At(1);
        out[1] = a.At(2) * b.At(0) - a.At(0) * b.At(2);
        out[2] = a.At(0) * b.At(1) - a.At(1) * b.At(0);
        return true;
    }

    case MaterialConstantOp::Clamp:
        // UE preshader Clamp = Min(Max(x, lo), hi)(ShaderValue.cpp:1569–1572 — HLSL clamp와 같다).
        for (usize index = 0; index < components; ++index) {
            out[index] =
                UeMin(UeMax(operands[0].At(index), operands[1].At(index)), operands[2].At(index));
        }

        return true;
    case MaterialConstantOp::Splat:
        for (usize index = 0; index < components; ++index) {
            out[index] = operands[0].At(0);
        }

        return true;
    case MaterialConstantOp::Swizzle:
        for (usize index = 0; index < components; ++index) {
            const usize source = static_cast<usize>(
                (instruction.immediates[0] >> (index * MaterialConstantSwizzleBits)) & SwizzleMask);
            out[index] = source < operands[0].count ? operands[0].At(source) : static_cast<T>(0);
        }

        return true;
    case MaterialConstantOp::Append:
        for (usize index = 0; index < components; ++index) {
            const uint8 first = operands[0].count;
            out[index] = index < first ? operands[0].At(index) : operands[1].At(index - first);
        }

        return true;
    case MaterialConstantOp::Convert:
        for (usize index = 0; index < components; ++index) {
            out[index] = operands[0].At(index);
        }

        return true;
    default:
        break;
    }

    if (instruction.operandCount == 1) {
        for (usize index = 0; index < components; ++index) {
            if (!Unary(op, operands[0].At(index), out[index])) {
                return false;
            }
        }

        return true;
    }

    for (usize index = 0; index < components; ++index) {
        if (!Binary(op, operands[0].At(index), operands[1].At(index), out[index])) {
            return false;
        }
    }

    return true;
}

// 명령의 모양이 맞는가(로드 검증 ValidateMaterialArtifact와 같은 규칙 — 평가도 다시 본다).
bool ValidShape(const MaterialConstantInstruction& instruction) noexcept {
    if (instruction.op > LastMaterialConstantOp ||
        instruction.operandCount != MaterialConstantOperandCount(instruction.op)) {
        return false;
    }

    if (instruction.op == MaterialConstantOp::Texture) {
        return instruction.scalar == MaterialConstantScalar::Texture && instruction.components == 0;
    }

    if (instruction.op == MaterialConstantOp::SubsurfaceProfile ||
        instruction.op == MaterialConstantOp::ToonProfile ||
        instruction.op == MaterialConstantOp::SpecularProfile) {
        return instruction.scalar == MaterialConstantScalar::Float && instruction.components == 1;
    }

    return (instruction.scalar == MaterialConstantScalar::Float ||
            instruction.scalar == MaterialConstantScalar::Double) &&
           instruction.components >= 1 && instruction.components <= MaxComponents;
}

} // namespace

Result<void> MakeMaterialRenderState(const MaterialArtifact& artifact,
                                     MaterialRenderState& out) noexcept {
    MaterialShaderTraitsFixed traits;
    usize consumed = 0;
    if (auto read = ReadMaterialShaderTraitsFixed(artifact.traits.View(), traits, consumed);
        !read || consumed != artifact.traits.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (artifact.textures.Size() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.domain = traits.domain;
    out.blendMode = traits.blendMode;
    out.twoSided = traits.twoSided;
    out.shadingModels = traits.shadingModels;
    out.usesOpacityMask = traits.usesOpacityMask;
    out.usesWpo = traits.usesWpo;
    out.usesPdo = traits.usesPdo;
    out.castsShadow = traits.castsShadow;
    out.castsRayTracedShadow = traits.castsRayTracedShadow;
    out.engineDefaultMaterial = traits.engineDefaultMaterial;
    out.floatVectors = artifact.floatVectors;
    out.textureSlots = static_cast<uint32>(artifact.textures.Size());
    return Result<void>::Success();
}

Result<void> EvaluateMaterialConstants(const MaterialArtifact& artifact,
                                       const MaterialConstantInputs& inputs,
                                       MaterialConstantWorkspace& workspace,
                                       Span<float> out) noexcept {
    if (out.Size() !=
        static_cast<usize>(artifact.floatVectors) * MaterialConstantWorkspace::ComponentsPerValue) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.textures.Size() != artifact.textures.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto prepared = workspace.Prepare(artifact.program.Size()); !prepared) {
        return prepared;
    }

    for (usize index = 0; index < artifact.program.Size(); ++index) {
        const MaterialConstantInstruction& instruction = artifact.program[index];
        const bool texture = instruction.op == MaterialConstantOp::Texture;
        if (!ValidShape(instruction)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        Operand<double> wide[MaxUsedOperands];
        Operand<float> narrow[MaxUsedOperands];
        for (usize operand = 0; operand < instruction.operandCount; ++operand) {
            const uint32 source = instruction.operands[operand];
            if (source >= index) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            wide[operand] = Operand<double>{workspace.Components(source), workspace.Count(source)};
            narrow[operand] = Operand<float>{workspace.Components(source), workspace.Count(source)};
        }

        double* result = workspace.Components(index);
        for (usize component = 0; component < MaxComponents; ++component) {
            result[component] = 0.0;
        }

        workspace.Count(index) = instruction.components;
        if (texture) {
            // 텍스처는 slot 번호다(TextureSize의 피연산자 — 값으로 쓰이지 않는다).
            continue;
        }

        if (instruction.op == MaterialConstantOp::SubsurfaceProfile) {
            // 행은 입력을 만드는 쪽이 정한다(override·기본 — Renderer 32.6.5절). 번호가 입력 표
            // 밖이면 손상이 아니라 입력 부족이다(profile을 주지 않는 쪽).
            const uint64 table = instruction.immediates[MaterialConstantTableImmediate];
            uint32 row = inputs.defaultSubsurfaceProfileRow;
            if (table != DefaultSubsurfaceProfileReference) {
                if (table >= inputs.subsurfaceProfileRows.Size()) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                row = inputs.subsurfaceProfileRows[static_cast<usize>(table)];
            }

            result[0] = static_cast<double>(static_cast<float>(row) / SubsurfaceProfileRowDivisor);
            continue;
        }

        if (instruction.op == MaterialConstantOp::ToonProfile ||
            instruction.op == MaterialConstantOp::SpecularProfile) {
            // profile이 없는 노드는 기본 행 0이다(ToonShading 4.2절, LayeredSurface 12.3절).
            static_assert(DefaultToonProfileReference == DefaultSpecularProfileReference &&
                          ToonProfileRowDivisor == SpecularProfileRowDivisor);
            const Span<const uint32> rows = instruction.op == MaterialConstantOp::ToonProfile
                                                ? inputs.toonProfileRows
                                                : inputs.specularProfileRows;
            const uint64 table = instruction.immediates[MaterialConstantTableImmediate];
            uint32 row = 0;
            if (table != DefaultToonProfileReference) {
                if (table >= rows.Size()) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                row = rows[static_cast<usize>(table)];
            }

            result[0] = static_cast<double>(static_cast<float>(row) / ToonProfileRowDivisor);
            continue;
        }

        bool computed = false;
        if (instruction.scalar == MaterialConstantScalar::Double) {
            double values[MaxComponents] = {0.0, 0.0, 0.0, 0.0};
            computed = Compute(instruction, wide, inputs, artifact, values);
            for (usize component = 0; component < instruction.components; ++component) {
                result[component] = values[component];
            }
        } else if (instruction.scalar == MaterialConstantScalar::Float) {
            float values[MaxComponents] = {0.0f, 0.0f, 0.0f, 0.0f};
            computed = Compute(instruction, narrow, inputs, artifact, values);
            for (usize component = 0; component < instruction.components; ++component) {
                result[component] = static_cast<double>(values[component]);
            }
        }

        if (!computed) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    for (float& value : out) {
        value = 0.0f;
    }

    for (const MaterialConstantSlot& slot : artifact.constants) {
        const usize first =
            static_cast<usize>(slot.vector) * MaterialConstantWorkspace::ComponentsPerValue +
            slot.firstComponent;
        if (slot.instruction >= artifact.program.Size() || slot.components == 0 ||
            slot.firstComponent + slot.components > MaterialConstantWorkspace::ComponentsPerValue ||
            first + slot.components > out.Size() ||
            workspace.Count(slot.instruction) < slot.components) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const double* value = workspace.Components(slot.instruction);
        for (usize component = 0; component < slot.components; ++component) {
            const double number = value[component];
            switch (slot.kind) {
            case MaterialConstantSlotKind::Value:
                out[first + component] = CanonicalFloat(static_cast<float>(number));
                break;
            case MaterialConstantSlotKind::DoubleTile:
                // 생성 원문 상수(MaterialSourceWriter DoubleLiteral)·Ignis 해석기와 같은 함수다
                // (double로 floor(v / 크기 + 0.5)). UE GetTileFor는 float로 바꾼 뒤 floor한다(큰
                // 값의 경계에서 다를 수 있다 — Rocks는 원문 쪽에 맞춘다).
                out[first + component] = CanonicalFloat(SplitMaterialDouble(number).tile);
                break;
            case MaterialConstantSlotKind::DoubleOffset:
                out[first + component] = CanonicalFloat(SplitMaterialDouble(number).offset);
                break;
            default:
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }
    }

    return Result<void>::Success();
}

uint32 MaterialTextureReference(const MaterialArtifact& artifact,
                                Span<const MaterialParameterInfo> parameters, usize slot) noexcept {
    if (slot >= artifact.textures.Size()) {
        return NoMaterialReference;
    }

    const MaterialTextureSlot& texture = artifact.textures[slot];
    if (texture.parameter != NoMaterialReference) {
        // 파라미터 번호가 표 밖이면 계약 위반이다(조용히 slot 텍스처로 대체하지 않는다).
        if (texture.parameter >= parameters.Size()) {
            return NoMaterialReference;
        }

        if (parameters[texture.parameter].texture != NoMaterialReference) {
            return parameters[texture.parameter].texture;
        }
    }

    return texture.texture;
}

} // namespace rocks::material
