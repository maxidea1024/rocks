#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigRadialWeights.h"
#include "RigScratch.h"
#include "RigSpatialMath.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigRbfInputType.generated.h>
#include <ControlRig/RigRbfInterpolateProperties.generated.h>
#include <ControlRig/RigRbfKernel.generated.h>
#include <ControlRig/RigRbfRotationDistance.generated.h>
#include <ControlRig/RigRbfVectorDistance.generated.h>
#include <ControlRig/RigSettingsReader.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

// 보기로 준 자세마다의 값을 가까움으로 섞는 노드다(Docs/Design/ControlRig 14.4절).
namespace rocks::rig_nodes {

namespace {

using Type = RigValueType;

constexpr Type ValueTypes[] = {Type::Float, Type::Vec3, Type::Quaternion, Type::Transform,
                               Type::Color};
constexpr usize MaxTargets = 64;

using Settings = RigRbfInterpolateProperties;

bool UsesTwistAxis(const Settings& settings) noexcept {
    return settings.inputType == RigRbfInputType::Quaternion &&
           (settings.rotationDistance == RigRbfRotationDistance::SwingAngle ||
            settings.rotationDistance == RigRbfRotationDistance::TwistAngle);
}

// Radius가 각인지다.
bool MeasuresAngle(const Settings& settings) noexcept {
    return settings.inputType == RigRbfInputType::Quaternion ||
           settings.vectorDistance == RigRbfVectorDistance::ArcLength;
}

Result<void> ReadProperties(nodegraph::NodePropertyReader& properties, Settings& out) noexcept {
    return RigPropertyFields(properties)
        .Enum("inputType", RigRbfInputType::Vector, out.inputType)
        .Enum("rotationDistance", RigRbfRotationDistance::TwistAngle, out.rotationDistance)
        .Enum("vectorDistance", RigRbfVectorDistance::ArcLength, out.vectorDistance)
        .Enum("kernel", RigRbfKernel::Quintic, out.kernel)
        .Finish();
}

Result<void> ReadSettings(RigSettingsReader& reader, Settings& out) noexcept {
    return ReadProperties(reader.Properties(), out);
}

Result<void> DescribePins(nodegraph::NodePropertyReader& properties,
                          RigNodePinList& pins) noexcept {
    Settings settings;
    if (auto read = ReadProperties(properties, settings); !read) {
        return read;
    }

    const Type type =
        settings.inputType == RigRbfInputType::Quaternion ? Type::Quaternion : Type::Vec3;
    const RigNodePin first[] = {
        RigInputPin("Input", type),
        RigArrayPin(RigInputPin("Targets", type)),
        RigArrayPin(AnyInputPin("Values")),
        AnyInputPin("Default"),
    };
    if (auto added = AddPins(pins, first); !added) {
        return added;
    }

    if (UsesTwistAxis(settings)) {
        const RigNodePin axis =
            Labeled(RigInputPin("TwistAxis", Type::Vec3, Vec3d(1.0, 0.0, 0.0)), "Twist Axis");
        if (auto added = pins.Add(axis); !added) {
            return added;
        }
    }

    const RigNodePin rest[] = {
        MeasuresAngle(settings) ? Labeled(RigInputPin("Radius", Type::Float, 45.0), "Radius (deg)")
                                : RigInputPin("Radius", Type::Float, 5.0),
        RigInputPin("Normalize", Type::Bool),
        AnyResultPin,
        RigArrayPin(RigOutputPin("Weights", Type::Float)),
    };
    return AddPins(pins, rest);
}

// 앞에서 구한 계수에 딸린 것이다.
struct RbfMemory {
    bool isKnown;
    // 목표들이 거의 같아 풀지 못했다. 다시 풀지 않는다.
    bool isUnsolvable;
};

// 입력과 목표를 거리를 재는 값으로 바꾼다.
class PointReader {
public:
    PointReader(RigNodeContext& context, const Settings& settings, const Vec3d& twistAxis) noexcept
        : context_(context), settings_(settings), twistAxis_(twistAxis) {
    }

