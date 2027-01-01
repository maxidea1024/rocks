#include <Renderer/ShadowViewConstants.h>

#include <Core/Math/Vector4.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/Renderer.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>

// 그림자 view의 View 상수다(Docs/Design/Renderer 53.3절).
namespace rocks::render {

void MakeVirtualShadowViewConstants(const RenderView& context, const ViewConstants& scene,
                                    ViewConstants& out) noexcept {
    out = scene;
    out.msaaSampleCount = 1;
    out.translatedWorldToClip = ToShaderMatrix(context.translatedWorldToClipNoJitter);
    out.clipToTranslatedWorld = ToShaderMatrix(context.clipToTranslatedWorldNoJitter);
    out.viewToClip = ToShaderMatrix(context.viewToClipNoJitter);
    out.clipToView = ToShaderMatrix(context.clipToViewNoJitter);
    out.temporalAaParams = {0.0f, 1.0f, 0.0f, 0.0f};
    out.materialTextureMipBias = 0.0f;
    out.materialTextureDerivativeMultiply = 1.0f;
}

void MakeShadowViewConstants(const ShadowViewSetup& setup, const RenderView& context,
                             const ViewConstants& scene, ViewConstants& out) noexcept {
    MakeVirtualShadowViewConstants(context, scene, out);
    // 행 벡터 p·M = (dot(p, X), dot(p, Y), dot(p, Z))다.
    const Mat4d toView =
        Mat4d::FromColumns(Vector4<double>(setup.axisX.x, setup.axisX.y, setup.axisX.z, 0.0),
                           Vector4<double>(setup.axisY.x, setup.axisY.y, setup.axisY.z, 0.0),
                           Vector4<double>(setup.axisZ.x, setup.axisZ.y, setup.axisZ.z, 0.0),
                           Vector4<double>(0.0, 0.0, 0.0, 1.0));
    out.translatedWorldToView = ToShaderMatrix(toView);
    out.viewToTranslatedWorld = ToShaderMatrix(toView.Transposed());
    const float tile = static_cast<float>(setup.tileResolution);
    out.renderSize = {tile, tile};
    out.invRenderSize = {1.0f / tile, 1.0f / tile};
    out.viewRectMin = {static_cast<float>(setup.atlasX), static_cast<float>(setup.atlasY)};
}

void WriteShadowCullCameras(Span<const RenderViewResult> cameras, const Vec3d& origin,
                            shader::ShaderFloat4 (&out)[MaxShadowCullCameras],
                            float& count) noexcept {
    count = static_cast<float>(cameras.Size());
    for (usize index = 0; index < MaxShadowCullCameras; ++index) {
        Vec3d offset;
        if (index < cameras.Size()) {
            offset = cameras[index].view.cameraLocation - origin;
        }

        out[index] = {static_cast<float>(offset.x), static_cast<float>(offset.y),
                      static_cast<float>(offset.z), 0.0f};
    }
}

} // namespace rocks::render
