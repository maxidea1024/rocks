#include "ExtractMeshUse.h"
#include "SkyTargets.h"

#include <Core/Math/MathUtility.h>

// 하늘 capture가 찍는 먼 기하 모으기다(Docs/Design/Ignis 14.12.5절 "대상").
namespace rocks::bake_extract {

namespace extract_sky_targets {

namespace {

// IGN036 detail이다: 1 굽기가 다루지 않는 종류의 컴포넌트.
constexpr uint64 UnsupportedPrimitive = 1;

bool IsInsideThreshold(const SkyRecord& sky, const Vec3d& point) noexcept {
    const Vec3d offset = point - sky.position;
    return math::Abs(offset.x) <= sky.distanceThreshold &&
           math::Abs(offset.y) <= sky.distanceThreshold &&
           math::Abs(offset.z) <= sky.distanceThreshold;
}

// 컴포넌트의 경계가 문턱 밖에 닿는지다. 크기가 0인 경계는 런타임 메시가 아직 없는 것이라 밖으로
// 친다.
bool MayReach(const SkyRecord& sky, const SkySkippedPrimitive& primitive) noexcept {
    const Vec3d& extent = primitive.boxExtent;
    if (extent.x <= 0.0 && extent.y <= 0.0 && extent.z <= 0.0) {
        return true;
    }

    return !IsInsideThreshold(sky, primitive.boxCenter - extent) ||
           !IsInsideThreshold(sky, primitive.boxCenter + extent);
}

} // namespace

} // namespace extract_sky_targets

bool IsSkyCaptureTarget(const ExtractState& state, const MeshComponent& component,
                        uint32 subIndex) noexcept {
    if (!state.CapturesSky() || !component.visibleInSkyCapture) {
        return false;
    }

    // 옮긴 꼭짓점이 모두 안이면 상자도 안이다.
    const MeshBuildBounds& bounds = state.meshes[component.mesh].lods[0].bounds;
    const Mat4d& world = InstanceWorld(component, subIndex);
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3d local((corner & 1) != 0 ? bounds.boxMax.x : bounds.boxMin.x,
                          (corner & 2) != 0 ? bounds.boxMax.y : bounds.boxMin.y,
                          (corner & 4) != 0 ? bounds.boxMax.z : bounds.boxMin.z);
        if (!extract_sky_targets::IsInsideThreshold(state.skies[0], world.TransformPoint(local))) {
            return true;
        }
    }

    return false;
}

Result<void> CollectSkyCapture(ExtractState& state) noexcept {
    // Static sky light의 하늘은 굽는 물체와 광원만 본다(UE bStaticSceneOnly).
    const bool seesMovable =
        state.CapturesSky() && state.skies[0].sky.mobility == BakeLightMobility::Stationary;
    if (!seesMovable || state.skies[0].emissiveOnly) {
        state.skyOnlyLights.Clear();
    }

    if (seesMovable) {
        for (SkyMeshCandidate& candidate : state.skyMeshes) {
            if (auto added = AddMeshComponent(state, candidate.mesh, Move(candidate.component));
                !added) {
                return added;
            }
        }
    }

    state.skyMeshes.Clear();
    if (!state.CapturesSky()) {
        return Result<void>::Success();
    }

    for (const SkySkippedPrimitive& primitive : state.skySkipped) {
        if ((!primitive.isStatic && !seesMovable) ||
            !extract_sky_targets::MayReach(state.skies[0], primitive)) {
            continue;
        }

        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::SkyCapturePrimitiveSkipped,
                                       IgnisDiagnosticSeverity::Warning, primitive.component,
                                       primitive.key, extract_sky_targets::UnsupportedPrimitive);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
