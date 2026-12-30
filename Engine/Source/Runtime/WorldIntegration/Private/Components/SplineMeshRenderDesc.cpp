#include <WorldIntegration/Components/SplineMeshRenderDesc.h>

namespace rocks {

namespace {

static_assert(static_cast<uint8>(render::RenderSplineMeshAxis::X) ==
              static_cast<uint8>(SplineMeshAxis::X));
static_assert(static_cast<uint8>(render::RenderSplineMeshAxis::Y) ==
              static_cast<uint8>(SplineMeshAxis::Y));
static_assert(static_cast<uint8>(render::RenderSplineMeshAxis::Z) ==
              static_cast<uint8>(SplineMeshAxis::Z));

Vec3 SplineRenderVector(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

Vec2 SplineRenderVector(const Vec2d& value) noexcept {
    return Vec2(static_cast<float>(value.x), static_cast<float>(value.y));
}

} // namespace

render::RenderSplineMeshDesc SplineMeshRenderDesc(const SplineMeshCurve& curve) noexcept {
    const SplineMeshParams& params = curve.Params();
    render::RenderSplineMeshDesc desc;
    desc.startPosition = SplineRenderVector(params.startPos);
    desc.endPosition = SplineRenderVector(params.endPos);
    desc.startTangent = SplineRenderVector(params.startTangent);
    desc.endTangent = SplineRenderVector(params.endTangent);
    desc.startScale = SplineRenderVector(params.startScale);
    desc.endScale = SplineRenderVector(params.endScale);
    desc.startOffset = SplineRenderVector(params.startOffset);
    desc.endOffset = SplineRenderVector(params.endOffset);
    desc.startRoll = static_cast<float>(params.startRoll);
    desc.endRoll = static_cast<float>(params.endRoll);
    desc.upDirection = SplineRenderVector(curve.UpDir());
    desc.meshLow = static_cast<float>(curve.MeshLow());
    desc.meshRange = static_cast<float>(curve.MeshRange());
    desc.minRatio = static_cast<float>(curve.MinRatio());
    desc.maxRatio = static_cast<float>(curve.MaxRatio());
    desc.polyteClusterBoundsScale = params.polyteClusterBoundsScale;
    desc.forwardAxis = static_cast<render::RenderSplineMeshAxis>(curve.ForwardAxis());
    desc.smoothInterpolation = curve.SmoothsRollAndScale();
    return desc;
}

render::RenderLocalBounds SplineMeshRenderBounds(const SplineMeshCurve& curve) noexcept {
    const ComponentBounds bounds = curve.DeformBounds();
    return render::RenderLocalBounds{bounds.origin, bounds.boxExtent, bounds.sphereRadius};
}

} // namespace rocks
