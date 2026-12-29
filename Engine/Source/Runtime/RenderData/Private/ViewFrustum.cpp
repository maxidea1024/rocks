#include <RenderData/ViewFrustum.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Vector4.h>

namespace rocks::render {

namespace {

// clip 열 j(행 벡터 규약 clip = p·M이라 clip 성분 j = p·열 j)다.
Vector4<double> ClipColumn(const Mat4d& matrix, int column) noexcept {
    return Vector4<double>(matrix.At(0, column), matrix.At(1, column), matrix.At(2, column),
                           matrix.At(3, column));
}

// a·p + d ≥ 0이 안쪽인 평면을 단위 normal 평면으로 만든다(Plane: Dot(n, p) = distance).
bool AppendPlane(const Vector4<double>& clip, Plane<double>* planes, uint32& count) noexcept {
    auto plane = Plane<double>::TryMake(Vec3d(clip.x, clip.y, clip.z), -clip.w);
    if (!plane) {
        return false;
    }

    planes[count++] = plane.Value();
    return true;
}

} // namespace

const char* ValidateViewProjection(const ViewDesc& desc) noexcept {
    if (desc.projection == ViewProjection::Perspective) {
        if (!(desc.horizontalFov > 0.0) || !(desc.horizontalFov < math::Pi<double>) ||
            !(desc.nearPlane > 0.0) || !math::IsFinite(desc.nearPlane)) {
            return "perspective field of view or near plane is out of range";
        }

        if (!(desc.maxViewDistance >= 0.0) || !math::IsFinite(desc.maxViewDistance)) {
            return "max view distance is negative or not finite";
        }
    } else if (desc.projection == ViewProjection::Orthographic) {
        if (!(desc.orthoWidth > 0.0) || !math::IsFinite(desc.orthoWidth) ||
            !(desc.orthoNearPlane >= 0.0) || !math::IsFinite(desc.orthoFarPlane) ||
            !(desc.orthoFarPlane > desc.orthoNearPlane)) {
            return "orthographic width or clip planes are out of range";
        }
    } else {
        return "unknown projection";
    }

    return nullptr;
}

Result<Mat4d> TryMakeViewToClip(const ViewDesc& desc) noexcept {
    const double width = static_cast<double>(desc.renderSize.x);
    const double height = static_cast<double>(desc.renderSize.y);
    if (desc.projection == ViewProjection::Orthographic) {
        // UE FReversedZOrthoMatrix(OrthoWidth / 2, OrthoHeight / 2, …) — 높이는 폭 / 화면 비율.
        const double halfWidth = desc.orthoWidth * 0.5;
        return TryMakeOrthographic(halfWidth, halfWidth * height / width, desc.orthoNearPlane,
                                   desc.orthoFarPlane);
    }

    // near보다 먼 거리만 유한한 먼 평면이 된다(UE SceneCaptureRendering.cpp:1772).
    const bool finiteFar = desc.finiteFarPlane && desc.maxViewDistance > desc.nearPlane;
    return finiteFar ? TryMakePerspective(desc.horizontalFov * 0.5, width, height, desc.nearPlane,
                                          desc.maxViewDistance)
                     : TryMakePerspective(desc.horizontalFov * 0.5, width, height, desc.nearPlane);
}

Result<ConvexVolume<double>> TryMakeViewFrustum(const ViewDesc& desc) noexcept {
    const Rotator<double>& rotation = desc.cameraRotation;
    const bool valid = desc.renderSize.x > 0 && desc.renderSize.y > 0 &&
                       desc.cameraLocation.IsFinite() && math::IsFinite(rotation.pitch) &&
                       math::IsFinite(rotation.yaw) && math::IsFinite(rotation.roll) &&
                       ValidateViewProjection(desc) == nullptr;
    const auto viewToClip =
        valid ? TryMakeViewToClip(desc) : Result<Mat4d>::Failure(ErrorCode::InvalidArgument);
    if (!viewToClip) {
        return Result<ConvexVolume<double>>::Failure(viewToClip.Error());
    }

    const Mat4d view = MakeViewRotation(rotation);
    return TryMakeViewFrustum(desc, view, view * viewToClip.Value());
}

// UE 주 view의 GetViewFrustumBounds(…, false)와 같다(SceneView.cpp:807: near 평면 없음, reversed-Z
// far는 z ≥ 0). 무한 원평면 원근은 far가 없고, maxViewDistance가 0보다 크면 view 앞쪽의 그 거리에
// 먼 평면을 둔다(UE OverrideFarClippingPlaneDistance — SceneView.cpp:798).
Result<ConvexVolume<double>> TryMakeViewFrustum(const ViewDesc& desc,
                                                const Mat4d& translatedWorldToView,
                                                const Mat4d& translatedWorldToClip) noexcept {
    const bool orthographic = desc.projection == ViewProjection::Orthographic;
    const Vec3d forward(translatedWorldToView.At(0, 2), translatedWorldToView.At(1, 2),
                        translatedWorldToView.At(2, 2));
    const Vector4<double> x = ClipColumn(translatedWorldToClip, 0);
    const Vector4<double> y = ClipColumn(translatedWorldToClip, 1);
    const Vector4<double> z = ClipColumn(translatedWorldToClip, 2);
    const Vector4<double> w = ClipColumn(translatedWorldToClip, 3);
    Plane<double> planes[OrthographicFrustumPlanes];
    uint32 count = 0;
    const bool built =
        AppendPlane(w + x, planes, count) && AppendPlane(w - x, planes, count) &&
        AppendPlane(w + y, planes, count) && AppendPlane(w - y, planes, count) &&
        (!orthographic || AppendPlane(z, planes, count)) &&
        (orthographic || !(desc.maxViewDistance > 0.0) ||
         AppendPlane(Vector4<double>(-forward.x, -forward.y, -forward.z, desc.maxViewDistance),
                     planes, count));
    if (!built) {
        return Result<ConvexVolume<double>>::Failure(ErrorCode::InvalidArgument);
    }

    return ConvexVolume<double>::TryMake(Span<const Plane<double>>(planes, count));
}

} // namespace rocks::render
