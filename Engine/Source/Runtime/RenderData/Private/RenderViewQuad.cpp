#include <RenderData/RenderViewQuad.h>

#include <Core/Math/MathUtility.h>
#include <Curves/TangentCurve.h>

namespace rocks::render {

namespace render_view_quad_cpp {

namespace {

float EvaluateCurve(const RenderViewQuadCurve& curve, float distance) noexcept {
    return curve.present ? EvaluateTangentCurveKeys(curve.defaultValue, curve.preExtrapolation,
                                                    curve.postExtrapolation, curve.keys, distance)
                         : 1.0f;
}

// 위치를 없앤 행렬이다. normalizes면 축마다 길이를 1로 만든다(셰이더가 방향을 옮기는 행렬).
Mat4d LinearPart(const Mat4d& matrix, bool normalizes) noexcept {
    Mat4d out;
    for (int axis = 0; axis < 3; ++axis) {
        Vec3d row = matrix.GetScaledAxis(axis);
        if (normalizes) {
            row = row / row.Length();
        }

        out.SetRow(axis, Vec4d(row.x, row.y, row.z, 0.0));
    }

    return out;
}

bool IsFiniteVector(const Vec3& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

} // namespace

} // namespace render_view_quad_cpp

Span<const uint16> RenderViewQuadIndices(bool mirrored) noexcept {
    static constexpr uint16 Front[RenderViewQuadIndexCount] = {0, 1, 2, 2, 1, 3};
    static constexpr uint16 Mirrored[RenderViewQuadIndexCount] = {0, 2, 1, 2, 3, 1};
    return Span<const uint16>(mirrored ? Mirrored : Front, RenderViewQuadIndexCount);
}

bool BuildRenderViewQuad(const RenderViewQuad& quad, const RenderViewQuadView& view,
                         const Mat4d& localToWorld,
                         RenderViewQuadVertex (&vertices)[RenderViewQuadVertexCount]) noexcept {
    using namespace render_view_quad_cpp;
    // 모서리는 원점에서의 차이로 옮긴다. 원점에서 먼 물체도 정밀도를 잃지 않는다.
    const Mat4d linear = LinearPart(localToWorld, false);
    auto toLocal = linear.TryInverse();
    if (!toLocal) {
        return false;
    }

    auto directionToLocal = LinearPart(localToWorld, true).TryInverse();
    if (!directionToLocal) {
        return false;
    }

    const Vec3d offset = localToWorld.GetTranslation() - view.cameraLocation;
    const float distance = static_cast<float>(offset.Length());
    const double sizeScale = static_cast<double>(EvaluateCurve(quad.sizeCurve, distance));
    double halfHeight = static_cast<double>(quad.halfHeight) * sizeScale;
    double halfWidth = static_cast<double>(quad.halfWidth) * sizeScale;
    if (quad.sizeIsInScreenSpace) {
        // 원점의 clip w다.
        const double depth = view.orthographic ? 1.0 : Dot(offset, view.forward);
        halfHeight *= depth;
        halfWidth *= depth * view.widthScale;
    }

    const float opacity = EvaluateCurve(quad.opacityCurve, distance);
    const Vec3d down = view.up * -1.0;
    const Vec3d facing = view.forward * -1.0;
    const double handedness = Dot(Cross(facing, view.right), down) * linear.Determinant();
    const Vec3 tangent(directionToLocal.Value().TransformVector(view.right));
    const Vec3 normal(directionToLocal.Value().TransformVector(facing));
    if (!math::IsFinite(opacity) || !IsFiniteVector(tangent) || !IsFiniteVector(normal)) {
        return false;
    }

    for (uint32 index = 0; index < RenderViewQuadVertexCount; ++index) {
        const bool isRight = index >= 2;
        const bool isBottom = (index & 1u) != 0;
        const Vec3d corner = view.right * (isRight ? halfWidth : -halfWidth) +
                             view.up * (isBottom ? -halfHeight : halfHeight);
        RenderViewQuadVertex& vertex = vertices[index];
        vertex.position = Vec3(toLocal.Value().TransformVector(corner));
        if (!IsFiniteVector(vertex.position)) {
            return false;
        }

        vertex.tangent = tangent;
        vertex.normal = normal;
        vertex.bitangentSign = handedness < 0.0 ? -1.0f : 1.0f;
        vertex.texCoord = Vec2(isRight ? 1.0f : 0.0f, isBottom ? 1.0f : 0.0f);
        vertex.opacity = math::Clamp(opacity, 0.0f, 1.0f);
    }

    return true;
}

} // namespace rocks::render