    RigRadialMetric Metric() const noexcept {
        if (settings_.inputType == RigRbfInputType::Vector) {
            switch (settings_.vectorDistance) {
            case RigRbfVectorDistance::Euclidean:
                return RigRadialMetric::Straight;
            case RigRbfVectorDistance::Manhattan:
                return RigRadialMetric::Manhattan;
            case RigRbfVectorDistance::ArcLength:
                return RigRadialMetric::Direction;
            }
        }

        switch (settings_.rotationDistance) {
        case RigRbfRotationDistance::ArcLength:
            return RigRadialMetric::Rotation;
        case RigRbfRotationDistance::Euclidean:
            return RigRadialMetric::RotationChord;
        case RigRbfRotationDistance::SwingAngle:
        case RigRbfRotationDistance::TwistAngle:
            break;
        }

        return RigRadialMetric::Direction;
    }

    // 거짓이면 오류를 알렸다.
    bool Read(const Quatd& given, RigRadialPoint& out) const noexcept {
        Quatd rotation;
        if (!ReadRotation(context_, given, rotation)) {
            return false;
        }

        out = RigRadialPoint();
        if (!UsesTwistAxis(settings_)) {
            out.rotation = rotation;
        } else if (settings_.rotationDistance == RigRbfRotationDistance::SwingAngle) {
            out.vector = rotation.RotateVector(twistAxis_);
        } else {
            out.vector = TwistDirection(rotation, twistAxis_);
        }

        return true;
    }

    bool Read(const Vec3d& given, RigRadialPoint& out) const noexcept {
        out = RigRadialPoint();
        out.vector = given;
        if (settings_.vectorDistance == RigRbfVectorDistance::ArcLength) {
            return RequireDirection(context_, out.vector);
        }

        if (!given.IsFinite()) {
            context_.Fail(RigNodeError::NotFinite);
            return false;
        }

        return true;
    }

    template <typename T>
    bool ReadAll(const RigValueView& input, const RigValueView& targets, RigRadialPoint& point,
                 Span<RigRadialPoint> points) const noexcept {
        const Span<const T> values = targets.Values<T>();
        for (usize index = 0; index < values.Size(); ++index) {
            if (!Read(values[index], points[index])) {
                return false;
            }
        }

        return Read(input.Get<T>(), point);
    }

private:
    RigNodeContext& context_;
    const Settings& settings_;
    const Vec3d& twistAxis_;
};

uint64 HashOf(const RigRadialShape& shape, Span<const RigRadialPoint> targets) noexcept {
    uint64 hash = HashCombine(static_cast<uint64>(shape.metric), static_cast<uint64>(shape.kernel));
    const auto add = [&hash](double number) noexcept {
        uint64 bits = 0;
        platform::MemoryCopy(&bits, &number, sizeof(bits));
        hash = HashCombine(hash, bits);
    };
    add(shape.radius);
    for (const RigRadialPoint& target : targets) {
        for (const double number :
             {target.rotation.x, target.rotation.y, target.rotation.z, target.rotation.w,
              target.vector.x, target.vector.y, target.vector.z}) {
            add(number);
        }
    }

    return hash;
}

// 계수를 돌려준다. 목표와 설정이 앞과 같으면 풀지 않는다. 비었으면 오류를 알렸다. fallback은 기억을
// 얻지 못했을 때 쓴다.
Span<const double> FindCoefficients(RigNodeContext& context, const RigRadialShape& shape,
                                    Span<const RigRadialPoint> targets, Span<double> fallback,
                                    Span<double> work) noexcept {
    bool isNew = false;
    Span<double> coefficients =
        context.History<double>(fallback.Size(), HashOf(shape, targets), isNew);
    RbfMemory* const memory = context.Cache<RbfMemory>();
    if (coefficients.IsEmpty() || memory == nullptr) {
        coefficients = fallback;
        isNew = true;
    }

    bool isUnsolvable = false;
    if (!isNew && memory->isKnown) {
        isUnsolvable = memory->isUnsolvable;
    } else {
        if (!context.Spend(fallback.Size() * targets.Size() / 8)) {
            return {};
        }

        isUnsolvable = !SolveRadialCoefficients(shape, targets, coefficients, work);
        if (memory != nullptr) {
            // 기억에 두지 못한 계수는 다음에 없다.
            *memory = RbfMemory{coefficients.Data() != fallback.Data(), isUnsolvable};
        }
    }

    if (isUnsolvable) {
        context.Fail(RigNodeError::InvalidValue);
        return {};
    }

    return coefficients;
}

// 값에 가중을 곱해 더한다.
class WeightedValue {
public:
    WeightedValue(RigNodeContext& context, Type type) noexcept : context_(context), type_(type) {
    }

