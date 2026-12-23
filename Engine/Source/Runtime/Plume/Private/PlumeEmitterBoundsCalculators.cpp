#include "PlumeAllocator.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Float16.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeAttributeDefault.h>
#include <Plume/PlumeAttributeDefaults.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeEmitterBoundsCalculators.h>
#include <Plume/PlumeTypeId.h>
#include <Platform/Fatal.h>

namespace rocks {

namespace {

constexpr StringView CalcPositionName = "Particles.Position";
constexpr StringView CalcSpriteSizeName = "Particles.SpriteSize";
constexpr StringView CalcScaleName = "Particles.Scale";
constexpr StringView CalcRibbonWidthName = "Particles.RibbonWidth";
constexpr StringView CalcLightRadiusName = "Particles.LightRadius";
constexpr uint32 CalcScalar = 1;
constexpr uint32 CalcVector2 = 2;
constexpr uint32 CalcVector3 = 3;
// UE GetSafeScaleReciprocal 허용값(SMALL_NUMBER) — 이보다 작은 크기 성분의 역수는 0이다.
constexpr double CalcSafeScaleTolerance = 1.0e-8;

// UE FMath::Min·Max(a <= b ? a : b) — NaN 차례가 UE와 같다.
float CalcMinF(float a, float b) noexcept {
    return a <= b ? a : b;
}

float CalcMaxF(float a, float b) noexcept {
    return a >= b ? a : b;
}

double CalcMinD(double a, double b) noexcept {
    return a <= b ? a : b;
}

double CalcMaxD(double a, double b) noexcept {
    return a >= b ? a : b;
}

// 열 타입 묶음(float 판·half 판과 성분 수)이다.
struct CalcColumnType {
    PlumeTypeId full;
    PlumeTypeId half;
    PlumeTypeId alternate; // position 열은 vec3도 받는다(없으면 무효 id)
    uint32 components = 0;
};

constexpr CalcColumnType CalcPositionType{PlumeTypes::Position, PlumeTypes::HalfVec3,
                                          PlumeTypes::Vec3, CalcVector3};
constexpr CalcColumnType CalcVec2Type{PlumeTypes::Vec2, PlumeTypes::HalfVec2, PlumeTypeId{},
                                      CalcVector2};
constexpr CalcColumnType CalcVec3Type{PlumeTypes::Vec3, PlumeTypes::HalfVec3, PlumeTypeId{},
                                      CalcVector3};
constexpr CalcColumnType CalcFloatType{PlumeTypes::Float, PlumeTypes::Half, PlumeTypeId{},
                                       CalcScalar};

Vec3d CalcSafeReciprocal(const Vec3d& scale) noexcept {
    const auto component = [](double value) noexcept {
        return math::Abs(value) <= CalcSafeScaleTolerance ? 0.0 : 1.0 / value;
    };

    return Vec3d(component(scale.x), component(scale.y), component(scale.z));
}

Vec3d CalcComponentMax(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(CalcMaxD(a.x, b.x), CalcMaxD(a.y, b.y), CalcMaxD(a.z, b.z));
}

Vec3d CalcComponentMin(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(CalcMinD(a.x, b.x), CalcMinD(a.y, b.y), CalcMinD(a.z, b.z));
}

} // namespace

PlumeEmitterBoundsCalculators::PlumeEmitterBoundsCalculators() noexcept
    : calculators_(detail::PlumeAllocator()) {
}

namespace {

template <typename ColumnT>
ColumnT CalcFindColumn(const PlumeDataSetLayout& layout, StringView name,
                       const CalcColumnType& type) noexcept {
    ColumnT column;
    if (name.IsEmpty()) {
        return column;
    }

    auto found = layout.FindVariable(name);
    if (!found) {
        return column;
    }

    const PlumeDataSetVariable variable = layout.Variable(found.Value());
    if (variable.type == type.half && variable.halfCount == type.components) {
        column.start = variable.halfStart;
        column.count = type.components;
        column.half = true;
        column.found = true;
    } else if ((variable.type == type.full ||
                (type.alternate.IsValid() && variable.type == type.alternate)) &&
               variable.floatCount == type.components) {
        column.start = variable.floatStart;
        column.count = type.components;
        column.found = true;
    }

    return column;
}

} // namespace

Result<void> PlumeEmitterBoundsCalculators::Bind(Span<const PlumeBoundsCalculator> descriptors,
                                                 const PlumeDataSetLayout& layout) noexcept {
    calculators_.Clear();
    if (auto reserved = calculators_.TryReserve(descriptors.Size()); !reserved) {
        return reserved;
    }

    // 속성 기본값 표에 늘 있는 값이다(없으면 표가 깨진 것).
    const PlumeAttributeDefault* lightRadius = FindPlumeAttributeDefault(CalcLightRadiusName);
    if (lightRadius == nullptr) {
        platform::Fatal("Plume attribute default Particles.LightRadius is missing");
    }

    for (const PlumeBoundsCalculator& descriptor : descriptors) {
        Resolved resolved;
        resolved.kind = descriptor.kind;
        resolved.meshExtents = descriptor.meshExtents;
        resolved.maxLocalMeshOffset = descriptor.maxLocalMeshOffset;
        resolved.maxWorldMeshOffset = descriptor.maxWorldMeshOffset;
        resolved.radiusScale = descriptor.radiusScale;
        resolved.defaultRadius = lightRadius->floats[0];
        switch (descriptor.kind) {
        case PlumeBoundsCalculatorKind::Sprite:
            resolved.position = CalcFindColumn<Column>(layout, CalcPositionName, CalcPositionType);
            resolved.size = CalcFindColumn<Column>(layout, CalcSpriteSizeName, CalcVec2Type);
            break;
        case PlumeBoundsCalculatorKind::Mesh:
            resolved.position = CalcFindColumn<Column>(layout, CalcPositionName, CalcPositionType);
            resolved.size = CalcFindColumn<Column>(layout, CalcScaleName, CalcVec3Type);
            break;
        case PlumeBoundsCalculatorKind::Ribbon:
            resolved.position = CalcFindColumn<Column>(layout, CalcPositionName, CalcPositionType);
            resolved.size = CalcFindColumn<Column>(layout, CalcRibbonWidthName, CalcFloatType);
            break;
        case PlumeBoundsCalculatorKind::Light:
            resolved.position =
                CalcFindColumn<Column>(layout, descriptor.positionAttribute, CalcPositionType);
            resolved.size =
                CalcFindColumn<Column>(layout, descriptor.radiusAttribute, CalcFloatType);
            break;
        case PlumeBoundsCalculatorKind::Decal:
            resolved.position =
                CalcFindColumn<Column>(layout, descriptor.positionAttribute, CalcPositionType);
            resolved.size = CalcFindColumn<Column>(layout, descriptor.sizeAttribute, CalcVec3Type);
            break;
        }

        (void)calculators_.TryPushBack(resolved); // 위에서 자리를 잡았다
    }

    return Result<void>::Success();
}

bool PlumeEmitterBoundsCalculators::IsEmpty() const noexcept {
    return calculators_.IsEmpty();
}

PlumeBounds PlumeEmitterBoundsCalculators::Calculate(const ParticleBuffer& buffer, int32 count,
                                                     const Transform& systemTransform,
                                                     bool localSpace) const noexcept {
    PlumeBounds bounds;
    if (count <= 0) {
        return bounds;
    }

    for (const Resolved& calculator : calculators_) {
        bounds.Merge(CalculateOne(calculator, buffer, count, systemTransform, localSpace));
    }

    return bounds;
}

namespace {

template <typename ColumnT>
float CalcValue(const ParticleBuffer& buffer, const ColumnT& column, uint32 component,
                int32 row) noexcept {
    if (column.half) {
        return platform::PlatformMath::HalfToFloat(
            buffer.HalfComponent(column.start + component)[row]);
    }

    return buffer.FloatComponent(column.start + component)[row];
}

// UE FNiagaraDataSetAccessor GetMinMaxElement(시작 ±FLT_MAX, 행 차례 Min·Max).
template <typename ColumnT>
void CalcMinMax(const ParticleBuffer& buffer, const ColumnT& column, uint32 component, int32 count,
                float& minValue, float& maxValue) noexcept {
    minValue = NumericLimits<float>::Max();
    maxValue = -NumericLimits<float>::Max();
    for (int32 row = 0; row < count; ++row) {
        const float value = CalcValue(buffer, column, component, row);
        minValue = CalcMinF(minValue, value);
        maxValue = CalcMaxF(maxValue, value);
    }
}

// UE GetMaxElement(시작 −FLT_MAX).
template <typename ColumnT>
float CalcMax(const ParticleBuffer& buffer, const ColumnT& column, uint32 component,
              int32 count) noexcept {
    float maxValue = -NumericLimits<float>::Max();
    for (int32 row = 0; row < count; ++row) {
        maxValue = CalcMaxF(maxValue, CalcValue(buffer, column, component, row));
    }

    return maxValue;
}

// 0에 가까운 크기는 1로 본다(UE FMath::IsNearlyZero(size) ? 1 : size).
float CalcNonZeroSize(float size) noexcept {
    return math::Abs(size) <= PlumeBoundsNearlyZeroSize ? 1.0f : size;
}

} // namespace

PlumeBounds PlumeEmitterBoundsCalculators::CalculateOne(const Resolved& calculator,
                                                        const ParticleBuffer& buffer, int32 count,
                                                        const Transform& systemTransform,
                                                        bool localSpace) const noexcept {
    if (!calculator.position.found) {
        return PlumeBounds();
    }

    float minimum[CalcVector3];
    float maximum[CalcVector3];
    for (uint32 component = 0; component < CalcVector3; ++component) {
        CalcMinMax(buffer, calculator.position, component, count, minimum[component],
                   maximum[component]);
    }

    PlumeBounds bounds = PlumeBounds::FromMinMax(Vec3d(minimum[0], minimum[1], minimum[2]),
                                                 Vec3d(maximum[0], maximum[1], maximum[2]));
    const Column& size = calculator.size;
    switch (calculator.kind) {
    case PlumeBoundsCalculatorKind::Sprite: {
        float spriteSize = PlumeBoundsDefaultSpriteSize;
        if (size.found) {
            spriteSize = CalcMaxF(CalcMax(buffer, size, 0, count), CalcMax(buffer, size, 1, count));
        }

        return bounds.ExpandedBy(CalcMaxF(PlumeBoundsMinExpand, CalcNonZeroSize(spriteSize)));
    }
    case PlumeBoundsCalculatorKind::Ribbon: {
        const float width =
            size.found ? CalcMax(buffer, size, 0, count) : PlumeBoundsDefaultSpriteSize;
        return bounds.ExpandedBy(CalcMaxF(PlumeBoundsMinExpand, CalcNonZeroSize(width)));
    }
    case PlumeBoundsCalculatorKind::Mesh: {
        Vec3 maxScale = Vec3::One();
        if (size.found) {
            maxScale = Vec3(CalcMax(buffer, size, 0, count), CalcMax(buffer, size, 1, count),
                            CalcMax(buffer, size, 2, count));
        }

        // 입자 회전을 보지 않으므로 extent를 구처럼 본다(UE — 길이).
        const Vec3d scaled = calculator.meshExtents * Vec3d(maxScale);
        const float maxSize = CalcMaxF(PlumeBoundsMinExpand, static_cast<float>(scaled.Length()));
        Vec3d offset;
        if (localSpace) {
            const Vec3d world =
                systemTransform.rotation.UnrotateVector(calculator.maxWorldMeshOffset) *
                CalcSafeReciprocal(systemTransform.scale);
            offset = CalcComponentMax(calculator.maxLocalMeshOffset, world);
        } else {
            const Vec3d local = systemTransform.rotation.RotateVector(
                calculator.maxLocalMeshOffset * systemTransform.scale);
            offset = CalcComponentMax(calculator.maxWorldMeshOffset, local);
        }

        bounds.max = CalcComponentMax(bounds.max, bounds.max + offset);
        bounds.min = CalcComponentMin(bounds.min, bounds.min - offset);
        return bounds.ExpandedBy(maxSize);
    }
    case PlumeBoundsCalculatorKind::Light: {
        const float radius =
            size.found ? CalcMax(buffer, size, 0, count) : calculator.defaultRadius;
        return bounds.ExpandedBy(radius * calculator.radiusScale);
    }
    case PlumeBoundsCalculatorKind::Decal: {
        if (!size.found) {
            return bounds;
        }

        const float x = math::Abs(CalcMax(buffer, size, 0, count));
        const float y = math::Abs(CalcMax(buffer, size, 1, count));
        const float z = math::Abs(CalcMax(buffer, size, 2, count));
        return bounds.ExpandedBy(CalcMaxF(CalcMaxF(x, y), z));
    }
    }

    return bounds;
}

} // namespace rocks
