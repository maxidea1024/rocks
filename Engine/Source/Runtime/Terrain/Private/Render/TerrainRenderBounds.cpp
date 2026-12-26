// 지형 component 렌더 bounds(Docs/Design/Terrain 3.10.1절 — UE ULandscapeComponent::CalcBounds,
// L/Private/Landscape.cpp:2308–2320).
#include <Terrain/Render/TerrainRenderBounds.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>

namespace rocks {

namespace {

// 이보다 작은 |scale Z|는 0으로 본다(나누면 local 상자가 무한대가 된다).
constexpr double TerrainBoundsMinScale = 1e-8;

// 상자의 아래·위 Z를 넓힌다. 음수 넓힘이 상자를 뒤집으면 가운데로 모은다.
BoxSphereBounds<double> TerrainBoundsExpandZ(const BoxSphereBounds<double>& bounds, double below,
                                             double above) noexcept {
    double low = bounds.origin.z - bounds.boxExtent.z - below;
    double high = bounds.origin.z + bounds.boxExtent.z + above;
    if (low > high) {
        low = (low + high) * 0.5;
        high = low;
    }

    BoxSphereBounds<double> expanded = bounds;
    expanded.origin.z = (low + high) * 0.5;
    expanded.boxExtent.z = (high - low) * 0.5;
    expanded.sphereRadius = expanded.boxExtent.Length();
    return expanded;
}

} // namespace

TerrainRenderBounds TerrainRenderBounds::Compute(const Box<double>& localBox,
                                                 const Transform& localToWorld, double negativeZ,
                                                 double positiveZ) noexcept {
    BoxSphereBounds<double> local;
    local.origin = (localBox.min + localBox.max) * 0.5;
    local.boxExtent = (localBox.max - localBox.min) * 0.5;
    local.sphereRadius = local.boxExtent.Length();

    TerrainRenderBounds bounds;
    const BoxSphereBounds<double> moved =
        TransformBoxSphereBounds(local, localToWorld.ToMatrix(), BoundsSphereRule::BoxExtent);
    bounds.world = TerrainBoundsExpandZ(moved, negativeZ, positiveZ);

    const double scale = localToWorld.scale.z;
    const double size = math::Abs(scale);
    if (size < TerrainBoundsMinScale) {
        bounds.local = local;
        return bounds;
    }

    const double below = scale > 0.0 ? negativeZ : positiveZ;
    const double above = scale > 0.0 ? positiveZ : negativeZ;
    bounds.local = TerrainBoundsExpandZ(local, below / size, above / size);
    return bounds;
}

} // namespace rocks
