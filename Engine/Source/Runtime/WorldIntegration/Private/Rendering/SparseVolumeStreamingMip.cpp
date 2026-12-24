#include <WorldIntegration/Rendering/SparseVolumeStreamingMip.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks {

SparseVolumeStreamingView SparseVolumeStreamingViewOf(const render::ViewDesc& view) noexcept {
    const double width =
        static_cast<double>(view.outputSize.x > 0 ? view.outputSize.x : view.renderSize.x);
    // 투영 행렬 M[0][0]이다.
    const double scale = view.projection == render::ViewProjection::Orthographic
                             ? 2.0 / view.orthoWidth
                             : 1.0 / math::Tan(view.horizontalFov * 0.5);
    return SparseVolumeStreamingView{view.cameraLocation, width * scale};
}

float OptimalSparseVolumeStreamingMip(Span<const SparseVolumeStreamingView> views,
                                      const Vec3d& boundsCenter, const Vec3d& boundsExtent,
                                      const IntVec3& resolution, int32 mipCount,
                                      float mipBias) noexcept {
    const double lastMip = static_cast<double>(math::Max(mipCount, 1) - 1);
    const double largestExtent =
        math::Max(boundsExtent.x, math::Max(boundsExtent.y, boundsExtent.z));
    const double smallestResolution =
        static_cast<double>(math::Min(resolution.x, math::Min(resolution.y, resolution.z)));
    double best = lastMip;
    for (const SparseVolumeStreamingView& view : views) {
        // 거리 1에서 픽셀 하나의 폭과, 볼륨 상자에서 가장 가까운 곳까지의 거리다. 상자 안쪽 축의
        // 음수 값도 길이에 든다(UE와 같다).
        const double pixelWidth = 1.0 / (view.fovScreenSize * 0.5);
        const Vec3d offset(math::Abs(view.origin.x - boundsCenter.x) - boundsExtent.x,
                           math::Abs(view.origin.y - boundsCenter.y) - boundsExtent.y,
                           math::Abs(view.origin.z - boundsCenter.z) - boundsExtent.z);
        const double distance = math::Max(1.0, offset.Length());
        const double coverage = 2.0 * largestExtent / (distance * pixelWidth);
        // 크기가 0인 볼륨은 화면을 덮지 않는다.
        const double mip =
            coverage > 0.0 ? platform::PlatformMath::Log2(smallestResolution / coverage) + mipBias
                           : lastMip;
        best = math::Min(best, math::Clamp(mip, 0.0, lastMip));
    }

    return static_cast<float>(best);
}

} // namespace rocks
