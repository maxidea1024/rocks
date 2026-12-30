#include <Core/Math/MathUtility.h>
#include <MeshTools/StaticMeshScreenSizes.h>

// 자동 LOD 화면 크기(Docs/Design/MeshAnimationAssets 5.5.2절 8).
namespace rocks {

namespace {

namespace static_mesh_screen_sizes {

// UE가 거리를 구할 때 쓰는 화면이다(시야각 90도, 1920×1080).
constexpr float HalfScreenWidth = 960.0f;
constexpr float AspectRatio = 1920.0f / 1080.0f;
// 허용 픽셀 오차의 하한이다(UE UStaticMesh::MinimumAutoLODPixelError).
constexpr float MinimumPixelError = 1.e-8f;

float ReducedScreenSize(const StaticMeshLodScreenError& error, float sphereRadius) noexcept {
    const float viewDistance =
        error.maxDeviation * HalfScreenWidth / math::Max(error.pixelError, MinimumPixelError);
    // 오차가 중심이 아니라 bounds 겉에 있다고 보고 반지름만큼 물러난다. UE
    // ComputeBoundsScreenSize의 배율은 가로·세로 투영 가운데 큰 쪽(세로)이고, 지름을 견주므로 0.5와
    // 2가 지워진다.
    return AspectRatio * sphereRadius / math::Max(1.0f, viewDistance + sphereRadius);
}

} // namespace static_mesh_screen_sizes

} // namespace

void StaticMeshAutoScreenSizes(Span<const StaticMeshLodScreenError> errors, double sphereRadius,
                               Span<float> out) noexcept {
    float power = 1.0f;
    for (usize index = 0; index < out.Size(); ++index) {
        if (index == 0) {
            out[index] = StaticMeshLod0ScreenSize;
            continue;
        }

        power *= StaticMeshAutoLodPowerBase;
        const bool reduced = index < errors.Size() && errors[index].maxDeviation > 0.0f;
        const float size = reduced ? static_mesh_screen_sizes::ReducedScreenSize(
                                         errors[index], static_cast<float>(sphereRadius))
                                   : power;
        out[index] = size > out[index - 1] ? out[index - 1] / 2.0f : size;
    }
}

void StaticMeshAutoScreenSizes(Span<float> out) noexcept {
    StaticMeshAutoScreenSizes(Span<const StaticMeshLodScreenError>(), 0.0, out);
}

} // namespace rocks
