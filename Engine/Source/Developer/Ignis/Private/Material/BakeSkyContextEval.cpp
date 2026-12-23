#include "BakeSkyContextEval.h"

#include "BakeMaterialContextSlots.h"
#include "BakeSupplyGeometry.h"

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderLightDesc.h>

namespace rocks::bake_sky_context_eval {

namespace {

using bake_material::BakeContextField;
using bake_material::BakeMaterialBatch;
using bake_material::BakeMaterialSlot;
using bake_material::BakeSkyCamera;
using bake_material::BakeSkyLights;
using bake_material::BakeSkyPlace;
using bake_material::BakeSupplyInstance;
using bake_material::BakeSupplySample;
using bake_material::BakeSupplyState;
using bake_material_context_eval::MaxElements;
using bake_material_context_eval::VectorComponents;

// 칸 하나의 점이다.
struct SkyPoint {
    // sky light에서 본 위치(world 축, cm)다.
    Vec3d translated;
    // 화면 좌표다(−1–1, 위가 +).
    Vec2d ndc;
    // 면의 앞쪽으로 잰 깊이(cm)다.
    double depth = 0.0;
};

double DivideOrZero(double value, double divisor) noexcept {
    return divisor != 0.0 ? value / divisor : 0.0;
}

bool PointOf(const BakeSupplyState& state, const BakeSkyCamera& camera,
             const BakeMaterialBatch& batch, uint32 lane, SkyPoint& out) noexcept {
    BakeSupplySample sample;
    if (!SampleOf(state, batch, lane, sample)) {
        return false;
    }

    const Vec3 local =
        sample.Evaluate([&state](uint32 vertex) noexcept { return state.mesh->positions[vertex]; });
    out.translated = state.instance->localToWorld.TransformPoint(Vec3d(local)) - camera.position;
    const Vec3d view = camera.ToView(out.translated);
    out.depth = view.z;
    if (batch.corner < bake_material::BakeMaterialCorners) {
        // 정점 단계다. 카메라 뒤의 꼭짓점도 나눗셈의 결과를 그대로 쓴다(래스터는 근평면에서
        // 자른다).
        out.ndc = Vec2d(DivideOrZero(view.x, view.z), DivideOrZero(view.y, view.z));
        return true;
    }

    const Vec2d position = GridPositionOf(state, batch, lane);
    const double side = state.view->gridSide;
    out.ndc = Vec2d(2.0 * position.x / side - 1.0, 1.0 - 2.0 * position.y / side);
    return true;
}

// 화면 값이다. 식은 런타임 pass와 같다(MaterialPassSupply.rsh). 역방향 z는 근평면 / 깊이다.
void PutScreen(BakeContextField field, const SkyPoint& point, double side, double nearPlane,
               double* values) noexcept {
    const double u = point.ndc.x * 0.5 + 0.5;
    const double v = point.ndc.y * -0.5 + 0.5;
    switch (field) {
    case BakeContextField::SkyViewportUv:
        values[0] = u;
        values[1] = v;
        break;
    case BakeContextField::SkyPixelPosition:
        values[0] = u * side;
        values[1] = v * side;
        break;
    case BakeContextField::SkySvPosition:
        values[0] = u * side;
        values[1] = v * side;
        values[2] = DivideOrZero(nearPlane, point.depth);
        values[3] = point.depth;
        break;
    default:
        // ScreenPosition이다(clip 위치).
        values[0] = point.ndc.x * point.depth;
        values[1] = point.ndc.y * point.depth;
        values[2] = nearPlane;
        values[3] = point.depth;
        break;
    }
}

// 인자 0의 위치를 sky light에서 본 위치로 읽는다. Double은 world, Float은 translated world다(번역의
// 규칙 — LowerSupply.cpp).
bool ReadTranslated(Span<const BakeMaterialSlot> arguments, uint32 lane,
                    const BakeSkyCamera& camera, Vec3d& out) noexcept {
    if (!bake_material_context_eval::ReadVector(arguments, lane, out)) {
        return false;
    }

    if (arguments[0].width != VectorComponents) {
        out = out - camera.position;
    }

    return true;
}

// 광원 번호 인자를 읽는다(UInt 상수 — 번역이 0–1로 자른다).
bool ReadLight(Span<const BakeMaterialSlot> arguments, usize at, uint32 lane,
               uint32& out) noexcept {
    if (at >= arguments.Size() || arguments[at].width != 1) {
        return false;
    }

    out = arguments[at].Lane(lane)[0];
    return out < render::RenderAtmosphereLightCount;
}

// 인자 0을 받아 벡터를 내는 값이다. 아니면 거짓이고 result는 그대로다.
bool MapsVector(BakeContextField field) noexcept {
    return field == BakeContextField::SkyLocalToTranslated ||
           field == BakeContextField::SkyTranslatedToLocal ||
           field == BakeContextField::SkyTranslatedToView ||
           field == BakeContextField::SkyViewToTranslated ||
           field == BakeContextField::SkyPeriodicOrigin ||
           field == BakeContextField::SkyAtmosphereViewLuminance;
}

Vec3d MapOf(const BakeSupplyInstance& instance, const BakeSkyPlace& place, BakeContextField field,
            const Vec3d& input) noexcept {
    const BakeSkyCamera& camera = *place.camera;
    switch (field) {
    case BakeContextField::SkyLocalToTranslated:
        return instance.localToWorld.TransformPoint(input) - camera.position;
    case BakeContextField::SkyTranslatedToLocal:
        return instance.worldToLocal.TransformPoint(input + camera.position);
    case BakeContextField::SkyTranslatedToView:
        return camera.ToView(input);
    case BakeContextField::SkyViewToTranslated:
        return camera.FromView(input);
    case BakeContextField::SkyPeriodicOrigin:
        return bake_material_context_eval::PeriodicOrigin(camera.position, input);
    default:
        return place.atmosphere->ViewLuminance(input);
    }
}

// 묶음 공통인 벡터다. 아니면 거짓이다.
bool SharedVector(const BakeSupplyInstance& instance, const BakeSkyPlace& place,
                  BakeContextField field, Vec3d& out) noexcept {
    const Vec3d& camera = place.camera->position;
    const BakeSkyLights& lights = place.atmosphere->Lights();
    switch (field) {
    case BakeContextField::SkyObjectTranslatedPosition:
        out = instance.localToWorld.TransformPoint(instance.boundsCenter) - camera;
        return true;
    case BakeContextField::SkyActorTranslatedPosition:
        out = instance.actorPosition - camera;
        return true;
    case BakeContextField::SkyCameraPosition:
        out = camera;
        return true;
    case BakeContextField::SkyPreViewTranslation:
        out = -camera;
        return true;
    case BakeContextField::SkyNearPlane:
        out = Vec3d(place.camera->nearPlaneCm, 0.0, 0.0);
        return true;
    case BakeContextField::SkyMainLightDirection:
        out = lights.mainDirection;
        return true;
    case BakeContextField::SkyMainLightIlluminance:
        out = lights.mainIlluminance;
        return true;
    case BakeContextField::SkyAtmosphericLightVector:
        out = lights.directions[0];
        return true;
    case BakeContextField::SkyAtmosphericLightColor:
        out = lights.groundIlluminance[0];
        return true;
    case BakeContextField::SkyDistantLight:
        out = lights.distantLight;
        return true;
    default:
        return false;
    }
}

// translated world → view 행렬(행 벡터)이나 그 역이다. 카메라가 원점이라 이동이 없다.
void PutViewMatrix(const BakeSkyCamera& camera, bool toView, double* values) noexcept {
    constexpr uint32 Side = bake_material_context_eval::MatrixSide;
    const Vec3d axes[VectorComponents] = {camera.right, camera.up, camera.forward};
    for (uint32 axis = 0; axis < VectorComponents; ++axis) {
        const double parts[VectorComponents] = {axes[axis].x, axes[axis].y, axes[axis].z};
        for (uint32 component = 0; component < VectorComponents; ++component) {
            const uint32 at = toView ? component * Side + axis : axis * Side + component;
            values[at] = parts[component];
        }
    }

    values[MaxElements - 1] = 1.0;
}

} // namespace

} // namespace rocks::bake_sky_context_eval

