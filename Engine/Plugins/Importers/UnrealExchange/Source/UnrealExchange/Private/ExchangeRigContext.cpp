#include "ExchangeRigContext.h"

#include "ExchangeRigValue.h"

namespace rocks::exchange_detail {

bool ExchangeRigContext::ReadTransform(JsonValue value, Transform3d& out) noexcept {
    out = Transform3d::Identity();
    const JsonValue rotation = Member(value, "Rotation");
    bool isExact = !rotation.IsValid() || ReadExchangeRigRotation(rotation, out.rotation);
    Vec3d translation = Vec3d::Zero();
    if (OptVector(Member(value, "Translation"), translation) && translation.IsFinite()) {
        out.translation = translation;
    } else {
        isExact = false;
    }

    Vec3d scale = Vec3d::One();
    if (OptVector(Member(value, "Scale3D"), scale) && scale.IsFinite()) {
        out.scale = scale;
    } else {
        isExact = false;
    }

    return isExact;
}

} // namespace rocks::exchange_detail
