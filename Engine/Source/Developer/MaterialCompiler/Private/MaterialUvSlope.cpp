#include "MaterialUvSlope.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <Platform/Memory.h>

namespace rocks::material {

namespace {

// 정점 진입점의 맞춤 UV 결과 slot이다(끝에 채널 번호가 붙는다).
constexpr StringView CustomizedUvSlot = "CustomizedUv";

constexpr uint32 UvSwizzleBits = 2;
constexpr uint64 UvSwizzleMask = 3;

UvSlope Unchanging() noexcept {
    UvSlope slope;
    slope.state = UvSlope::State::Unchanging;
    return slope;
}

UvSlope Product(double coefficient) noexcept {
    if (!math::IsFinite(coefficient)) {
        return Unchanging();
    }

    UvSlope slope;
    slope.state = UvSlope::State::Product;
    slope.u = coefficient;
    return slope;
}

UvSlope Linear(uint8 channel, double u, double v) noexcept {
    UvSlope slope;
    slope.state = UvSlope::State::Linear;
    slope.channel = channel;
    slope.u = u;
    slope.v = v;
    return slope;
}

// 상수의 성분 하나다. 정수를 실수로 바꾼 값이 정확하므로 double 하나로 둔다.
double ConstantComponent(IrScalar scalar, uint64 bits) noexcept {
    switch (scalar) {
    case IrScalar::Float:
        return platform::BitCast<float>(static_cast<uint32>(bits));
    case IrScalar::Double:
        return platform::BitCast<double>(bits);
    case IrScalar::Int:
        return static_cast<int32>(static_cast<uint32>(bits));
    default:
        return static_cast<uint32>(bits);
    }
}

bool FactorLess(const UvFactor& left, const UvFactor& right) noexcept {
    if (left.parameter != right.parameter) {
        return left.parameter < right.parameter;
    }

    return left.component != right.component ? left.component < right.component
                                             : left.divides < right.divides;
}

bool SameFactors(const UvSlope& left, const UvSlope& right) noexcept {
    if (left.factorCount != right.factorCount) {
        return false;
    }

    for (uint8 index = 0; index < left.factorCount; ++index) {
        if (!(left.factors[index] == right.factors[index])) {
            return false;
        }
    }

    return true;
}

// 두 목록을 순서대로 합쳐 out에 쓴다. 최대 수를 넘으면 거짓이다.
bool MergeFactors(const UvSlope& left, const UvSlope& right, UvSlope& out) noexcept {
    if (left.factorCount + right.factorCount > MaxMaterialTextureSampleFactors) {
        return false;
    }

    uint8 fromLeft = 0;
    uint8 fromRight = 0;
    out.factorCount = static_cast<uint8>(left.factorCount + right.factorCount);
    for (uint8 index = 0; index < out.factorCount; ++index) {
        const bool takeRight = fromLeft == left.factorCount ||
                               (fromRight < right.factorCount &&
                                FactorLess(right.factors[fromRight], left.factors[fromLeft]));
        out.factors[index] = takeRight ? right.factors[fromRight++] : left.factors[fromLeft++];
    }

    return true;
}

// 1 ÷ value다. 변하는 값의 역수는 선형이 아니다.
UvSlope Inverse(const UvSlope& value) noexcept {
    if (!value.IsUnchanging()) {
        return UvSlope{};
    }

    if (value.state != UvSlope::State::Product || value.u == 0.0) {
        return Unchanging();
    }

    UvSlope inverse = Product(1.0 / value.u);
    if (inverse.state != UvSlope::State::Product) {
        return inverse;
    }

    inverse.factorCount = value.factorCount;
    for (uint8 index = 0; index < value.factorCount; ++index) {
        inverse.factors[index] = value.factors[index];
        inverse.factors[index].divides = !value.factors[index].divides;
    }

    // 같은 성분을 곱하고 나눈 인수가 함께 있으면 순서가 바뀐다.
    for (uint8 index = 1; index < inverse.factorCount; ++index) {
        const UvFactor moving = inverse.factors[index];
        uint8 at = index;
        while (at > 0 && FactorLess(moving, inverse.factors[at - 1])) {
            inverse.factors[at] = inverse.factors[at - 1];
            --at;
        }

        inverse.factors[at] = moving;
    }

    return inverse;
}

// left + sign × right다.
UvSlope Sum(const UvSlope& left, const UvSlope& right, double sign) noexcept {
    if (left.IsUnchanging() && right.IsUnchanging()) {
        return Unchanging();
    }

    if (left.state == UvSlope::State::Unknown || right.state == UvSlope::State::Unknown) {
        return UvSlope{};
    }

    UvSlope sum = left;
    if (right.IsUnchanging()) {
        return sum;
    }

    // 회전 표시는 그대로다. 행 하나의 부호를 뒤집어도 특이값은 같다.
    if (left.IsUnchanging()) {
        sum = right;
        sum.u *= sign;
        sum.v *= sign;
        return sum;
    }

    if (left.channel != right.channel || left.rotation != NoUvRotation ||
        right.rotation != NoUvRotation || !SameFactors(left, right)) {
        return UvSlope{};
    }

    sum.u += sign * right.u;
    sum.v += sign * right.v;
    return math::IsFinite(sum.u) && math::IsFinite(sum.v) ? sum : UvSlope{};
}

// 성분마다 식을 따라가는 연산인가다(UvSlopeTable::FollowComponent).
bool FollowsComponents(IrOp op) noexcept {
    switch (op) {
    case IrOp::Convert:
    case IrOp::Negate:
    case IrOp::Frac:
    case IrOp::Reciprocal:
    case IrOp::Add:
    case IrOp::Subtract:
    case IrOp::Multiply:
    case IrOp::Divide:
    case IrOp::Modulo:
    case IrOp::Dot:
    case IrOp::Fmod:
    case IrOp::AddressDemote:
        return true;
    default:
        return false;
    }
}

} // namespace

Result<void> UvSlopeTable::Build(const IrModule& module) noexcept {
    values_ = module.Values();
    rotations_.Clear();
    for (IrValueId& customized : customizedUvs_) {
        customized = NoIrValue;
    }

    for (const IrResult& result : module.Results()) {
        if (result.entry != IrEntry::Vertex ||
            result.slot.ByteCount() != CustomizedUvSlot.ByteCount() + 1 ||
            !result.slot.StartsWith(CustomizedUvSlot, StringComparison::CaseSensitive)) {
            continue;
        }

        const uint32 channel = static_cast<uint32>(result.slot.Data()[CustomizedUvSlot.ByteCount()]) -
                               static_cast<uint32>('0');
        if (channel < MaxUvChannels) {
            customizedUvs_[channel] = result.value;
        }
    }

    // 픽셀 단계가 정점 단계의 결과를 읽으므로 정점이 먼저다. 피연산자는 늘 앞 번호다.
    Array<UvSlopes>* const stages[] = {&vertex_, &pixel_};
    for (const Stage stage : {Stage::Vertex, Stage::Pixel}) {
        Array<UvSlopes>& slopes = *stages[static_cast<usize>(stage)];
        slopes.Clear();
        if (auto reserved = slopes.TryReserve(values_.Size()); !reserved) {
            return reserved;
        }

        for (const IrValue& value : values_) {
            auto followed = Follow(value, stage);
            if (!followed) {
                return Result<void>::Failure(followed.Error());
            }

            if (auto added = slopes.TryPushBack(followed.Value()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<UvSlopes> UvSlopeTable::Follow(const IrValue& value, Stage stage) noexcept {
    const Array<UvSlopes>& slopes = Slopes(stage);
    const auto operand = [&](uint8 index) noexcept -> const UvSlopes& {
        return slopes[value.operands[index]];
    };

    UvSlopes out;
    const uint8 components = value.type.components;
    switch (value.op) {
    case IrOp::Constant:
        for (uint8 index = 0; index < components; ++index) {
            out.components[index] =
                Product(ConstantComponent(value.type.scalar, value.immediate[index]));
        }

        return Result<UvSlopes>::Success(out);
    case IrOp::Parameter:
        for (uint8 index = 0; index < components; ++index) {
            UvSlope& slope = out.components[index];
            slope = Product(1.0);
            slope.factorCount = 1;
            slope.factors[0].parameter = static_cast<uint32>(value.immediate[3]);
            slope.factors[0].component = index;
        }

        return Result<UvSlopes>::Success(out);
    case IrOp::CollectionValue:
    case IrOp::TextureSize:
        for (UvSlope& slope : out.components) {
            slope = Unchanging();
        }

        return Result<UvSlopes>::Success(out);
    case IrOp::Extern:
        return Result<UvSlopes>::Success(FollowExtern(value, stage));
    case IrOp::Interpolate:
        return Result<UvSlopes>::Success(vertex_[value.operands[0]]);
    case IrOp::Splat:
        for (uint8 index = 0; index < components; ++index) {
            out.components[index] = operand(0).components[0];
        }

        return Result<UvSlopes>::Success(out);
    case IrOp::Swizzle:
        for (uint8 index = 0; index < components; ++index) {
            const uint64 source = (value.immediate[0] >> (index * UvSwizzleBits)) & UvSwizzleMask;
            out.components[index] = operand(0).components[source];
        }

        return Result<UvSlopes>::Success(out);
    case IrOp::Append: {
        const uint8 left = values_[value.operands[0]].type.components;
        for (uint8 index = 0; index < components; ++index) {
            out.components[index] =
                index < left ? operand(0).components[index] : operand(1).components[index - left];
        }

        return Result<UvSlopes>::Success(out);
    }

    default:
        break;
    }

    // 실수의 산술은 성분마다 따로 본다. 행렬에는 이런 연산이 없고, 정수는 아래의 규칙을 따른다.
    const bool real = value.type.scalar == IrScalar::Float || value.type.scalar == IrScalar::Double;
    if (real && FollowsComponents(value.op)) {
        for (uint8 index = 0; index < components; ++index) {
            auto followed = FollowComponent(value, index, stage);
            if (!followed) {
                return Result<UvSlopes>::Failure(followed.Error());
            }

            out.components[index] = followed.Value();
        }

        return Result<UvSlopes>::Success(out);
    }

    // 나머지 순수 연산은 피연산자가 모두 변하지 않으면 변하지 않는다. 표본과 Custom HLSL은 모른다.
    if (value.op < IrOp::Splat || value.op > IrOp::Smoothstep) {
        return Result<UvSlopes>::Success(out);
    }

    for (uint8 index = 0; index < value.operandCount; ++index) {
        const uint8 count = values_[value.operands[index]].type.components;
        for (uint8 component = 0; component < count; ++component) {
            if (!operand(index).components[component].IsUnchanging()) {
                return Result<UvSlopes>::Success(out);
            }
        }
    }

    for (UvSlope& slope : out.components) {
        slope = Unchanging();
    }

    return Result<UvSlopes>::Success(out);
}

Result<UvSlope> UvSlopeTable::FollowComponent(const IrValue& value, uint8 component,
                                              Stage stage) noexcept {
    const Array<UvSlopes>& slopes = Slopes(stage);
    const auto done = [](const UvSlope& slope) noexcept { return Result<UvSlope>::Success(slope); };

    const UvSlope first = slopes[value.operands[0]].components[component];
    const UvSlope second =
        value.operandCount > 1 ? slopes[value.operands[1]].components[component] : UvSlope{};
    switch (value.op) {
    case IrOp::Convert:
        // Float와 Double 사이거나 정수에서 온다. 정수로 바꾼 값은 변하지 않는 값뿐이다.
        return done(first);
    case IrOp::Frac:
    case IrOp::AddressDemote:
        // 픽셀에서는 이음매 말고는 기울기가 같다. 정점의 값은 이음매를 건너 보간되므로 다르다.
        return done(first.IsUnchanging()    ? Unchanging()
                    : stage == Stage::Pixel ? first
                                            : UvSlope{});
    case IrOp::Modulo:
    case IrOp::Fmod:
        return done(!second.IsUnchanging()  ? UvSlope{}
                    : first.IsUnchanging()  ? Unchanging()
                    : stage == Stage::Pixel ? first
                                            : UvSlope{});
    case IrOp::Add:
        return done(Sum(first, second, 1.0));
    case IrOp::Subtract:
        return done(Sum(first, second, -1.0));
    case IrOp::Negate:
        return Multiply(first, Product(-1.0));
    case IrOp::Multiply:
        return Multiply(first, second);
    case IrOp::Divide:
        return Multiply(first, Inverse(second));
    case IrOp::Reciprocal:
        return done(Inverse(first));
    default:
        return Dot(value, stage);
    }
}

UvSlopes UvSlopeTable::FollowExtern(const IrValue& value, Stage stage) const noexcept {
    UvSlopes out;
    const Span<const MaterialContextValue> table = MaterialContextValues();
    if (value.immediate[0] >= table.Size()) {
        return out;
    }

    const MaterialContextValue& context = table[static_cast<usize>(value.immediate[0])];
    if (context.name == "TexCoord") {
        // 채널 번호가 상수가 아니면 어느 채널인지 모른다.
        const IrValue* index = value.operandCount == 1 ? &values_[value.operands[0]] : nullptr;
        if (index == nullptr || index->op != IrOp::Constant ||
            index->type.scalar != IrScalar::UInt || index->immediate[0] >= MaxUvChannels) {
            return out;
        }

        const uint8 channel = static_cast<uint8>(index->immediate[0]);
        if (stage == Stage::Pixel && customizedUvs_[channel] != NoIrValue) {
            return vertex_[customizedUvs_[channel]];
        }

        out.components[0] = Linear(channel, 1.0, 0.0);
        out.components[1] = Linear(channel, 0.0, 1.0);
        return out;
    }

    // 정점마다 다른 값은 삼각형 안에서 변한다.
    if (context.derivative != MaterialDerivative::Zero ||
        (stage == Stage::Vertex && value.frequency > IrFrequency::Instance)) {
        return out;
    }

    const Array<UvSlopes>& slopes = Slopes(stage);
    for (uint8 index = 0; index < value.operandCount; ++index) {
        const uint8 count = values_[value.operands[index]].type.components;
        for (uint8 component = 0; component < count; ++component) {
            if (!slopes[value.operands[index]].components[component].IsUnchanging()) {
                return out;
            }
        }
    }

    for (UvSlope& slope : out.components) {
        slope = Unchanging();
    }

    return out;
}

Result<UvSlope> UvSlopeTable::Dot(const IrValue& value, Stage stage) noexcept {
    const Array<UvSlopes>& slopes = Slopes(stage);
    const UvSlopes& left = slopes[value.operands[0]];
    const UvSlopes& right = slopes[value.operands[1]];
    const uint8 components = values_[value.operands[0]].type.components;
    UvSlope sum;
    for (uint8 index = 0; index < components; ++index) {
        auto product = Multiply(left.components[index], right.components[index]);
        if (!product) {
            return product;
        }

        sum = index == 0 ? product.Value() : Sum(sum, product.Value(), 1.0);
    }

    if (sum.state != UvSlope::State::Unknown || components != 2) {
        return Result<UvSlope>::Success(sum);
    }

    auto rotated = Rotate(value.operands[0], value.operands[1], stage);
    if (!rotated || rotated.Value().state != UvSlope::State::Unknown) {
        return rotated;
    }

    return Rotate(value.operands[1], value.operands[0], stage);
}

Result<UvSlope> UvSlopeTable::Rotate(IrValueId row, IrValueId planar, Stage stage) noexcept {
    const auto unknown = []() noexcept { return Result<UvSlope>::Success(UvSlope{}); };
    Turn first;
    Turn second;
    if (!FindTurn(row, 0, stage, first) || !FindTurn(row, 1, stage, second) ||
        first.angle != second.angle || first.component != second.component ||
        first.cosine == second.cosine) {
        return unknown();
    }

    // 돌리는 값의 두 성분이다. 이미 돌린 값이면 그 회전의 두 결과가 함께 있어야 한다.
    const UvSlopes& point = Slopes(stage)[planar];
    const UvSlope& u = point.components[0];
    const UvSlope& v = point.components[1];
    if (u.state != UvSlope::State::Linear || v.state != UvSlope::State::Linear ||
        u.rotation != v.rotation ||
        (u.rotation != NoUvRotation && u.rotatedSide == v.rotatedSide)) {
        return unknown();
    }

    // 도는 방향이 다른 두 행은 서로 수직이 아니다. (cos, −sin)과 (sin, cos)이 한 짝이다.
    const uint8 side = first.cosine ? 0 : 1;
    const bool opposite = first.negative != second.negative;
    Rotation rotation;
    rotation.stage = stage;
    rotation.mirrored = side == 0 ? !opposite : opposite;
    rotation.rotated = planar;
    rotation.angle = first.angle;
    rotation.angleComponent = first.component;
    auto index = FindOrAddRotation(rotation);
    if (!index) {
        return Result<UvSlope>::Failure(index.Error());
    }

    UvSlope slope = side == 0 ? u : v;
    slope.rotation = index.Value();
    slope.rotatedSide = side;
    return Result<UvSlope>::Success(slope);
}

Result<UvSlope> UvSlopeTable::Multiply(const UvSlope& left, const UvSlope& right) noexcept {
    const auto done = [](const UvSlope& slope) noexcept { return Result<UvSlope>::Success(slope); };

    if (left.state == UvSlope::State::Linear && right.state == UvSlope::State::Product) {
        return Multiply(right, left);
    }

    if (left.state != UvSlope::State::Product ||
        (right.state != UvSlope::State::Product && right.state != UvSlope::State::Linear)) {
        return done(left.IsUnchanging() && right.IsUnchanging() ? Unchanging() : UvSlope{});
    }

    UvSlope product = right;
    product.u *= left.u;
    product.v *= left.u;
    if (!MergeFactors(left, right, product) || !math::IsFinite(product.u) ||
        !math::IsFinite(product.v)) {
        return done(right.IsUnchanging() ? Unchanging() : UvSlope{});
    }

    // 돌린 두 결과에 다른 값을 곱하면 더는 회전이 아니다. 같은 값을 곱한 것끼리만 짝이 된다.
    if (product.rotation != NoUvRotation) {
        Rotation scaled;
        scaled.scales = true;
        scaled.parent = right.rotation;
        scaled.coefficient = left.u;
        scaled.factorCount = left.factorCount;
        for (uint8 index = 0; index < left.factorCount; ++index) {
            scaled.factors[index] = left.factors[index];
        }

        auto index = FindOrAddRotation(scaled);
        if (!index) {
            return Result<UvSlope>::Failure(index.Error());
        }

        product.rotation = index.Value();
    }

    return done(product);
}

bool UvSlopeTable::FindTurn(IrValueId value, uint8 component, Stage stage,
                            Turn& out) const noexcept {
    out = Turn{};
    while (true) {
        const IrValue& current = values_[value];
        switch (current.op) {
        case IrOp::Cos:
        case IrOp::Sin:
            out.angle = current.operands[0];
            out.component = component;
            out.cosine = current.op == IrOp::Cos;
            return Slopes(stage)[out.angle].components[component].IsUnchanging();
        case IrOp::Splat:
            component = 0;
            value = current.operands[0];
            break;
        case IrOp::Swizzle:
            component = static_cast<uint8>((current.immediate[0] >> (component * UvSwizzleBits)) &
                                           UvSwizzleMask);
            value = current.operands[0];
            break;
        case IrOp::Append: {
            const uint8 left = values_[current.operands[0]].type.components;
            const bool fromRight = component >= left;
            component = fromRight ? static_cast<uint8>(component - left) : component;
            value = current.operands[fromRight ? 1 : 0];
            break;
        }

        case IrOp::Negate:
            out.negative = !out.negative;
            value = current.operands[0];
            break;
        case IrOp::Multiply: {
            // Rotator는 부호를 −1을 곱해 바꾼다.
            const auto isMinusOne = [&](IrValueId operand) noexcept {
                const UvSlope& slope = Slopes(stage)[operand].components[component];
                return slope.state == UvSlope::State::Product && slope.factorCount == 0 &&
                       slope.u == -1.0;
            };

            const uint8 sign = isMinusOne(current.operands[0]) ? 0 : 1;
            if (sign == 1 && !isMinusOne(current.operands[1])) {
                return false;
            }

            out.negative = !out.negative;
            value = current.operands[1 - sign];
            break;
        }

        default:
            return false;
        }
    }
}

Result<uint32> UvSlopeTable::FindOrAddRotation(const Rotation& rotation) noexcept {
    // 번호는 1부터다(0은 NoUvRotation이다). 머티리얼 하나의 회전은 몇 개뿐이다.
    for (usize index = 0; index < rotations_.Size(); ++index) {
        if (rotations_[index] == rotation) {
            return Result<uint32>::Success(static_cast<uint32>(index + 1));
        }
    }

    if (auto added = rotations_.TryPushBack(rotation); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(rotations_.Size()));
}

} // namespace rocks::material