namespace rocks::bake_material {

Result<void> FillSky(const BakeSupplyState& state, const BakeSkyPlace& place,
                     BakeContextField field, const material::IrValue& value,
                     Span<const BakeMaterialSlot> arguments, const BakeMaterialBatch& batch,
                     BakeMaterialSlot out) noexcept {
    using namespace bake_material_context_eval;
    namespace sky = bake_sky_context_eval;
    const BakeSkyCamera& camera = *place.camera;
    const BakeSupplyInstance& instance = *state.instance;
    if (sky::MapsVector(field)) {
        return MapVector(value, arguments, batch, out, [&](const Vec3d& input) noexcept {
            return sky::MapOf(instance, place, field, input);
        });
    }

    Vec3d shared;
    if (sky::SharedVector(instance, place, field, shared)) {
        const double values[MaxElements] = {shared.x, shared.y, shared.z};
        Broadcast(value, values, batch, out);
        return Result<void>::Success();
    }

    if (field == BakeContextField::SkyTranslatedToViewMatrix ||
        field == BakeContextField::SkyViewToTranslatedMatrix) {
        if (EvalElements(value.type) != MaxElements) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        double values[MaxElements] = {};
        sky::PutViewMatrix(camera, field == BakeContextField::SkyTranslatedToViewMatrix, values);
        Broadcast(value, values, batch, out);
        return Result<void>::Success();
    }

    const uint32 lanes = LaneCount(batch, out);
    for (uint32 lane = 0; lane < lanes; ++lane) {
        double values[MaxElements] = {};
        const auto put = [&values](const Vec3d& vector) noexcept {
            values[0] = vector.x;
            values[1] = vector.y;
            values[2] = vector.z;
        };

        // 광원 번호와 위치 인자만 읽는 값이다.
        if (field == BakeContextField::SkyAtmosphereLightDirection ||
            field == BakeContextField::SkyAtmosphereGroundIlluminance ||
            field == BakeContextField::SkyAtmosphereLightIlluminance) {
            const bool hasPosition = field == BakeContextField::SkyAtmosphereLightIlluminance;
            uint32 light = 0;
            Vec3d position;
            if (!sky::ReadLight(arguments, hasPosition ? 1 : 0, lane, light) ||
                (hasPosition && !sky::ReadTranslated(arguments, lane, camera, position))) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            const BakeSkyLights& lights = place.atmosphere->Lights();
            put(hasPosition ? place.atmosphere->LightIlluminance(position, light)
                : field == BakeContextField::SkyAtmosphereLightDirection
                    ? lights.directions[light]
                    : lights.groundIlluminance[light]);
            Write(value.type, values, out.Lane(lane));
            continue;
        }

        sky::SkyPoint point;
        if (!sky::PointOf(state, camera, batch, lane, point)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        switch (field) {
        case BakeContextField::SkyTranslatedPosition:
            put(point.translated);
            break;
        case BakeContextField::SkyCameraVector:
            put((-point.translated).NormalizedOr(Vec3d::Zero()));
            break;
        case BakeContextField::SkyTwoSidedSign:
            values[0] = place.isTwoSided && !state.place.points[lane].isFront ? -1.0 : 1.0;
            break;
        case BakeContextField::SkyPixelDepth:
            values[0] = point.depth;
            break;
        case BakeContextField::SkyViewportUv:
        case BakeContextField::SkyPixelPosition:
        case BakeContextField::SkySvPosition:
        case BakeContextField::SkyScreenPosition:
            sky::PutScreen(field, point, state.view->gridSide, camera.nearPlaneCm, values);
            break;
        case BakeContextField::SkyAtmosphereAerialPerspective: {
            Vec3d position;
            if (!sky::ReadTranslated(arguments, lane, camera, position)) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            const Vec4d aerial = place.atmosphere->AerialPerspective(position, point.ndc);
            put(Vec3d(aerial.x, aerial.y, aerial.z));
            values[3] = aerial.w;
            break;
        }
        default:
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Write(value.type, values, out.Lane(lane));
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
