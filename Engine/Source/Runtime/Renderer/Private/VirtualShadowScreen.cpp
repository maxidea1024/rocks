#include <Renderer/VirtualShadowScreen.h>

#include <Renderer/RenderView.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowSettings.h>

namespace rocks::render {

VirtualShadowScreen VirtualShadowScreenOf(const RenderView& view,
                                          const VirtualShadowSettings& settings) noexcept {
    // 설정의 단위다. 1이면 시야 반폭의 1/1000이다.
    constexpr double NormalBiasUnit = 1.0 / 1000.0;
    VirtualShadowScreen screen;
    screen.camera = view.cameraLocation;
    screen.pixelSize = VirtualShadowPixelSize(view, 1.0);
    // 투영의 첫 칸의 역수는 원근이면 반시야각의 tan, 직교면 화면의 반폭이다.
    screen.normalBias = settings.normalBias * NormalBiasUnit / view.viewToClipNoJitter.At(0, 0);
    screen.screenReach = settings.screenRayLength * 0.5 * view.renderSize.y * screen.pixelSize;
    screen.orthographic = view.projection == ViewProjection::Orthographic;
    return screen;
}

} // namespace rocks::render
