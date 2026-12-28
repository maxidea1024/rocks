#include <Renderer/RadiaCardView.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RadiaSurfaceCache.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

namespace {

// 앞면에서 물러나는 거리다(깊이 반 크기에 대한 비율과 하한 cm).
constexpr double CardViewPaddingRatio = 1.0e-4;
constexpr double CardViewMinPadding = 0.01;

} // namespace

RadiaCardView MakeRadiaCardView(const RadiaCard& card, const RadiaCapture& capture) noexcept {
    const Vec3d extent(card.halfExtent);
    const Vec3d right(card.axisX);
    const Vec3d up(card.axisY);
    const Vec3d forward = -Vec3d(card.axisZ);
    const double padding = math::Max(extent.z * CardViewPaddingRatio, CardViewMinPadding);
    const double depth = 2.0 * (extent.z + padding);

    // 페이지가 덮는 카드 평면이다. 카드 UV의 v는 아래로 커진다.
    const RadiaCardRect& page = capture.cardRect;
    const double left = extent.x * (2.0 * static_cast<double>(page.minX) - 1.0);
    const double rightEdge = extent.x * (2.0 * static_cast<double>(page.maxX) - 1.0);
    const double top = extent.y * (1.0 - 2.0 * static_cast<double>(page.minY));
    const double bottom = extent.y * (1.0 - 2.0 * static_cast<double>(page.maxY));
    const double width = rightEdge - left;
    const double height = top - bottom;

    RadiaCardView view;
    view.rect = capture.source;
    view.cameraLocation = card.origin - forward * (extent.z + padding);
    // 행 벡터 p·M = (dot(p, 오른쪽), dot(p, 위), dot(p, 앞))이다.
    view.translatedWorldToView = Mat4d::FromColumns(
        Vector4<double>(right.x, right.y, right.z, 0.0), Vector4<double>(up.x, up.y, up.z, 0.0),
        Vector4<double>(forward.x, forward.y, forward.z, 0.0), Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.viewToTranslatedWorld = view.translatedWorldToView.Transposed();
    view.viewToClip = Mat4d::FromColumns(
        Vector4<double>(2.0 / width, 0.0, 0.0, -(left + rightEdge) / width),
        Vector4<double>(0.0, 2.0 / height, 0.0, -(top + bottom) / height),
        Vector4<double>(0.0, 0.0, -1.0 / depth, 1.0), Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.clipToView = Mat4d::FromColumns(
        Vector4<double>(0.5 * width, 0.0, 0.0, 0.5 * (left + rightEdge)),
        Vector4<double>(0.0, 0.5 * height, 0.0, 0.5 * (top + bottom)),
        Vector4<double>(0.0, 0.0, -depth, depth), Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.translatedWorldToClip = view.translatedWorldToView * view.viewToClip;
    view.clipToTranslatedWorld = view.clipToView * view.viewToTranslatedWorld;
    return view;
}

void MakeRadiaCardViewConstants(const RadiaCardView& view, uint32 captureAtlasSize,
                                float preExposure, const ViewConstants& scene,
                                ViewConstants& out) noexcept {
    out = scene;
    const shader::ShaderFloat4x4 worldToView = ToShaderMatrix(view.translatedWorldToView);
    const shader::ShaderFloat4x4 viewToWorld = ToShaderMatrix(view.viewToTranslatedWorld);
    const shader::ShaderFloat4x4 viewToClip = ToShaderMatrix(view.viewToClip);
    const shader::ShaderFloat4x4 clipToView = ToShaderMatrix(view.clipToView);
    const shader::ShaderFloat4x4 worldToClip = ToShaderMatrix(view.translatedWorldToClip);
    const shader::ShaderFloat4x4 clipToWorld = ToShaderMatrix(view.clipToTranslatedWorld);
    out.translatedWorldToView = worldToView;
    out.viewToTranslatedWorld = viewToWorld;
    out.translatedWorldToCameraView = worldToView;
    out.cameraViewToTranslatedWorld = viewToWorld;
    out.viewToClip = viewToClip;
    out.clipToView = clipToView;
    out.translatedWorldToClip = worldToClip;
    out.translatedWorldToClipNoJitter = worldToClip;
    out.clipToTranslatedWorld = clipToWorld;
    // 카드에는 이전 프레임이 없다.
    out.prevTranslatedWorldToView = worldToView;
    out.prevViewToTranslatedWorld = viewToWorld;
    out.prevTranslatedWorldToCameraView = worldToView;
    out.prevCameraViewToTranslatedWorld = viewToWorld;
    out.prevViewToClip = viewToClip;
    out.prevClipToView = clipToView;
    out.prevTranslatedWorldToClip = worldToClip;
    out.prevTranslatedWorldToClipNoJitter = worldToClip;
    out.prevClipToTranslatedWorld = clipToWorld;
    SplitDoubleFloat(view.cameraLocation, out.cameraPositionHigh, out.cameraPositionLow);
    out.prevCameraPositionHigh = out.cameraPositionHigh;
    out.prevCameraPositionLow = out.cameraPositionLow;

    constexpr shader::ShaderFloat4 OrthographicTangents = {1.0f, 1.0f, 1.0f, 1.0f};
    out.tanAndInvTanHalfFov = OrthographicTangents;
    out.prevTanAndInvTanHalfFov = OrthographicTangents;
    out.firstPersonTanAndInvTanHalfFov = OrthographicTangents;
    out.prevFirstPersonTanAndInvTanHalfFov = OrthographicTangents;
    out.fieldOfView = {0.0f, 0.0f};
    out.prevFieldOfView = {0.0f, 0.0f};
    out.firstPersonFieldOfView = {0.0f, 0.0f};
    out.prevFirstPersonFieldOfView = {0.0f, 0.0f};
    out.firstPersonScale = 1.0f;
    out.prevFirstPersonScale = 1.0f;
    out.temporalAaParams = {0.0f, 1.0f, 0.0f, 0.0f};
    const Vec4 deviceZ = ComputeInvDeviceZToWorldZTransform(view.viewToClip);
    out.invDeviceZToWorldZTransform = {deviceZ.x, deviceZ.y, deviceZ.z, deviceZ.w};
    out.nearPlane = 0.0f;

    const float width = static_cast<float>(view.rect.width);
    const float height = static_cast<float>(view.rect.height);
    const float texel = 1.0f / static_cast<float>(captureAtlasSize);
    out.renderSize = {width, height};
    out.invRenderSize = {1.0f / width, 1.0f / height};
    out.viewRectMin = {static_cast<float>(view.rect.x), static_cast<float>(view.rect.y)};
    out.invBufferSize = {texel, texel};
    out.resolutionFraction = {1.0f, 1.0f};

    out.preExposure = preExposure;
    out.oneOverPreExposure = 1.0f / preExposure;
    out.materialTextureMipBias = 0.0f;
    out.materialTextureDerivativeMultiply = 1.0f;
    out.msaaSampleCount = 1;
    out.viewFlags = 0;
    out.viewMode = 0;
    out.reflectionCaptureParameters.x = 0;
}

PolyteCullView MakeRadiaCardCullView(const RadiaCard& card, const RadiaCapture& capture,
                                     const ViewConstants& constants) noexcept {
    const Vec3 forward = -card.axisZ;
    PolyteCullView view =
        MakePolyteCullView(constants, shader::ShaderFloat3{forward.x, forward.y, forward.z},
                           IntVec2(capture.source.width, capture.source.height));
    // 대상에 바로 그린다.
    view.raster = PolyteRasterMode::Hardware;
    // 카드는 카메라와 무관하게 찍는다.
    view.cullCameraCount = 0;
    return view;
}

} // namespace rocks::render
