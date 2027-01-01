#include <Renderer/PolyteCullView.h>

#include <Core/Math/MathUtility.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

namespace {

namespace layout = polyte_layout;

static_assert(PolyteCullViewRows == layout::PolyteViewFloat4Count);
static_assert(PolyteCullCameraCount == layout::PolyteViewCullCameraLimit);
static_assert(PolyteNoiseFrames == layout::PolyteNoiseFrameCount);

// 픽셀 한계의 아래 한계다. 0이면 모든 메시가 가장 자세한 단계로 간다.
constexpr float PolyteMinPixelLimit = 0.01f;
// 모든 cluster가 하드웨어 한계를 넘는 배율이다.
constexpr float PolyteAlwaysHardwareScale = 1.0e20f;

void EncodePolyteMatrix(const shader::ShaderFloat4x4& matrix, shader::ShaderFloat4* rows) noexcept {
    for (usize row = 0; row < 4; ++row) {
        rows[row] =
            shader::ShaderFloat4{matrix[row][0], matrix[row][1], matrix[row][2], matrix[row][3]};
    }
}

// pixels는 거리 1 cm에 있는 1 cm의 픽셀 수다.
float PolyteHardwareScale(PolyteRasterMode mode, float pixels,
                          const PolyteSettings& settings) noexcept {
    switch (mode) {
    case PolyteRasterMode::Software:
        return 0.0f;
    case PolyteRasterMode::Hardware:
        return PolyteAlwaysHardwareScale;
    case PolyteRasterMode::Auto:
        break;
    }

    if (!settings.computeRaster) {
        return PolyteAlwaysHardwareScale;
    }

    return pixels / math::Max(settings.minPixelsPerEdgeHardware, PolyteMinPixelLimit);
}

shader::ShaderFloat4 EncodePolyteSizes(const PolyteCullCamera& camera) noexcept {
    return shader::ShaderFloat4{
        static_cast<float>(camera.viewSize.x), static_cast<float>(camera.viewSize.y),
        static_cast<float>(camera.hzbSize.x), static_cast<float>(camera.hzbSize.y)};
}

} // namespace

bool IsOrthographicPolyteCamera(const PolyteCullCamera& camera) noexcept {
    return camera.viewToClip[3][3] >= 1.0f;
}

PolyteCullView MakePolyteCullView(const ViewConstants& constants,
                                  const shader::ShaderFloat3& forward, IntVec2 size) noexcept {
    PolyteCullView view;
    view.current.translatedToClip = constants.translatedWorldToClip;
    view.current.viewToClip = constants.viewToClip;
    view.current.positionHigh = constants.cameraPositionHigh;
    view.current.positionLow = constants.cameraPositionLow;
    view.current.viewSize = size;
    view.previous.translatedToClip = constants.prevTranslatedWorldToClip;
    view.previous.viewToClip = constants.prevViewToClip;
    view.previous.positionHigh = constants.prevCameraPositionHigh;
    view.previous.positionLow = constants.prevCameraPositionLow;
    view.previous.viewSize = size;
    view.forward = forward;
    view.nearPlane = constants.nearPlane;
    // 자기 카메라라 상대 위치는 0이다.
    view.cullCameraCount = 1;
    // 셰이딩이 같은 규칙으로 구한다(BasePass/MeshPassPolyteVoxel.rsh MeshPassPolyteNoiseFrame).
    view.noiseFrame = constants.temporalAaParams.y > 1.0f ? constants.stateFrameIndex : 0u;
    return view;
}

void EncodePolyteCullView(const PolyteCullView& view, const PolyteSettings& settings,
                          Span<shader::ShaderFloat4> out) noexcept {
    const PolyteCullCamera& current = view.current;
    const PolyteCullCamera& previous = view.previous;
    const bool ortho = IsOrthographicPolyteCamera(current);
    const bool occlusion =
        view.occlusion && previous.hzbMips != 0 && IsOrthographicPolyteCamera(previous) == ortho;
    uint32 flags = ortho ? layout::PolyteViewOrtho : 0u;
    flags |= ortho && !view.nearClip ? layout::PolyteViewNoNearClip : 0u;
    flags |= occlusion ? layout::PolyteViewOcclusion : 0u;
    flags |= view.primary ? layout::PolyteViewPrimary : 0u;
    // 거리 1 cm에 있는 1 cm의 픽셀 수다(UE FPackedView::UpdateLODScales).
    const float pixels = 0.5f * current.viewToClip[1][1] * static_cast<float>(current.viewSize.y);
    const float lodScale = pixels * settings.streamingQuality /
                           math::Max(settings.maxPixelsPerEdge, PolyteMinPixelLimit);
    const float hardwareScale = PolyteHardwareScale(view.raster, pixels, settings);
    const auto position = [](const shader::ShaderFloat3& value, float w) noexcept {
        return shader::ShaderFloat4{value.x, value.y, value.z, w};
    };
    EncodePolyteMatrix(current.translatedToClip, &out[layout::PolyteViewClip]);
    EncodePolyteMatrix(previous.translatedToClip, &out[layout::PolyteViewPreviousClip]);
    out[layout::PolyteViewCameraHigh] = position(current.positionHigh, view.nearPlane);
    out[layout::PolyteViewCameraLow] = position(current.positionLow, lodScale);
    out[layout::PolyteViewPreviousCameraHigh] = position(previous.positionHigh, hardwareScale);
    out[layout::PolyteViewPreviousCameraLow] =
        position(previous.positionLow,
                 static_cast<float>(view.shadowMap * layout::PolyteViewMapScale + view.shadowMip));
    out[layout::PolyteViewForward] = position(view.forward, static_cast<float>(flags));
    out[layout::PolyteViewSizes] = EncodePolyteSizes(current);
    out[layout::PolyteViewPreviousSizes] = EncodePolyteSizes(previous);
    out[layout::PolyteViewProjection] =
        shader::ShaderFloat4{current.viewToClip[2][2], current.viewToClip[3][2],
                             previous.viewToClip[2][2], previous.viewToClip[3][2]};
    out[layout::PolyteViewMips] = shader::ShaderFloat4{
        static_cast<float>(current.hzbMips), static_cast<float>(previous.hzbMips),
        static_cast<float>(view.cullCameraCount),
        static_cast<float>(view.noiseFrame % PolyteNoiseFrames)};
    for (usize index = 0; index < PolyteCullCameraCount; ++index) {
        out[layout::PolyteViewCullCameras + index] = view.cullCameras[index];
    }
}

} // namespace rocks::render
