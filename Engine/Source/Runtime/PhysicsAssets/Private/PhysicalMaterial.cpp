#include <Core/Math/MathUtility.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>

// 물리 재질 에셋 검증과 body 재질 값 변환이다(Docs/Design/PhysicsModule 7.1.31절 PH7a2).
namespace rocks {

namespace {

// 에셋 값을 body 재질 값으로 옮긴다(source는 부른 쪽이 넣는다).
BodyMaterial ToBodyMaterial(const PhysicalMaterial& material) noexcept {
    BodyMaterial value;
    value.friction = material.friction;
    value.staticFriction = material.staticFriction;
    value.restitution = material.restitution;
    value.density = material.density;
    value.raiseMassToPower = material.raiseMassToPower;
    value.frictionCombineMode = material.frictionCombineMode;
    value.restitutionCombineMode = material.restitutionCombineMode;
    value.surfaceType = material.surfaceType;
    return value;
}

} // namespace

Result<void> PhysicalMaterial::Validate() const noexcept {
    const auto nonNegative = [](float value) noexcept {
        return math::IsFinite(value) && value >= 0.0f;
    };
    const bool sleepValid = nonNegative(sleepLinearVelocityThreshold) &&
                            nonNegative(sleepAngularVelocityThreshold) &&
                            sleepCounterThreshold >= 0;
    if (!sleepValid || !IsValidBodyMaterial(ToBodyMaterial(*this))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> PhysicalMaterial::MakeBodyMaterial(BodyMaterial& out) const noexcept {
    if (auto valid = Validate(); !valid) {
        return valid;
    }

    // 원천이 null이면 장면이 기본 재질로 보고 결합 방식을 무시하므로 대표 에셋만 받는다.
    if (Id().IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    BodyMaterial value = ToBodyMaterial(*this);
    value.source = Id();
    out = value;
    return Result<void>::Success();
}

Result<void> ReadPhysicalBodyMaterial(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle object, BodyMaterial& out) noexcept {
    auto material = registry.Resolve<PhysicalMaterial>(access, object);
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    auto value = material.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return value.Value()->MakeBodyMaterial(out);
}

} // namespace rocks
