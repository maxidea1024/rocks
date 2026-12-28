#include <Renderer/SplineMeshValues.h>

#include <Core/Math/MathUtility.h>
#include <Shared/SplineMeshLayout.h>

namespace rocks::render {

namespace {

shader::ShaderFloat4 SplineFloat4(const Vec3& value, float w) noexcept {
    return shader::ShaderFloat4{value.x, value.y, value.z, w};
}

} // namespace

bool IsFiniteSplineMesh(const RenderSplineMeshDesc& spline) noexcept {
    return spline.startPosition.IsFinite() && spline.endPosition.IsFinite() &&
           spline.startTangent.IsFinite() && spline.endTangent.IsFinite() &&
           spline.upDirection.IsFinite() && spline.startScale.IsFinite() &&
           spline.endScale.IsFinite() && spline.startOffset.IsFinite() &&
           spline.endOffset.IsFinite() && math::IsFinite(spline.startRoll) &&
           math::IsFinite(spline.endRoll) && math::IsFinite(spline.meshLow) &&
           math::IsFinite(spline.meshRange) && math::IsFinite(spline.minRatio) &&
           math::IsFinite(spline.maxRatio) && math::IsFinite(spline.polyteClusterBoundsScale) &&
           math::IsFinite(spline.polyteMaxStretch) && math::IsFinite(spline.polyteErrorScale) &&
           math::IsFinite(spline.polyteBulge);
}

bool IsSplineMeshStartMirrored(const RenderSplineMeshDesc& spline) noexcept {
    const bool flipsX = spline.startScale.x < 0.0f;
    const bool flipsY = spline.startScale.y < 0.0f;
    const bool flipsRange = spline.meshRange < 0.0f;
    return (flipsX != flipsY) != flipsRange;
}

void PackSplineMesh(const RenderSplineMeshDesc& spline, shader::ShaderFloat4* out) noexcept {
    const uint32 modes = static_cast<uint32>(spline.forwardAxis) +
                         (spline.smoothInterpolation ? SplineMeshSmoothMode : 0u);
    out[SplineMeshStartPositionFloat4] = SplineFloat4(spline.startPosition, spline.startRoll);
    out[SplineMeshEndPositionFloat4] = SplineFloat4(spline.endPosition, spline.endRoll);
    out[SplineMeshStartTangentFloat4] = SplineFloat4(spline.startTangent, spline.meshLow);
    out[SplineMeshEndTangentFloat4] = SplineFloat4(spline.endTangent, spline.meshRange);
    out[SplineMeshScaleFloat4] = {spline.startScale.x, spline.startScale.y, spline.endScale.x,
                                  spline.endScale.y};
    out[SplineMeshOffsetFloat4] = {spline.startOffset.x, spline.startOffset.y, spline.endOffset.x,
                                   spline.endOffset.y};
    out[SplineMeshUpFloat4] = SplineFloat4(spline.upDirection, static_cast<float>(modes));
    out[SplineMeshRatioFloat4] = {spline.minRatio, spline.maxRatio, spline.polyteClusterBoundsScale,
                                  0.0f};
    out[SplineMeshPolyteFloat4] = {spline.polyteMaxStretch, spline.polyteErrorScale,
                                   spline.polyteBulge, 0.0f};
}

} // namespace rocks::render
