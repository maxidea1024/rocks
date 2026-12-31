#include <Renderer/PolyteShadowView.h>

#include <Platform/PlatformMath.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/ShadowViewConstants.h>

namespace rocks::render {

namespace {

static_assert(PolyteCullCameraCount == MaxShadowCullCameras);

// clip z를 w − z로 바꾼다.
Mat4d WithReversedShadowDepth(Mat4d matrix) noexcept {
    for (int32 row = 0; row < 4; ++row) {
        matrix.At(row, 2) = matrix.At(row, 3) - matrix.At(row, 2);
    }

    return matrix;
}

// 원점이 카메라이고 축이 그림자 축인 view 공간의 투영이다.
Mat4d ShadowViewToClip(const ShadowViewSetup& setup) noexcept {
    ShadowViewSetup local = setup;
    local.origin = Vec3d(0.0, 0.0, 0.0);
    local.axisX = Vec3d(1.0, 0.0, 0.0);
    local.axisY = Vec3d(0.0, 1.0, 0.0);
    local.axisZ = Vec3d(0.0, 0.0, 1.0);
    return TranslatedWorldToShadowClip(local, local.origin);
}

} // namespace

PolyteCullView PolyteShadowViewOf(const ShadowViewSetup& setup,
                                  Span<const RenderViewResult> cameras) noexcept {
    const bool ortho = IsOrthographicShadow(setup.kind);
    PolyteCullView view;
    PolyteCullCamera& camera = view.current;
    camera.translatedToClip =
        ToShaderMatrix(WithReversedShadowDepth(TranslatedWorldToShadowClip(setup, setup.origin)));
    camera.viewToClip = ToShaderMatrix(WithReversedShadowDepth(ShadowViewToClip(setup)));
    SplitDoubleFloat(setup.origin, camera.positionHigh, camera.positionLow);
    camera.viewSize =
        IntVec2(static_cast<int32>(setup.tileResolution), static_cast<int32>(setup.tileResolution));
    view.previous = camera;
    view.forward =
        shader::ShaderFloat3{static_cast<float>(setup.axisZ.x), static_cast<float>(setup.axisZ.y),
                             static_cast<float>(setup.axisZ.z)};
    view.nearPlane = ortho ? 1.0f : static_cast<float>(setup.nearZ);
    view.nearClip = !ortho;
    view.raster = PolyteRasterMode::Hardware;
    float cameraCount = 0.0f;
    WriteShadowCullCameras(cameras, setup.origin, view.cullCameras, cameraCount);
    view.cullCameraCount = static_cast<uint32>(cameraCount);
    return view;
}

PolyteSettings PolyteShadowSettingsOf(const PolyteSettings& settings,
                                      const ShadowSettings& shadows) noexcept {
    PolyteSettings result = settings;
    result.maxPixelsPerEdge *= platform::PlatformMath::Pow(2.0f, shadows.polyteLodBias);
    return result;
}

PolyteSettings PolyteCardSettingsOf(const PolyteSettings& settings) noexcept {
    PolyteSettings result = settings;
    result.maxPixelsPerEdge = 1.0f;
    return result;
}

} // namespace rocks::render
