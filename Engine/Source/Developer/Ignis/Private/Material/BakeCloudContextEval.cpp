#include "BakeCloudContextEval.h"

#include "BakeMaterialContextSlots.h"
#include "BakeMaterialEvalCommon.h"

#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::bake_material {

Result<void> FillCloud(const BakeCloudPlace& place, BakeContextField field,
                       const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                       const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept {
    using namespace bake_material_context_eval;
    if (field == BakeContextField::CloudTangentNormal) {
        // normalize(mul(v, M))이고 M은 단위 행렬이다.
        return MapVector(value, arguments, batch, out, [](const Vec3d& input) noexcept {
            return input.NormalizedOr(Vec3d::Zero());
        });
    }

    if (field == BakeContextField::CloudPeriodicOrigin) {
        return MapVector(value, arguments, batch, out, [&place](const Vec3d& scale) noexcept {
            return PeriodicOrigin(place.cameraCm, scale);
        });
    }

    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        const render::VolumetricCloudMediumPoint& point = place.points[lane];
        const Vec3d translated = point.worldCm - place.cameraCm;
        double values[MaxElements] = {};
        const auto put = [&values](const Vec3d& vector) noexcept {
            values[0] = vector.x;
            values[1] = vector.y;
            values[2] = vector.z;
        };

        switch (field) {
        case BakeContextField::CloudWorldPosition:
            put(point.worldCm);
            break;
        case BakeContextField::CloudTranslatedPosition:
            put(translated);
            break;
        case BakeContextField::CloudCameraVector:
            put((-translated).NormalizedOr(Vec3d::Zero()));
            break;
        case BakeContextField::CloudReflectionVector:
            put(translated.NormalizedOr(Vec3d::Zero()));
            break;
        case BakeContextField::CloudAltitude:
            values[0] = point.altitudeCm;
            break;
        case BakeContextField::CloudAltitudeInLayer:
            values[0] = point.altitudeInLayerCm;
            break;
        case BakeContextField::CloudNormAltitude:
            values[0] = point.normAltitude;
            break;
        case BakeContextField::CloudShadowDistance:
            values[0] = point.shadowDistanceCm;
            break;
        case BakeContextField::CloudConservativeDensity: {
            const Vec4 density = place.conservativeDensity.IsEmpty()
                                     ? Vec4(1.0f, 1.0f, 1.0f, 1.0f)
                                     : place.conservativeDensity[lane];
            values[0] = density.x;
            values[1] = density.y;
            values[2] = density.z;
            values[3] = density.w;
            break;
        }
        case BakeContextField::CloudSkippingRadius:
            values[0] = point.skippingRadiusCm;
            break;
        case BakeContextField::CloudCameraPosition:
            put(place.cameraCm);
            break;
        case BakeContextField::CloudPreViewTranslation:
            put(-place.cameraCm);
            break;
        default:
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Write(value.type, values, out.Lane(lane));
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