    // 거짓이면 값이 틀려 오류를 알렸다.
    bool Add(const void* data, double weight) noexcept {
        if (type_ == Type::Transform) {
            Transform3d value;
            if (!ReadTransform(context_, *static_cast<const Transform3d*>(data), value)) {
                return false;
            }

            sum_.translation += value.translation * weight;
            sum_.scale += value.scale * weight;
            AddTurn(value.rotation, weight);
            return true;
        }

        if (type_ == Type::Quaternion) {
            Quatd rotation;
            if (!ReadRotation(context_, *static_cast<const Quatd*>(data), rotation)) {
                return false;
            }

            AddTurn(rotation, weight);
            return true;
        }

        const RigNumbers value = ReadNumbers(type_, data);
        numbers_.count = value.count;
        for (uint32 index = 0; index < value.count; ++index) {
            numbers_.values[index] += value.values[index] * weight;
        }

        return true;
    }

    void Write(const RigValueSlot& output) const noexcept {
        if (type_ != Type::Transform && type_ != Type::Quaternion) {
            WriteNumbers(context_, numbers_, false, output);
            return;
        }

        // 반대쪽 회전이 서로를 지우면 큰 쪽이다.
        const auto unit = sum_.rotation.TryNormalize();
        const Quatd rotation = unit ? unit.Value() : heaviest_;
        if (type_ == Type::Quaternion) {
            WriteRotation(context_, rotation, output);
        } else {
            WriteTransform(context_, Transform3d(rotation, sum_.translation, sum_.scale), output);
        }
    }

private:
    void AddTurn(const Quatd& rotation, double weight) noexcept {
        first_ = hasFirst_ ? first_ : rotation;
        hasFirst_ = true;
        if (weight > most_) {
            most_ = weight;
            heaviest_ = rotation;
        }

        const double signedWeight = Dot(rotation, first_) < 0.0 ? -weight : weight;
        Quatd& turn = sum_.rotation;
        turn = Quatd(turn.x + rotation.x * signedWeight, turn.y + rotation.y * signedWeight,
                     turn.z + rotation.z * signedWeight, turn.w + rotation.w * signedWeight);
    }

