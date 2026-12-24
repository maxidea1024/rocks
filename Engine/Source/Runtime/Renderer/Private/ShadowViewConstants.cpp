#include <Renderer/ShadowViewConstants.h>

#include <Core/Math/Vector4.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>

// 그림자 view의 View 상수다(Docs/Design/Renderer 53.3절).
namespace rocks::render {

void MakeShadowViewConstants(const ShadowViewSetup& setup, const RenderView& context,
                             const ViewConstants& scene, ViewConstants& out) noexcept {
    out = scene;
    out.msaaSampleCount = 1;
    // 행 벡터 p·M = (dot(p, X), dot(p, Y), dot(p, Z))다.
    const Mat4d toView =
        Mat4d::FromColumns(Vector4<double>(setup.axisX.x, setup.axisX.y, setup.axisX.z, 0.0),
                           Vector4<double>(setup.axisY.x, setup.axisY.y, setup.axisY.z, 0.0),
                           Vector4<double>(setup.axisZ.x, setup.axisZ.y, setup.axisZ.z, 0.0),
                           Vector4<double>(0.0, 0.0, 0.0, 1.0));
    out.translatedWorldToView = ToShaderMatrix(toView);
    out.viewToTranslatedWorld = ToShaderMatrix(toView.Transposed());
    out.translatedWorldToClip = ToShaderMatrix(context.translatedWorldToClipNoJitter);
    out.clipToTranslatedWorld = ToShaderMatrix(context.clipToTranslatedWorldNoJitter);
    out.viewToClip = ToShaderMatrix(context.viewToClipNoJitter);
    out.clipToView = ToShaderMatrix(context.clipToViewNoJitter);
    out.temporalAaParams = {0.0f, 1.0f, 0.0f, 0.0f};
    out.materialTextureMipBias = 0.0f;
    out.materialTextureDerivativeMultiply = 1.0f;
    const float tile = static_cast<float>(setup.tileResolution);
    out.renderSize = {tile, tile};
    out.invRenderSize = {1.0f / tile, 1.0f / tile};
    out.viewRectMin = {static_cast<float>(setup.atlasX), static_cast<float>(setup.atlasY)};
}

} // namespace rocks::render