    RigNodeContext& context_;
    Type type_;
    RigNumbers numbers_;
    Transform3d sum_ = Transform3d(Quatd(0.0, 0.0, 0.0, 0.0), Vec3d(), Vec3d());
    // 부호를 맞출 회전과 가중이 가장 큰 회전이다.
    Quatd first_;
    Quatd heaviest_;
    double most_ = -1.0;
    bool hasFirst_ = false;
};

// 가중을 고르고 Default의 몫을 돌려준다.
double ShareRest(Span<double> weights, bool normalizes) noexcept {
    double total = 0.0;
    for (const double weight : weights) {
        total += weight;
    }

    if (!normalizes || total <= 0.0) {
        return math::Max(1.0 - total, 0.0);
    }

    for (double& weight : weights) {
        weight /= total;
    }

    return 0.0;
}

// 축과 반지름을 읽는다. next는 Default의 다음 핀이다. 거짓이면 오류를 알렸다.
bool ReadShape(RigNodeContext& context, const Settings& settings, Inputs inputs, uint32& next,
               Vec3d& twistAxis, RigRadialShape& shape) noexcept {
    if (UsesTwistAxis(settings)) {
        twistAxis = inputs[next++].Get<Vec3d>();
        if (!RequireDirection(context, twistAxis)) {
            return false;
        }
    }

    if (!ReadFinite(context, inputs[next++], shape.radius)) {
        return false;
    }

    shape.kernel = settings.kernel;
    shape.radius *= MeasuresAngle(settings) ? math::Pi<double> / 180.0 : 1.0;
    if (shape.radius <= NearlyZeroNumber) {
        context.Fail(RigNodeError::InvalidValue);
        return false;
    }

    return true;
}

void EvaluateRbf(RigNodeContext& context, const void* chosen, Inputs inputs,
                 Outputs outputs) noexcept {
    const auto& settings = *static_cast<const Settings*>(chosen);
    const usize count = inputs[1].AsArray().Count();
    if (count > MaxTargets || inputs[2].AsArray().Count() != count) {
        context.Fail(count > MaxTargets ? RigNodeError::LimitExceeded : RigNodeError::InvalidValue);
        return;
    }

    uint32 next = 4;
    Vec3d twistAxis;
    RigRadialShape shape;
    if (!ReadShape(context, settings, inputs, next, twistAxis, shape)) {
        return;
    }

    const usize square = count * count;
    Span<RigRadialPoint> targets;
    Span<double> closeness;
    Span<double> fallback;
    Span<double> work;
    if (!context.Spend(square + count) || !context.Resize(outputs[1], static_cast<uint32>(count)) ||
        !SplitScratch(context, RigScratchPart{targets, count}, RigScratchPart{closeness, count},
                      RigScratchPart{fallback, square}, RigScratchPart{work, square})) {
        return;
    }

    const PointReader reader(context, settings, twistAxis);
    shape.metric = reader.Metric();
    RigRadialPoint input;
    const bool isRead = settings.inputType == RigRbfInputType::Quaternion
                            ? reader.ReadAll<Quatd>(inputs[0], inputs[1], input, targets)
                            : reader.ReadAll<Vec3d>(inputs[0], inputs[1], input, targets);
    if (!isRead) {
        return;
    }

    const Span<double> weights = outputs[1].Values<double>();
    if (count != 0) {
        const Span<const double> coefficients =
            FindCoefficients(context, shape, targets, fallback, work);
        if (coefficients.IsEmpty()) {
            return;
        }

        ReadRadialWeights(shape, targets, coefficients, input, closeness, weights);
    }

    const double rest = ShareRest(weights, inputs[next].Get<bool>());
    WeightedValue sum(context, outputs[0].Type());
    for (uint32 index = 0; index < count; ++index) {
        if (!sum.Add(inputs[2].AsArray().At(index), weights[index])) {
            return;
        }
    }

    if (sum.Add(inputs[3].Data(), rest)) {
        sum.Write(outputs[0]);
    }
}

constexpr RigNodeType Nodes[] = {WithState<RbfMemory>(
    WithSettings<Settings, &ReadSettings>(WithProperties(
        PureAnyNode(
            "Rig.RbfInterpolate", "RBF Interpolate", "Interpolation", {}, ValueTypes, &EvaluateRbf,
            "Radial Basis Function Pose Driver Corrective Scattered Weights Blend",
            "Blends Values by how close Input is to each of Targets. On a target the result is "
            "exactly its value. Far from every target the result is Default, unless Normalize is "
            "on. Radius sets how far a target reaches. If the targets are much closer together "
            "than Radius the node reports an invalid value. Use a smaller Radius or the "
            "Exponential kernel."),
        &GeneratedType<RigRbfInterpolateProperties>::Schema, &DescribePins)),
    RigStateUse::Cache)};

} // namespace

Span<const RigNodeType> RbfNodes() noexcept {
    return Nodes;
}

} // namespace rocks::rig_nodes
